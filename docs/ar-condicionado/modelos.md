# Modelos testados

Aparelhos de ar-condicionado já testados com este projeto, com o protocolo do controle remoto e a plataforma
`climate` usada no YAML.

| Ar-condicionado | Protocolo | Plataforma | Status | Observações |
|---|---|---|---|---|
| Super Split SS009 | Mirage, modelo KKG9AC1 | [`mirage`](../../components/mirage) (deste repositório) | Funciona | Frio, aquecer, desumidificar, ventilar e automático. 16 a 32 °C. O controle original atualiza o Home Assistant. Testado com o ESPHome 2026.10.2. |
| Midea (modelo não anotado), com controle Carrier | Coolix | [`coolix`](https://esphome.io/components/climate/climate_ir/) | Em teste | Ventilação e oscilação funcionam pelo Home Assistant. Os quadros de frio, ventilar e desligar são iguais aos do controle Carrier, mas ainda falta confirmar que o ar gela com o comando do ESP32. A plataforma `midea_ir` não controlou o aparelho. 17 a 30 °C. O controle original atualiza o Home Assistant. Testado com o ESPHome 2026.10.2. |
| ELECTRO EL-18H2A | Neoclima | [`neoclima`](../../components/neoclima) (deste repositório) | Em teste | Ligar, temperatura e ventilação funcionam pelo Home Assistant. Falta testar desligar, os outros modos, o swing e a atualização do Home Assistant pelo controle original. 16 a 32 °C. Testado com o ESPHome 2026.10.2. |

**Status**
- **Funciona:** ligar, desligar, modo, temperatura e ventilação testados pelo Home Assistant.
- **Parcial:** funciona com limitações, descritas nas observações.
- **Em teste:** protocolo identificado, mas os testes pelo Home Assistant ainda não terminaram.
- **Não funciona:** nenhuma plataforma testada controlou o aparelho.

## Como adicionar um modelo

1. Descubra o protocolo seguindo a seção "Descobrir o protocolo" do [guia do ar-condicionado](README.md#descobrir-o-protocolo).
2. Teste pelo Home Assistant: ligar, desligar, cada modo, a temperatura mínima e a máxima, e cada velocidade de
   ventilação.
3. Acrescente uma linha na tabela com o modelo da etiqueta do aparelho, o protocolo que apareceu no log, a plataforma
   usada e o resultado.

## Protocolo Mirage (KKG9AC1)

Mapa dos 14 bytes, montado com a documentação do
[IRremoteESP8266](https://github.com/crankyoldgit/IRremoteESP8266/blob/master/src/ir_Mirage.h) e conferido com
capturas do controle do Super Split SS009. O checksum vem depois dos 14 bytes e é a soma de todos os nibbles.

| Byte | Bits | Conteúdo |
|---|---|---|
| 0 | todos | Cabeçalho, sempre `0x56` |
| 1 | todos | Temperatura + `0x5C` (16 °C = `0x6C`, 32 °C = `0x7C`) |
| 3 | 3 | Alterna o display. Só vem ligado no quadro do botão de display |
| 4 | 4–7 | Modo: 1 aquecer, 2 frio, 3 desumidificar, 4 automático, 5 ventilar |
| 4 | 0–1 | Ventilação: 0 automática, 1 alta, 2 baixa, 3 média |
| 5 | 1–7 | Aleta: 3, 5, 7, 9 e 11 são posições fixas, de baixo para cima, e 13 é o movimento contínuo. Valores a partir de `0x5F` indicam desligado. |
| 8 e 10 | todos | Sempre `0x0C` |
| 11 a 13 | todos | Segundos, minutos e horas do relógio do controle, em binário. O aparelho ignora. |

Os bytes 2, 6, 7 e 9 ficaram em zero em todas as capturas. O byte 3 só muda no botão de display.

Detalhes do SS009 que diferem da documentação do IRremoteESP8266:
- **Desligar:** o controle sempre envia `0xC0` no byte 5, qualquer que seja a posição da aleta.
- **Ventilação:** a ordem é a do modelo KKG29AC1 (2 baixa, 3 média), não a do KKG9AC1.
- **Relógio:** os campos vêm em binário, não em BCD.
- **Desumidificar:** nesse modo, o controle sempre envia 17 °C.

## Protocolo Coolix (Midea com controle Carrier)

Quadros de 3 bytes capturados do controle Carrier com `dump: all`. O ESPHome mostra cada um como
`Received Coolix: 0x...`. Os quadros enviados pela plataforma `coolix` saem iguais.

| Botão no controle | Quadro | Conteúdo |
|---|---|---|
| Desligar | `0xB27BE0` | Desligado |
| Frio, 21 °C, ventilação alta | `0xB23F60` | Frio |
| Frio, 21 °C, ventilação automática | `0xB2BF60` | Frio |
| Modo | `0xB21F64` | Desumidificar |
| Modo | `0xB2BF6C` | Aquecer |
| Modo | `0xB2BFE4` | Ventilar |
| Modo | `0xB21F68` | Automático |

O botão de modo segue a ordem frio, desumidificar, aquecer, ventilar e automático.

## Protocolo Neoclima (ELECTRO EL-18H2A)

Quadro de 12 bytes, do bit menos significativo para o mais significativo. Mapa da documentação do
[IRremoteESP8266](https://github.com/crankyoldgit/IRremoteESP8266/blob/master/src/ir_Neoclima.h), conferido com
capturas do controle do EL-18H2A. O ESPHome não reconhece o protocolo e mostra os quadros como `Received Pronto`.

| Tempo | Valor |
|---|---|
| Cabeçalho | 6,1 ms ligado, 7,4 ms desligado |
| Bit | 0,54 ms ligado, seguido de 0,57 ms (0) ou 1,65 ms (1) desligado |
| Fim | 0,54 ms ligado, 7,4 ms desligado e mais 0,54 ms ligado |

| Byte | Bits | Conteúdo |
|---|---|---|
| 3 | todos | Sempre `0x20` no EL-18H2A (zero na documentação do IRremoteESP8266) |
| 5 | 0–4 | Botão apertado: `0x00` liga/desliga, `0x01` modo, `0x02` temperatura +, `0x03` temperatura −, `0x04` swing, `0x05` ventilação |
| 7 | 1 | Ligado |
| 7 | 2–3 | Aleta vertical: 1 em movimento, 2 parada |
| 7 | 5–6 | Ventilação: 0 automática, 1 alta, 2 média, 3 baixa |
| 8 | todos | Sempre `0x80` no EL-18H2A (zero na documentação do IRremoteESP8266) |
| 9 | 0–4 | Temperatura − 16 (21 °C = 5) |
| 9 | 5–7 | Modo: 0 automático, 1 frio, 2 desumidificar, 3 ventilar, 4 aquecer |
| 10 | todos | Sempre `0xA5` |
| 11 | todos | Checksum: soma dos bytes 0 a 10 |

O aparelho aplica o estado inteiro do quadro. A plataforma escolhe o código do botão pelo que mudou desde o último
comando. No modo desumidificar, o controle sempre envia ventilação baixa, e a plataforma faz o mesmo.

| Botão no controle | Quadro |
|---|---|
| Ligar (frio, 21 °C, ventilação alta) | `00 00 00 20 00 00 00 2A 80 25 A5 94` |
| Desligar | `00 00 00 20 00 00 00 08 80 29 A5 76` |
| Temperatura + (22 °C) | `00 00 00 20 00 02 00 2A 80 26 A5 97` |
| Modo (desumidificar, 25 °C) | `00 00 00 20 00 01 00 6A 80 49 A5 F9` |

