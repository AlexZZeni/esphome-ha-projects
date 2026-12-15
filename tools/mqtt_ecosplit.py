"""Publica os valores do Carrier Ecosplit no Home Assistant por MQTT, sem nunca transmitir no barramento.

Lê um ou mais aparelhos, cada um no seu adaptador USB-RS485, com a mesma decodificação do monitor_ecosplit.py. As
entidades aparecem sozinhas no Home Assistant, pela descoberta do MQTT. O guia está em
docs/carrier-ecosplit/mqtt.md.

Uso:
    python3 mqtt_ecosplit.py                        # usa o mqtt_ecosplit.toml da mesma pasta
    python3 mqtt_ecosplit.py /caminho/config.toml

Só um programa pode ler cada adaptador por vez: feche os monitores antes de abrir este.

Ctrl+C encerra.
"""

import argparse
import datetime
import json
import pathlib
import re
import signal
import sys
import threading
import time
import tomllib

import paho.mqtt.client as mqtt
from serial import SerialException

from captura_rs485 import open_port
from monitor_ecosplit import DC_BUS_STEP, FrameParser, csv_row, decode, open_csv

# Same timeout as the ESPHome component: without valid frames for this long, the values are stale.
STALE_AFTER = 5.0
REOPEN_EVERY = 10.0
DEFAULT_INTERVAL = 10
EVAPORATOR_FAN_BIT = 0x08
OUTDOOR_FAN_BIT = 0x04

# Section 5.12 of the installation manual, for the 380 and 440 V models. Same names as components/ecosplit.
ERROR_NAMES = {
    1: "Sequência de fase errada", 2: "Falta de fase", 3: "Sensor da temperatura externa",
    4: "Sensor do condensador", 5: "Sensor de sucção", 6: "Sensor de descarga 1", 7: "Sensor de descarga 2",
    8: "Pressão de sucção baixa", 9: "Pressão de descarga alta", 10: "Pressão de sucção baixa repetida",
    11: "Pressão de descarga alta repetida", 12: "Comunicação", 13: "Descarga 1 quente", 14: "Descarga 2 quente",
    15: "Chaves DIP", 16: "Parada de emergência", 17: "Condensador quente", 18: "Conexão do compressor inverter",
    19: "Conexão do controle", 20: "Corrente alta no compressor fixo 1", 21: "Corrente alta no compressor fixo 2",
    22: "Sensor remoto", 23: "Comunicação com a placa do ventilador", 24: "Temperatura de sucção alta",
    25: "Temperatura de sucção baixa", 27: "Comunicação com a escrava 2", 28: "Comunicação com a escrava 3",
    38: "Corrente alta na placa do compressor", 40: "Placa do inverter (corrente)",
    41: "Placa do inverter (processadores)", 42: "Sensor do dissipador do inverter",
    43: "Falta de fase na placa do inverter", 44: "Módulo inverter quente", 45: "Módulo inverter",
    46: "Placa do inverter", 47: "Corrente alta no compressor inverter", 48: "Tensão do barramento DC",
    49: "Dissipador do inverter quente", 50: "Corrente alta no ventilador",
    51: "Corrente alta na placa do ventilador", 52: "Motor do ventilador travado",
    53: "Falta de fase no ventilador", 54: "Ventilador lento", 55: "Sobrecarga na partida do ventilador",
    56: "Sensor hall do ventilador", 57: "Placa do ventilador", 58: "Barramento DC da placa do ventilador",
    59: "Placa do ventilador quente", 60: "Processador",
}


def measure(name, unit, device_class=None, **extra):
    config = {"name": name, "unit_of_measurement": unit, "state_class": "measurement", **extra}
    if device_class:
        config["device_class"] = device_class
    return "sensor", config


def temperature(name, **extra):
    return measure(name, "°C", "temperature", **extra)


