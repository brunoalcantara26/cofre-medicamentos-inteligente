/*
 * Cofre de Medicamentos Inteligente - firmware ESP32
 * Sistemas Embarcados e Prototipação - POLI/UPE
 *
 * Requer Arduino-ESP32 3.x (API ledcAttach/ledcWrite por pino).
 *
 * Fluxo:
 *  - Na hora da dose: LED vermelho + buzzer (padrão lento),
 *    até o idoso apertar "Tomei". Nos demais momentos: LED verde aceso.
 *  - Temperatura fora da faixa (15-40 C), luz forte (>80%) ou tampa aberta por muito tempo: LED RGB (canal azul)
 *    "respira" e, se persistir, o buzzer toca (padrão duplo).
 *  - Comandos locais por Bluetooth (BLE, Nordic UART) ou pelo Serial Monitor (simulação).
 *  - Telemetria e RPC por MQTT (ThingsBoard). Sem Wi-Fi o cofre segue local.
 */

#include <WiFi.h>
#include <PubSubClient.h>
#include <Preferences.h>
#include <time.h>
#include <math.h>
#include "secrets.h"

// ============================================================================
// CONFIGURAÇÃO DE AMBIENTE
// ============================================================================
#define SIMULACAO_WOKWI 0   // 1 = Wokwi | 0 = placa real
#define USE_REDE        1   // 1 = Wi-Fi + MQTT + NTP | 0 = TESTE OFFLINE (comandos pelo Serial Monitor)
#define USE_BLE         1   // 1 = Bluetooth BLE ativo (exige partição "Huge APP" na IDE)
                            // (e troque a partição para "Huge APP" na IDE).
#define MQTT_VIA_NODERED 1  // 1 = publica no Aedes do Node-RED (MQTT_HOST = IP do PC, porta 1884)
                            // 1 = publica no Aedes do Node-RED (placa real, MQTT_HOST = IP do PC, porta 1884)

#if USE_BLE
  #include <BLEDevice.h>
  #include <BLEServer.h>
  #include <BLEUtils.h>
  #include <BLE2902.h>
#endif

// ============================================================================
// PINOS (ADC1 nos analógicos; nenhum strapping pin)
// ============================================================================
const uint8_t PIN_TAMPA        = 27;  // entrada digital + interrupção (chave: LOW = tampa fechada)
const uint8_t PIN_TOMEI        = 26;  // entrada digital + interrupção (botão "Tomei")
const uint8_t PIN_LED_VERMELHO = 4;   // saída digital: dose pendente
const uint8_t PIN_LED_VERDE    = 25;  // saída digital: estado normal
const uint8_t PIN_LDR          = 34;  // entrada analógica ADC1: luz dentro da caixa
const uint8_t PIN_NTC          = 35;  // entrada analógica ADC1: temperatura interna
const uint8_t PIN_BUZZER       = 18;  // saída PWM: buzzer (tom 2 kHz)
const uint8_t PIN_LED_AZUL     = 19;  // saída PWM: canal azul do LED RGB (alerta ambiente)

// ============================================================================
// CONSTANTES
// ============================================================================
// Sensores
const float    ADC_MAX             = 4095.0f;  // ADC de 12 bits
const float    NTC_BETA            = 3950.0f;  // coeficiente Beta do NTC 10k
const float    TEMP_OFFSET_C       = 0.0f;     // ajuste fino da temperatura (compare com um termômetro)
const bool     LDR_INVERTIDO       = true;     // LDR no lado GND do divisor (resistor 1k no 3V3): mais luz = ADC menor
                                               // false: LDR "solto" entre 3V3 e o nó do ADC.
const uint8_t  N_AMOSTRAS          = 16;       // janela da média móvel
const uint32_t INTERVALO_AMOSTRA_MS = 100;

// Limites de alerta ambiente
const float    TEMP_MIN_C          = 15.0f;
const float    TEMP_MAX_C          = 40.0f;
const float    LUZ_MAX_PCT         = 80.0f;    // luz acima disso = alerta (caixa aberta / luz forte)
const float    HISTERESE_LUZ_PCT   = 5.0f;
const float    HISTERESE_C         = 0.5f;
const uint32_t TAMPA_MAX_ABERTA_MS = 30UL * 1000UL;       // tampa aberta por mais que isso = alerta
const uint32_t ALERTA_BUZZER_APOS_MS = 10UL * 1000UL;     // buzzer só se o alerta persistir
const uint32_t SILENCIO_MS         = 10UL * 60UL * 1000UL; // duração do SILENCIAR

