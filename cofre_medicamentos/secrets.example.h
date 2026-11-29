// secrets.example.h - COPIE para secrets.h e preencha. NÃO versione o secrets.h.
#pragma once

// Wi-Fi (rede ou hotspot do celular, a mesma do computador com o Node-RED)
#define WIFI_SSID  "NOME_DA_REDE"
#define WIFI_PASS  "SENHA_DA_REDE"

// Placa real (MQTT_VIA_NODERED 1): IP do computador que roda o Node-RED, porta do Aedes 1884.
// O ESP32 não usa token: quem fala com o ThingsBoard é o Node-RED.
#define MQTT_HOST  "192.168.0.100"
#define MQTT_PORT  1884
#define MQTT_TOKEN ""
