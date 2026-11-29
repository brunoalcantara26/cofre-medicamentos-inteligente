// Teste dos periféricos do cofre (bancada) - sem Wi-Fi, sem Bluetooth.
// Entradas: chave da tampa (GPIO 27) e botão Tomei (GPIO 26) são impressas ao mudar.
// Saídas: a cada 2 s passa para o próximo passo (LED vermelho, LED verde, LED azul PWM, buzzer).
// Requer Arduino-ESP32 3.x (ledcAttach por pino).

const uint8_t PIN_TAMPA        = 27;
const uint8_t PIN_TOMEI        = 26;
const uint8_t PIN_LED_VERMELHO = 4;
const uint8_t PIN_LED_VERDE    = 25;
const uint8_t PIN_BUZZER       = 18;
const uint8_t PIN_LED_AZUL     = 19;

const uint32_t PASSO_MS        = 2000;   // duração de cada passo da sequência
const uint32_t DEBOUNCE_MS     = 50;
const uint8_t  N_PASSOS        = 6;

uint8_t  passo = 0;
uint32_t tPasso = 0;
int      tampaAnterior = -1, tomeiAnterior = -1;
uint32_t tTampa = 0, tTomei = 0;

void aplicarPasso(uint8_t p) {
  digitalWrite(PIN_LED_VERMELHO, LOW);
  digitalWrite(PIN_LED_VERDE, LOW);
  ledcWriteTone(PIN_BUZZER, 0);
  ledcWrite(PIN_LED_AZUL, 0);
  switch (p) {
    case 0: Serial.println("passo 0: tudo apagado"); break;
    case 1: Serial.println("passo 1: LED vermelho (GPIO 4)"); digitalWrite(PIN_LED_VERMELHO, HIGH); break;
    case 2: Serial.println("passo 2: LED verde (GPIO 25)"); digitalWrite(PIN_LED_VERDE, HIGH); break;
    case 3: Serial.println("passo 3: LED azul 25% (GPIO 19)"); ledcWrite(PIN_LED_AZUL, 64); break;
    case 4: Serial.println("passo 4: LED azul 100% (GPIO 19)"); ledcWrite(PIN_LED_AZUL, 255); break;
    case 5: Serial.println("passo 5: buzzer (GPIO 18)"); ledcWriteTone(PIN_BUZZER, 2000); break;
  }
}

void lerEntradas() {
  uint32_t agora = millis();
  int tampa = digitalRead(PIN_TAMPA);
  int tomei = digitalRead(PIN_TOMEI);
  if (tampa != tampaAnterior && agora - tTampa > DEBOUNCE_MS) {
    tTampa = agora;
    tampaAnterior = tampa;
    Serial.printf("[entrada] tampa (GPIO 27) = %s\n", tampa == LOW ? "LOW = FECHADA" : "HIGH = ABERTA");
  }
  if (tomei != tomeiAnterior && agora - tTomei > DEBOUNCE_MS) {
    tTomei = agora;
    tomeiAnterior = tomei;
    Serial.printf("[entrada] Tomei (GPIO 26) = %s\n", tomei == LOW ? "LOW = APERTADO" : "HIGH = solto");
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_TAMPA, INPUT_PULLUP);
  pinMode(PIN_TOMEI, INPUT_PULLUP);
  pinMode(PIN_LED_VERMELHO, OUTPUT);
  pinMode(PIN_LED_VERDE, OUTPUT);
  ledcAttach(PIN_BUZZER, 2000, 8);
  ledcAttach(PIN_LED_AZUL, 5000, 8);
  Serial.println("Teste de perifericos iniciado");
  aplicarPasso(0);
  tPasso = millis();
}

void loop() {
  lerEntradas();
  if (millis() - tPasso >= PASSO_MS) {
    tPasso = millis();
    passo = (passo + 1) % N_PASSOS;
    aplicarPasso(passo);
  }
}
