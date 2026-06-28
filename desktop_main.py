"""Entry point for the packaged desktop build (PyInstaller).

Kept as a top-level module so the bundler has a clear, importable target.
"""
from grabber.gui import run

if __name__ == "__main__":
    raise SystemExit(run())
