"""Mostra ao vivo, lado a lado, os valores de dois Carrier Ecosplit, sem nunca transmitir.

Cada aparelho precisa do seu adaptador USB-RS485. Usa a mesma decodificação do monitor_ecosplit.py e
abre as portas do mesmo jeito, com o RTS e o DTR desligados, sem nunca escrever nelas.

Uso no Windows e no Ubuntu:
    python monitor_ecosplit_duplo.py                                  # acha sozinho os dois CH340
    python monitor_ecosplit_duplo.py COM6 COM7
    python monitor_ecosplit_duplo.py /dev/ttyUSB0 /dev/ttyUSB1 --nomes sala quarto
    python monitor_ecosplit_duplo.py --csv leituras.csv               # uma linha por ciclo de cada aparelho

Sem as portas, o primeiro aparelho é o CH340 com o menor nome de porta. Se os aparelhos aparecerem trocados,
passe as portas na ordem certa.

Ctrl+C encerra.
"""

import argparse
import csv
import datetime
import os
import sys
import time

from monitor_ecosplit import (FIELDS, FrameParser, csv_value, decode, find_ch340, format_value, highlight,
                              open_or_exit, status_text)

COLUMN = 14


class Unit:
    """One unit on its own adapter: port, parser and the latest decoded values."""

    def __init__(self, name, port):
        self.name = name
        self.port = port
        self.ser = open_or_exit(port)
        self.parser = FrameParser()
        self.values, self.raw, self.baseline, self.counts = {}, {}, {}, {}
        self.last_rx = None

    def poll(self):
        """Read what arrived and return how many cycles closed (a unit frame after a controller frame)."""
        waiting = self.ser.in_waiting
        if not waiting:
            return 0
        cycles = 0
        for frame in self.parser.feed(self.ser.read(waiting)):
            self.last_rx = time.monotonic()
            decoded = decode(frame)
            name = decoded[0] if decoded else f"{frame[2]:02X}->{frame[3]:02X}"
            self.counts[name] = self.counts.get(name, 0) + 1
            if not decoded:
                continue
            self.values.update(decoded[1])
            self.raw[name] = frame
            self.baseline.setdefault(name, frame)
            if name == "evaporadora" and "ligado" in self.values:
                cycles += 1
        return cycles


def cell(unit, key, unit_label, confirmed, index):
    if confirmed:
        return format_value(unit.values[key], unit_label) if key in unit.values else "—"
    frame = unit.raw.get("evaporadora")
    if not frame:
        return "—"
    raw = f"{frame[index]:>3} ({frame[index]:02X})"
    value = unit.values.get(key)
    # Fields decoded to something other than the raw number, like the type, show both.
    return raw if value is None or value == frame[index] else f"{value} {raw}"


def render(units):
    lines = [f"Carrier Ecosplit, {len(units)} aparelhos, 9600 8N1, só escutando    "
             f"{datetime.datetime.now():%H:%M:%S}"]
    for u in units:
        lines.append(f"  {u.name} em {u.port}: {sum(u.counts.values())} quadros válidos, "
                     f"{u.parser.invalid} descartados, {status_text(u.last_rx)}")
    lines.append("")
    header = "".join(f"{u.name:>{COLUMN}}" for u in units)
    lines.append(f"{'Confirmados':<28}{header}")
    for key, label, unit_label, confirmed, index in FIELDS:
        if confirmed:
            lines.append(f"  {label:<26}" + "".join(f"{cell(u, key, unit_label, True, index):>{COLUMN}}"
                                                    for u in units))
    lines.append("")
    lines.append(f"{'Hipóteses (byte bruto)':<28}{header}")
    for key, label, unit_label, confirmed, index in FIELDS:
        if not confirmed and key != "estado":
            lines.append(f"  {label:<26}" + "".join(f"{cell(u, key, unit_label, False, index):>{COLUMN}}"
                                                    for u in units))
    lines.append("  Estado (byte 17)")
    for u in units:
        lines.append(f"    {u.name:<12} {u.values.get('estado', '—')}")
    lines.append("")
    lines.append("Quadros brutos (em amarelo, os bytes que mudaram desde o início):")
    for u in units:
        for source in ("controlador", "evaporadora"):
            if source in u.raw:
                lines.append(f"  {u.name:<8} {source:<12} {highlight(u.raw[source], u.baseline.get(source))}")
        others = {k: v for k, v in u.counts.items() if k not in ("controlador", "evaporadora")}
        if others:
            lines.append(f"  {u.name:<8} outros: " + ", ".join(f"{k} {v}x" for k, v in others.items()))
    lines.append("")
    lines.append("Ctrl+C encerra.")
    sys.stdout.write("\x1b[H" + "\x1b[K\n".join(lines) + "\x1b[K\n\x1b[J")
    sys.stdout.flush()


def main(argv=None):
    parser_args = argparse.ArgumentParser(description="Mostra ao vivo os valores de dois Carrier Ecosplit.")
    parser_args.add_argument("portas", nargs="*",
                             help="as duas portas seriais, como COM6 COM7; sem elas, procura dois CH340")
    parser_args.add_argument("--nomes", nargs=2, default=["evap-1", "evap-2"], metavar=("NOME1", "NOME2"),
                             help="nomes dos aparelhos na tela e no CSV (padrão: evap-1 evap-2)")
    parser_args.add_argument("--csv", help="grava uma linha por ciclo de cada aparelho neste arquivo CSV")
    args = parser_args.parse_args(argv)

    ports = args.portas or find_ch340(2)
    if len(ports) != 2:
        parser_args.error("passe duas portas, ou nenhuma para procurar os dois CH340")
    if ports[0] == ports[1]:
        parser_args.error("as duas portas são a mesma")

    if os.name == "nt":
        os.system("")  # turns on ANSI escape codes in the Windows console

    units = []
    csv_file = writer = None
    try:
        for name, port in zip(args.nomes, ports):
            units.append(Unit(name, port))

        if args.csv:
            new = not os.path.exists(args.csv)
            csv_file = open(args.csv, "a", newline="", encoding="utf-8")
            # Semicolons and decimal commas, so Excel in Portuguese opens it in columns.
            writer = csv.writer(csv_file, delimiter=";")
            if new:
                writer.writerow(["hora", "aparelho"] + [key for key, *_ in FIELDS])

        sys.stdout.write("\x1b[2J")
        last_draw = 0.0
        while True:
            for u in units:
                for _ in range(u.poll()):
                    if writer:
                        writer.writerow([datetime.datetime.now().isoformat(timespec="seconds"), u.name] +
                                        [csv_value(u.values.get(key, "")) for key, *_ in FIELDS])
                        csv_file.flush()
            if time.monotonic() - last_draw > 0.5:
                render(units)
                last_draw = time.monotonic()
            time.sleep(0.02)
    except KeyboardInterrupt:
        pass
    finally:
        for u in units:
            u.ser.close()
        if csv_file:
            csv_file.close()
        print("\nEncerrado.")


if __name__ == "__main__":
    main()
