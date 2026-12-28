# Protocolo do barramento do Carrier Ecosplit

Mapa parcial, montado a partir de capturas feitas com o
[`tools/captura_rs485.py`](../../tools/captura_rs485.py). O guia do projeto está no
[README](README.md), e o jeito de capturar está em [captura.md](captura.md).

![O controlador e a placa da condensadora líder conversam pelo cabo em ciclos de 656 ms, e o ESP32 só escuta](barramento.svg)

RS-485 a **9600 baud, 8 bits, sem paridade e 2 bits de parada (8N2)**. Os 8.690 quadros capturados seguem o formato
abaixo, sem nenhum erro de verificação.

Ler em 8N1 também funciona, e foi assim que o PC e o ESP32 leram o cabo até 28/12/2026: o receptor só confere o
primeiro bit de parada. Mas, medindo os pulsos no cabo com o ESP32, cada byte da líder ocupa 11 bits, e o bit depois
dos dados é sempre 1. A líder exige esse formato: respostas em 8N1, com 10 bits por byte, foram todas rejeitadas e
deram [E-19](#sem-o-controlador), mesmo com o conteúdo e o tempo iguais aos do controlador.

| Byte | Conteúdo |
|---|---|
| 0 e 1 | Início, sempre `9A 56` |
| 2 | Endereço de origem (provável) |
| 3 | Endereço de destino (provável) |
| 4 | Tamanho do quadro inteiro, em bytes |
| 5 até o antepenúltimo | Dados |
| Penúltimo | XOR de todos os bytes anteriores |
| Último | Soma, módulo 256, de todos os bytes anteriores, incluindo o XOR |

## Endereços e ciclo

O barramento repete sempre o mesmo ciclo de 4 quadros a cada 656 ms:

| Ordem | Origem → destino | Tamanho | Conteúdo |
|---|---|---|---|
| 1 | `01` → `C1` | 9 | Consulta, com os dados `FF FF` |
| 2 | `C1` → `FE` | 13 | Resposta do controlador, 35 ms depois |
| 3 | `01` → `F1` | 9 | Consulta, com os dados `FF FF`. Ninguém responde |
| 4 | `01` → `FE` | 31 | Leituras da placa da condensadora líder |

- `01`: placa de controle da condensadora líder. Ela comanda o barramento. O
  [manual do controlador][ecock] chama as condensadoras de ODU `[01]`, `[02]` e `[03]`, e o
  [manual da instalação][iom] chama a `01` de unidade líder e as outras de escravas. Cada aparelho daqui tem uma
  condensadora só, então só aparece a `01`.
- `C1`: controlador da parede, o Carrier ECOCKFR6A.
- `F1`: não responde nesta instalação. Provavelmente é a vaga do kit de automação Modbus, veja
  [abaixo](#o-endereço-f1).
- `FE`: todos.

A placa da condensadora líder é quem decide: ela aciona os compressores e o ventilador da evaporadora, que aparece
no byte 17 do quadro dela. O controlador só manda os pedidos e mostra o que recebe. A tabela de erros do manual
confirma isso: o erro E-12 na unidade líder é a falha de comunicação "entre a unidade Líder e o Controle".

### Energização e partida

Capturado em 21/12/2026 no primeiro aparelho, que estava desligado no disjuntor. O segundo continuou gelando, com a
captura rodando ao mesmo tempo, e só mostrou o ciclo normal.

| Horário | O que passou no cabo |
|---|---|
| 07:16:21 a 07:16:34 | Bytes soltos `FF` e um `DF`: ruído dos circuitos ligando, logo depois do disjuntor. Na energização de 28/12/2026 eles não apareceram, e o cabo ficou em silêncio até o primeiro quadro |
| 07:16:40.435 | Primeiro quadro: as leituras da líder (`01` → `FE`), já no formato normal. O dissipador (byte 12) e o barramento DC (byte 20) vêm em `00` nos primeiros 1 e 2 ciclos |
| 07:16:40.645 | Primeira consulta ao controlador (`01` → `C1`) |
| 07:16:40.679 | O controlador responde 34 ms depois com o quadro comum: `18 01 1C 00 00 01`, desligado, 24 °C, 28,4 °C no ambiente e modo frio |
| 07:18:10.476 | Ligado pelo controlador: só o byte 5 do quadro dele muda, de `18` para `98` |
| 07:18:11.541 | No ciclo seguinte, a líder liga o ventilador da evaporadora (byte 17 em `08`) e pede 90% de capacidade (byte 22 em `5A`) |
| 07:18:31 | Ventilador externo ligado (byte 17 em `0C`), com a rotação subindo. A frequência pedida ao inverter (byte 23) ainda em `00` |
| 07:22:55 | Os dois compressores funcionando (byte 17 em `0E`): inverter a 60 Hz e compressor 2 com 8,25 A |

Na energização, não passa nenhum quadro de identificação ou de configuração: o ciclo de 4 quadros começa direto, e
o controlador responde à primeira consulta com o mesmo quadro de sempre. Para ligar, também não há confirmação nem
quadro extra. Os bytes 8 e 9 do controlador ficaram em `00 00` do começo ao fim.

### Sem o controlador

Testado em 28/12/2026 no primeiro aparelho e depois no segundo, com o controlador fora do cabo:

- Sem nenhuma resposta válida ao `C1`, a líder continua consultando no mesmo ciclo e dá **E-19** ("erro de conexão
  do controle"), não o E-12. O aparelho para: ventiladores, compressores e demanda vão a zero.
- O E-19 aparece cerca de 2 minutos depois de a líder ligar, mesmo com o aparelho desligado. Com o controlador saindo
  com o aparelho funcionando, ele aparece em menos de 2 minutos.
- O E-19 sai sozinho, menos de 1 segundo depois de voltar uma resposta válida. Não precisa desligar o disjuntor.
- Respostas em 8N1 não contam como válidas, mesmo com o conteúdo certo. Com 8N2, a líder aceitou o ESP32 como
  controlador, partiu os dois compressores e acompanhou a mudança da temperatura desejada.
- Não há identificação na partida nem detecção do controlador pelo 12 V: com o controlador alimentado e só o G/B e o
  Y/A fora do cabo, o E-19 aparece do mesmo jeito.
- A tensão entre Y/A e G/B em repouso fica entre 3,2 e 3,9 V, com e sem o controlador. Quem polariza o cabo é a líder.

### O endereço `F1`

O [manual da instalação][iom] diz que o barramento é "RS-485, com protocolo fechado, para converter em protocolo
Modbus RTU deve ser usado um conversor", o **kit de automação K35402026**, que só funciona com as condensadoras
38EXC e 38EVC. Não há outro aparelho previsto no cabo do controlador além do próprio controlador, que é
obrigatório. Por isso a hipótese mais provável é que o `F1` seja o endereço desse conversor. Ele ainda não foi
confirmado: não foi achado nenhum manual nem foto do kit.

Responder ao `F1` com uma cópia do quadro do controlador não teve efeito. Veja o
[teste](captura.md#resultado-do-teste) em captura.md. Se o `F1` for o kit, ele deve usar outro formato de
quadro.

## Quadro do controlador (`C1` → `FE`, 13 bytes)

O controlador ECOCKFR6A permite a temperatura desejada de 17 a 30 °C, e o padrão de fábrica é 24 °C. O relógio, o
temporizador e a opção de voltar ligado depois de uma falta de energia ficam só no controlador. O botão do
ventilador não funciona nesta versão, que tem uma velocidade só.

Exemplo: `9A 56 C1 FE 0D 19 01 01 00 00 03 E4 BE`, com 25 °C desejados, 25,7 °C no ambiente e modo ventilar.

O controlador responde uns 35 ms depois da consulta, contados pelo PC. O ESP32 responde 18 ms depois de terminar de
receber a consulta, e o PC mede 33 a 35 ms, o mesmo tempo. A líder aceita a resposta nesse tempo.

| Byte | Conteúdo | Situação |
|---|---|---|
| 5 | Bit 7 (`80`): ligado. Bits 0 a 6: temperatura desejada em °C. `19` = desligado, 25 °C. `99` = ligado, 25 °C. `94` = ligado, 20 °C. `14` = desligado, 20 °C | Confirmado com 25, 23 e 20 °C, ligado e desligado |
| 6 e 7 | Temperatura ambiente medida no controlador, em décimos de °C, byte mais alto primeiro. `01 01` = 25,7 °C | Confirmado: `01 02` = 25,8 °C, como na tela. A tela atualiza mais devagar que o barramento |
| 8 e 9 | `00 00` em todas as capturas, ligado ou desligado e também na [energização](#energização-e-partida). Talvez a ventilação. Não parecem ser as capacidades das escravas 2 e 3 do "Capa Type" (`V10+00+00`), porque o controlador recebe esses dados das condensadoras | A descobrir |
| 10 | Modo: `01` frio, `02` aquecer, `03` ventilar. Segue a ordem do botão de modo | Confirmado |

## Quadro da condensadora líder (`01` → `FE`, 31 bytes)

Os dois aparelhos usam o mesmo quadro. O byte 5 era `30` no primeiro e `20` no segundo, por causa do
[tipo](#tipo-da-condensadora). Exemplo do primeiro aparelho com o compressor 2 funcionando em frio:
`9A 56 01 FE 1F 30 00 4F 54 4E 5B 56 52 13 00 1C 06 0F 00 02 BC 98 5A 00 0C 01 07 00 00 66 A0`.

As temperaturas vêm em °C + 55, um byte cada: `4E` = 78 − 55 = 23 °C. As correntes vêm em passos de 0,25 A. As duas
codificações foram conferidas com os valores da tela no fim de uma captura com o compressor 2 funcionando:

| Tela | Byte | Valor | Conta |
|---|---|---|---|
| Externa 23 °C | 7 | `4E` | 78 − 55 = 23 |
| Condensador 29 °C | 8 | `54` | 84 − 55 = 29 |
| Sucção 21 °C | 9 | `4C` | 76 − 55 = 21 |
| Descarga 1: 42 °C | 10 | `60` | 96 − 55 = 41. A descarga subia 1 °C a cada 7 s |
| Descarga 2: 33 °C | 11 | `58` | 88 − 55 = 33 |
| Corrente 1: 0,0 A | 14 | `00` | 0 × 0,25 = 0,0 |
| Corrente 2: 6,7 A | 15 | `1B` | 27 × 0,25 = 6,75. A tela corta para 6,7 |

| Byte | Comportamento nas capturas | Hipótese |
|---|---|---|
| 6 | `00` em todas as capturas sem erro. `18` no primeiro aparelho com o E-24 na tela, e `00` no segundo, sem erro, no mesmo dia | **Confirmado:** código do erro atual, em binário. `18` = 24 = E-24. `00` = sem erro |
| 7 | `4A` às 8 h, `4F` ao meio-dia | **Confirmado:** temperatura externa, °C + 55 |
| 8 | Subiu de `4F` para `54` com o compressor funcionando | **Confirmado:** condensador, °C + 55 |
| 9 | Desceu de `4F` para `4C` com o compressor funcionando | **Confirmado:** sucção, °C + 55 |
| 10 | Subiu de `50` para `60` com o compressor funcionando | **Confirmado:** descarga 1, °C + 55 |
| 11 | Subiu de `50` para `58` com o compressor funcionando | **Confirmado:** descarga 2, °C + 55 |
| 12 | `51` a `56` (26 a 31 °C) | **Confirmado:** dissipador do inverter, °C + 55. Conferido no mesmo instante com a tela do controlador do outro aparelho |
| 13 | `13` (19) no primeiro aparelho e `23` (35) no segundo, fixo, ligado ou desligado | Não é a externa nem a frequência. Provavelmente configuração. No primeiro, passou para `23` quando ele foi configurado como inverter, veja o [tipo](#tipo-da-condensadora) |
| 14 | `00` | **Confirmado:** corrente 1, em passos de 0,25 A. Sempre `00` nos dois aparelhos. Nas condensadoras inverter, o compressor 1 é o inverter, e a corrente dele vem no byte 19. Este byte deve ser usado só nas condensadoras de velocidade fixa (38EXC), em que os dois compressores são fixos |
| 15 | `00` desligado. Pulou para `42` na partida e ficou entre `17` e `1C` | **Confirmado:** corrente do compressor 2, em passos de 0,25 A. Conferido com 7,0 A (`1C`) e 6,7 A (`1B`). O `42` = 16,5 A é o pico da partida, típico do compressor fixo |
| 17 | `00` desligado, `08` ao ligar, `0C` com o ventilador externo, `0E` com os dois compressores. Veja os [bits](#bits-do-byte-17) | Bits de estado. **Confirmados:** `08` = ventilador da evaporadora, `04` = ventilador externo e `02` = compressor 2 |
| 18 | `00` desligado. No segundo aparelho, subiu de `1F` para `24` com o inverter funcionando. No primeiro, ficou em `00` enquanto ele estava configurado como fixo | **Confirmado nos dois aparelhos:** frequência do compressor inverter, em Hz. No segundo, a tela mostrava cerca de 35 Hz |
| 19 | `02` desligado. No segundo aparelho, entre `14` e `16` com o inverter funcionando. No primeiro, ficou em `02` enquanto ele estava configurado como fixo | **Confirmado nos dois aparelhos:** corrente do compressor inverter, em passos de 0,25 A. `16` = 5,5 A, como na tela |
| 20 | No segundo aparelho: `8F` desligado, `84` com o compressor funcionando. No primeiro: `BA` a `C0` o tempo todo, ligado ou desligado | **Confirmado no segundo aparelho:** tensão do barramento DC do inverter, em passos de 4 V. `8F` = 143 × 4 = 572 V e `84` = 132 × 4 = 528 V, contra 572 V e 524 V na tela. No primeiro aparelho, o mesmo cálculo dá ~756 V, mas o multímetro mede ~560 V no banco de capacitores dele. Lá os passos parecem ser de 3 V, veja a [diferença](#barramento-dc-os-dois-aparelhos-são-diferentes) |
| 21 | `00` desligado. Na partida, sobe até cerca de `99` (153). Em regime, para em `27` a `28` (39 a 40) por longos períodos | **Confirmado:** rotação do ventilador externo, em passos de 4 RPM. Contadas 32 voltas em 10 s (192 RPM) com o byte entre 48 e 50 (192 a 200 RPM). O piso dá 156 a 160 RPM, e o [manual][iom] informa motor DC, de 158 a 870 RPM |
| 22 | `00` desligado. Sobe e desce devagar com a necessidade de frio, até `64` (100) | **Confirmado:** demanda de capacidade, em %, de onde sai a frequência pedida. Veja a [capacidade](#demanda-e-frequência) |
| 23 | `00` desligado, de `1E` (30) a `50` (80) com o inverter funcionando | **Confirmado:** frequência pedida ao inverter, em Hz. A real, no byte 18, segue esse valor de 1 em 1 Hz |
| 26 | De `00` a `09`, subindo e descendo de 1 em 1, e virando entre `09` e `00` | **Confirmado:** décimo de grau da sucção. Veja a [sucção](#décimo-da-sucção) |

Exemplo do segundo aparelho com os dois compressores funcionando, o inverter a 36 Hz e 5,5 A:
`9A 56 01 FE 1F 20 00 4D 52 4B 5A 57 52 23 00 1C 06 0E 24 16 84 99 5A 2E 0C 01 03 00 00 65 C2`.

Até 14/12/2026, os dados do inverter do primeiro aparelho não mudavam, nem com o compressor funcionando: frequência
(byte 18) em 0 e corrente (byte 19) em 0,5 A. A placa estava configurada como fixa e só usava o compressor fixo, veja
o [tipo da condensadora](#tipo-da-condensadora). Configurada como inverter, ela voltou a usar o compressor inverter,
com a frequência e a corrente variando e iguais às do controlador.

### Barramento DC: os dois aparelhos são diferentes

O byte 20 do primeiro aparelho parece vir em **passos de 3 V**, e não de 4 V como no segundo. Com 4 V, ele daria de
752 a 768 V, acima da faixa normal de 350 a 650 V do [manual da instalação][iom], mas o inverter funciona e o
multímetro mediu cerca de 560 V no banco de capacitores. Com 3 V, a conta bate:

| Data | Primeiro, × 4 | Primeiro, × 3 | Segundo, × 4 |
|---|---|---|---|
| 08/12/2026 | `BC` = 752 V | 564 V | `8E` = 568 V |
| 15/12/2026 | `BD` a `C0` = 756 a 768 V | 567 a 576 V | `90` = 576 V |

A causa ainda não é conhecida. As duas placas do inverter parecem ser do mesmo modelo. Pode ser uma revisão ou um
programa diferente, com outra escala, ou a medição de tensão da placa do primeiro aparelho, que leria cerca de 1/3
acima. Nos dois casos, multiplicar por 3 dá o valor medido com o multímetro. Falta comparar com o "Dcbus Volt" da 3ª
página do controlador do primeiro aparelho.

Nada no quadro diferencia os dois aparelhos, então a escala é informada à mão:

| Onde | Primeiro (`evap-1`) | Segundo (`evap-2`) |
|---|---|---|
| `esp32-evaporadoras.yaml` | `dc_bus_step: 3` | `dc_bus_step: 4` |
| `monitor_ecosplit.py` | `--passo-dc 3` | 4, o padrão |
| `monitor_ecosplit_duplo.py` | `--passo-dc 3 4`, na ordem das portas | |

Se a placa do inverter do primeiro aparelho for trocada, compare de novo com o multímetro ou com o controlador, porque
a escala pode mudar.

### Tipo da condensadora

Os bytes 5 e 13 também são diferentes entre os dois aparelhos, e o controlador do primeiro não mostra a página do
inverter. Pelo [manual do controlador][ecock], essa página só aparece quando a condensadora é inverter, e a 4ª linha
da tela principal ("Capa Type") mostra o tipo, `F` (fixa) ou `V` (inverter), e a capacidade em TR. **O primeiro
aparelho mostra `F10+00+00`, e o segundo `V10+00+00`**, mesmo os dois sendo 38EVC10, com compressor inverter. A placa
do primeiro está tratando a condensadora como fixa, e por isso não comanda o inverter.

O tipo vem das chaves DIP da placa. Pela tabela da seção 4.1 do [manual da instalação][iom], uma condensadora
sozinha de 10 TR fica assim (ON = ligada):

| Chave | 38EVC10 (inverter) | 38EXC10 (fixa) |
|---|---|---|
| SW1 e SW2 | ON e ON | ON e ON |
| SW3 e SW4 | OFF e OFF | OFF e OFF |
| SW5 | **OFF** | **ON** |
| SW6 | OFF (retorno de óleo) | ON em 380 e 440 V (seleção da tensão) |

Só a SW5 separa as duas, e a SW6 muda de função conforme o tipo. Nos dois aparelhos daqui, a SW6 fica ligada, ao
contrário da tabela. O primeiro estava com a SW1, a SW2 e a SW5 ligadas, e a SW6 desligada. Em 14/12/2026, as chaves
dele foram copiadas do segundo (SW1, SW2 e SW6 ligadas), e o controlador passou a mostrar `V10`. Com a troca, o byte 5
dele passou de `30` para `20`, e o byte 13 de `13` para `23`, os mesmos valores do segundo. Então os dois levam a
configuração. Como a SW5 e a SW6 mudaram juntas, não dá para saber qual chave aparece em qual byte. O bit `10` do byte
5 está **confirmado** como o tipo: ligado na fixa e desligado na inverter. Os monitores o mostram como "Tipo (Capa
Type)".

Os `+00+00` são as escravas 2 e 3, que não existem aqui: cada aparelho tem uma condensadora só, como as chaves SW1
e SW2 em ON indicam. A capacidade (o `10`) é a mesma nos dois aparelhos, então não dá para achar o byte dela
comparando os dois. Os candidatos são os bytes que nunca mudam: o nibble baixo do byte 13 (`3` nos dois, e o nibble
alto, `1` no fixo e `2` no inverter, também pode ser o tipo) e os bytes 16 (`06`), 24 (`0C`) e 25 (`01`).

### Demanda e frequência

Em 15/12/2026, duas gravações dos dois aparelhos em frio, uma de 46 minutos (8.518 leituras) e outra de 13 minutos
(2.310 leituras), mostraram como a placa comanda o inverter:

- Só com o inverter, a demanda (byte 22) × 1,4 dá a frequência pedida (byte 23), com mínimo de 30 e máximo de 80 Hz.
  Com o inverter funcionando e fora da rotina do bit `80`, a conta fecha com diferença de até 1 Hz. A placa deve
  calcular com uma parte decimal da demanda que não aparece no quadro.
- Com demanda 57, o inverter chega ao teto de 80 Hz. O primeiro aparelho chegou lá com o ambiente 0,3 °C acima da
  temperatura desejada.
- Acima disso, entra o compressor 2, que vale cerca de 57 da demanda, o mesmo que o inverter a 80 Hz. O inverter desce
  e cuida do resto: (demanda − 57) × 1,4. **Confirmado** no primeiro aparelho, com a demanda subindo de 83 para 91 e a
  frequência pedida de 36 para 47 Hz (1.157 leituras, diferença de até 1 Hz). O quadro de exemplo acima também fecha:
  (90 − 57) × 1,4 = 46.

A demanda é uma **porcentagem**, de 0 a 100%. Em uma terceira gravação no mesmo dia, a do primeiro aparelho, que subia 1
ponto a cada 1 ou 2 minutos, parou em 100 e ficou ali por mais de 6 minutos (575 leituras), com o ambiente ainda 0,3 °C
acima da temperatura desejada. Em 100%, o compressor 2 funciona com o inverter a 60 Hz: (100 − 57) × 1,4 = 60. Com os
dois compressores, então, o inverter não chega aos 80 Hz.

Às 10:44:30, a demanda caiu de 100 para 90% de uma vez, ficou assim por 39 segundos e voltou para 100%, sem mudança no
ambiente nem na temperatura desejada. A causa não é conhecida.

Falta gravar o momento em que o compressor 2 entra e sai por demanda. Ele entrou entre as duas gravações: a demanda foi
até 61 na primeira, sem ele, e já estava em 83 no começo da segunda, com ele.

### Bits do byte 17

| Bit | O que é | Situação |
|---|---|---|
| `08` | Ventilador da evaporadora | Confirmado |
| `02` | Compressor 2 (fixo), o segundo estágio | Confirmado: liga e desliga junto com a corrente 2 |
| `04` | Ventilador externo | Confirmado: liga junto com a rotação do byte 21 |
| `01` | Compressor 1 nas condensadoras fixas | Hipótese: só apareceu no primeiro aparelho, configurado como fixo |
| `80` | Retorno de óleo | Hipótese forte: apareceu três vezes, só no segundo aparelho, com 50 minutos de intervalo |

O bit `80` marca uma rotina que não depende da demanda. Em 15/12/2026, ela apareceu três vezes no segundo aparelho,
com a demanda entre 26 e 39%:

| Início | Fim | Observação |
|---|---|---|
| 9:11:26 | 9:16:58 | 10 minutos depois da partida do inverter |
| Não gravado | 10:12:50 | |
| 11:02:51 | Não gravado | 50 minutos depois do fim da anterior |

A placa desce o inverter para 30 Hz, acelera o ventilador externo, liga o compressor 2 e sobe o inverter para 40 Hz.
Na primeira vez, o compressor 2 ficou ligado por 5 minutos, e depois tudo voltou ao normal. Entre o fim da primeira e
o fim da segunda passaram 56 minutos, o que também combina com 50 minutos de intervalo mais a duração da rotina.

Deve ser a função de retorno de óleo da chave SW6, ligada nos dois aparelhos. O primeiro não fez essa rotina em
nenhuma das gravações. Talvez a placa só a faça quando o inverter passa muito tempo em frequência baixa, mas isso
ainda não foi confirmado.

### Décimo da sucção

O byte 26 é o dígito dos décimos da temperatura de sucção, e o byte 9 traz os graus inteiros. O byte 9 tem uma folga
para não ficar oscilando: ele sobe quando o décimo passa de 0 para 1 e desce quando passa de 6 para 5. Por isso, não
dá para só juntar os dois: com o byte 9 em 21 °C e o décimo em 8, a sucção pode ser 20,8 ou 21,8 °C. Com o décimo de 1
a 5, a leitura é exata.

Por isso, os monitores e a placa mostram a sucção só em graus inteiros, como o controlador. O décimo continua no
quadro bruto que os monitores gravam no CSV.

Os outros bytes não mudaram em nenhuma captura. Ainda faltam os bytes 16, 24 e 25, sempre em `06`, `0C` e `01`, e os
bytes 27 e 28, sempre em `00`. O [`tools/monitor_ecosplit.py`](../../tools/monitor_ecosplit.py) mostra esses valores
ao vivo.

## O que o controlador mostra

O botão VERIFICAR do controlador mostra 3 páginas por condensadora. Todos esses dados chegam a ele pelo barramento,
então todos devem estar no quadro de 31 bytes:

| Página | Na tela | Byte |
|---|---|---|
| 1 | Ambient Temp (externa) | 7 |
| 1 | Condenser Temp | 8 |
| 1 | Suction Temp | 9 |
| 1 | Sys Error | 6 |
| 2 | Discharge1 Temp e Discharge2 Temp | 10 e 11 |
| 2 | Current1 e Current2 | 14 e 15 |
| 3 | Comp Freq | 18 |
| 3 | Comp Current | 19 |
| 3 | Heatsink Temp | 12 |
| 3 | Dcbus Volt | 20 |

A 3ª página só aparece nas condensadoras inverter. O botão ALARME mostra os últimos 24 erros, com a data, a hora e a
condensadora. O histórico fica guardado no controlador.

O controlador também aceita um sensor de temperatura remoto, o RT8, que vem com ele. Esse sensor é ligado na entrada
AI8 da placa da condensadora líder, e com ele o controlador deixa de usar o próprio sensor. Nesta instalação, a
temperatura dos bytes 6 e 7 do quadro do controlador é a do sensor dele.

## Códigos de erro

Tabela do [manual da instalação][iom], seção 5.12, para as condensadoras 38EXC e 38EV. Os aparelhos daqui são de
380 V. Quando o erro é de uma condensadora só, o manual põe o endereço dela entre colchetes, como `[01]`. O código do
erro atual vem no byte 6 do quadro da condensadora, em binário: `18` = 24 = E-24, e `00` quando não há erro. Ele foi
confirmado com o E-24 do primeiro aparelho, em 08/12/2026. O histórico do botão ALARME fica só no controlador e não
passa pelo barramento.

| Código | Erro |
|---|---|
| E-01 | Sequência de fase errada. Só detectado com o aparelho ligado |
| E-02 | Falta de fase |
| E-03 | Falha no sensor da temperatura externa |
| E-04 | Falha no sensor do meio do condensador |
| E-05 | Falha no sensor de sucção |
| E-06 | Falha no sensor de descarga do compressor 1 |
| E-07 | Falha no sensor de descarga do compressor 2 |
| E-08 | Pressão de sucção baixa. Volta sozinho quando o pressostato libera |
| E-09 | Pressão de descarga alta. Volta sozinho quando o pressostato libera |
| E-10 | Pressão de sucção baixa mais de 3 vezes em 1 hora. Não volta sozinho |
| E-11 | Pressão de descarga alta mais de 3 vezes em 1 hora. Não volta sozinho |
| E-12 | Falha de comunicação. Na unidade líder, com o controlador, e nenhuma unidade funciona. Nas escravas, veja E-27 e E-28 |
| E-13 | Temperatura de descarga alta no compressor 1 |
| E-14 | Temperatura de descarga alta no compressor 2 |
| E-15 | Chaves DIP configuradas errado |
| E-16 | Parada de emergência, pela entrada DI4. Ela sai de fábrica com um jumper |
| E-17 | Temperatura alta no condensador |
| E-18 | Falta de conexão entre o compressor inverter e a placa dele |
| E-19 | Erro de conexão do controle. Nesta instalação, é o erro de quando a líder fica sem resposta válida do controlador. Veja [sem o controlador](#sem-o-controlador) |
| E-20 | Corrente alta no compressor fixo 1. Não volta sozinho |
| E-21 | Corrente alta no compressor fixo 2. Não volta sozinho |
| E-22 | Erro no sensor remoto. O controlador volta a usar o próprio sensor |
| E-23 | Erro de comunicação com a placa do ventilador |
| E-24 | Temperatura de sucção alta. Não volta sozinho |
| E-25 | Temperatura de sucção baixa. Volta sozinho depois de 5 minutos, e o ventilador da evaporadora continua funcionando |
| E-27 | Erro de comunicação entre a líder e a escrava 2. Aparece só no display da condensadora |
| E-28 | Erro de comunicação entre a líder e a escrava 3. Aparece só no display da condensadora |
| E-38 | Corrente alta na placa do compressor. Só nos modelos de 220 V |
| E-40 | Erro na placa do compressor inverter (corrente) |
| E-41 | Erro na placa do compressor inverter (comunicação entre processadores) |
| E-42 | Erro no sensor do dissipador da placa do compressor inverter |
| E-43 | Falta de fase na entrada da placa do compressor inverter |
| E-44 | Temperatura alta no módulo inverter da placa do compressor |
| E-45 | Erro no módulo inverter |
| E-46 | Erro na placa do compressor inverter |
| E-47 | Corrente alta no compressor inverter |
| E-48 | Tensão do barramento DC fora da faixa de 350 a 650 V |
| E-49 | Temperatura alta no dissipador da placa do compressor inverter |
| E-50 | Corrente alta no ventilador |
| E-51 | Corrente alta no módulo da placa do ventilador |
| E-52 | Motor do ventilador travado |
| E-53 | Falta de fase no motor do ventilador |
| E-54 | Velocidade baixa no motor do ventilador |
| E-55 | Sobrecarga na partida do ventilador |
| E-56 | Erro no sensor hall do ventilador |
| E-57 | Erro na placa do ventilador |
| E-58 | Erro na tensão do barramento DC da placa do ventilador |
| E-59 | Temperatura alta no módulo da placa do ventilador |
| E-60 | Erro de processador. Desligue a energia e ligue de novo |

De E-41 a E-49, o mesmo código quer dizer outra coisa nos modelos de 220 V. A tabela acima traz o significado para
380 e 440 V.

## Fontes

- [Manual do controlador ECOCKFR6A][ecock], revisão B de 01/2015
- [Manual de instalação, operação e manutenção do Ecosplit Inverter 40MX][iom], revisão C de 08/2021

[ecock]: https://carrierdobrasil.com.br/wp-content/uploads/2020/03/57bad-MI_Contr-Remoto-ECOCKFR6A-B-01-15-256.01.093-_view.pdf
[iom]: https://carrierdobrasil.com.br/wp-content/uploads/2020/03/256.01.112_IOM-Ecosplit-Inverter-40MX_STD-C-08-21-view.pdf
