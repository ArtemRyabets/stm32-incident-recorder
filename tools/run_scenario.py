#!/usr/bin/env python3
"""Запуск сценарію вимірювань через RFC2217-сервер Wokwi (ЛР4, методичка §7.1).

Однаковий сценарій для обох прошивок (тег lab3 і FreeRTOS): команди, паузи і
тривалість задає файл tools/scenarios/<ім'я>.txt, весь вивід прошивки пишеться
в лог. Вручну лишаються тільки дії, які не можна подати по UART (кнопка,
повзунки датчиків у Wokwi) — для них скрипт друкує підказку і далі відлічує час.

Формат файлу сценарію (один рядок — одна дія, '#' — коментар):
  cmd <текст>          надіслати команду (по одному символу, див. --char-delay)
  wait <секунди>       чекати, записуючи вивід
  prompt <текст>       показати підказку оператору (час не зупиняється)
  burst <команда> <n>  надіслати n копій команди одним блоком (потік без пауз)

Символи надсилаються з паузою --char-delay, бо super loop ЛР3 приймає байт
лише між тіками (до ~0.3 с) — інакше сам сценарій губив би команди.

Використання:
  python3 tools/run_scenario.py --file tools/scenarios/S1.txt --out docs/metrics/lab4/S1.log
"""

import argparse
import socket
import sys
import time

IAC = 0xFF


def strip_telnet(data: bytes) -> bytes:
    out = bytearray()
    i = 0
    while i < len(data):
        b = data[i]
        if b == IAC and i + 1 < len(data):
            cmd = data[i + 1]
            if cmd == IAC:
                out.append(IAC)
                i += 2
            elif cmd == 250:
                j = data.find(bytes([IAC, 240]), i + 2)
                i = len(data) if j < 0 else j + 2
            elif 251 <= cmd <= 254:
                i += 3
            else:
                i += 2
        else:
            out.append(b)
            i += 1
    return bytes(out)


class Link:
    def __init__(self, host: str, port: int, log):
        self.sock = socket.create_connection((host, port), timeout=5)
        self.sock.settimeout(0.05)
        self.log = log
        self.text = ""
        time.sleep(0.5)
        self.pump(0.3)
        self.text = ""

    def pump(self, seconds: float) -> None:
        end = time.time() + seconds
        while time.time() < end:
            try:
                chunk = self.sock.recv(4096)
            except socket.timeout:
                continue
            if not chunk:
                raise ConnectionError("Wokwi закрив з'єднання (симуляцію зупинено?)")
            t = strip_telnet(chunk).decode("ascii", errors="replace")
            self.text += t
            self.log.write(t)
            self.log.flush()
            sys.stdout.write(t)
            sys.stdout.flush()

    def send_line(self, line: str, char_delay: float) -> None:
        mark = len(self.text)
        for ch in line + "\r":
            self.sock.sendall(ch.encode("ascii"))
            self.pump(char_delay)
        self.pump(0.5)
        if line not in self.text[mark:]:
            msg = f"\n[WARN] ехо команди '{line}' не отримано — можлива втрата байтів\n"
            sys.stdout.write(msg)

    def send_block(self, data: bytes) -> None:
        self.sock.sendall(data)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default="host.docker.internal")
    ap.add_argument("--port", type=int, default=4000)
    ap.add_argument("--file", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--char-delay", type=float, default=0.35)
    args = ap.parse_args()

    steps = []
    with open(args.file, encoding="utf-8") as f:
        for raw in f:
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            op, _, rest = line.partition(" ")
            steps.append((op, rest.strip()))

    with open(args.out, "w", encoding="utf-8", newline="") as log:
        try:
            link = Link(args.host, args.port, log)
        except OSError as e:
            print(f"[ERR] не вдалося підключитися до {args.host}:{args.port}: {e}")
            print("      Перевірте: симуляцію запущено (порт 4000 відкривається після Start).")
            return 1
        t0 = time.time()
        for op, rest in steps:
            if op == "cmd":
                link.send_line(rest, args.char_delay)
            elif op == "wait":
                link.pump(float(rest))
            elif op == "prompt":
                sys.stdout.write(f"\n>>> [{time.time() - t0:6.1f} с] ОПЕРАТОР: {rest}\n")
                sys.stdout.flush()
            elif op == "burst":
                cmd, _, n = rest.rpartition(" ")
                payload = (cmd + "\r").encode("ascii") * int(n)
                link.send_block(payload)
                note = f"\n[BURST cmd='{cmd}' count={n} sent_bytes={len(payload)}]\n"
                log.write(note)
                sys.stdout.write(note)
                link.pump(0.5)
            else:
                print(f"[ERR] невідома дія: {op}")
                return 1
        link.pump(1.0)
        sys.stdout.write(f"\n[DONE] {args.file} -> {args.out}, {time.time() - t0:.0f} с\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())