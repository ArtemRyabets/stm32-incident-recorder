#!/usr/bin/env python3
"""Verify layered architecture #include rules for STM32 Incident Recorder."""

import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent / "firmware"
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')

HAL_FORBIDDEN = ("stm32", "main.h", "cmsis", "core_cm", "platform_", "board_pins.h")
APP_HEADERS = ("recorder.h", "cli.h", "selftest.h")


def iter_sources(layer: str):
    base = ROOT / layer
    if not base.exists():
        return
    for path in sorted(base.rglob("*")):
        if path.suffix in (".c", ".h"):
            yield path


def main() -> int:
    errors = []

    for path in iter_sources("Devices"):
        for lineno, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            m = INCLUDE_RE.match(line)
            if not m:
                continue
            inc = m.group(1)
            if any(tok in inc.lower() for tok in HAL_FORBIDDEN):
                errors.append(f"{path.relative_to(ROOT)}:{lineno}: Devices must not include HAL/Platform ({inc})")
            if inc in APP_HEADERS:
                errors.append(f"{path.relative_to(ROOT)}:{lineno}: Devices must not depend on App ({inc})")

    for path in iter_sources("App"):
        for lineno, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            m = INCLUDE_RE.match(line)
            if not m:
                continue
            inc = m.group(1)
            if any(tok in inc.lower() for tok in HAL_FORBIDDEN):
                errors.append(f"{path.relative_to(ROOT)}:{lineno}: App must not include HAL/Platform ({inc})")

    for path in iter_sources("Platform"):
        for lineno, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            m = INCLUDE_RE.match(line)
            if not m:
                continue
            inc = m.group(1)
            if inc in APP_HEADERS:
                errors.append(f"{path.relative_to(ROOT)}:{lineno}: Platform must not depend on App ({inc})")

    if errors:
        print("[FAIL] Layer dependency violations detected:")
        for e in errors:
            print(f"  - {e}")
        return 1

    print("[OK] Layer dependency check passed (Devices & App are HAL-free).")
    return 0


if __name__ == "__main__":
    sys.exit(main())