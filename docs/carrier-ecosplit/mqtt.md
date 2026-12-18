# Ecosplit no Home Assistant pelo PC, por MQTT

Enquanto o ESP32 não está ligado nos barramentos, um PC com Linux e os adaptadores USB-RS485 pode mandar as leituras dos
aparelhos para o Home Assistant. O [`tools/mqtt_ecosplit.py`](../../tools/mqtt_ecosplit.py) só escuta o barramento,
como os monitores, e nunca transmite nele. A ligação dos adaptadores está em [captura.md](captura.md#adaptador-usb).

## Preparar o Home Assistant

1. Instale o add-on **Mosquitto broker** e inicie.
2. Em **Configurações → Pessoas → Usuários**, crie um usuário só para o script, por exemplo `ecosplit`. O Mosquitto
   aceita os usuários do Home Assistant.
3. Em **Configurações → Dispositivos e serviços**, configure a integração **MQTT**.

## Preparar o PC

Os comandos usam a pasta `~/ecosplit`. Copie para ela `captura_rs485.py`, `monitor_ecosplit.py`, `mqtt_ecosplit.py`,
`mqtt_ecosplit.exemplo.toml` e `mqtt_ecosplit.service`, da pasta [`tools/`](../../tools/).

```bash
sudo apt install python3-serial python3-paho-mqtt
cd ~/ecosplit
cp mqtt_ecosplit.exemplo.toml mqtt_ecosplit.toml
chmod 600 mqtt_ecosplit.toml        # ele guarda a senha do MQTT
ls -l /dev/serial/by-path           # os nomes das portas para o arquivo
```

No `mqtt_ecosplit.toml`, preencha o endereço do Home Assistant, o usuário, a senha e as portas. O arquivo fica fora do
git. O script precisa do Python 3.11 ou mais novo.

## Testar

Feche os monitores, porque só um programa pode ler cada adaptador por vez, e rode:

```bash
python3 mqtt_ecosplit.py
```

Em poucos segundos, devem aparecer as linhas "recebendo quadros", de cada aparelho, e "MQTT: conectado". No Home
Assistant, os aparelhos aparecem na integração MQTT com as mesmas entidades do
[guia da placa](README.md#entidades), menos o SHT31 e os bytes ainda não identificados. Ctrl+C encerra.

## Deixar rodando

```bash
mkdir -p ~/.config/systemd/user
cp mqtt_ecosplit.service ~/.config/systemd/user/
systemctl --user daemon-reload
systemctl --user enable --now mqtt_ecosplit
sudo loginctl enable-linger $USER   # inicia junto com o PC, sem precisar fazer login
```

Se a pasta não for `~/ecosplit`, ajuste o `WorkingDirectory` no arquivo do serviço. O PC não pode suspender.

| Para | Comando |
|---|---|
| Ver o log | `journalctl --user -u mqtt_ecosplit -f` |
| Parar, para usar um monitor | `systemctl --user stop mqtt_ecosplit` |
| Voltar | `systemctl --user start mqtt_ecosplit` |

## Como funciona

- Cada aparelho publica um JSON em `ecosplit/evap-1/estado`. As leituras saem a cada 10 segundos (`intervalo`), e as
  mudanças de estado, como ligar, modo, compressor 2 e erro, saem na hora.
- Sem quadros por 5 segundos, "Comunicação" desliga e os valores ficam indisponíveis. Se o PC ou o script parar, tudo
  fica indisponível, o que pode levar até 45 segundos se o PC cair.
- Se um adaptador for desconectado, o script tenta abrir a porta de novo a cada 10 segundos. O outro aparelho
  continua normal.
- A seção `[csv]` do arquivo de configuração grava também um CSV por dia, com os quadros brutos. Com dois aparelhos,
  são cerca de 75 MB por dia.

## Solução de problemas

- **"O broker recusou a conexão":** confira o usuário e a senha no `mqtt_ecosplit.toml`.
- **"Não responde":** confira o endereço e se o Mosquitto está rodando. Se `homeassistant.local` não funcionar, use o
  IP.
- **"Could not exclusively lock port":** outro programa está com a porta, como um monitor aberto.
- **Os aparelhos aparecem trocados:** troque as portas no `mqtt_ecosplit.toml`.
