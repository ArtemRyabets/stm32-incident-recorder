#!/usr/bin/env python3
"""Accurate VCD timing measurement and sigrok-cli decoder for STM32 Incident Recorder."""

import re
import subprocess
from pathlib import Path

VCD_SELFTEST = Path("docs/captures/i2c_uart_adc_selftest.vcd")
VCD_NACK = Path("docs/captures/i2c_anomaly_nack.vcd")


def parse_vcd_symbols(lines):
    syms = {}
    for line in lines:
        m = re.match(r"^\$var wire 1 (\S+) (\S+) \$end", line)
        if m:
            syms[m.group(2)] = m.group(1)
        elif line.startswith("$enddefinitions"):
            break
    return syms


def analyze_vcd_timings(vcd_path: Path):
    if not vcd_path.exists():
        print(f"[ERR] File not found: {vcd_path}")
        return

    lines = vcd_path.read_text(encoding="utf-8", errors="ignore").splitlines()
    syms = parse_vcd_symbols(lines)

    sym_scl = syms.get("D0")
    sym_adc = syms.get("D6")

    t_curr = 0
    adc_rise = None
    adc_rises = []
    adc_widths_us = []

    scl_last_edge = None
    scl_last_val = None
    scl_high_us = []
    scl_low_us = []

    for line in lines:
        if line.startswith("#"):
            try:
                t_curr = int(line[1:])
            except ValueError:
                pass
            continue

        if sym_adc and len(line) == 1 + len(sym_adc) and line[1:] == sym_adc:
            val = line[0]
            if val == "1":
                adc_rise = t_curr
                adc_rises.append(t_curr)
            elif val == "0" and adc_rise is not None and t_curr > adc_rise:
                adc_widths_us.append((t_curr - adc_rise) / 1000.0)
                adc_rise = None

        if sym_scl and len(line) == 1 + len(sym_scl) and line[1:] == sym_scl:
            val = line[0]
            if scl_last_edge is not None and val != scl_last_val:
                dt_us = (t_curr - scl_last_edge) / 1000.0
                if 1.0 <= dt_us <= 20.0:  # active I2C clock half-periods only
                    if scl_last_val == "1":
                        scl_high_us.append(dt_us)
                    else:
                        scl_low_us.append(dt_us)
            scl_last_edge = t_curr
            scl_last_val = val

    print("=" * 68)
    print(f"1. ADC Marker (D6 / PA8 / D7) & I2C1 SCL Timing -> {vcd_path.name}")
    print("=" * 68)
    print(f"D6 pulses total: {len(adc_rises)}")
    if adc_widths_us:
        print(
            f"D6 pulse width: min={min(adc_widths_us):.2f} us, "
            f"max={max(adc_widths_us):.2f} us, avg={sum(adc_widths_us)/len(adc_widths_us):.2f} us"
        )
    else:
        print("D6 pulse width: [NONE MEASURED]")

    periods_ms = [(adc_rises[i] - adc_rises[i - 1]) / 1e6 for i in range(1, len(adc_rises))]
    if periods_ms:
        steady = periods_ms[2:] if len(periods_ms) > 3 else periods_ms
        print(f"D6 first 5 periods (ms): {[round(x, 2) for x in periods_ms[:5]]}")
        print(
            f"D6 all periods:    min={min(periods_ms):.2f} ms, max={max(periods_ms):.2f} ms, "
            f"avg={sum(periods_ms)/len(periods_ms):.2f} ms"
        )
        print(
            f"D6 steady (n>=3):  min={min(steady):.2f} ms, max={max(steady):.2f} ms, "
            f"avg={sum(steady)/len(steady):.2f} ms ({1000.0/(sum(steady)/len(steady)):.2f} Hz)"
        )

    if scl_high_us and scl_low_us:
        avg_h = sum(scl_high_us) / len(scl_high_us)
        avg_l = sum(scl_low_us) / len(scl_low_us)
        period = avg_h + avg_l
        print(
            f"I2C1 SCL (D0): t_HIGH={avg_h:.2f} us, t_LOW={avg_l:.2f} us, "
            f"T={period:.2f} us, f={1000.0/period:.2f} kHz (n={len(scl_high_us)})"
        )
    print()


