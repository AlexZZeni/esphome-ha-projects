"""Testa se a placa da condensadora aceita comandos de um segundo controlador, no endereço F1.

A cada ciclo de 656 ms, a placa da condensadora líder (endereço 01) chama o controlador da parede (C1) e
depois o endereço F1, que ninguém responde. Este script responde a essa chamada do F1 com uma cópia do último quadro do
controlador da parede, trocando a origem para F1 e, se pedido, a temperatura desejada, o modo ou o ligado.

Ele só transmite logo depois de a placa chamar o F1, nunca por conta própria, e só pelo número de ciclos pedido
(1 por padrão). Depois continua escutando e mostra o que mudou no barramento. O adaptador CH340 só transmite com
o RTS ligado, e o RTS fica ligado só durante cada resposta.

Uso (a porta é obrigatória, para não transmitir no aparelho errado):
    python teste_f1_ecosplit.py /dev/ttyUSB0                        # espelha o controlador, 1 ciclo
    python teste_f1_ecosplit.py /dev/ttyUSB0 --ciclos 30            # espelha por cerca de 20 s
    python teste_f1_ecosplit.py /dev/ttyUSB0 --desejada 24          # pede 24 °C, 1 ciclo
    python teste_f1_ecosplit.py COM6 --modo ventilar --ciclos 5

Para na hora com Ctrl+C. Também para sozinho se outro aparelho responder como F1 ou se o controlador da parede
parar de responder.
"""

import argparse
import datetime
import sys
import time

from captura_rs485 import open_port, to_hex
from monitor_ecosplit import MODES, FrameParser, decode_controller

BAUD = 9600
ADDR_UNIT = 0x01
ADDR_CONTROLLER = 0xC1
ADDR_F1 = 0xF1
ADDR_ALL = 0xFE
POLL_F1 = bytes.fromhex("9A 56 01 F1 09 FF FF 35 1E")
CONTROLLER_SIZE = 13
MODE_CODES = {name: code for code, name in MODES.items()}
# Sem quadro do controlador por este tempo, o script para.
CONTROLLER_TIMEOUT = 3.0
# Só responde se o controlador respondeu neste mesmo ciclo (ele fala cerca de 175 ms antes da chamada do F1).
CONTROLLER_MAX_AGE = 0.5
# Chamadas do F1 sem resposta de ninguém que o script espera antes de transmitir pela primeira vez.
QUIET_POLLS = 3
# Bytes do quadro da condensadora que oscilam sozinhos (temperaturas, correntes, inverter, contador). Mudanças
# só neles ficam só no log, para a tela mostrar o que mudou por causa do teste.
NOISY_UNIT_BYTES = {7, 8, 9, 10, 11, 12, 14, 15, 18, 19, 20, 21, 26}


def with_checksum(body):
    """Add the XOR and the sum, the last two bytes of every frame."""
    xor = 0
    for b in body:
        xor ^= b
    return bytes(body) + bytes([xor, (sum(body) + xor) & 0xFF])


def build_reply(controller_frame, target=None, mode=None, power=None):
    """Copy the wall controller's frame as F1, with the requested changes."""
    body = bytearray(controller_frame[:-2])
    body[2] = ADDR_F1
    if target is not None:
        body[5] = (body[5] & 0x80) | target
    if power is not None:
        body[5] = (body[5] & 0x7F) | (0x80 if power else 0)
    if mode is not None:
        body[10] = MODE_CODES[mode]
    return with_checksum(body)


def describe_controller(frame):
    values = decode_controller(frame)
    return (f"ligado {values['ligado']}, modo {values['modo']}, desejada {values['desejada']} °C, "
            f"ambiente {values['ambiente']:.1f} °C")


def changed_bytes(old, new):
    return " ".join(f"b{i}:{old[i]:02X}→{new[i]:02X}" for i in range(5, len(new) - 2) if old[i] != new[i])


class Log:
    def __init__(self, path):
        self.file = open(path, "w", encoding="utf-8")
        self.path = path

    def __call__(self, text, show=True):
        line = f"{datetime.datetime.now():%H:%M:%S.%f}"[:-3] + "  " + text
        self.file.write(line + "\n")
        self.file.flush()
        if show:
            print(line)

    def close(self):
        self.file.close()


def transmit(ser, frame, log):
    """Send one frame with the driver on only while it goes out."""
    frame_time = len(frame) * 10 / BAUD
    ser.rts = True
    try:
        ser.write(frame)
        ser.flush()
        # flush() may return while the adapter still has bytes in its own buffer.
        time.sleep(frame_time + 0.005)
    finally:
        ser.rts = False
    log(f"ENVIADO como F1: {to_hex(frame)}")


