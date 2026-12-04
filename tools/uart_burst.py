#!/usr/bin/env python3
"""Потік команд у USART2 прошивки без пауз (методичка ЛР3, §6.2 «Потік команд по UART»).

Wokwi відкриває послідовний порт симульованого МК як RFC2217-сервер
(wokwi.toml: rfc2217ServerPort = 4000). RFC2217 працює поверх Telnet, тож
для відправлення ASCII-команд достатньо звичайного TCP-з'єднання.

Скрипт:
  1) надсилає COUNT копій команди одним блоком (байти йдуть у лінію підряд,
     без пауз між командами — на відміну від терміналу Wokwi, який відправляє
     лише один рядок за раз);
  2) читає відповідь прошивки WAIT секунд і друкує її;
  3) друкує точну кількість надісланих байтів — для порівняння з
     UART rx_bytes у виводі команди stats (втрачено = надіслано − прийнято).

Використання:
  python3 tools/uart_burst.py --host host.docker.internal --port 4000 --cmd status --count 8 --wait 3
"""

import argparse
import socket
import sys
import time

IAC = 0xFF  # Telnet: початок службової послідовності


def strip_telnet(data: bytes) -> bytes:
    """Прибирає службові послідовності Telnet (IAC ...) з відповіді сервера."""
    out = bytearray()
    i = 0
    while i < len(data):
        b = data[i]
        if b == IAC and i + 1 < len(data):
            cmd = data[i + 1]
            if cmd == IAC:          # екранований байт 0xFF
                out.append(IAC)
                i += 2
            elif cmd == 250:        # SB ... IAC SE — підузгодження (RFC2217)
                j = data.find(bytes([IAC, 240]), i + 2)
                i = len(data) if j < 0 else j + 2
            elif 251 <= cmd <= 254:  # WILL / WONT / DO / DONT + опція
                i += 3
            else:
                i += 2
        else:
            out.append(b)
            i += 1
    return bytes(out)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default="host.docker.internal")
    ap.add_argument("--port", type=int, default=4000)
    ap.add_argument("--cmd", default="status")
    ap.add_argument("--count", type=int, default=8)
    ap.add_argument("--wait", type=float, default=3.0, help="скільки секунд читати відповідь")
    args = ap.parse_args()

    payload = (args.cmd + "\r").encode("ascii") * args.count
    try:
        sock = socket.create_connection((args.host, args.port), timeout=5)
    except OSError as e:
        print(f"[ERR] не вдалося підключитися до {args.host}:{args.port}: {e}")
        print("      Перевірте: rfc2217ServerPort у wokwi.toml, симуляцію запущено, вкладка симулятора видима.")
        return 1

    time.sleep(0.5)  # дати серверу завершити узгодження Telnet
    sock.settimeout(0.2)
    try:
        sock.recv(4096)  # відкинути вітальні службові байти
    except socket.timeout:
        pass

    t0 = time.time()
    sock.sendall(payload)
    print(f"BURST cmd={args.cmd!r} count={args.count} sent_bytes={len(payload)} "
          f"wire_time_ms={len(payload) * 10 / 115200 * 1000:.2f}")

    resp = bytearray()
    while time.time() - t0 < args.wait:
        try:
            chunk = sock.recv(4096)
            if not chunk:
                break
            resp += chunk
        except socket.timeout:
            continue
    sock.close()

    text = strip_telnet(bytes(resp)).decode("ascii", errors="replace")
    print("--- відповідь прошивки ---")
    print(text.rstrip())
    print(f"--- кінець; відповідей '{args.cmd}' у потоці: {text.count('State=')} з {args.count} ---")
    return 0


if __name__ == "__main__":
    sys.exit(main())