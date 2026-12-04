#!/usr/bin/env python3
"""Аналіз запису логічного аналізатора Wokwi (VCD) для ЛР3 (методичка, §5.3).

Канали (diagram.json):
  D3 — PA5 LED_ARM (реакція продукту на кнопку)
  D5 — PA7 BTN_ACTION (фізична подія, активний LOW)
  D7 — PB4 PROBE_TICK (службовий пін: високий рівень на час тіку T3..T8)

Що рахується:
  * тік (D7): ширина імпульсу = тривалість тіку; відстань між фронтами = період,
    джитер відносно 200 мс, пропущені тіки (інтервал > 2 періодів);
  * реакція на кнопку: від спаду D5 (перший спад після >= 20 мс тиші — так само,
    як фільтр в EXTI прошивки) до найближчої зміни D3. Натискання без зміни D3
    до наступного натискання вважається пропущеним.

Час береться з VCD без проріджування (крок Wokwi — 1 нс).

Вікно сценарію: якщо передано лог терміналу (--log), аналізуються лише події між
командою `stats reset` і командою `stats` — їх моменти обчислюються з останнього
рядка RUN (t_ms − since_reset_ms … t_ms). Так у результат не потрапляють старт
прошивки і затримка, яку створює сам вивід `stats`.

Використання:
  python3 tools/analyze_probes.py wokwi.vcd
  python3 tools/analyze_probes.py wokwi.vcd --log docs/metrics/S1.log
"""

import re
import sys
from pathlib import Path

TICK_PERIOD_US = 200_000.0
BTN_QUIET_US = 20_000.0  # той самий поріг, що BTN_QUIET_US у platform_io.c
CHANNELS = ("D3", "D5", "D7")


def parse_vcd(path: Path):
    """Повертає {канал: [(t_ns, '0' | '1' | 'x'), ...]} — лише моменти зміни рівня."""
    scale_ns = 1.0
    id_to_ch = {}
    edges = {ch: [] for ch in CHANNELS}
    last = {}
    t = 0
    in_header = True
    timescale_buf = ""
    in_timescale = False

    units = {"s": 1e9, "ms": 1e6, "us": 1e3, "ns": 1.0, "ps": 1e-3, "fs": 1e-6}

    with path.open("r", encoding="utf-8", errors="ignore") as f:
        for raw in f:
            line = raw.strip()
            if not line:
                continue
            if in_header:
                if line.startswith("$timescale") or in_timescale:
                    timescale_buf += " " + line
                    in_timescale = "$end" not in line
                    if not in_timescale:
                        m = re.search(r"(\d+)\s*(s|ms|us|ns|ps|fs)", timescale_buf)
                        if m:
                            scale_ns = int(m.group(1)) * units[m.group(2)]
                    continue
                m = re.match(r"\$var\s+\S+\s+1\s+(\S+)\s+(\S+)", line)
                if m:
                    name = m.group(2).split(".")[-1]
                    if name in CHANNELS:
                        id_to_ch[m.group(1)] = name
                    continue
                if line.startswith("$enddefinitions"):
                    in_header = False
                continue

            if line[0] == "#":
                try:
                    t = int(line[1:])
                except ValueError:
                    pass
                continue
            if line[0] in "01xXzZ":
                val, ident = line[0], line[1:]
                ch = id_to_ch.get(ident)
                if ch is None:
                    continue
                val = val if val in "01" else "x"
                if last.get(ch) != val:
                    edges[ch].append((t * scale_ns, val))
                    last[ch] = val
    return edges


def read_window(log_path: Path):
    """Вікно сценарію (мс від старту прошивки) з останнього рядка RUN у лозі терміналу."""
    run = None
    for line in log_path.read_text(encoding="utf-8", errors="ignore").splitlines():
        m = re.search(r"RUN fw=(\S+) t_ms=(\d+) since_reset_ms=(\d+)", line)
        if m:
            run = m
    if run is None:
        return None
    t_ms = int(run.group(2))
    since = int(run.group(3))
    return run.group(1), t_ms - since, t_ms


def clip(edges, t0_ns, t1_ns):
    """Лишає зміни рівня всередині вікна; рівень на початку вікна зберігається першим елементом."""
    out = {}
    for ch, lst in edges.items():
        before = [e for e in lst if e[0] < t0_ns]
        inside = [e for e in lst if t0_ns <= e[0] <= t1_ns]
        start = [(t0_ns, before[-1][1])] if before else []
        out[ch] = start + inside
    return out


def stat_line(name, values_us):
    if not values_us:
        return f"LA name={name} n=0"
    return (f"LA name={name} n={len(values_us)} min_us={min(values_us):.1f} "
            f"avg_us={sum(values_us) / len(values_us):.1f} max_us={max(values_us):.1f}")