def decode_i2c(vcd_path: Path, out_path: Path):
    cmd = [
        "sigrok-cli", "-i", str(vcd_path),
        "-I", "vcd:downsample=500",
        "-P", "i2c:scl=D0:sda=D1",
        "-A", "i2c=start:repeat-start:stop:address-read:address-write:data-read:data-write:ack:nack",
    ]
    res = subprocess.run(cmd, capture_output=True, text=True, check=False)
    out_path.write_text(res.stdout, encoding="utf-8")
    return res.stdout.splitlines()


def analyze_i2c_selftest(vcd_path: Path):
    if not vcd_path.exists():
        return
    lines = decode_i2c(vcd_path, Path("docs/captures/i2c_selftest_decoded.txt"))
    print("=" * 68)
    print(f"2. I2C1 MPU6050 Exact Transactions (total events: {len(lines)})")
    print("=" * 68)

    # First MPU6050 WHO_AM_I + init sequence
    for idx, line in enumerate(lines):
        if "Address write: 68" in line:
            print("--- Boot / WHO_AM_I sequence ---")
            for j in range(max(0, idx - 1), min(len(lines), idx + 22)):
                print(f"  [{j+1:4d}] {lines[j]}")
            break

    # First 6-byte ACCEL_XOUT_H (0x3B) burst read
    for idx, line in enumerate(lines):
        if "Data write: 3B" in line:
            print("--- First ACCEL_XOUT_H (0x3B) 6-byte burst read ---")
            for j in range(max(0, idx - 3), min(len(lines), idx + 24)):
                print(f"  [{j+1:4d}] {lines[j]}")
            break
    print()


def analyze_uart(vcd_path: Path):
    if not vcd_path.exists():
        return
    out_path = Path("docs/captures/uart_selftest_decoded.txt")
    cmd = [
        "sigrok-cli", "-i", str(vcd_path),
        "-I", "vcd:downsample=500",
        "-P", "uart:rx=D2:baudrate=115200:format=ascii",
        "-A", "uart=rx-data",
    ]
    res = subprocess.run(cmd, capture_output=True, text=True, check=False)
    out_path.write_text(res.stdout, encoding="utf-8")

    chars = []
    for line in res.stdout.splitlines():
        if not line.startswith("uart-1: "):
            continue
        tok = line[len("uart-1: "):]
        if tok == "[0D]":
            continue
        elif tok == "[0A]":
            chars.append("\n")
        elif len(tok) == 1:
            chars.append(tok)
        else:
            chars.append(tok)

    text = "".join(chars).strip()
    print("=" * 68)
    print("3. USART2 TX Stream Decoded (115200 8N1)")
    print("=" * 68)
    print(text[:500])
    print()


def analyze_nack(vcd_path: Path):
    if not vcd_path.exists():
        print(f"[ERR] {vcd_path} not found")
        return
    lines = decode_i2c(vcd_path, Path("docs/captures/i2c_nack_decoded.txt"))
    print("=" * 68)
    print(f"4. I2C Anomaly Check (0x69 NACK) -> total events: {len(lines)}")
    print("=" * 68)
    hits = [i for i, l in enumerate(lines) if "Address write: 69" in l or "Address read: 69" in l]
    if not hits:
        print("[WARN] Address 0x69 NOT FOUND in i2c_anomaly_nack.vcd!")
        print("       Likely cause: bufferSize=100000 filled up before 'diag nack' was typed.")
    else:
        for idx in hits[:2]:
            for j in range(max(0, idx - 2), min(len(lines), idx + 8)):
                print(f"  [{j+1:4d}] {lines[j]}")
    print()


if __name__ == "__main__":
    analyze_vcd_timings(VCD_SELFTEST)
    analyze_i2c_selftest(VCD_SELFTEST)
    analyze_uart(VCD_SELFTEST)
    analyze_nack(VCD_NACK)