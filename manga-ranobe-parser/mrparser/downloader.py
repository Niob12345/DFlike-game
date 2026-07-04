"""Оркестрация скачивания: раскладка по папкам, главы, PDF, перевод."""

from __future__ import annotations

import json
from pathlib import Path

from .pdfmaker import make_pdf
from .sources.base import ChapterInfo, SearchResult, Source
from .utils import download_file, safe_filename


def _chapter_filename(index: int, chapter: ChapterInfo, ext: str = "") -> str:
    name = f"{index:04d}. {chapter.label}"
    return safe_filename(name) + ext


def _save_metadata(work_dir: Path, item: SearchResult, source: Source) -> None:
    slug = str(item.slug)
    if slug.startswith("http"):
        url = slug
    else:
        base = getattr(source, "site_url", "") or getattr(source, "base", "")
        url = f"{base}/{slug}" if base else ""
    meta = {
        "title": item.title,
        "title_ru": item.title_ru,
        "year": item.year,
        "status": item.status,
        "slug": item.slug,
        "source": source.name,
        "url": url,
    }
    (work_dir / "info.json").write_text(
        json.dumps(meta, ensure_ascii=False, indent=2), encoding="utf-8"
    )


def download_ranobe(
    source: Source,
    item: SearchResult,
    out_dir: Path,
    *,
    translate: bool = False,
    limit: int | None = None,
) -> Path:
    """Скачивает ранобэ: главы в .txt, единый PDF, опционально перевод на русский.

    Раскладка:
        <out>/<Название>/
            <Название>.pdf          — всё произведение одним файлом
            chapters/*.txt          — по главам
            info.json               — метаданные
            translated_ru/          — то же самое в переводе (если включён)
    """
    title = safe_filename(item.display_title)
    work_dir = out_dir / title
    chapters_dir = work_dir / "chapters"
    chapters_dir.mkdir(parents=True, exist_ok=True)
    _save_metadata(work_dir, item, source)

    print(f"Получаю список глав «{item.display_title}»...")
    chapter_list = source.chapters(item)
    if limit:
        chapter_list = chapter_list[:limit]
    if not chapter_list:
        raise RuntimeError("Список глав пуст — возможно, произведение недоступно.")
    print(f"Глав к скачиванию: {len(chapter_list)}")

    translator = None
    translated_dir = None
    if translate:
        from .translator import Translator

        translator = Translator(target="ru")
        translated_dir = work_dir / "translated_ru" / "chapters"
        translated_dir.mkdir(parents=True, exist_ok=True)

    original_book: list[tuple[str, str]] = []
    translated_book: list[tuple[str, str]] = []

    for i, chapter in enumerate(chapter_list, 1):
        print(f"  [{i}/{len(chapter_list)}] {chapter.label}")
        txt_path = chapters_dir / _chapter_filename(i, chapter, ".txt")
        if txt_path.exists():
            text = txt_path.read_text(encoding="utf-8")
        else:
            try:
                text = source.chapter_text(item, chapter)
            except ConnectionError as exc:
                print(f"    ! глава пропущена: {exc}")
                continue
            if not text.strip():
                print("    ! пустая глава, пропущена")
                continue
            txt_path.write_text(text, encoding="utf-8")
        original_book.append((chapter.label, text))

        if translator and translated_dir:
            tr_path = translated_dir / _chapter_filename(i, chapter, ".txt")
            if tr_path.exists():
                tr_text = tr_path.read_text(encoding="utf-8")
            else:
                print("    перевожу...")
                tr_text = translator.translate(text)
                tr_path.write_text(tr_text, encoding="utf-8")
            translated_book.append((chapter.label, tr_text))

    if not original_book:
        raise RuntimeError("Не удалось скачать ни одной главы.")

    print("Собираю PDF...")
    make_pdf(item.display_title, original_book, work_dir / f"{title}.pdf")
    if translated_book:
        make_pdf(
            f"{item.display_title} (перевод)",
            translated_book,
            work_dir / "translated_ru" / f"{title}_ru.pdf",
        )
    print(f"Готово: {work_dir}")
    return work_dir


def download_manga(
    source: Source,
    item: SearchResult,
    out_dir: Path,
    *,
    limit: int | None = None,
) -> Path:
    """Скачивает мангу по главам (изображения страниц).

    Раскладка:
        <out>/<Название>/
            chapters/<NNNN. Том X Глава Y>/001.jpg ...
            info.json
    """
    title = safe_filename(item.display_title)
    work_dir = out_dir / title
    chapters_dir = work_dir / "chapters"
    chapters_dir.mkdir(parents=True, exist_ok=True)
    _save_metadata(work_dir, item, source)

    print(f"Получаю список глав «{item.display_title}»...")
    chapter_list = source.chapters(item)
    if limit:
        chapter_list = chapter_list[:limit]
    if not chapter_list:
        raise RuntimeError("Список глав пуст — возможно, произведение недоступно.")
    print(f"Глав к скачиванию: {len(chapter_list)}")

    session = getattr(source, "session", None)
    if session is None:
        from .utils import make_session

        session = make_session()

    for i, chapter in enumerate(chapter_list, 1):
        ch_dir = chapters_dir / _chapter_filename(i, chapter)
        done_marker = ch_dir / ".done"
        if done_marker.exists():
            print(f"  [{i}/{len(chapter_list)}] {chapter.label} — уже скачана")
            continue
        print(f"  [{i}/{len(chapter_list)}] {chapter.label}")
        try:
            pages = source.chapter_pages(item, chapter)
        except ConnectionError as exc:
            print(f"    ! глава пропущена: {exc}")
            continue
        if not pages:
            print("    ! нет страниц, пропущена")
            continue
        ch_dir.mkdir(parents=True, exist_ok=True)
        ok_count = 0
        for page_no, url in enumerate(pages, 1):
            ext = Path(url.split("?")[0]).suffix or ".jpg"
            page_path = ch_dir / f"{page_no:03d}{ext}"
            if page_path.exists():
                ok_count += 1
                continue
            candidates = [url] + (
                source.alternate_page_urls(url)
                if hasattr(source, "alternate_page_urls")
                else []
            )
            for candidate in candidates:
                if download_file(
                    session, candidate, page_path, headers=source.image_headers()
                ):
                    ok_count += 1
                    break
            else:
                print(f"    ! страница {page_no} не скачалась")
        if ok_count == len(pages):
            done_marker.touch()
        print(f"    страниц: {ok_count}/{len(pages)}")

    print(f"Готово: {work_dir}")
    return work_dir
