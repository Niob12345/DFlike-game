"""Сборка глав ранобэ в единый PDF-файл (с поддержкой кириллицы)."""

from __future__ import annotations

import os
from pathlib import Path

# Пути, где обычно лежат TTF-шрифты с кириллицей (Linux, Windows, macOS).
FONT_CANDIDATES = [
    os.environ.get("MRP_FONT", ""),
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    "C:\\Windows\\Fonts\\arial.ttf",
    "C:\\Windows\\Fonts\\calibri.ttf",
    "/System/Library/Fonts/Supplemental/Arial.ttf",
    "/Library/Fonts/Arial.ttf",
]

BOLD_CANDIDATES = [
    os.environ.get("MRP_FONT_BOLD", ""),
    "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
    "/usr/share/fonts/dejavu/DejaVuSans-Bold.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
    "C:\\Windows\\Fonts\\arialbd.ttf",
    "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
]


def _find_font(candidates: list[str]) -> str | None:
    for path in candidates:
        if path and Path(path).is_file():
            return path
    return None


def make_pdf(
    book_title: str,
    chapters: list[tuple[str, str]],
    out_path: Path,
) -> None:
    """Собирает PDF: титульная страница + каждая глава с новой страницы.

    chapters — список пар (заголовок главы, текст главы).
    """
    from fpdf import FPDF

    regular = _find_font(FONT_CANDIDATES)
    if not regular:
        raise RuntimeError(
            "Не найден TTF-шрифт с кириллицей. Укажите путь к шрифту "
            "в переменной окружения MRP_FONT (например, DejaVuSans.ttf)."
        )
    bold = _find_font(BOLD_CANDIDATES) or regular

    pdf = FPDF(format="A4")
    pdf.add_font("Book", "", regular)
    pdf.add_font("Book", "B", bold)
    pdf.set_auto_page_break(auto=True, margin=18)

    # Титульная страница
    pdf.add_page()
    pdf.set_font("Book", "B", 26)
    pdf.ln(80)
    pdf.multi_cell(0, 12, book_title, align="C")
    pdf.set_font("Book", "", 12)
    pdf.ln(10)
    pdf.multi_cell(0, 8, f"Глав: {len(chapters)}", align="C")

    for title, text in chapters:
        pdf.add_page()
        pdf.set_font("Book", "B", 16)
        pdf.multi_cell(0, 9, title)
        pdf.ln(4)
        pdf.set_font("Book", "", 11)
        for paragraph in text.split("\n\n"):
            paragraph = paragraph.strip()
            if paragraph:
                pdf.multi_cell(0, 6, paragraph)
                pdf.ln(3)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    pdf.output(str(out_path))
