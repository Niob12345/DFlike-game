"""Asset path resolution that works both from source and from a PyInstaller bundle."""

import os
import sys


def asset_dir():
    if getattr(sys, "frozen", False):
        base = getattr(sys, "_MEIPASS", os.path.dirname(sys.executable))
        return os.path.join(base, "assets")
    return os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "assets")


def asset_path(name):
    return os.path.join(asset_dir(), name)
