# Ar-condicionado central Carrier Ecosplit pelo barramento do controlador

Lê e controla dois aparelhos centrais Carrier Ecosplit pelo Home Assistant, com um só ESP32 ligado nos cabos dos
dois controladores da parede. Cada aparelho aparece no Home Assistant com um termostato, o modo, a temperatura desejada,
as temperaturas da unidade externa, as correntes dos compressores e os dados do inverter. Um sensor ligado ao ESP32
mede a temperatura e a humidade do cômodo.

> **Em teste.** Desde 28/12/2026, a placa responde no lugar dos dois controladores da parede, que saíram dos cabos, e
> os dois aparelhos funcionam por ela. Falta acompanhar alguns dias, veja as [pendências](#pendências).

Outros documentos deste projeto:

- [protocolo.md](protocolo.md): o mapa dos quadros do barramento
- [captura.md](captura.md): como o protocolo foi descoberto e como capturar o barramento pelo PC
- [mqtt.md](mqtt.md): como mandar as leituras para o Home Assistant pelo PC, por MQTT, sem o ESP32

## Peças

- ESP32 DevKit
- Dois módulos RS-485 de **direção automática** que aceitem 3,3 V, um para cada aparelho. Do lado do ESP32, eles têm
  os pinos GND, VCC, TXD e RXD, e do lado do barramento, GND, D−/B e D+/A. Prefira os **isolados**: sem isolação, o
  ESP32 une o GND dos dois aparelhos
- Dois resistores de 10 kΩ (qualquer valor de 1 kΩ a 10 kΩ serve), um para cada módulo
- Fonte USB de 5 V para o ESP32
- Sensor de temperatura e humidade SHT31 em plaquinha (veja as
  [alternativas](../ar-condicionado/README.md#sensor-de-temperatura-e-humidade))

Não alimente os módulos com 5 V. A saída de dados deles fica na tensão do VCC, e o GPIO do ESP32 não aguenta 5 V. Pelo
mesmo motivo, evite o **MAX485 alimentado em 5 V**, o módulo azul mais comum.

Os módulos de direção automática ligam o transmissor sozinhos quando o pino de entrada deles vai para nível baixo.
Por isso, a ligação abaixo mantém esse pino sempre em 3,3 V, e o módulo só recebe.

## Ligações

![Esquema de ligação do ESP32 com o módulo RS-485, o cabo do controlador, o sensor SHT31 e a fonte de 5 V](ligacoes.svg)

```
Módulo RS-485 1 (evaporadora 1)
  GND ── GND
  VCC ── 3V3
  TXD ── GPIO4 (D4)
  RXD ── resistor de 10 kΩ ── 3V3
  GND (lado do barramento) ── GND do cabo do controlador 1
  D−/B ── G/B do cabo do controlador 1
  D+/A ── Y/A do cabo do controlador 1

Módulo RS-485 2 (evaporadora 2)
  igual ao 1, com o TXD no GPIO25 (D25) e o barramento no cabo do controlador 2

Cabos dos controladores
  12V ── sem ligação

Sensor SHT31
  VCC ── 3V3
  GND ── GND
  SDA ── GPIO21
  SCL ── GPIO22

Fonte de 5 V
  cabo USB na placa (ou + no VIN e − no GND)
```

- **TXD e RXD:** cada fabricante usa um sentido para esses nomes. A ligação acima segue o mais comum, com o TXD como
  a saída do módulo. Se a "Comunicação" do aparelho ficar desligada com tudo conferido, troque o TXD e o RXD de lugar.
  Nenhum dos dois jeitos faz o módulo transmitir: o pino do ESP32 tem pull-up, e o resistor segura o outro em 3,3 V.
- Ligue o resistor e o pino de dados antes de ligar o módulo no barramento. Sem eles, o pino de entrada fica solto, e
  o módulo pode transmitir por engano.
- O módulo entra **em paralelo** com o controlador, sem desligar nenhum fio dele.
- Mexa só no cabo do controlador. A alimentação do aparelho é de 380 V.
- O fio de 12V do cabo do controlador fica sem ligação. Isole a ponta dele enquanto mexe: se ele encostar em A ou B,
  o módulo pode queimar.
- O GND precisa ser comum entre a fonte do ESP32, o módulo e o cabo do controlador. Sem ele, a referência fica solta
  e a leitura falha. Nos módulos isolados, o GND do lado do barramento vai no cabo do controlador, e o do lado do
  ESP32, no ESP32. Não ligue um no outro. Para saber se o módulo é isolado, meça a continuidade entre os dois GND dele
  com o módulo solto: se apitar, ele não é isolado, e o ESP32 une o GND dos dois aparelhos.
- Muitos módulos têm um resistor de terminação de 120 Ω entre A e B (marcado "121"). O barramento já tem a sua
  terminação, e mais uma pode enfraquecer o sinal entre o controlador e a condensadora. Com o módulo ligado, meça a
  tensão entre A e B com o aparelho funcionando. Se ela cair abaixo de cerca de 1 V, retire o resistor.
- Para usar outros pinos, troque a variável `rx_pin` de cada aparelho em
  [`esp32-evaporadoras.yaml`](../../esp32-evaporadoras.yaml). Evite o GPIO0, o GPIO2, o GPIO5, o GPIO12 e o GPIO15,
  que decidem o modo de inicialização.

### Como a placa usa o barramento

![O controlador e a placa da condensadora líder conversam pelo cabo em ciclos de 656 ms, e o ESP32 só escuta](barramento.svg)

O controlador da parede e a placa de controle da condensadora conversam pelo cabo em RS-485, a 9600 baud. A cada 656
ms, a placa da condensadora consulta o controlador, que responde com o modo e a temperatura desejada, e depois manda
para todos as leituras do aparelho. O ESP32 escuta essa conversa e publica os valores. Com o
[controle](#controle-pelo-esp32) ligado e o controlador fora do cabo, ele também responde às consultas no lugar do
controlador. O mapa completo está em [protocolo.md](protocolo.md).

O pino de entrada de cada módulo fica em 3,3 V pelo resistor de 10 kΩ, o que deixa o transmissor dele desligado. Só
o firmware, pelo pino de TX, faz o módulo transmitir.

### Ligação para controlar

Para [controlar](#controle-pelo-esp32), a placa também precisa enviar. Esta é a ligação em uso desde 28/12/2026:

![Esquema de ligação para receber e enviar, com o RXD de cada módulo também ligado a um GPIO de TX e os controladores retirados dos cabos](ligacoes-controle.svg)

```
Módulo RS-485 1: RXD ── GPIO17 (TX2), além do resistor de 10 kΩ para o 3V3
Módulo RS-485 2: RXD ── GPIO26 (D26), além do resistor de 10 kΩ para o 3V3
Controladores da parede: saem dos cabos
```

- O resto da ligação não muda. Se o TXD e o RXD tiverem sido trocados no teste, o fio novo vai no pino que hoje está
  no resistor.
- O resistor continua. Enquanto o ESP32 reinicia ou recebe firmware novo, o GPIO fica solto, e o resistor segura a
  linha em 3,3 V para o módulo não transmitir.
- O GPIO17 e o GPIO26 não decidem o modo de inicialização e não mandam pulsos durante a partida, ao contrário do
  GPIO5, do GPIO14 e do GPIO15.
- O firmware só transmite com a chave "Controle pelo ESP32" ligada e depois de o controlador parar de responder.
  Mesmo assim, não grave nesta placa outro firmware que use o GPIO17 ou o GPIO26 com o controlador no cabo: os dois
  falariam ao mesmo tempo.
- O controlador pode ter a terminação daquela ponta do cabo. Com tudo desligado, meça a resistência entre Y/A e G/B no
  cabo, com e sem o controlador. Se ela subir sem ele, deixe o resistor de 120 Ω do módulo no lugar.

## Sensor de temperatura e humidade

A placa `esp32-evaporadoras.yaml` inclui o pacote do SHT31, em
[`packages/sht31.yaml`](../../packages/sht31.yaml), o mesmo do ar-condicionado por IR. Para usar outro sensor, siga
as [alternativas](../ar-condicionado/README.md#sensor-de-temperatura-e-humidade) do guia do ar-condicionado.

O controlador da parede também mede a temperatura, e ela aparece como "Temperatura no controlador". O SHT31 mede
onde o ESP32 estiver, então dá para comparar os dois pontos do cômodo. Com o [controle](#controle-pelo-esp32) ligado,
o SHT31 é a reserva da temperatura que vai para a líder. Mantenha o sensor longe do calor da placa e
fora do vento da saída de ar.

## Primeira gravação

Prepare o ambiente e o `secrets.yaml` como descrito no [README](../../README.md#preparar-o-ambiente). Depois, na
raiz do repositório, grave a placa:

```sh
.venv/bin/esphome run esp32-evaporadoras.yaml
```

Com a placa no USB, escolha a porta serial. As próximas gravações podem ser feitas pelo Wi-Fi.

A leitura dos dois aparelhos já vem ativa no [`esp32-evaporadoras.yaml`](../../esp32-evaporadoras.yaml), em
`evap_1` e `evap_2`. Sem os módulos ligados, a "Comunicação" de cada aparelho fica desligada. Para ligar um módulo de
cada vez, comente o outro aparelho e grave de novo. Na primeira gravação, a chave "Controle pelo ESP32" de cada
aparelho vem desligada, e a placa só escuta.

Para conferir a leitura, olhe o log: `.venv/bin/esphome logs esp32-evaporadoras.yaml`. Em poucos segundos, os valores
devem aparecer sendo publicados.

## Home Assistant

### Adicionar o dispositivo

1. Em **Configurações → Dispositivos e serviços**, a placa deve aparecer como descoberta. Clique em
   **Adicionar**.
2. Se ela não aparecer, vá em **Adicionar integração → ESPHome** e informe `esp32-evaporadoras.local` ou o
   IP do ESP32, com a porta `6053`.
3. Informe o `api_key` do `secrets.yaml` quando for solicitado.

A placa aparece como "ESP32 Evaporadoras", com a temperatura e a humidade do SHT31. Com a leitura ativada, cada aparelho
aparece como um dispositivo próprio, "Evaporadora 1" e "Evaporadora 2".

### Entidades

| Entidade | De onde vem |
|---|---|
| Ligado, Modo, Temperatura desejada, Temperatura no controlador | Pedidos do controlador da parede |
| Temperatura externa, do condensador, de sucção, de descarga 1 e 2 | Sensores da unidade externa |
| Temperatura do dissipador, Frequência do compressor 1 (inverter), Frequência pedida ao compressor 1 (inverter), Corrente do compressor 1 (inverter), Tensão do barramento DC | Inverter. O barramento DC do primeiro aparelho usa uma [escala diferente](protocolo.md#barramento-dc-os-dois-aparelhos-são-diferentes) |
| Demanda de capacidade | Quanto frio ou calor a placa está pedindo, de 0 a 100% da capacidade. Define a frequência do inverter e a entrada do compressor 2. É o que a placa pede, e não o que o aparelho entrega |
| Compressor 2 (fixo) | Liga quando o compressor fixo está funcionando: como segundo estágio, quando a demanda passa do que o inverter alcança, e por alguns minutos no que parece ser o retorno de óleo. O nome segue a numeração da Carrier |
| Corrente 1, Corrente 2 | As mesmas "Current1" e "Current2" do controlador. A corrente 2 é do compressor 2 (fixo). A corrente 1 fica sempre em 0 nas condensadoras inverter: a do compressor 1 vem em "Corrente do compressor 1 (inverter)" |
| Ventilador externo, Rotação do ventilador externo | Ventilador da condensadora, de velocidade variável |
| Ventilador da evaporadora | Bit de estado da placa da condensadora, que comanda o ventilador |
| Erro, Código de erro | Erro atual da condensadora, o mesmo do "Sys Error" do controlador. "Erro" liga quando há algum, e "Código de erro" mostra o código e o nome, como "E-24: Temperatura de sucção alta" |
| Temperatura, Humidade | Sensor SHT31 da placa |
| Comunicação | Fica desligada quando a placa passa 5 segundos sem receber um quadro válido |
| Ar | Termostato do aparelho. Com o controlador da parede no comando, só mostra o que ele pede. Veja o [controle](#controle-pelo-esp32) |
| Controle pelo ESP32, Estado do controle | A chave do controle e o que a placa está fazendo: só escutando, esperando o controlador parar de responder, ou respondendo no lugar dele |
| Temperatura para a líder, Fonte da temperatura para a líder | A temperatura ambiente que a placa manda, ou mandaria, no lugar do controlador, e de onde ela vem |

Sem comunicação, os valores do barramento ficam como indisponíveis, em vez de mostrar números velhos.

Em **Diagnóstico** também ficam os contadores do modo sombra: "Respostas simuladas diferentes", "Consultas não
vistas", "Consultas sem resposta do controlador" e "Maior intervalo do loop". Eles comparam, a cada consulta, a
resposta que a placa montaria com a do controlador, e mostram se ela teria visto a consulta a tempo.

Em **Diagnóstico** ficam ainda os bytes não identificados, como "Evaporadora byte 16", e os bits do byte 17 ainda
não confirmados. Eles ficam no histórico do Home Assistant para ajudar a descobrir o que são. Cada valor é publicado
só quando muda, para não encher o histórico a cada ciclo de 656 ms.

## Controle pelo ESP32

A placa responde às consultas da líder no lugar do controlador da parede, no mesmo formato dele. Para isso, o
controlador sai do cabo: o G/B e o Y/A dele são desligados. O 12 V e o GND podem continuar, e ele fica com erro de
comunicação na tela. Cada aparelho tem a sua chave "Controle pelo ESP32":

- **Desligada:** a placa só escuta.
- **Ligada, com o controlador respondendo:** a placa espera, sem transmitir.
- **Ligada, sem resposta do controlador por 3 consultas seguidas (2 s):** a placa assume, com o último estado que o
  controlador pedia. Se outra resposta do `C1` aparecer no cabo, ela para de responder e volta a esperar.

A chave e o termostato voltam como estavam depois de a placa reiniciar. Enquanto ela reinicia ou recebe firmware novo,
uns 20 s, a líder fica sem resposta. Sem resposta válida por 1 a 2 minutos, a líder dá E-19 e para o aparelho, e o
erro sai sozinho assim que a placa volta a responder. Veja o [teste sem o controlador](protocolo.md#sem-o-controlador).

O termostato "Ar" liga e desliga o aparelho, escolhe frio, aquecer ou ventilar e a temperatura desejada, de 17 a
30 °C. A placa da condensadora continua decidindo quando ligar os compressores e mantém as proteções do aparelho.

A temperatura ambiente que vai para a líder vem de um ajudante do Home Assistant, do tipo "Combinar o estado de vários
sensores": `sensor.temperatura_ambiente_evaporadora_1` e `_2`. Para trocar o sensor, ou usar a média de vários,
edite o ajudante em **Configurações → Dispositivos e serviços → Ajudantes**, sem regravar a placa. Sem valor no
ajudante, ou com a placa desconectada do Home Assistant, ela usa o SHT31 da placa. Sem nenhum dos dois, repete a
última temperatura enviada.

Sem o controlador, perdem-se a tela, o relógio, o temporizador e o histórico de alarmes, que ficam só nele. O código
do erro atual continua no Home Assistant, em "Código de erro".

**Para devolver o comando ao controlador:** desligue a chave "Controle pelo ESP32" primeiro e depois ligue o G/B e o
Y/A do controlador no cabo. Na ordem contrária, os dois respondem juntos até a placa perceber.

Detalhes que custaram o primeiro teste:

- A líder exige bytes com 2 bits de parada (8N2). Em 8N1, ela rejeita todas as respostas e dá E-19. O pacote
  [`packages/ecosplit.yaml`](../../packages/ecosplit.yaml) já configura `stop_bits: 2`.
- O módulo de direção automática não devolve o que a placa transmite: enquanto ele transmite, a saída TXD fica solta, e
  o pull-up segura o pino em 1. Não dá para conferir a resposta pelo eco.

## Solução de problemas

- **"Comunicação" fica desligada:** confira se A e B estão invertidos, se o GND do módulo está ligado ao GND do cabo
  do controlador e se o TXD vai no pino certo, GPIO4 no primeiro aparelho e GPIO25 no segundo. Se tudo estiver certo,
  troque o TXD e o RXD do módulo de lugar. Para conferir o barramento sem o ESP32, use o
  [monitor ao vivo](captura.md#monitor-ao-vivo) pelo PC.
- **O controlador da parede mostra erro de comunicação depois de ligar o módulo:** solte o módulo. Confira se o resistor
  de 10 kΩ liga ao 3V3 o pino que não vai no ESP32 e se o módulo tem o resistor de 120 Ω entre A e B. Os códigos de
  erro do controlador, como o E-19 (conexão do controle) e o E-12 (comunicação), estão no
  [protocolo](protocolo.md#códigos-de-erro).
- **E-19 com a placa no controle:** a líder não está aceitando as respostas. Confira se o "Estado do controle" está
  em "Respondendo no lugar do controlador", se o UART está com `stop_bits: 2` e se o RXD do módulo chega no GPIO17 ou
  no GPIO26. Sem resposta, a líder dá E-19 em 1 a 2 minutos.
- **Os valores do inverter ficam parados:** foi o que aconteceu no primeiro aparelho até 14/12/2026. A placa da
  condensadora estava configurada como fixa, com a chave DIP SW5 ligada, e o controlador mostrava `F10` em vez de
  `V10`. Configurada assim, ela não comanda o inverter. Confira o tipo na 4ª linha da tela principal do controlador
  ("Capa Type") e as chaves DIP. Veja o [tipo da condensadora](protocolo.md#tipo-da-condensadora).
- **O sensor I²C não dá leitura:** veja a [solução](../ar-condicionado/README.md#solução-de-problemas) no guia do
  ar-condicionado.

## Equipamentos

| Peça | Modelo | Observação |
|---|---|---|
| Unidade externa (condensadora) | 38EVC10386S | 10 TR, 380 V |
| Unidade interna (evaporadora) | 40VX10HHG236V1V | Linha Ecosplit, com resistências de aquecimento |
| Controlador com fio | Carrier ECOCKFR6A | Cabo de 4 fios: 12V, GND, Y/A e G/B. Controla frio, ventilação e aquecimento. [Manual][ecock] |

São dois conjuntos iguais, e cada um tem o seu cabo e o seu controlador. Cada aparelho tem dois compressores: um
inverter (1º estágio) e um fixo (2º estágio). O comando do aparelho trabalha em 12 V: o controlador é alimentado pelo
fio de 12V e as contatoras são de 12 V.

Quem comanda o aparelho é a placa de controle da condensadora. O controlador ECOCKFR6A é obrigatório nas
condensadoras 38EVC e se liga nela pelo cabo de 4 fios. A placa é configurada por 6 chaves DIP: SW1 e SW2 dão o tipo
e o endereço (líder ou escrava), SW3 a capacidade, SW4 o número de condensadoras, SW5 o sistema e SW6 o retorno de
óleo nas inverter.

Além da temperatura ambiente, do modo e da temperatura desejada, os controladores mostram a temperatura externa, do
condensador, de sucção e de descarga 1 e 2 e o código de erro da unidade externa. Mesmo com o equipamento igual, cada
controlador mostra leituras extras diferentes. Pelo manual do controlador, a página do inverter só aparece quando a
placa informa que a condensadora é inverter:

| Aparelho | Leituras extras no controlador |
|---|---|
| Primeiro | Corrente 1 e corrente 2. Tipo `F10` na tela principal |
| Segundo | Frequência do compressor, corrente do compressor, temperatura do dissipador e tensão do barramento DC. Tipo `V10` na tela principal |

O barramento dos dois leva os mesmos dados, e a placa mostra todos eles.

O [catálogo do Ecosplit][catalogo] lista a 38EVC10386S como condensadora compatível com as evaporadoras 40VX. O
[manual de instalação, operação e manutenção][iom] traz as chaves DIP, a tabela de códigos de erro e o kit de
automação. O [manual do controlador ECOCKFR6A][ecock] mostra o menu e as telas de leitura.

## Plano

1. **Capturar pelo PC.** Feito. O barramento é RS-485 a 9600 baud. O PC lê em 8N1, mas no fio os bytes têm 2 bits de
   parada (8N2). Veja [captura.md](captura.md).
2. **Mapear o protocolo.** Quase todo feito: modo, temperaturas, correntes, inverter e código de erro estão
   confirmados. Ainda faltam alguns bytes. Veja [protocolo.md](protocolo.md).
3. **Ler pelo Home Assistant.** Feito em 28/12/2026. A placa `esp32-evaporadoras` lê os dois aparelhos.
4. **Controlar.** No RS-485, só um lado pode comandar por vez. A placa da condensadora consulta um endereço `F1` que
   ninguém responde, e responder a ele no formato do controlador [não teve efeito](captura.md#resultado-do-teste).
   Pelo [manual][iom], o barramento é um "protocolo fechado", e a Carrier vende um conversor para Modbus RTU, o
   **kit de automação K35402026**. O `F1` deve ser esse kit. Os caminhos que sobram:
   - **Comprar o kit K35402026.** É o caminho oficial. O ESP32 conversaria com o kit em Modbus RTU, pelo
     `modbus_controller` do ESPHome. Com o kit instalado, dá para capturar o que ele manda como `F1` e depois fazer o
     ESP32 imitar o kit, se valer a pena.
   - **Trocar o controlador pelo ESP32.** Feito em 28/12/2026, nos dois aparelhos. O ESP32 responde como `C1`, no
     formato já mapeado, e o controlador da parede sai do cabo. Perde a tela, o relógio e o histórico de erros. Veja o
     [controle pelo ESP32](#controle-pelo-esp32).
   - **Testar outros formatos no `F1`.** Sem saber o formato do kit, é tentativa às cegas.

   Em qualquer caminho, a placa da condensadora continua decidindo quando ligar os compressores e a resistência e
   mantém as proteções do aparelho, como não ligar a resistência com o ventilador parado.

## Pendências

- Descobrir por que o barramento DC do primeiro aparelho tem uma [escala
  diferente](protocolo.md#barramento-dc-os-dois-aparelhos-são-diferentes): passos de 3 V, contra 4 V no segundo, com
  placas que parecem do mesmo modelo. O primeiro já usa 3 V, que bate com os ~560 V do multímetro. Comparar com o
  "Dcbus Volt" do controlador e com as etiquetas das duas placas. Se aparecer o erro E-48 de vez em quando, a placa
  deve estar medindo a tensão errado
- Conferir a carga de gás do primeiro aparelho com um técnico. O histórico de erros (botão ALARME) tem E-02 (falta de
  fase), E-10 duas vezes (pressão de sucção baixa mais de 3 vezes em 1 hora) e E-22 (sensor remoto), e em 08/12/2026
  ele parou com o E-24 (temperatura de sucção alta, não volta sozinho). Pressão de sucção baixa e sucção quente juntas
  são um sinal típico de falta de gás. Em 15/12/2026, já como inverter, ele funcionou 46 minutos sem erro, com a
  sucção igual à do segundo, então a verificação ficou menos urgente
- Descobrir os bytes que faltam no [mapa](protocolo.md)
- Ver por que a descarga 2 do primeiro aparelho fica quente (63 °C) com o compressor 2 parado. No segundo, ela fica em
  43 °C. Não é calor que sobrou: na partida a frio, só com o inverter, ela subiu junto com a descarga 1. Pode ser a
  posição do sensor ou gás quente voltando pelo compressor 2, se a válvula de retenção dele não vedar. Para saber, meça
  a temperatura do tubo de descarga do compressor 2 com ele parado e o inverter funcionando
- Procurar o preço e o manual do kit K35402026 com a Carrier ou uma revenda
- Acompanhar o controle pelo ESP32 por alguns dias: "Maior intervalo do loop" bem abaixo de 18 ms e nenhuma resposta
  não enviada no log. Se aparecerem respostas puladas, mandar a resposta de uma tarefa separada, sem depender do loop
- Decidir onde fica o SHT31, que é a reserva da temperatura ambiente. Junto da placa, longe do ambiente refrigerado,
  ele lê mais quente que o cômodo, e o aparelho gelaria demais quando o Home Assistant cair
- O manual diz que o controlador ECOCKFR6A é obrigatório. Ver se falta alguma função dele, como o retorno depois de
  uma falta de energia, que a placa substitui guardando o estado

[iom]: https://carrierdobrasil.com.br/wp-content/uploads/2020/03/256.01.112_IOM-Ecosplit-Inverter-40MX_STD-C-08-21-view.pdf
[ecock]: https://carrierdobrasil.com.br/wp-content/uploads/2020/03/57bad-MI_Contr-Remoto-ECOCKFR6A-B-01-15-256.01.093-_view.pdf
[catalogo]: https://cdn.carrierdobrasil.com.br/downloads_docs/1196f-CT-Ecosplit-Inverter-J-11-14--view-.pdf