// Entradas
const uint32_t DEBOUNCE_MS         = 50;

// Modo demonstração: nova dose a cada N minutos (contados do boot ou do último Tomei).
// 0 = desligado (usa só o HORARIO diário).
const uint32_t DOSE_DEMO_INTERVALO_MIN = 2;


// LED azul
const uint32_t PERIODO_RESPIRAR_MS = 1600;
const uint8_t  LED_AZUL_SILENCIADO = 40;

// Buzzer: tempos alternados ligado/desligado (ms), índice par = ligado
const uint16_t PADRAO_DOSE[]       = { 300, 700 };                          // beep lento
const uint16_t PADRAO_AMBIENTE[]   = { 120, 120, 120, 120, 120, 900 };      // 3 beeps rápidos
const uint8_t  PADRAO_DOSE_N       = sizeof(PADRAO_DOSE) / sizeof(PADRAO_DOSE[0]);
const uint8_t  PADRAO_AMBIENTE_N   = sizeof(PADRAO_AMBIENTE) / sizeof(PADRAO_AMBIENTE[0]);
const uint16_t BUZZER_FREQ_SIM_HZ  = 2000;     // só usado na simulação

// Rede
const uint32_t INTERVALO_TELEMETRIA_MS   = 5000;
const uint32_t INTERVALO_WIFI_MS         = 15000;
const uint32_t INTERVALO_RECONEXAO_MQTT_MS = 5000;
const int      WIFI_CANAL                = SIMULACAO_WOKWI ? 6 : 0;  // canal 6 acelera o Wokwi-GUEST

// Horário
const char*    FUSO_HORARIO        = "<-03>3";  // America/Sao_Paulo
const time_t   TIMESTAMP_VALIDO    = 1700000000;
const uint16_t HORARIO_DOSE_PADRAO_MIN = 8 * 60;  // 08:00

// MQTT
#if MQTT_VIA_NODERED
  // ESP32 -> Aedes (Node-RED) -> SQLite + ThingsBoard. O Node-RED traduz o RPC em "cofre/comando".
  const char* TOPICO_TELEMETRIA   = "cofre/telemetria";
  const char* TOPICO_EVENTO       = "cofre/evento";
  const char* TOPICO_COMANDO      = "cofre/comando";   // assinado pelo ESP32 (mesmo protocolo do Bluetooth)
#else
  // ESP32 -> ThingsBoard direto
  const char* TOPICO_TELEMETRIA   = "v1/devices/me/telemetry";
  const char* TOPICO_EVENTO       = "v1/devices/me/telemetry";
  const char* TOPICO_RPC_REQUEST  = "v1/devices/me/rpc/request/+";
  const char* TOPICO_RPC_RESPONSE = "v1/devices/me/rpc/response/";
#endif

// Bluetooth (Nordic UART Service: funciona com o app "Serial Bluetooth Terminal", modo BLE)
#define NUS_SERVICE_UUID "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define NUS_RX_UUID      "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"  // celular -> ESP32
#define NUS_TX_UUID      "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"  // ESP32 -> celular

// ============================================================================
// ESTADO GLOBAL
// ============================================================================
enum EstadoDose { DOSE_NORMAL, DOSE_PENDENTE };

struct Relogio {
  int  hh, mm, dia, mes;
  long diaId;     // identifica o dia (para disparar a dose só uma vez por dia)
  bool ntp;       // true = hora vinda do NTP
};

// Interrupções
volatile bool     flagTampa = false;
volatile bool     flagTomei = false;
volatile uint32_t tIsrTampa = 0;
volatile uint32_t tIsrTomei = 0;

// Sensores
uint16_t ntcBuf[N_AMOSTRAS];
uint16_t ldrBuf[N_AMOSTRAS];
uint8_t  idxAmostra  = 0;
uint32_t tAmostra    = 0;
float    temperaturaC = 25.0f;
float    luzPct       = 0.0f;