def analyze_tick(d7):
    rises, widths = [], []
    rise = None
    for i, (t, v) in enumerate(d7):
        if v == "1" and i > 0 and d7[i - 1][1] == "0":
            rise = t
            rises.append(t)
        elif v == "0" and rise is not None:
            widths.append((t - rise) / 1000.0)
            rise = None
    periods = [(rises[i] - rises[i - 1]) / 1000.0 for i in range(1, len(rises))]
    jitter = [p - TICK_PERIOD_US for p in periods]
    missed = sum(1 for p in periods if p > 2 * TICK_PERIOD_US)

    print(stat_line("tick_width", widths))
    print(stat_line("tick_period", periods))
    if jitter:
        print(f"LA name=tick_jitter n={len(jitter)} min_us={min(jitter):.1f} "
              f"max_us={max(jitter):.1f} missed={missed}")
    # Найгірші інтервали з моментом їх кінця — для зіставлення з JITAT прошивки
    worst = sorted(range(len(periods)), key=lambda i: periods[i])
    for tag, idx in (("min", worst[:3]), ("max", worst[-3:][::-1])):
        for i in idx:
            print(f"LA tick_jitter_{tag} at_ms={rises[i + 1] / 1e6:.3f} jitter_us={jitter[i]:.1f}")
    long_w = [w for w in widths if w > 5000.0]
    print(f"LA name=tick_long count={len(long_w)} (ширина > 5 мс — тік з перемальовуванням OLED)")


def stable_release(d5, t_press):
    """Перший фронт відпускання після t_press, за яким >= 20 мс немає змін (кінець брязкоту)."""
    for i, (t, v) in enumerate(d5):
        if t <= t_press or v != "1":
            continue
        t_next = d5[i + 1][0] if i + 1 < len(d5) else float("inf")
        if (t_next - t) / 1000.0 >= BTN_QUIET_US:
            return t
    return None


def analyze_button(d5, d3):
    presses = []
    prev_edge_t = None
    for i, (t, v) in enumerate(d5):
        quiet = (t - prev_edge_t) / 1000.0 if prev_edge_t is not None else None
        is_fall = v == "0" and i > 0 and d5[i - 1][1] == "1"
        if is_fall and (quiet is None or quiet >= BTN_QUIET_US):
            presses.append(t)
        if i > 0:
            prev_edge_t = t
        else:
            prev_edge_t = None if v == "x" else t

    if d5 and d5[0][1] != "1":
        print("NOTE D5: початковий рівень у VCD не 1 (до першої зміни рівень невідомий) — "
              "натискання до першого відпускання не враховане")

    d3_times = [t for i, (t, v) in enumerate(d3) if i > 0 and v in "01" and d3[i - 1][1] in "01"]
    reacts, missed = [], 0
    for k, tp in enumerate(presses):
        t_next = presses[k + 1] if k + 1 < len(presses) else float("inf")
        rel = stable_release(d5, tp)
        dur_ms = (rel - tp) / 1e6 if rel is not None else float("nan")
        hit = next((t for t in d3_times if tp < t < t_next), None)
        if hit is None:
            missed += 1
            print(f"PRESS t_ms={tp / 1e6:.3f} hold_ms={dur_ms:.1f} react=NONE")
        else:
            r = (hit - tp) / 1000.0
            reacts.append(r)
            print(f"PRESS t_ms={tp / 1e6:.3f} hold_ms={dur_ms:.1f} react_us={r:.1f}")
    print(stat_line("btn_led", reacts) + f" missed={missed}")


def main():
    args = sys.argv[1:]
    log_path = None
    if len(args) == 3 and args[1] == "--log":
        log_path = Path(args[2])
        args = args[:1]
    if len(args) != 1:
        print(__doc__)
        return 2
    path = Path(args[0])
    if not path.exists():
        print(f"[ERR] файл не знайдено: {path}")
        return 1
    edges = parse_vcd(path)
    print(f"LAFILE {path.name} edges D3={len(edges['D3'])} D5={len(edges['D5'])} D7={len(edges['D7'])}")
    if log_path is not None:
        if not log_path.exists():
            print(f"[ERR] лог не знайдено: {log_path}")
            return 1
        win = read_window(log_path)
        if win is None:
            print(f"[ERR] у {log_path} немає рядка RUN (команда stats)")
            return 1
        fw, w0, w1 = win
        # Час прошивки відстає від часу симуляції приблизно на 1 мс (старт до HAL_Init):
        # вікно звужується на 2 мс з кожного боку, щоб не захопити сусідні події.
        edges = clip(edges, (w0 + 2) * 1e6, (w1 - 2) * 1e6)
        print(f"LAWINDOW log={log_path.name} fw={fw} from_ms={w0} to_ms={w1} ({(w1 - w0) / 1000:.1f} s)")
    analyze_tick(edges["D7"])
    analyze_button(edges["D5"], edges["D3"])
    return 0


if __name__ == "__main__":
    sys.exit(main())