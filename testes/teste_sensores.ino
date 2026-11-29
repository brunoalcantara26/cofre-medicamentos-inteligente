// Teste rápido dos sensores (bancada) - Cofre de Medicamentos
// LDR  -> GPIO 34 (LDR no lado GND, resistor 1k no lado 3V3)
// NTC  -> GPIO 35 (NTC no lado GND, potenciômetro 10k no lado 3V3)

const int PIN_LDR = 34;
const int PIN_NTC = 35;

const float BETA = 3950.0;
const float R_REF = 10000.0;     // NTC de 10k a 25 °C
const float T_REF_K = 298.15;    // 25 °C em Kelvin
const float R_SERIE = 10000.0;   // relação série/NTC validada em bancada (29,5 °C no ambiente)
const unsigned long INTERVALO_MS = 1000;

unsigned long ultimo = 0;

// média de 16 leituras para reduzir ruído do ADC
int lerMedia(int pino) {
  long soma = 0;
  for (int i = 0; i < 16; i++) soma += analogRead(pino);
  return soma / 16;
}

void setup() {
  Serial.begin(115200);
  analogReadResolution(12);
  Serial.println("Teste de sensores iniciado");
}

void loop() {
  if (millis() - ultimo < INTERVALO_MS) return;
  ultimo = millis();

  int adcLdr = lerMedia(PIN_LDR);
  int adcNtc = lerMedia(PIN_NTC);

  // LDR no lado GND: mais luz -> ADC menor
  float luzPct = 100.0 - (adcLdr * 100.0 / 4095.0);

  // NTC no lado GND, potenciômetro como resistor de cima
  float tempC = NAN;
  if (adcNtc > 0 && adcNtc < 4095) {
    float rNtcRel = (float)adcNtc / (4095 - adcNtc);   // R_ntc / R_pot
    float rNtc = rNtcRel * R_SERIE;                    // resistor fixo de cima
    tempC = 1.0 / (1.0 / T_REF_K + log(rNtc / R_REF) / BETA) - 273.15;
  }

  Serial.printf("LDR adc=%4d luz=%5.1f%% | NTC adc=%4d temp=%5.1f C\n",
                adcLdr, luzPct, adcNtc, tempC);
}