// Tampa e dose
bool       tampaAberta = false;
uint32_t   tAbertura   = 0;
EstadoDose estadoDose  = DOSE_NORMAL;
uint32_t   tDisparoMs  = 0;
uint32_t   tRefDoseDemo = 0;   // referência do modo demonstração (boot ou último Tomei)
uint16_t   horarioDoseMin = HORARIO_DOSE_PADRAO_MIN;
long       diaUltimoDisparo = -1;
char       ultimaDoseTxt[24] = "nenhuma";
long       ultimaDoseAtrasoMin = -1;

// Relógio de reserva (sem NTP): segundos do dia = offset + millis()/1000
uint32_t offsetRelogioSeg = 0;

// Alerta ambiente
bool     alertaTemperatura = false;
bool     alertaTampa       = false;
bool     alertaLuz         = false;
bool     alertaAmbiente    = false;
uint32_t tInicioAlerta     = 0;
bool     silenciado        = false;
uint32_t tSilencio         = 0;

// Atuadores
const uint16_t* padraoAtual = nullptr;
uint8_t  padraoIdx  = 0;
uint32_t tPadrao    = 0;

// Rede
WiFiClient   clienteWifi;
PubSubClient mqtt(clienteWifi);
Preferences  prefs;
uint32_t tWifi = 0, tMqtt = 0, tTelemetria = 0;
String   bufSerial;

#if USE_BLE
BLECharacteristic* bleTx = nullptr;
volatile bool bleConectado = false;
String        cmdBle;
volatile bool cmdBleNovo = false;
#endif

// ============================================================================
// PROTÓTIPOS
// ============================================================================
void responder(const char* msg);
void processarComando(String linha);
void publicarTelemetria();
void publicarEvento(const char* nome);
void publicarJson(const char* json);

// ============================================================================
// INTERRUPÇÕES (só marcam a flag; o tratamento é no loop)
// ============================================================================
void IRAM_ATTR isrTampa() {
  uint32_t t = millis();
  if (t - tIsrTampa > DEBOUNCE_MS) { tIsrTampa = t; flagTampa = true; }
}

void IRAM_ATTR isrTomei() {
  uint32_t t = millis();
  if (t - tIsrTomei > DEBOUNCE_MS) { tIsrTomei = t; flagTomei = true; }
}

// ============================================================================
// SENSORES
// ============================================================================
float mediaAmostras(const uint16_t* buf) {
  uint32_t soma = 0;
  for (uint8_t i = 0; i < N_AMOSTRAS; i++) soma += buf[i];
  return (float)soma / N_AMOSTRAS;
}

// Equação Beta. Ligação: 3V3 -> resistor fixo 10k -> nó do ADC -> NTC -> GND.
float converterNtc(float adc) {
  adc = constrain(adc, 1.0f, ADC_MAX - 1.0f);
  return 1.0f / (logf(1.0f / (ADC_MAX / adc - 1.0f)) / NTC_BETA + 1.0f / 298.15f) - 273.15f;
}

float converterLdr(float adc) {
  float pct = adc / ADC_MAX * 100.0f;
  return LDR_INVERTIDO ? 100.0f - pct : pct;
}

void amostrarSensores() {
  if (millis() - tAmostra < INTERVALO_AMOSTRA_MS) return;
  tAmostra = millis();
  ntcBuf[idxAmostra] = analogRead(PIN_NTC);
  ldrBuf[idxAmostra] = analogRead(PIN_LDR);
  idxAmostra = (idxAmostra + 1) % N_AMOSTRAS;
  temperaturaC = converterNtc(mediaAmostras(ntcBuf)) + TEMP_OFFSET_C;
  luzPct       = converterLdr(mediaAmostras(ldrBuf));
}

// ============================================================================
// RELÓGIO
// ============================================================================
Relogio lerRelogio() {
  Relogio r;
  time_t t = time(nullptr);
  if (t > TIMESTAMP_VALIDO) {
    struct tm tmLocal;
    localtime_r(&t, &tmLocal);
    r.hh = tmLocal.tm_hour; r.mm = tmLocal.tm_min;
    r.dia = tmLocal.tm_mday; r.mes = tmLocal.tm_mon + 1;
    r.diaId = tmLocal.tm_year * 1000L + tmLocal.tm_yday;
    r.ntp = true;
  } else {
    uint32_t seg = offsetRelogioSeg + millis() / 1000UL;
    r.hh = (seg / 3600UL) % 24; r.mm = (seg / 60UL) % 60;
    r.dia = 0; r.mes = 0;
    r.diaId = (long)(seg / 86400UL);
    r.ntp = false;
  }
  return r;
}