def run(args, log):
    ser = open_port(args.porta, BAUD)
    ser.rts = False
    parser = FrameParser()
    last = {}
    controller = None
    controller_time = None
    sent = 0
    confirmed = args.sem_confirmar
    reply_at = None
    stop_at = None
    quiet_polls = 0
    started = time.monotonic()
    try:
        while True:
            now = time.monotonic()
            if stop_at is not None and now >= stop_at:
                log(f"Fim: {sent} resposta(s) enviada(s) e {args.depois:g} s de escuta depois da última.")
                return 0
            if controller is None and now - started > CONTROLLER_TIMEOUT:
                log("Nenhum quadro do controlador da parede. Confira a porta e as ligações. Nada foi enviado.")
                return 1
            if controller_time is not None and now - controller_time > CONTROLLER_TIMEOUT:
                log("ATENÇÃO: o controlador da parede parou de responder. Parando de transmitir.")
                return 2

            if reply_at is not None and now >= reply_at:
                reply_at = None
                transmit(ser, build_reply(controller, args.desejada, args.modo, args.power), log)
                sent += 1
                if sent >= args.ciclos:
                    stop_at = time.monotonic() + args.depois
                continue

            data = ser.read(ser.in_waiting or 1)
            for frame in parser.feed(data):
                arrived = time.monotonic()
                src, dst = frame[2], frame[3]
                key = (src, dst, len(frame))

                if src == ADDR_F1:
                    log(f"ATENÇÃO: outro aparelho respondeu como F1: {to_hex(frame)}. Parando sem transmitir.")
                    return 3

                if key not in last:
                    tag = "" if key in ((ADDR_UNIT, ADDR_CONTROLLER, 9), (ADDR_CONTROLLER, ADDR_ALL, 13),
                                        (ADDR_UNIT, ADDR_F1, 9), (ADDR_UNIT, ADDR_ALL, 31)) else "  ← TIPO NOVO"
                    log(f"{src:02X}→{dst:02X} [{len(frame):>2}] {to_hex(frame)}{tag}")
                elif last[key] != frame:
                    changed = {i for i in range(5, len(frame) - 2) if last[key][i] != frame[i]}
                    noisy = key == (ADDR_UNIT, ADDR_ALL, 31) and changed <= NOISY_UNIT_BYTES
                    log(f"{src:02X}→{dst:02X} mudou: {changed_bytes(last[key], frame)}", show=not noisy)
                else:
                    log(f"{src:02X}→{dst:02X} [{len(frame):>2}] {to_hex(frame)}", show=False)
                last[key] = frame

                if key == (ADDR_CONTROLLER, ADDR_ALL, CONTROLLER_SIZE):
                    controller, controller_time = frame, arrived
                    if not confirmed:
                        reply = build_reply(frame, args.desejada, args.modo, args.power)
                        print()
                        print(f"Porta: {args.porta}")
                        print(f"Controlador da parede agora: {describe_controller(frame)}")
                        print(f"Resposta como F1:            {describe_controller(reply)}")
                        print(f"Quadro: {to_hex(reply)}")
                        print(f"Vai responder em {args.ciclos} ciclo(s) e escutar mais {args.depois:g} s.")
                        input("Enter para começar, Ctrl+C para desistir. ")
                        confirmed = True
                        quiet_polls = 0
                        parser = FrameParser()  # drop what piled up while waiting
                        ser.reset_input_buffer()
                        controller_time = time.monotonic()
                        break

                if frame == POLL_F1 and confirmed and sent < args.ciclos and stop_at is None:
                    if quiet_polls < QUIET_POLLS:
                        quiet_polls += 1
                        if quiet_polls == QUIET_POLLS:
                            log(f"{QUIET_POLLS} chamadas do F1 sem resposta. Começando a responder.")
                    elif controller_time is None or arrived - controller_time > CONTROLLER_MAX_AGE:
                        log("O controlador não respondeu neste ciclo. Esta chamada do F1 fica sem resposta.")
                    else:
                        reply_at = arrived + args.atraso / 1000
    finally:
        ser.rts = False
        ser.close()


def main(argv=None):
    parser = argparse.ArgumentParser(description="Responde à chamada do F1 como um segundo controlador.")
    parser.add_argument("porta", help="porta do adaptador do aparelho a testar, como /dev/ttyUSB0 ou COM6")
    parser.add_argument("--ciclos", type=int, default=1, help="quantas chamadas do F1 responder (padrão 1)")
    parser.add_argument("--desejada", type=int, help="temperatura desejada em °C, de 17 a 30")
    parser.add_argument("--modo", choices=sorted(MODE_CODES), help="modo pedido")
    power = parser.add_mutually_exclusive_group()
    power.add_argument("--ligar", dest="power", action="store_const", const=True, help="pede para ligar")
    power.add_argument("--desligar", dest="power", action="store_const", const=False, help="pede para desligar")
    parser.add_argument("--atraso", type=float, default=35, help="ms entre a chamada e a resposta (padrão 35)")
    parser.add_argument("--depois", type=float, default=20, help="segundos de escuta depois da última resposta")
    parser.add_argument("--log", help="arquivo do log (padrão teste-f1-DATA-HORA.txt)")
    parser.add_argument("--sem-confirmar", action="store_true", help="não pede Enter antes de começar")
    args = parser.parse_args(argv)

    # A faixa do controlador ECOCKFR6A.
    if args.desejada is not None and not 17 <= args.desejada <= 30:
        parser.error("use uma temperatura desejada de 17 a 30 °C")
    if not 1 <= args.ciclos <= 200:
        parser.error("use de 1 a 200 ciclos")
    if not 5 <= args.atraso <= 150:
        parser.error("use um atraso de 5 a 150 ms; a placa manda o próximo quadro cerca de 235 ms depois")

    log = Log(args.log or datetime.datetime.now().strftime("teste-f1-%Y%m%d-%H%M%S.txt"))
    log(f"# teste_f1_ecosplit {' '.join(sys.argv[1:] if argv is None else argv)}", show=False)
    try:
        return run(args, log)
    except KeyboardInterrupt:
        log("Interrompido com Ctrl+C.")
        return 130
    finally:
        log.close()
        print(f"Log salvo em {log.path}")


if __name__ == "__main__":
    sys.exit(main())
