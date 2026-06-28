#!/usr/bin/env python3
# audit_static.py — статический аудит worldsim.
# Ищет два класса "нерабочих частей кода":
#   1) DEAD: функции, определённые, но нигде не вызываемые (write-only / висячие).
#   2) UNCLOSED-REIGN: смена royalDynastyId без закрытия правления предыдущего дома.
#
# Возвращает ненулевой код, если найдено НЕ внесённое в allowlist нарушение —
# чтобы audit.sh падал на регрессиях. Известные/намеренные исключения вносятся
# в ALLOW_DEAD / ALLOW_DYNSWAP с обоснованием.
#
# Использование:  python3 tools/audit_static.py src
import re, sys, glob, os, collections

SRC = sys.argv[1] if len(sys.argv) > 1 else "src"

# --- Намеренно неиспользуемые символы (публичный API/задел). Каждый — с причиной. ---
ALLOW_DEAD = {
    # имя : причина, по которой отсутствие вызовов допустимо
    "main": "точка входа",
    "tick": "вызывается по интерфейсу/CRTP",
    "step": "главный цикл, дёргается харнессом",
    # --- baseline на момент аудита v11: рабочие, но пока не вызванные утилиты/accessor'ы ---
    # (не «сломаны», а вестигиальны; оставлены как API/задел. Новый мёртвый код впредь
    #  сюда НЕ вносить без причины — сканер должен на него падать.)
    "isCoast": "accessor флага берега — API WorldMap",
    "isLake": "accessor флага озера — API WorldMap",
    "descriptor": "текстовый дескриптор Ethos — API домена",
    "efficiency": "производный КПД державы — API домена",
    "fantasyRaces": "таблица фэнтези-рас — справочный API",
    "naturalDeathCauses": "пул причин смерти — справочный API",
    "fullRulerName": "полное имя правителя — API имён",
    "reachedIron": "флаг Железного века — API эпох",
    "yearOfEra": "год внутри эпохи — API эпох",
    "eraStart": "год начала эпохи — API эпох",
    "weighted": "взвешенный выбор — утилита RNG",
    "borderCached": "проверка кэша границ — внутренний хелпер",
    "peopleById": "accessor народа — API движка",
    # recordsAt: НЕЗАВЕРШЁННАЯ ФИЧА (C1/блок H). addRecord копит историю мест, но
    # единственный потребитель recordsAt() не подключён к выводу (chronicle/экспорт).
    # Оставлено в baseline осознанно — это задел под H-экспортёр, не регрессия.
    "recordsAt": "C1 слоистая история мест — задел под H-экспортёр (chronicle ещё не выводит)",
    # API двойного датирования эпох (показ/UI) — родственники yearOfEra/eraStart.
    "macroEraName": "имя макроэпохи — API эпох (UI)",
    "macroEraStart": "год начала макроэпохи — API эпох (UI)",
    "subEraName": "имя суб-эпохи — API эпох (UI)",
    "subEraStart": "год начала суб-эпохи — API эпох (UI)",
    "yearOfSub": "год внутри суб-эпохи — API эпох (UI)",
    "subAge": "под-возраст — справочный API эпох",
    "subPeriodName": "имя суб-периода — справочный API эпох",
    "subStartYear": "год начала суб-периода — справочный API эпох",
    # прочие справочные/задельные хелперы (baseline, не регрессия этой сессии)
    "gate": "сезонные ворота торговли — внутренний хелпер",
    "genWord": "генератор слогов имён — утилита",
    "invalidateRep": "сброс кэша репутации — внутренний хелпер",
    "seasonOpen": "проверка сезона — внутренний хелпер",
    "lairAt": "accessor логова по гексу — API карты (десктоп)",
    "biomeAtYear": "биом с учётом климат-сдвига года — API карты (задел)",
    # лямбды генератора (используются внутри generateWorld/serializeWorld; эвристика
    # сканера ложно метит лямбды как мёртвые функции).
    "bytesOf": "лямбда-сериализатор слоя .world (worldgen)",
    "floodComps": "лямбда заливки регионов (worldgen)",
}

# --- Строки смены династии, у которых закрытие правления НЕ требуется ---
# (новые государства: предыдущего правителя нет). Сверяется по текстовому контексту.
ALLOW_DYNSWAP_CONTEXT = (
    "foundColony", "foundState", "seedState", "newDynasty(peopleId,true)",  # учредительные
)

KEYWORDS = {"if", "for", "while", "switch", "catch", "return", "sizeof",
            "do", "else", "case", "and", "or", "not"}

# Имена-типы и прочее, что матчер определений может принять за функцию.
TYPE_NOISE = {"double", "float", "int", "bool", "char", "void", "auto", "size_t",
              "string", "uint8_t", "uint32_t", "uint64_t", "long", "short",
              "unsigned", "signed", "const", "static", "inline", "struct"}

def read_sources():
    files = []
    for ext in ("*.hpp", "*.cpp"):
        files += glob.glob(os.path.join(SRC, ext))
    return {f: open(f, encoding="utf-8", errors="replace").read() for f in files}

