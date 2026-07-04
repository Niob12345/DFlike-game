"""Перевод текста на русский через бесплатный Google Translate (deep-translator)."""

from __future__ import annotations

import time

# Google Translate принимает не более ~5000 символов за запрос.
CHUNK_LIMIT = 4200


def _split_paragraph(paragraph: str, limit: int) -> list[str]:
    """Режет слишком длинный абзац по предложениям/пробелам."""
    parts = []
    while len(paragraph) > limit:
        cut = paragraph.rfind(". ", 0, limit)
        if cut < limit // 2:
            cut = paragraph.rfind(" ", 0, limit)
        if cut <= 0:
            cut = limit
        parts.append(paragraph[: cut + 1])
        paragraph = paragraph[cut + 1 :]
    if paragraph:
        parts.append(paragraph)
    return parts


def _make_chunks(text: str, limit: int = CHUNK_LIMIT) -> list[str]:
    """Разбивает текст на куски <= limit символов по границам абзацев."""
    chunks: list[str] = []
    current = ""
    for paragraph in text.split("\n\n"):
        pieces = _split_paragraph(paragraph, limit) if len(paragraph) > limit else [paragraph]
        for piece in pieces:
            if len(current) + len(piece) + 2 > limit and current:
                chunks.append(current)
                current = piece
            else:
                current = f"{current}\n\n{piece}" if current else piece
    if current:
        chunks.append(current)
    return chunks


class Translator:
    """Переводчик глав. target='ru' по умолчанию."""

    def __init__(self, target: str = "ru", source: str = "auto") -> None:
        try:
            from deep_translator import GoogleTranslator
        except ImportError as exc:
            raise RuntimeError(
                "Для перевода установите пакет: pip install deep-translator"
            ) from exc
        self._translator = GoogleTranslator(source=source, target=target)

    def translate(self, text: str) -> str:
        """Переводит текст произвольной длины. При сбое куска оставляет оригинал."""
        translated: list[str] = []
        for chunk in _make_chunks(text):
            result = None
            for attempt in range(3):
                try:
                    result = self._translator.translate(chunk)
                    break
                except Exception:
                    time.sleep(2 ** (attempt + 1))
            if result:
                translated.append(result)
            else:
                print("    ! кусок не перевёлся, оставлен оригинал")
                translated.append(chunk)
            time.sleep(0.4)
        return "\n\n".join(translated)