# Key in the JSON state: (Home Assistant platform, discovery config). Same names as packages/ecosplit.yaml.
ENTITIES = {
    "comunicacao": ("binary_sensor", {"name": "Comunicação", "device_class": "connectivity",
                                      "entity_category": "diagnostic"}),
    "ligado": ("binary_sensor", {"name": "Ligado", "device_class": "power"}),
    "modo": ("sensor", {"name": "Modo", "icon": "mdi:hvac"}),
    "desejada": temperature("Temperatura desejada"),
    "ambiente": temperature("Temperatura no controlador", suggested_display_precision=1),
    "externa": temperature("Temperatura externa"),
    "condensador": temperature("Temperatura do condensador"),
    "succao": temperature("Temperatura de sucção"),
    "descarga1": temperature("Temperatura de descarga 1"),
    "descarga2": temperature("Temperatura de descarga 2"),
    "dissipador": temperature("Temperatura do dissipador"),
    "corrente1": measure("Corrente 1", "A", "current"),
    "corrente2": measure("Corrente 2", "A", "current"),
    "demanda": measure("Demanda de capacidade", "%", icon="mdi:gauge"),
    "frequencia": measure("Frequência do compressor 1 (inverter)", "Hz", "frequency"),
    "frequencia_pedida": measure("Frequência pedida ao compressor 1 (inverter)", "Hz", "frequency"),
    "corrente_inverter": measure("Corrente do compressor 1 (inverter)", "A", "current"),
    "barramento_dc": measure("Tensão do barramento DC", "V", "voltage"),
    "compressor2": ("binary_sensor", {"name": "Compressor 2 (fixo)", "device_class": "running"}),
    "retorno_oleo": ("binary_sensor", {"name": "Retorno de óleo (provável)", "device_class": "running"}),
    "ventilador_externo_ligado": ("binary_sensor", {"name": "Ventilador externo", "device_class": "running"}),
    "ventilador_externo": measure("Rotação do ventilador externo", "rpm", icon="mdi:fan"),
    "ventilador_evaporadora": ("binary_sensor", {"name": "Ventilador da evaporadora", "device_class": "running"}),
    "erro": ("binary_sensor", {"name": "Erro", "device_class": "problem"}),
    "codigo_erro": ("sensor", {"name": "Código de erro", "icon": "mdi:alert-circle-outline"}),
    "tipo": ("sensor", {"name": "Tipo (Capa Type)", "entity_category": "diagnostic"}),
}

# A change in any of these is published at once. The others wait for the interval, so the noise in the currents and
# in the fan speed doesn't fill up the Home Assistant history.
IMMEDIATE = ("comunicacao", "ligado", "modo", "desejada", "compressor2", "retorno_oleo", "ventilador_externo_ligado",
             "ventilador_evaporadora", "erro", "codigo_erro", "tipo")


def log(text):
    print(text, flush=True)


def on_off(value):
    return "ON" if value else "OFF"


class Unit:
    """One air conditioner on its own adapter. Keeps trying to open the port if it fails or goes away."""

    def __init__(self, config):
        self.id = config["id"]
        self.name = config.get("nome", self.id)
        self.port = config["porta"]
        self.dc_step = config.get("passo_dc", DC_BUS_STEP)
        self.ser = None
        self.parser = FrameParser()
        self.raw, self.values, self.seen = {}, {}, {}
        self.next_open = 0.0
        self.port_error = None
        self.online = False
        self.sent_online = None
        self.sent_state = None
        self.sent_at = 0.0

    def open(self):
        try:
            self.ser = open_port(self.port, 9600)
        except (SerialException, OSError) as error:
            self.port_failed(error)
            return
        self.parser = FrameParser()
        self.port_error = None
        log(f"{self.id}: porta {self.port} aberta, só escutando")

    def port_failed(self, error):
        self.close()
        self.next_open = time.monotonic() + REOPEN_EVERY
        if str(error) != self.port_error:  # once per problem, not on every retry
            self.port_error = str(error)
            log(f"{self.id}: erro na porta {self.port}: {error}. Tento de novo a cada {REOPEN_EVERY:.0f} s")

    def close(self):
        if self.ser:
            try:
                self.ser.close()
            except (SerialException, OSError):
                pass
            self.ser = None

    def poll(self):
        """Read what arrived and return how many cycles closed (a unit frame after a controller frame)."""
        if not self.ser:
            if time.monotonic() >= self.next_open:
                self.open()
            return 0
        try:
            waiting = self.ser.in_waiting
            data = self.ser.read(waiting) if waiting else b""
        except (SerialException, OSError) as error:
            self.port_failed(error)
            return 0
        cycles = 0
        for frame in self.parser.feed(data):
            self.seen["qualquer"] = time.monotonic()
            decoded = decode(frame, self.dc_step)
            if not decoded:
                continue
            source, values = decoded
            self.raw[source] = frame
            self.values[source] = values
            self.seen[source] = time.monotonic()
            if source == "evaporadora" and "controlador" in self.values:
                cycles += 1
        return cycles

    def fresh(self, source):
        return source in self.seen and time.monotonic() - self.seen[source] < STALE_AFTER

    def merged(self):
        return {**self.values.get("controlador", {}), **self.values.get("evaporadora", {})}

    def update_online(self):
        online = self.fresh("qualquer")
        if online != self.online:
            self.online = online
            log(f"{self.id}: " + ("recebendo quadros" if online else f"sem quadros válidos há {STALE_AFTER:.0f} s"))

    def state(self):
        """Values for the JSON state. The ones from a side that went silent are None, shown as unknown."""
        state = dict.fromkeys(ENTITIES)
        state["comunicacao"] = on_off(self.online)
        if self.fresh("controlador"):
            values = self.values["controlador"]
            state.update(ligado=on_off(values["ligado"] == "sim"), modo=values["modo"].capitalize(),
                         desejada=values["desejada"], ambiente=values["ambiente"])
        if self.fresh("evaporadora"):
            values, frame = self.values["evaporadora"], self.raw["evaporadora"]
            state.update({key: values[key] for key in ENTITIES if key in values})
            code = frame[6]
            state.update(
                compressor2=on_off(values["compressor2"] == "ligado"),
                retorno_oleo=on_off(values["retorno_oleo"] == "ligado"),
                ventilador_externo_ligado=on_off(frame[17] & OUTDOOR_FAN_BIT),
                ventilador_evaporadora=on_off(frame[17] & EVAPORATOR_FAN_BIT),
                erro=on_off(code),
                codigo_erro=f"E-{code:02d}: {ERROR_NAMES.get(code, 'Desconhecido')}" if code else "Sem erro",
            )
        return state


