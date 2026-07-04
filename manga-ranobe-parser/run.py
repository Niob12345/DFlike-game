"""Точка входа для сборки в exe (PyInstaller).

В собранном exe консоль закрывается сразу после завершения, поэтому
в конце ждём Enter, чтобы пользователь успел прочитать вывод.
"""

import sys

from mrparser.cli import run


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
