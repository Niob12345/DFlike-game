"""Точка входа для сборки в exe (PyInstaller).

В собранном exe консоль закрывается сразу после завершения, поэтому
в конце ждём Enter, чтобы пользователь успел прочитать вывод.
"""

import os
import sys


def _setup_console() -> None:
    """Windows-консоль по умолчанию не в UTF-8 — русский вывод падает."""
    if os.name == "nt":
        try:
            import ctypes

            ctypes.windll.kernel32.SetConsoleOutputCP(65001)
            ctypes.windll.kernel32.SetConsoleCP(65001)
        except Exception:
            pass
    for stream in (sys.stdout, sys.stderr, sys.stdin):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except Exception:
            pass


_setup_console()

from mrparser.cli import run  # noqa: E402 - после настройки консоли


def main() -> None:
    try:
        code = run()
    except KeyboardInterrupt:
        print("\nПрервано пользователем.")
        code = 130
    except Exception as exc:  # noqa: BLE001 - показываем ошибку перед закрытием окна
        print(f"\nНепредвиденная ошибка: {exc}")
        code = 1
    if getattr(sys, "frozen", False):
        try:
            input("\nНажмите Enter для выхода...")
        except EOFError:
            pass
    sys.exit(code)


if __name__ == "__main__":
    main()