void definirRelogioManual(int hh, int mm) {
  offsetRelogioSeg = (uint32_t)(hh * 3600UL + mm * 60UL) - millis() / 1000UL;
}

bool lerHHMM(const String& s, int& hh, int& mm) {
  if (s.indexOf(':') < 0) return false;
  if (sscanf(s.c_str(), "%d:%d", &hh, &mm) != 2) return false;
  return hh >= 0 && hh < 24 && mm >= 0 && mm < 60;
}

// ============================================================================
// LÓGICA DE DOSE E ALERTAS
// ============================================================================
const char* rotuloEstado() {
  if (alertaAmbiente)               return "ALERTA_AMBIENTE";
  if (estadoDose == DOSE_PENDENTE)  return "DOSE_PENDENTE";
  return "NORMAL";
}

void verificarHorarioDose() {
  static uint32_t tUltima = 0;
  if (millis() - tUltima < 1000) return;
  tUltima = millis();
  if (estadoDose != DOSE_NORMAL) return;

  Relogio r = lerRelogio();
  bool horaDaDose = ((uint16_t)(r.hh * 60 + r.mm) == horarioDoseMin && r.diaId != diaUltimoDisparo);
  bool doseDemo   = (DOSE_DEMO_INTERVALO_MIN > 0 &&
                     millis() - tRefDoseDemo >= DOSE_DEMO_INTERVALO_MIN * 60000UL);
  if (horaDaDose || doseDemo) {
    if (horaDaDose) diaUltimoDisparo = r.diaId;
    estadoDose = DOSE_PENDENTE;
    tDisparoMs = millis();
    publicarEvento("dose_pendente");
    publicarTelemetria();
  }
}

void confirmarDose() {
  if (estadoDose != DOSE_PENDENTE) {
    Serial.println("Botao Tomei sem dose pendente (ignorado)");
    return;
  }
  long atrasoMin = (long)((millis() - tDisparoMs) / 60000UL);
  estadoDose = DOSE_NORMAL;
  tRefDoseDemo = millis();   // modo demonstração: próxima dose daqui a N minutos
  Serial.printf("[dose] confirmada (Tomei), atraso %ld min\n", atrasoMin);

  Relogio r = lerRelogio();
  if (r.ntp) snprintf(ultimaDoseTxt, sizeof(ultimaDoseTxt), "%02d/%02d %02d:%02d", r.dia, r.mes, r.hh, r.mm);
  else       snprintf(ultimaDoseTxt, sizeof(ultimaDoseTxt), "%02d:%02d", r.hh, r.mm);
  ultimaDoseAtrasoMin = atrasoMin;

  char js[96];
  snprintf(js, sizeof(js), "{\"evento\":\"dose_confirmada\",\"atraso_min\":%ld}", atrasoMin);
  publicarJson(js);
  publicarTelemetria();
}

void avaliarAlertaAmbiente() {
  // Histerese na temperatura para não oscilar no limite
  if (!alertaTemperatura) {
    alertaTemperatura = (temperaturaC < TEMP_MIN_C || temperaturaC > TEMP_MAX_C);
  } else {
    alertaTemperatura = (temperaturaC < TEMP_MIN_C + HISTERESE_C || temperaturaC > TEMP_MAX_C - HISTERESE_C);
  }
  // Histerese na luz
  if (!alertaLuz) alertaLuz = (luzPct > LUZ_MAX_PCT);
  else            alertaLuz = (luzPct > LUZ_MAX_PCT - HISTERESE_LUZ_PCT);
  alertaTampa = tampaAberta && (millis() - tAbertura >= TAMPA_MAX_ABERTA_MS);

  bool ativo = alertaTemperatura || alertaLuz || alertaTampa;
  if (ativo && !alertaAmbiente) {
    alertaAmbiente = true;
    tInicioAlerta = millis();
    silenciado = false;
    publicarEvento(alertaTemperatura ? "alerta_temperatura" : alertaLuz ? "alerta_luz" : "alerta_tampa");
    publicarTelemetria();
  } else if (!ativo && alertaAmbiente) {
    alertaAmbiente = false;
    silenciado = false;
    publicarEvento("alerta_ambiente_normalizado");
    publicarTelemetria();
  }

  if (silenciado && millis() - tSilencio >= SILENCIO_MS) silenciado = false;
}

