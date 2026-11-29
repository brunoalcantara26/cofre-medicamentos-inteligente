# Cofre de Medicamentos Inteligente

Projeto final de Sistemas Embarcados e Prototipação (POLI/UPE, Prof. Emmanuel Andrade).
Grupo: Cauê, Bruno Alcântara e Matheus Lebre.

O cofre guarda os remédios de uma pessoa idosa, avisa a hora da dose com LED e buzzer e alerta quando a temperatura sai da faixa, entra luz demais ou a tampa fica aberta por muito tempo. Funciona sem Wi-Fi; com Wi-Fi, envia dados ao Node-RED, que grava em SQLite e repassa ao ThingsBoard.

## Hardware

| Componente | Função | GPIO |
|---|---|---|
| Chave da tampa | Entrada digital com interrupção (pull-up) | 27 |
| Botão "Tomei" | Entrada digital com interrupção (pull-up) | 26 |
| LED vermelho | Dose pendente (saída digital) | 4 |
| LED verde | Sem alertas (saída digital) | 25 |
| LDR + resistor 1 kΩ | Luz (ADC1) | 34 |
| NTC 10 kΩ + resistor 10 kΩ | Temperatura (ADC1) | 35 |
| LED RGB, canal azul | Alerta ambiental (PWM) | 19 |
| Buzzer | Aviso sonoro (PWM, tom de 2 kHz) | 18 |

Divisor do LDR: 3V3, resistor 1 kΩ, ponto do ADC, LDR, GND.
Divisor do NTC: 3V3, resistor 10 kΩ, ponto do ADC, NTC, GND.

## Comportamento

- **Dose:** no horário, o LED vermelho acende e, depois de 10 s, o buzzer toca, até apertar "Tomei". O LED verde fica aceso o tempo todo e só apaga quando o vermelho ou o azul ligam.
- **Alerta ambiental:** temperatura fora de 15 a 40 °C, luz acima de 80 % ou tampa aberta por mais de 30 s faz o LED azul "respirar"; se persistir por 10 s, o buzzer toca.
- **Sem `delay()`** no laço principal: tudo roda por `millis()`.

## Como rodar

1. Arduino IDE com o pacote **ESP32 (Arduino-ESP32 3.x)** e a biblioteca **PubSubClient**.
2. Placa **ESP32 Dev Module** e Partition Scheme **Huge APP (3MB No OTA/1MB SPIFFS)**.
3. Em `cofre_medicamentos/`, copie `secrets.example.h` para `secrets.h` e preencha a rede (2,4 GHz) e o `MQTT_HOST` (IP do computador com o Node-RED). O `secrets.h` não vai para o repositório.
4. Grave `cofre_medicamentos.ino` e abra o Serial Monitor em 115200.

### Opções no topo do `.ino`

| Constante | Efeito |
|---|---|
| `USE_REDE` | 1 = Wi-Fi, MQTT e NTP; 0 = teste offline, com comandos pelo Serial Monitor |
| `USE_BLE` | 1 = Bluetooth BLE ativo |
| `DOSE_DEMO_INTERVALO_MIN` | Nova dose a cada N minutos (modo demonstração); 0 desliga |
| `TEMP_MAX_C`, `LUZ_MAX_PCT` | Limites dos alertas |

## Bluetooth (BLE, Nordic UART)

Dispositivo **Cofre-Medicamentos**, pelo app *Serial Bluetooth Terminal* (modo BLE). Qualquer comando inválido responde `ERRO`.

| Comando | Efeito |
|---|---|
| `HORARIO hh:mm` | Define a hora da dose diária |
| `RELOGIO hh:mm` | Ajusta o relógio manualmente |
| `SILENCIAR` | Silencia o buzzer do alerta por 10 min |
| `STATUS` | Estado, temperatura, luz, tampa, horário, Wi-Fi e MQTT |
| `ULTIMA_DOSE` | Hora e atraso da última dose |

Os mesmos comandos funcionam pelo Serial Monitor (Newline) e por MQTT (`cofre/comando`).

## Node-RED, banco e ThingsBoard

ESP32, broker Aedes no Node-RED (porta 1884), SQLite e ThingsBoard Cloud.

1. Importe `nodered/nodered-flow.json` no Node-RED.
2. No nó de configuração do ThingsBoard, aba Security, preencha o **Access Token** do device (não versionado). Ajuste o caminho do `cofre.db` no nó do SQLite.
3. Crie as tabelas com `nodered/schema.sql` (`leituras` e `eventos`).
4. As consultas de acompanhamento estão em `nodered/consultas.sql`.

Tópicos MQTT: `cofre/telemetria`, `cofre/evento` e `cofre/comando`. O RPC `silenciar_alerta` do ThingsBoard chega ao ESP32 como o comando `SILENCIAR`.

## Testes

Em `testes/`: `teste_sensores.ino` (mostra o ADC do LDR e do NTC) e `teste_perifericos.ino` (aciona LEDs e buzzer e lê chave e botão).

## Segurança

Nenhuma senha ou token está no repositório. O `.gitignore` bloqueia `secrets.h` e arquivos `.db`.
