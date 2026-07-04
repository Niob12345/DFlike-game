"""Интерфейс командной строки.

Запуск без аргументов — интерактивный режим (вопрос-ответ).
Запуск с аргументами:
    python -m mrparser --type ranobe --title "Shadow Slave" --out ~/books --translate
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

from .downloader import download_manga, download_ranobe
from .sources import GenericTocSource, SearchResult, Source, get_sources, source_names


def _ask(prompt: str, default: str = "") -> str:
    suffix = f" [{default}]" if default else ""
    answer = input(f"{prompt}{suffix}: ").strip()
    return answer or default


def _ask_yes_no(prompt: str, default: bool = False) -> bool:
    hint = "Y/n" if default else "y/N"
    answer = input(f"{prompt} ({hint}): ").strip().lower()
    if not answer:
        return default
    return answer in ("y", "yes", "д", "да", "1")


def _choose_result(results: list[SearchResult]) -> SearchResult | None:
    print("\nНайдено:")
    for i, res in enumerate(results, 1):
        source_name = res.raw.get("_source_name", "")
        extra = " / ".join(
            x for x in (res.title, res.year, res.status, source_name) if x
        )
        print(f"  {i}. {res.display_title}" + (f"  ({extra})" if extra else ""))
    while True:
        answer = input(f"Выберите номер (1-{len(results)}, 0 — отмена): ").strip()
        if answer == "0":
            return None
        if answer.isdigit() and 1 <= int(answer) <= len(results):
            return results[int(answer) - 1]
        print("Некорректный ввод.")


def _search_everywhere(sources: list[Source], query: str) -> list[SearchResult]:
    results: list[tuple[Source, SearchResult]] = []
    for source in sources:
        try:
            found = source.search(query)
        except ConnectionError as exc:
            print(f"  {source.name}: недоступен ({str(exc)[:80]}...)")
            continue
        except Exception as exc:
            print(f"  {source.name}: ошибка ({exc})")
            continue
        if found:
            print(f"  {source.name}: найдено {len(found)}")
        results.extend((source, r) for r in found)
    # Прикрепляем источник к результату, чтобы потом знать, откуда качать.
    for source, res in results:
        res.raw["_source"] = source
        res.raw["_source_name"] = source.name
    return [r for _, r in results]


def run(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        prog="mrparser",
        description="Парсер манги и ранобэ с открытых сайтов (MangaLib, RanobeLib).",
    )
    parser.add_argument(
        "--title",
        help="название произведения ИЛИ прямая ссылка (http...) на страницу "
        "оглавления на любом сайте переводчика",
    )
    parser.add_argument(
        "--type",
        choices=["manga", "ranobe"],
        dest="kind",
        help="тип произведения: manga или ranobe",
    )
    parser.add_argument(
        "--site",
        help="искать только на одном сайте (например: ranobelib, kakuyomu, "
        "remanga, dragonholic); список см. в README",
    )
    parser.add_argument("--out", help="папка для сохранения")
    parser.add_argument(
        "--translate",
        action="store_true",
        help="перевести ранобэ на русский (Google Translate), оригинал сохраняется",
    )
    parser.add_argument(
        "--limit",
        type=int,
        default=None,
        help="скачать только первые N глав (для проверки)",
    )
    parser.add_argument(
        "--first",
        action="store_true",
        help="не спрашивать, брать первый результат поиска",
    )
    args = parser.parse_args(argv)

    print("=== Парсер манги и ранобэ ===\n")

    kind = args.kind
    while kind not in ("manga", "ranobe"):
        kind = _ask("Что скачиваем — manga или ranobe", "ranobe").lower()

    title = args.title or _ask("Название произведения (или ссылка на оглавление)")
    if not title:
        print("Название не задано.")
        return 1

    out = args.out or _ask("Папка для сохранения", str(Path.cwd() / "downloads"))
    out_dir = Path(out).expanduser()
    out_dir.mkdir(parents=True, exist_ok=True)

    if title.startswith(("http://", "https://")):
        # Режим «по ссылке»: работает с любым сайтом переводчика.
        if kind == "manga":
            print("Скачивание манги по прямой ссылке пока не поддерживается — "
                  "используйте поиск по названию (mangalib, remanga).")
            return 1
        source: Source = GenericTocSource(title)
        try:
            chosen = source.resolve()
        except ConnectionError as exc:
            print(f"Ошибка: {exc}")
            return 1
        print(f"Произведение: {chosen.display_title}")
    else:
        try:
            sources = get_sources(kind, only=args.site)
        except ValueError as exc:
            print(f"{exc} Доступные: {', '.join(source_names(kind))}")
            return 1
        print(f"\nИщу «{title}» ({kind})...")
        results = _search_everywhere(sources, title)
        if not results:
            print("Ничего не найдено. Проверьте название и доступность сайтов.")
            return 1

        if args.first:
            chosen = results[0]
            print(f"Выбран первый результат: {chosen.display_title}")
        else:
            chosen = _choose_result(results)
        if chosen is None:
            print("Отменено.")
            return 0

        source = chosen.raw.pop("_source")

    try:
        if kind == "manga":
            download_manga(source, chosen, out_dir, limit=args.limit)
        else:
            translate = args.translate
            if not translate and args.title is None:
                translate = _ask_yes_no(
                    "Перевести на русский через Google Translate?", default=False
                )
            download_ranobe(
                source, chosen, out_dir, translate=translate, limit=args.limit
            )
    except (RuntimeError, ConnectionError) as exc:
        print(f"Ошибка: {exc}")
        return 1
    return 0


def main() -> None:
    try:
        sys.exit(run())
    except KeyboardInterrupt:
        print("\nПрервано пользователем.")
        sys.exit(130)
