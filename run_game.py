#!/usr/bin/env python3
"""Запуск HexGuard: python run_game.py [--mods путь_к_модам]"""
import argparse
from pathlib import Path

from hexguard.ui.app import main

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="HexGuard")
    parser.add_argument("--mods", type=Path, default=None,
                        help="каталог модов (по умолчанию ./mods)")
    args = parser.parse_args()
    main(args.mods)