def strip_comments(code):
    code = re.sub(r"/\*.*?\*/", "", code, flags=re.S)
    code = re.sub(r"//[^\n]*", "", code)
    return code

# Доп. ПОТРЕБИТЕЛИ движка вне src/: десктоп-расширение (GDExtension) и UI на
# GDScript вызывают часть API (generateWorld/serializeWorld/riverClass/faunaAt/…).
# Учитываем их как «использование», иначе чистый скан src/ ложно метит их мёртвыми.
def read_extra_usage():
    root = os.path.dirname(os.path.abspath(SRC))
    pats = ["godot_port/gdextension/src/*.cpp", "godot_port/gdextension/src/*.h",
            "godot_port/worldforge/*.gd"]
    txt = []
    for p in pats:
        for f in glob.glob(os.path.join(root, p)):
            try: txt.append(open(f, encoding="utf-8", errors="replace").read())
            except OSError: pass
    return "\n".join(txt)

def find_dead_functions(src):
    code_nc = {f: strip_comments(c) for f, c in src.items()}
    allcode = "\n".join(code_nc.values()) + "\n" + read_extra_usage()
    # определения вида:  тип имя(args) [const] {   — без = (исключаем присваивания)
    defre = re.compile(r'([A-Za-z_]\w*)\s*\([^;{}=]*\)\s*(?:const)?\s*\{', re.M)
    defs = {}
    defcount = collections.Counter()
    for f, c in code_nc.items():
        for m in defre.finditer(c):
            nm = m.group(1)
            if nm in KEYWORDS or nm in TYPE_NOISE:
                continue
            # не считать std::foo(...) { ... } (стдлиб-вызов с лямбдой) за определение
            pre = c[max(0, m.start() - 2):m.start()]
            if pre.endswith("::"):
                continue
            defcount[nm] += 1
            defs.setdefault(nm, f)
    # вызовы: обычные name( и шаблонные name<...>(
    callre = re.compile(r'\b([A-Za-z_]\w*)\s*(?:<[^;{}()]*>)?\s*\(')
    uses = collections.Counter(m.group(1) for m in callre.finditer(allcode))
    dead = []
    for nm, f in sorted(defs.items()):
        if nm in ALLOW_DEAD:
            continue
        extra = uses[nm] - defcount[nm]
        if extra <= 0 and len(nm) >= 4 and nm[0].islower():
            dead.append((nm, f))
    return dead

def find_unclosed_reigns(src):
    """Каждое присваивание <state>.royalDynastyId=... у СУЩЕСТВУЮЩЕЙ державы должно
       сопровождаться закрытием правления (reignEnd/closeReign/endReign) рядом."""
    # присваивание именно через объект-державу: что-то.royalDynastyId = ...
    assign = re.compile(r'(\w+)\.royalDynastyId\s*=')
    problems = []
    for f, c in src.items():
        lines = c.splitlines()
        for i, ln in enumerate(lines):
            m = assign.search(ln)
            if not m:
                continue
            obj = m.group(1)
            window = "\n".join(lines[max(0, i-8):i+1])
            wide = "\n".join(lines[max(0, i-20):i+1])
            # учредительные контексты и свежесозданные локальные державы — пропускаем
            if any(k in wide for k in ALLOW_DYNSWAP_CONTEXT):
                continue
            # свежая локальная держава (колония/осколок) — у неё нет прежнего правителя.
            # эвристика: объект объявлен как `State <obj>` в окне выше.
            if re.search(r'\bState\s+&?\s*' + re.escape(obj) + r'\b', wide):
                continue
            # death-succession: монарх уже мёртв, closeReign(s,true) вызван в начале
            # цикла (маркер deadName уникален для этого блока) — повторные свопы линии
            # угасания закрывать не нужно.
            dctx = "\n".join(lines[max(0, i-45):i+10])
            if "deadName" in dctx:
                continue
            ctx = "\n".join(lines[max(0, i-8):i+9])
            if not re.search(r'reignEnd\s*=|closeReign\s*\(|endReign\s*\(', ctx):
                problems.append((f, i + 1, ln.strip()[:90]))
    return problems

def main():
    src = read_sources()
    if not src:
        print(f"audit_static: нет исходников в {SRC}", file=sys.stderr)
        return 2
    dead = find_dead_functions(src)
    unclosed = find_unclosed_reigns(src)

    print("=== DEAD FUNCTIONS (defined, never called) ===")
    if dead:
        for nm, f in dead:
            print(f"  [DEAD] {nm:24s} {f}")
    else:
        print("  none")

    print("\n=== UNCLOSED REIGNS (dynasty swap without reignEnd nearby) ===")
    if unclosed:
        for f, ln, txt in unclosed:
            print(f"  [REIGN] {f}:{ln}: {txt}")
    else:
        print("  none")

    fail = len(dead) + len(unclosed)
    print(f"\naudit_static: {len(dead)} dead, {len(unclosed)} unclosed-reign findings")
    return 1 if fail else 0

if __name__ == "__main__":
    sys.exit(main())
