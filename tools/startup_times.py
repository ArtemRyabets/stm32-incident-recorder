#!/usr/bin/env python3
"""Сценарій «старт» (ЛР3 / ЛР4, методичка ЛР4 §7.1) за записом аналізатора Wokwi.

Те саме, що в ЛР3 вимірювалося вручну в PulseView від t = 0 запису:
  * перший імпульс D6 (PA8, DBG_ADC) — перша вибірка АЦП (LDR);
  * перший і другий підйоми D7 (PB4, PROBE_TICK) — початок першого і другого тіку.

Використання:
  python3 tools/startup_times.py wokwi.vcd
"""

import re
import sys
from pathlib import Path

CHANNELS = ("D6", "D7")
UNITS_NS = {"s": 1e9, "ms": 1e6, "us": 1e3, "ns": 1.0, "ps": 1e-3, "fs": 1e-6}


def rising_edges(path: Path):
    """Повертає {канал: [t_ns підйомів 0 -> 1]}."""
    scale_ns = 1.0
    id_to_ch = {}
    rises = {ch: [] for ch in CHANNELS}
    level = {}
    t = 0
    header = True
    ts_buf = ""
    with path.open("r", encoding="utf-8", errors="ignore") as f:
        for raw in f:
            line = raw.strip()
            if not line:
                continue
            if header:
                if line.startswith("$timescale") or ts_buf:
                    ts_buf += " " + line
                    if "$end" in line:
                        m = re.search(r"(\d+)\s*(s|ms|us|ns|ps|fs)", ts_buf)
                        if m:
                            scale_ns = int(m.group(1)) * UNITS_NS[m.group(2)]
                        ts_buf = ""
                    continue
                m = re.match(r"\$var\s+\S+\s+1\s+(\S+)\s+(\S+)", line)
                if m:
                    name = m.group(2).split(".")[-1]
                    if name in CHANNELS:
                        id_to_ch[m.group(1)] = name
                    continue
                if line.startswith("$enddefinitions"):
                    header = False
                continue
            if line[0] == "#":
                try:
                    t = int(line[1:])
                except ValueError:
                    pass
                continue
            if line[0] in "01xXzZ":
                ch = id_to_ch.get(line[1:])
                if ch is None:
                    continue
                v = line[0]
                if v == "1" and level.get(ch) == "0":
                    rises[ch].append(t * scale_ns)
                level[ch] = v
    return rises


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    rises = rising_edges(Path(sys.argv[1]))
    d6 = rises["D6"]
    d7 = rises["D7"]
    fmt = lambda v: f"{v / 1e6:.2f}" if v is not None else "NONE"
    print(f"START first_adc_ms={fmt(d6[0] if d6 else None)} "
          f"first_tick_ms={fmt(d7[0] if d7 else None)} "
          f"second_tick_ms={fmt(d7[1] if len(d7) > 1 else None)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())