bool silenciarAlerta() {
  if (!alertaAmbiente) return false;
  silenciado = true;
  tSilencio = millis();
  publicarTelemetria();
  return true;
}

void processarInterrupcoes() {
  if (flagTampa) {
    flagTampa = false;
    bool aberta = (digitalRead(PIN_TAMPA) == HIGH);
    if (aberta != tampaAberta) {
      tampaAberta = aberta;
      if (aberta) tAbertura = millis();
      publicarEvento(aberta ? "tampa_aberta" : "tampa_fechada");
      publicarTelemetria();
    }
  }
  if (flagTomei) {
    flagTomei = false;
    confirmarDose();
  }
}

// ============================================================================
// ATUADORES
// ============================================================================
void buzzerLigar(bool ligar) {
  ledcWriteTone(PIN_BUZZER, ligar ? BUZZER_FREQ_SIM_HZ : 0);  // saída PWM (tom de 2 kHz)
}

void atualizarBuzzer() {
  bool ambienteAudivel = alertaAmbiente && !silenciado &&
                         (millis() - tInicioAlerta >= ALERTA_BUZZER_APOS_MS);

  const uint16_t* alvo = nullptr;
  uint8_t n = 0;
  if (ambienteAudivel)                    { alvo = PADRAO_AMBIENTE; n = PADRAO_AMBIENTE_N; }
  else if (estadoDose == DOSE_PENDENTE)   { alvo = PADRAO_DOSE;     n = PADRAO_DOSE_N; }

  if (alvo != padraoAtual) {            // trocou de padrão
    padraoAtual = alvo;
    padraoIdx = 0;
    tPadrao = millis();
    buzzerLigar(alvo != nullptr);
    return;
  }
  if (!alvo) return;
  if (millis() - tPadrao >= alvo[padraoIdx]) {
    padraoIdx = (padraoIdx + 1) % n;
    tPadrao = millis();
    buzzerLigar(padraoIdx % 2 == 0);
  }
}

void atualizarLedAzul() {
  uint8_t duty = 0;
  if (alertaAmbiente) {
    if (silenciado) {
      duty = LED_AZUL_SILENCIADO;
    } else {
      uint32_t meio = PERIODO_RESPIRAR_MS / 2;
      uint32_t fase = millis() % PERIODO_RESPIRAR_MS;
      duty = (fase < meio) ? map(fase, 0, meio, 0, 255) : map(fase, meio, PERIODO_RESPIRAR_MS, 255, 0);
    }
  }
  ledcWrite(PIN_LED_AZUL, duty);
}

void atualizarSaidas() {
  digitalWrite(PIN_LED_VERMELHO, estadoDose == DOSE_PENDENTE ? HIGH : LOW);
  // Verde aceso sempre; apaga só quando o vermelho (dose) ou o azul (alerta ambiente) estiverem ativos
  digitalWrite(PIN_LED_VERDE,    (estadoDose == DOSE_NORMAL && !alertaAmbiente) ? HIGH : LOW);

  atualizarLedAzul();
  atualizarBuzzer();
}

// ============================================================================
// COMANDOS (Serial no Wokwi / Bluetooth na placa real)
//   HORARIO hh:mm   define a hora da dose diária
//   SILENCIAR       silencia o alerta ambiente
//   STATUS          estado atual
//   ULTIMA_DOSE     última dose confirmada
//   RELOGIO hh:mm   ajusta a hora (só necessário sem Wi-Fi/NTP)
// Comando inválido => resposta começando com "ERRO".
// ============================================================================
void responder(const char* msg) {
  Serial.println(msg);
#if USE_BLE
  if (bleConectado && bleTx) {
    char b[200];
    snprintf(b, sizeof(b), "%s\n", msg);
    bleTx->setValue((uint8_t*)b, strlen(b));
    bleTx->notify();
  }
#endif
}

