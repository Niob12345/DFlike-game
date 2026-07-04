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
from .sources import SearchResult, Source, get_sources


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
        extra = " / ".join(x for x in (res.title, res.year, res.status) if x)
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
            print(f"! {source.name}: {exc}")
            continue
        results.extend((source, r) for r in found)
    # Прикрепляем источник к результату, чтобы потом знать, откуда качать.
    for source, res in results:
        res.raw["_source"] = source
    return [r for _, r in results]


def run(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        prog="mrparser",
        description="Парсер манги и ранобэ с открытых сайтов (MangaLib, RanobeLib).",
    )
    parser.add_argument("--title", help="название произведения")
    parser.add_argument(
        "--type",
        choices=["manga", "ranobe"],
        dest="kind",
        help="тип произведения: manga или ranobe",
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

    title = args.title or _ask("Название произведения")
    if not title:
        print("Название не задано.")
        return 1

    out = args.out or _ask("Папка для сохранения", str(Path.cwd() / "downloads"))
    out_dir = Path(out).expanduser()
    out_dir.mkdir(parents=True, exist_ok=True)

    sources = get_sources(kind)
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

    source: Source = chosen.raw.pop("_source")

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
