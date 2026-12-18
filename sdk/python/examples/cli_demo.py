#!/usr/bin/env python3
"""Small FossDive Python SDK example.

Usage: python3 examples/cli_demo.py [/path/to/fossdive] [output.png]
"""

from __future__ import annotations

import os
import sys
import tempfile
from pathlib import Path

SDK_DIR = Path(__file__).resolve().parents[1]
if str(SDK_DIR) not in sys.path:
    sys.path.insert(0, str(SDK_DIR))

from fossdive import FossDive, FossDiveError  # noqa: E402


def main() -> int:
    binary = sys.argv[1] if len(sys.argv) > 1 else None
    output = (
        sys.argv[2]
        if len(sys.argv) > 2
        else os.path.join(tempfile.gettempdir(), "fossdive-sdk-demo.png")
    )
    try:
        with FossDive(binary=binary) as desktop:
            status = desktop.status()
            backend = status.get("backend", {})
            print(
                "Connected to {} (backend: {}, version: {})".format(
                    status.get("name", "FossDive"),
                    backend.get("active", "unknown"),
                    status.get("version", "unknown"),
                )
            )
            shot = desktop.screenshot(output=output)
            print(
                "Screenshot: {} ({}x{}, {} bytes)".format(
                    shot.get("image_path", output),
                    shot.get("width", 0),
                    shot.get("height", 0),
                    shot.get("bytes", 0),
                )
            )
            cursor = desktop.cursor_position()
            print("Cursor: ({}, {})".format(cursor.get("x"), cursor.get("y")))
    except FossDiveError as exc:
        print("FossDive error [{}]: {}".format(exc.code, exc.message), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
