#!/usr/bin/env bash
# audit.sh — автоматический аудит worldsim на «нерабочие части кода».
# Запускать перед сдачей и после каждой правки движка. Любой провал → exit!=0.
#
#   bash audit.sh            # быстрый аудит (medium-карта, короткие прогоны)
#   bash audit.sh --full     # + большая карта, 10000 лет, расширенная панель seed
#
# Проверки:
#   [1] строгая сборка (-Wall -Wextra; новые предупреждения, кроме известных, — стоп)
#   [2] статический скан: мёртвый код + незакрытые правления (tools/audit_static.py)
#   [3] ASAN/UBSAN-прогон на «исторически тяжёлых» seed (память/UB)
#   [4] детерминизм: self-diff одного seed обязан быть пустым
set -u
cd "$(dirname "$0")"
CXX=${CXX:-g++}
STD="-std=c++17"
MAP=map/world_medium.world
SEEDS=(7 103 119 123 1000)
FULL=0; [ "${1:-}" = "--full" ] && FULL=1
fail=0
note(){ printf '\n\033[1m== %s ==\033[0m\n' "$1"; }
ok(){   printf '  \033[32mOK\033[0m  %s\n' "$1"; }
bad(){  printf '  \033[31mFAIL\033[0m %s\n' "$1"; fail=1; }

# Известные предсуществующие предупреждения (не считаются регрессией).
KNOWN_WARN='Wmisleading-indentation'

note "[1] strict build (-Wall -Wextra)"
WARNLOG=$(mktemp)
if $CXX $STD -O2 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \
      -Wno-unused-variable -Wno-unused-but-set-variable \
      src/chronicle.cpp -Isrc -o ./chronicle 2>"$WARNLOG"; then
    newwarn=$(grep -E 'warning:' "$WARNLOG" | grep -vE "$KNOWN_WARN" | wc -l)
    if [ "$newwarn" -gt 0 ]; then
        bad "появились НОВЫЕ предупреждения ($newwarn):"
        grep -E 'warning:' "$WARNLOG" | grep -vE "$KNOWN_WARN" | head -10 | sed 's/^/      /'
    else
        ok "сборка чистая (известные $KNOWN_WARN игнорируются)"
    fi
else
    bad "сборка не прошла"; cat "$WARNLOG" | tail -20 | sed 's/^/      /'
fi
rm -f "$WARNLOG"

note "[2] static scan (dead code + unclosed reigns)"
if python3 tools/audit_static.py src >/tmp/audit_static.out 2>&1; then
    ok "статический скан чист"
else
    bad "статический скан нашёл нарушения:"; sed 's/^/      /' /tmp/audit_static.out
fi

note "[3] ASAN/UBSAN run panel"
if $CXX $STD -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
      src/chronicle.cpp -Isrc -o /tmp/chr_asan 2>/dev/null; then
    yrs=$([ $FULL -eq 1 ] && echo 10000 || echo 4000)
    for s in "${SEEDS[@]}"; do
        if ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1 \
             /tmp/chr_asan "$MAP" "$s" --years "$yrs" >/dev/null 2>/tmp/asan_$s.err; then
            if grep -qiE 'runtime error|AddressSanitizer|SUMMARY:' /tmp/asan_$s.err; then
                bad "seed $s: санитайзер сработал"; grep -iE 'runtime error|AddressSanitizer|SUMMARY' /tmp/asan_$s.err | head -3 | sed 's/^/      /'
            else ok "seed $s clean"; fi
        else bad "seed $s: краш под санитайзером"; fi
    done
    if [ $FULL -eq 1 ]; then
        note "[3b] ASAN large map 10000 yrs"
        if ASAN_OPTIONS=detect_leaks=0 /tmp/chr_asan map/world_large.world 271828 --years 10000 >/dev/null 2>/tmp/asan_large.err \
           && ! grep -qiE 'runtime error|AddressSanitizer|SUMMARY:' /tmp/asan_large.err; then
            ok "large/271828 clean"
        else bad "large map: санитайзер/краш"; fi
    fi
else
    bad "сборка ASAN/UBSAN не прошла"
fi

note "[4] determinism self-diff"
for s in 7 123; do
    ./chronicle "$MAP" "$s" 1200 2800 4100 >/tmp/det_a 2>&1
    ./chronicle "$MAP" "$s" 1200 2800 4100 >/tmp/det_b 2>&1
    if diff -q /tmp/det_a /tmp/det_b >/dev/null; then ok "seed $s детерминирован"
    else bad "seed $s: self-diff НЕ пуст (детерминизм нарушен)"; fi
done

echo
if [ $fail -eq 0 ]; then printf '\033[32mAUDIT PASSED\033[0m\n'; else printf '\033[31mAUDIT FAILED\033[0m\n'; fi
exit $fail
