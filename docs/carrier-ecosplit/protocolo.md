# Protocolo do barramento do Carrier Ecosplit

Mapa parcial, montado a partir de capturas feitas com o
[`tools/captura_rs485.py`](../../tools/captura_rs485.py). O guia do projeto está no
[README](README.md), e o jeito de capturar está em [captura.md](captura.md).

![O controlador e a placa da condensadora líder conversam pelo cabo em ciclos de 656 ms, e o ESP32 só escuta](barramento.svg)

RS-485 a **9600 baud, 8N1**. Os 8.690 quadros capturados seguem o formato abaixo, sem nenhum erro de verificação.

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

| Byte | Conteúdo | Situação |
|---|---|---|
| 5 | Bit 7 (`80`): ligado. Bits 0 a 6: temperatura desejada em °C. `19` = desligado, 25 °C. `99` = ligado, 25 °C. `94` = ligado, 20 °C. `14` = desligado, 20 °C | Confirmado com 25, 23 e 20 °C, ligado e desligado |
| 6 e 7 | Temperatura ambiente medida no controlador, em décimos de °C, byte mais alto primeiro. `01 01` = 25,7 °C | Confirmado: `01 02` = 25,8 °C, como na tela. A tela atualiza mais devagar que o barramento |
| 8 e 9 | `00 00`, ligado ou desligado. Talvez a ventilação | A descobrir |
| 10 | Modo: `01` frio, `02` aquecer, `03` ventilar. Segue a ordem do botão de modo | Confirmado |

## Quadro da condensadora líder (`01` → `FE`, 31 bytes)

Os dois aparelhos usam o mesmo quadro. O byte 5 é `30` no primeiro e `20` no segundo, talvez o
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
| 13 | `13` (19) no primeiro aparelho e `23` (35) no segundo, fixo, ligado ou desligado | Não é a externa nem a frequência. Provavelmente configuração. O primeiro está configurado como fixo, e o segundo como inverter |
| 14 | `00` | **Confirmado:** corrente 1, em passos de 0,25 A. Sempre `00` nos dois aparelhos. Nas condensadoras inverter, o compressor 1 é o inverter, e a corrente dele vem no byte 19. Este byte deve ser usado só nas condensadoras de velocidade fixa (38EXC), em que os dois compressores são fixos |
| 15 | `00` desligado. Pulou para `42` na partida e ficou entre `17` e `1C` | **Confirmado:** corrente do compressor 2, em passos de 0,25 A. Conferido com 7,0 A (`1C`) e 6,7 A (`1B`). O `42` = 16,5 A é o pico da partida, típico do compressor fixo |
| 17 | `00` desligado, `08` ao ligar, `0C` 70 s depois de passar para frio, `0D` e `0F` antes da partida do compressor | Bits de estado. `08` = ventilador da evaporadora. Os outros ainda não se sabe quais são |
| 18 | `00` desligado. No segundo aparelho, subiu de `1F` para `24` com o inverter funcionando. No primeiro, ficou em `00` o tempo todo | **Confirmado no segundo aparelho:** frequência do compressor inverter, em Hz. A tela mostrava cerca de 35 Hz |
| 19 | `02` desligado. No segundo aparelho, entre `14` e `16` com o inverter funcionando. No primeiro, ficou em `02` o tempo todo | **Confirmado no segundo aparelho:** corrente do compressor inverter, em passos de 0,25 A. `16` = 5,5 A, como na tela |
| 20 | No segundo aparelho: `8F` desligado, `84` com o compressor funcionando. No primeiro: `BA` a `C0` o tempo todo, ligado ou desligado | **Confirmado no segundo aparelho:** tensão do barramento DC do inverter, em passos de 4 V. `8F` = 143 × 4 = 572 V e `84` = 132 × 4 = 528 V, contra 572 V e 524 V na tela. No primeiro aparelho, o mesmo cálculo dá ~756 V, mas o multímetro mede ~560 V no banco de capacitores dele. Lá o byte não é a tensão real |
| 21 | Subiu de `00` até `9E` em 35 s, depois do bit `04` do byte 17, e ficou entre `96` e `9B`. O mesmo nos dois aparelhos | Não é o inverter. Talvez a velocidade do ventilador da condensadora |
| 22 | `00`, depois `14` 20 s depois de passar para frio, depois `5A`. O mesmo nos dois aparelhos | Desconhecido |
| 23 | `00` desligado e `2E` (46) com o inverter funcionando, no segundo aparelho. `00` o tempo todo no primeiro | Algum dado do inverter |
| 26 | Muda sozinho de 1 em 1, às vezes subindo e às vezes descendo, de `00` a `09`. Continua mudando com o E-24 ativo, então não tem a ver com o erro | Desconhecido |