class DailyCsv:
    """One CSV per day, with the same columns as monitor_ecosplit_duplo.py."""

    def __init__(self, folder):
        self.folder = pathlib.Path(folder).expanduser()
        self.folder.mkdir(parents=True, exist_ok=True)
        self.day = self.file = self.writer = None

    def write(self, unit):
        now = datetime.datetime.now()
        if now.date() != self.day:
            self.close()
            self.day = now.date()
            self.file, self.writer = self.open(f"leituras-{self.day.isoformat()}")
        self.writer.writerow([now.isoformat(timespec="seconds"), unit.id] + csv_row(unit.merged(), unit.raw))
        self.file.flush()

    def open(self, name):
        for suffix in ("", *(f"-{n}" for n in range(2, 100))):
            try:
                return open_csv(str(self.folder / f"{name}{suffix}.csv"), ["hora", "aparelho"])
            except SystemExit:  # today's file came from a version with other columns
                continue
        sys.exit(f"Não consegui criar o CSV em {self.folder}")

    def close(self):
        if self.file:
            self.file.close()


class Publisher:
    """MQTT side: discovery, availability and the JSON state of each unit."""

    def __init__(self, config, units):
        self.units = units
        self.prefix = config.get("prefixo", "ecosplit")
        self.discovery = config.get("descoberta", "homeassistant")
        self.interval = config.get("intervalo", DEFAULT_INTERVAL)
        self.service_topic = f"{self.prefix}/disponivel"
        self.address = f"{config['host']}:{config.get('porta', 1883)}"
        self.announce = threading.Event()
        self.client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2,
                                  client_id=config.get("cliente", f"{self.prefix}-pc"))
        if config.get("usuario"):
            self.client.username_pw_set(config["usuario"], config.get("senha", ""))
        # The broker publishes this by itself if the PC or the script dies.
        self.client.will_set(self.service_topic, "offline", qos=1, retain=True)
        self.client.reconnect_delay_set(1, 60)
        self.client.on_connect = self.on_connect
        self.client.on_connect_fail = lambda *_: log(f"MQTT: {self.address} não responde. Tentando de novo")
        self.client.on_disconnect = self.on_disconnect
        self.client.connect_async(config["host"], config.get("porta", 1883), keepalive=30)

    def on_connect(self, _client, _userdata, _flags, reason, _properties):
        if reason.is_failure:
            log(f"MQTT: o broker recusou a conexão: {reason}. Confira o usuário e a senha")
            return
        log(f"MQTT: conectado em {self.address}")
        self.announce.set()

    def on_disconnect(self, _client, _userdata, _flags, reason, _properties):
        if reason.is_failure:
            log(f"MQTT: conexão perdida: {reason}. Reconectando")

    def unit_topic(self, unit, name):
        return f"{self.prefix}/{unit.id}/{name}"

    def announce_all(self):
        """On every connection, as a broker without persistence forgets the retained messages."""
        for unit in self.units:
            node = re.sub(r"\W", "_", f"{self.prefix}_{unit.id}")
            for key, (platform, entity) in ENTITIES.items():
                availability = [{"topic": self.service_topic}]
                if key != "comunicacao":
                    availability.append({"topic": self.unit_topic(unit, "disponivel")})
                config = {
                    **entity,
                    "unique_id": f"{node}_{key}",
                    "state_topic": self.unit_topic(unit, "estado"),
                    "value_template": f"{{{{ value_json.{key} }}}}",
                    "availability": availability,
                    "availability_mode": "all",
                    "device": {"identifiers": [node], "name": unit.name, "manufacturer": "Carrier",
                               "model": "Ecosplit"},
                    "origin": {"name": "mqtt_ecosplit.py"},
                }
                self.client.publish(f"{self.discovery}/{platform}/{node}/{key}/config",
                                    json.dumps(config, ensure_ascii=False), qos=1, retain=True)
            unit.sent_online = unit.sent_state = None
        self.client.publish(self.service_topic, "online", qos=1, retain=True)

    def update(self):
        if not self.client.is_connected():
            return
        if self.announce.is_set():
            self.announce.clear()
            self.announce_all()
        for unit in self.units:
            if unit.online != unit.sent_online:
                self.client.publish(self.unit_topic(unit, "disponivel"), "online" if unit.online else "offline",
                                    qos=1, retain=True)
                unit.sent_online = unit.online
            state = unit.state()
            due = time.monotonic() - unit.sent_at >= self.interval
            if due or unit.sent_state is None or any(state[k] != unit.sent_state[k] for k in IMMEDIATE):
                self.client.publish(self.unit_topic(unit, "estado"), json.dumps(state, ensure_ascii=False))
                unit.sent_state, unit.sent_at = state, time.monotonic()

    def start(self):
        self.client.loop_start()

    def stop(self):
        if self.client.is_connected():
            try:
                self.client.publish(self.service_topic, "offline", qos=1, retain=True).wait_for_publish(2)
            except (RuntimeError, ValueError):
                pass
        self.client.disconnect()
        self.client.loop_stop()