void processarComando(String linha) {
  linha.trim();
  if (linha.length() == 0) return;

  int sp = linha.indexOf(' ');
  String cmd = (sp < 0) ? linha : linha.substring(0, sp);
  String arg = (sp < 0) ? "" : linha.substring(sp + 1);
  arg.trim();
  cmd.toUpperCase();

  char resp[200];
  int hh, mm;

  if (cmd == "HORARIO") {
    if (!lerHHMM(arg, hh, mm)) { responder("ERRO formato: HORARIO hh:mm"); return; }
    horarioDoseMin = hh * 60 + mm;
    diaUltimoDisparo = -1;
    prefs.putUShort("horario", horarioDoseMin);
    snprintf(resp, sizeof(resp), "OK HORARIO %02d:%02d", hh, mm);
    responder(resp);

  } else if (cmd == "SILENCIAR") {
    if (silenciarAlerta()) responder("OK alerta ambiente silenciado por 10 min");
    else                   responder("OK nenhum alerta ambiente ativo");

  } else if (cmd == "STATUS") {
    Relogio r = lerRelogio();
    snprintf(resp, sizeof(resp),
             "STATUS estado=%s temp=%.1fC luz=%.0f%% tampa=%s horario=%02d:%02d agora=%02d:%02d wifi=%s mqtt=%s",
             rotuloEstado(), temperaturaC, luzPct, tampaAberta ? "ABERTA" : "FECHADA",
             horarioDoseMin / 60, horarioDoseMin % 60, r.hh, r.mm,
#if USE_REDE
             WiFi.status() == WL_CONNECTED ? "OK" : "OFF", mqtt.connected() ? "OK" : "OFF");
#else
             "OFF", "OFF");
#endif
    responder(resp);

  } else if (cmd == "ULTIMA_DOSE") {
    if (ultimaDoseAtrasoMin < 0) responder("ULTIMA_DOSE nenhuma");
    else {
      snprintf(resp, sizeof(resp), "ULTIMA_DOSE %s atraso=%ldmin", ultimaDoseTxt, ultimaDoseAtrasoMin);
      responder(resp);
    }

  } else if (cmd == "RELOGIO") {
    if (!lerHHMM(arg, hh, mm)) { responder("ERRO formato: RELOGIO hh:mm"); return; }
    definirRelogioManual(hh, mm);
    snprintf(resp, sizeof(resp), "OK RELOGIO %02d:%02d", hh, mm);
    responder(resp);

  } else {
    responder("ERRO comando invalido. Use: HORARIO hh:mm | SILENCIAR | STATUS | ULTIMA_DOSE | RELOGIO hh:mm");
  }
}

void lerSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (bufSerial.length()) { processarComando(bufSerial); bufSerial = ""; }
    } else if (bufSerial.length() < 64) {
      bufSerial += c;
    }
  }
}

// ============================================================================
// BLUETOOTH (BLE - Nordic UART Service)
// ============================================================================
#if USE_BLE
class CbServidor : public BLEServerCallbacks {
  void onConnect(BLEServer*) override { bleConectado = true; }
  void onDisconnect(BLEServer*) override { bleConectado = false; BLEDevice::startAdvertising(); }
};

class CbRx : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c) override {
    String v = String(c->getValue().c_str());
    v.trim();
    if (v.length() && !cmdBleNovo) { cmdBle = v; cmdBleNovo = true; }  // processado no loop
  }
};