Exemplo do segundo aparelho com os dois compressores funcionando, o inverter a 36 Hz e 5,5 A:
`9A 56 01 FE 1F 20 00 4D 52 4B 5A 57 52 23 00 1C 06 0E 24 16 84 99 5A 2E 0C 01 03 00 00 65 C2`.

No primeiro aparelho, os dados do inverter não mudaram durante as capturas, nem com o compressor funcionando: a
frequência (byte 18) ficou em 0, a corrente (byte 19) em 0,5 A, que é o valor do segundo aparelho desligado, e o
barramento DC (byte 20) em ~756 V. Só o compressor fixo funcionou. A causa é a placa estar configurada como fixa,
veja o [tipo da condensadora](#tipo-da-condensadora).

Os ~756 V não são a tensão real. Medido com multímetro, o banco de capacitores do compressor inverter do primeiro
aparelho está em cerca de 560 V, o mesmo do segundo. Isso também bate com a conta: os 380 V da rede, retificados, dão
cerca de 537 V. O barramento DC do primeiro aparelho está normal, dentro da faixa de 350 a 650 V do
[manual da instalação][iom].

Sobram duas explicações para o byte 20:

- **A placa do inverter mede errado**, cerca de 1,35 vez acima (756 ÷ 560). Com a condensadora configurada como
  inverter, essa leitura passaria da faixa e daria o erro E-48, e o compressor inverter não partiria. Isso explicaria
  alguém ter passado a condensadora para fixa.
- **O byte não é uma medição** quando a placa está configurada como fixa. A tensão é medida pela placa do inverter,
  e a placa principal talvez nem converse com ela. Aí os bytes 18 a 20 seriam restos ou outro dado.

Para separar os dois casos, grave os dois aparelhos ao mesmo tempo com o monitor duplo. Se o byte 20 do primeiro
subir e descer junto com o do segundo, na mesma proporção, a placa do inverter está medindo a rede com erro. Se não
acompanhar, o byte não é uma medição.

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

Só a SW5 separa as duas, e a SW6 muda de função conforme o tipo. O byte 5 é `30` no primeiro aparelho e `20` no
segundo, uma diferença de um bit só (`10`), então ele deve levar as chaves DIP ou o tipo. O byte 13 difere em dois
bits (`13` e `23`). Os monitores mostram esse bit como "Tipo, F ou V", nas hipóteses.

Os `+00+00` são as escravas 2 e 3, que não existem aqui: cada aparelho tem uma condensadora só, como as chaves SW1
e SW2 em ON indicam. A capacidade (o `10`) é a mesma nos dois aparelhos, então não dá para achar o byte dela
comparando os dois. Os candidatos são os bytes que nunca mudam: o nibble baixo do byte 13 (`3` nos dois, e o nibble
alto, `1` no fixo e `2` no inverter, também pode ser o tipo) e os bytes 16 (`06`), 24 (`0C`) e 25 (`01`).

Os outros bytes não mudaram em nenhuma captura. Ainda falta a ventilação. O
[`tools/monitor_ecosplit.py`](../../tools/monitor_ecosplit.py) mostra esses valores ao vivo.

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
| E-19 | Erro de conexão do controle |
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