def load_config(path):
    try:
        with open(path, "rb") as file:
            config = tomllib.load(file)
    except FileNotFoundError:
        sys.exit(f"Não achei {path}. Copie o mqtt_ecosplit.exemplo.toml com esse nome e preencha.")
    except tomllib.TOMLDecodeError as error:
        sys.exit(f"Erro em {path}: {error}")
    if not config.get("mqtt", {}).get("host"):
        sys.exit(f"Falta o host em [mqtt], no {path}")
    units = config.get("aparelho", [])
    if not units:
        sys.exit(f"Falta pelo menos um [[aparelho]] no {path}")
    for unit in units:
        if not unit.get("porta") or not re.fullmatch(r"[A-Za-z0-9_-]+", unit.get("id", "")):
            sys.exit(f"Cada [[aparelho]] precisa de porta e de id, só com letras sem acento, números, - e _ ({path})")
    for key in ("id", "porta"):
        if len({unit[key] for unit in units}) != len(units):
            sys.exit(f"Dois aparelhos com o mesmo valor em {key} ({path})")
    return config


def main(argv=None):
    default = pathlib.Path(__file__).with_name("mqtt_ecosplit.toml")
    parser_args = argparse.ArgumentParser(description="Publica o Carrier Ecosplit no Home Assistant por MQTT.")
    parser_args.add_argument("config", nargs="?", default=default, help="arquivo de configuração (padrão: %(default)s)")
    args = parser_args.parse_args(argv)

    config = load_config(args.config)
    units = [Unit(unit) for unit in config["aparelho"]]
    folder = config.get("csv", {}).get("pasta")
    csv_log = DailyCsv(folder) if folder else None
    publisher = Publisher(config["mqtt"], units)

    def stop(*_):
        raise KeyboardInterrupt

    signal.signal(signal.SIGTERM, stop)  # systemd stops the service with SIGTERM
    try:
        publisher.start()
        while True:
            for unit in units:
                for _ in range(unit.poll()):
                    if csv_log:
                        csv_log.write(unit)
                unit.update_online()
            publisher.update()
            time.sleep(0.05)
    except KeyboardInterrupt:
        pass
    finally:
        publisher.stop()
        for unit in units:
            unit.close()
        if csv_log:
            csv_log.close()
        log("Encerrado.")


if __name__ == "__main__":
    main()