void iniciarBle() {
  BLEDevice::init("Cofre-Medicamentos");
  BLEDevice::setMTU(185);
  BLEServer* servidor = BLEDevice::createServer();
  servidor->setCallbacks(new CbServidor());
  BLEService* servico = servidor->createService(NUS_SERVICE_UUID);

  bleTx = servico->createCharacteristic(NUS_TX_UUID, BLECharacteristic::PROPERTY_NOTIFY);
  bleTx->addDescriptor(new BLE2902());

  BLECharacteristic* rx = servico->createCharacteristic(
      NUS_RX_UUID, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  rx->setCallbacks(new CbRx());

  servico->start();
  BLEAdvertising* adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(NUS_SERVICE_UUID);
  adv->setScanResponse(true);
  BLEDevice::startAdvertising();
}

void processarBle() {
  if (!cmdBleNovo) return;
  String c = cmdBle;
  cmdBleNovo = false;
  processarComando(c);
}
#endif

// ============================================================================
// WI-FI + MQTT (sem bloquear o funcionamento local)
// ============================================================================
// Publica um evento pontual (dose_pendente, dose_confirmada, tampa_aberta...)
void publicarJson(const char* json) {
  if (!mqtt.connected()) return;
  mqtt.publish(TOPICO_EVENTO, json);
}

void publicarEvento(const char* nome) {
  char js[80];
  snprintf(js, sizeof(js), "{\"evento\":\"%s\"}", nome);
  publicarJson(js);
  Serial.printf("[evento] %s\n", nome);
}

void publicarTelemetria() {
  if (!mqtt.connected()) return;
  unsigned long pendenteMin = (estadoDose == DOSE_PENDENTE) ? (millis() - tDisparoMs) / 60000UL : 0;
  char js[256];
  snprintf(js, sizeof(js),
           "{\"temperatura\":%.1f,\"luz\":%.0f,\"tampa_aberta\":%s,\"estado\":\"%s\","
           "\"dose_pendente\":%s,\"minutos_pendente\":%lu,\"alerta_ambiente\":%s,\"silenciado\":%s}",
           temperaturaC, luzPct, tampaAberta ? "true" : "false", rotuloEstado(),
           estadoDose == DOSE_PENDENTE ? "true" : "false", pendenteMin,
           alertaAmbiente ? "true" : "false", silenciado ? "true" : "false");
  mqtt.publish(TOPICO_TELEMETRIA, js);
}

// RPC do ThingsBoard: {"method":"silenciar_alerta","params":{}}
void callbackMqtt(char* topico, byte* payload, unsigned int tam) {
  char msg[160];
  unsigned int n = (tam < sizeof(msg) - 1) ? tam : sizeof(msg) - 1;
  memcpy(msg, payload, n);
  msg[n] = '\0';

#if MQTT_VIA_NODERED
  // Comando de texto vindo do Node-RED: mesmo protocolo do Bluetooth (ex.: "SILENCIAR")
  Serial.printf("[mqtt] comando: %s\n", msg);
  processarComando(String(msg));
#else
  const char* p = strstr(topico, "/request/");
  String idReq = p ? String(p + 9) : String("0");

  if (strstr(msg, "silenciar_alerta")) {
    bool ok = silenciarAlerta();
    String topicoResp = String(TOPICO_RPC_RESPONSE) + idReq;
    mqtt.publish(topicoResp.c_str(), ok ? "{\"ok\":true}" : "{\"ok\":false,\"motivo\":\"sem alerta\"}");
    Serial.println("[rpc] silenciar_alerta");
  }
#endif
}

void gerenciarRede() {
#if !USE_REDE
  return;   // teste offline: sem Wi-Fi/MQTT
#endif
  static bool wifiAvisado = false;   // evita repetir a mensagem de Wi-Fi conectado
  uint32_t agora = millis();

  if (WiFi.status() == WL_CONNECTED && !wifiAvisado) {
    wifiAvisado = true;
    Serial.printf("[wifi] conectado, IP da placa: %s\n", WiFi.localIP().toString().c_str());
    Serial.printf("[mqtt] broker: %s:%d\n", MQTT_HOST, MQTT_PORT);
  }

  if (WiFi.status() != WL_CONNECTED) {
    wifiAvisado = false;
    if (agora - tWifi >= INTERVALO_WIFI_MS) {   // tenta de novo sem travar o laço
      tWifi = agora;
      Serial.printf("[wifi] sem conexao (status=%d), tentando a rede \"%s\"\n", (int)WiFi.status(), WIFI_SSID);
      WiFi.disconnect();
      WiFi.begin(WIFI_SSID, WIFI_PASS, WIFI_CANAL);
    }
    return;
  }

  if (!mqtt.connected()) {
    if (agora - tMqtt >= INTERVALO_RECONEXAO_MQTT_MS) {
      tMqtt = agora;
      String id = "cofre-" + String((uint32_t)ESP.getEfuseMac(), HEX);
#if MQTT_VIA_NODERED
      bool conectou = mqtt.connect(id.c_str());                     // Aedes sem autenticação
#else
      bool conectou = mqtt.connect(id.c_str(), MQTT_TOKEN, nullptr); // ThingsBoard: token como usuário
#endif
      if (conectou) {
#if MQTT_VIA_NODERED
        mqtt.subscribe(TOPICO_COMANDO);
#else
        mqtt.subscribe(TOPICO_RPC_REQUEST);
#endif
        Serial.println("[mqtt] conectado");
        publicarTelemetria();
      } else {
        Serial.printf("[mqtt] falhou rc=%d\n", mqtt.state());
      }
    }
    return;
  }

  mqtt.loop();
  if (agora - tTelemetria >= INTERVALO_TELEMETRIA_MS) {
    tTelemetria = agora;
    publicarTelemetria();
  }
}

// ============================================================================
// SETUP / LOOP
// ============================================================================
#if !USE_REDE
// Resumo a cada 2 s no Serial Monitor (só no teste offline)
void logOffline() {
  static uint32_t tLog = 0;
  if (millis() - tLog < 2000) return;
  tLog = millis();
  Serial.printf("[offline] temp=%.1fC luz=%.0f%% tampa=%s estado=%s | alerta: temp=%d luz=%d tampa=%d silenciado=%d\n",
                temperaturaC, luzPct, tampaAberta ? "ABERTA" : "FECHADA", rotuloEstado(),
                alertaTemperatura, alertaLuz, alertaTampa, silenciado);
}
#endif

void setup() {
  Serial.begin(115200);

  pinMode(PIN_TAMPA, INPUT_PULLUP);
  pinMode(PIN_TOMEI, INPUT_PULLUP);
  pinMode(PIN_LED_VERMELHO, OUTPUT);
  pinMode(PIN_LED_VERDE, OUTPUT);
  ledcAttach(PIN_BUZZER, BUZZER_FREQ_SIM_HZ, 8);
  ledcAttach(PIN_LED_AZUL, 5000, 8);

  analogReadResolution(12);
  analogSetPinAttenuation(PIN_LDR, ADC_11db);
  analogSetPinAttenuation(PIN_NTC, ADC_11db);
  for (uint8_t i = 0; i < N_AMOSTRAS; i++) {   // pré-enche a janela da média
    ntcBuf[i] = analogRead(PIN_NTC);
    ldrBuf[i] = analogRead(PIN_LDR);
  }
  temperaturaC = converterNtc(mediaAmostras(ntcBuf)) + TEMP_OFFSET_C;
  luzPct = converterLdr(mediaAmostras(ldrBuf));

  prefs.begin("cofre", false);
  horarioDoseMin = prefs.getUShort("horario", HORARIO_DOSE_PADRAO_MIN);

  tampaAberta = (digitalRead(PIN_TAMPA) == HIGH);
  tAbertura = millis();
  attachInterrupt(digitalPinToInterrupt(PIN_TAMPA), isrTampa, CHANGE);
  attachInterrupt(digitalPinToInterrupt(PIN_TOMEI), isrTomei, FALLING);

#if USE_REDE
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS, WIFI_CANAL);   // não bloqueia: o cofre já funciona local
  configTzTime(FUSO_HORARIO, "pool.ntp.org", "time.google.com");
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(callbackMqtt);
  mqtt.setBufferSize(512);
#else
  Serial.println("[offline] teste sem Wi-Fi/Bluetooth: use os comandos pelo Serial Monitor (Newline)");
#endif

#if USE_BLE
  iniciarBle();
#endif

  Serial.println("Cofre de Medicamentos Inteligente pronto.");
  Serial.println("Comandos: HORARIO hh:mm | SILENCIAR | STATUS | ULTIMA_DOSE | RELOGIO hh:mm");
}

void loop() {
  lerSerial();
#if USE_BLE
  processarBle();
#endif
  processarInterrupcoes();
  amostrarSensores();
  verificarHorarioDose();
  avaliarAlertaAmbiente();
  atualizarSaidas();
  gerenciarRede();
#if !USE_REDE
  logOffline();
#endif
}
