#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>

// ===================== CONFIGURAÇÕES =====================
#define WIFI_SSID "iPhone de Sérgio"
#define WIFI_PASS "sergio35e"

#define SUPABASE_URL "https://rwierayxqfsdxjlbljbh.supabase.co"
#define SUPABASE_KEY "sb_publishable_0VVk2PLkGKhTo-vpvyxIZA_dWy1qTnd"

#define USAR_TELEGRAM 1
#define TELEGRAM_BOT_TOKEN "8926432555:AAGS7rsFqB_HctddQArH39_IR5EoKHks3z8"
#define TELEGRAM_CHAT_ID   "5872209070"
#define INTERVALO_TELEGRAM_MS 15000UL

#define PINO_SENSOR_GAS 34   // D34 conectado ao AO do sensor de gás
#define PINO_BUZZER     13   // D13 conectado ao (+) do buzzer

#define LIMITE_MODERADO_MV   900      // Limite moderado usado nos gráficos do dashboard
#define LIMITE_GAS_MV        1500     // Dispara alerta acima de 1500 mV
#define TEMPO_AQUECIMENTO_MS 10000UL  // 10 s de estabilização ao ligar
#define INTERVALO_LEITURA_MS 1000UL   // Leitura do sensor a cada 1 s
#define INTERVALO_NUVEM_MS   2000UL   // Envio ao Supabase a cada 2 s
// =========================================================

unsigned long tLigou = 0;
unsigned long tUltLeitura = 0;
unsigned long tUltNuvem = 0;
unsigned long tUltTelegram = 0;
unsigned long tUltWifi = 0;

int tensaoMv = 0;
bool gasDetectado = false;
bool alertaEnviado = false;
uint32_t totalAlertas = 0;

bool aquecendo() {
  return (millis() - tLigou) < TEMPO_AQUECIMENTO_MS;
}

unsigned long tempoRestanteAquecimento() {
  unsigned long d = millis() - tLigou;
  return d >= TEMPO_AQUECIMENTO_MS ? 0 : (TEMPO_AQUECIMENTO_MS - d + 999) / 1000;
}

int lerMilivolts(int pino) {
  uint32_t soma = 0;
  for (int i = 0; i < 32; i++) {
    soma += analogReadMilliVolts(pino);
    delayMicroseconds(200);
  }
  return soma / 32;
}

String urlEncode(const String& s) {
  String out;
  const char* hex = "0123456789ABCDEF";
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += c;
    } else {
      out += '%';
      out += hex[(c >> 4) & 0xF];
      out += hex[c & 0xF];
    }
  }
  return out;
}

void garantirWifi() {
  if (WiFi.status() == WL_CONNECTED) return;
  if (tUltWifi && (millis() - tUltWifi < 15000UL)) return;
  tUltWifi = millis();
  Serial.println("[WiFi] Conectando...");
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASS);
}

bool enviarTelegram(const String& texto) {
#if USAR_TELEGRAM
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[Telegram] Sem Wi-Fi.");
    return false;
  }
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient https;
  String url = String("https://api.telegram.org/bot") + TELEGRAM_BOT_TOKEN +
               "/sendMessage?chat_id=" + TELEGRAM_CHAT_ID + "&text=" + urlEncode(texto);
  if (!https.begin(client, url)) return false;
  int code = https.GET();
  https.end();
  Serial.printf("[Telegram] HTTP %d\n", code);
  return (code == 200);
#else
  return false;
#endif
}

void enviarParaSupabase() {
  if (WiFi.status() != WL_CONNECTED) return;

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient https;

  String url = String(SUPABASE_URL) + "/rest/v1/leituras_gas";
  if (!https.begin(client, url)) return;

  https.addHeader("Content-Type", "application/json");
  https.addHeader("apikey", SUPABASE_KEY);
  https.addHeader("Prefer", "return=minimal");

  String payload = "{";
  payload += "\"mv\":" + String(tensaoMv) + ",";
  payload += "\"limite\":" + String(LIMITE_GAS_MV) + ",";
  payload += "\"moderado\":" + String(LIMITE_MODERADO_MV) + ",";
  payload += "\"aquecendo\":" + String(aquecendo() ? "true" : "false") + ",";
  payload += "\"restante\":" + String(tempoRestanteAquecimento()) + ",";
  payload += "\"rssi\":" + String(WiFi.RSSI()) + ",";
  payload += "\"ip\":\"" + WiFi.localIP().toString() + "\",";
  payload += "\"uptime\":" + String(millis() / 1000UL) + ",";
  payload += "\"alertas\":" + String(totalAlertas);
  payload += "}";

  int code = https.POST(payload);
  https.end();
  Serial.printf("[Supabase] HTTP %d\n", code);
}

void verificarAlertaTelegram() {
  if (aquecendo()) return;

  if (gasDetectado) {
    unsigned long espera = alertaEnviado ? INTERVALO_TELEGRAM_MS : 30000UL;
    if (tUltTelegram == 0 || (millis() - tUltTelegram >= espera)) {
      tUltTelegram = millis();
      String msg = "ALERTA: Gas ou fumaca detectado!\n"
                   "Leitura D34 (AO): " + String(tensaoMv) + " mV (Limite: " + String(LIMITE_GAS_MV) + " mV)\n"
                   "Status: RUIM. Ventile o ambiente.";
      if (enviarTelegram(msg)) {
        alertaEnviado = true;
        totalAlertas++;
      }
    }
  } else if (alertaEnviado) {
    enviarTelegram("Qualidade do ar normalizada (BOM). Leitura: " + String(tensaoMv) + " mV.");
    alertaEnviado = false;
    tUltTelegram = 0;
  }
}

void tratarSerial() {
  if (!Serial.available()) return;
  char c = Serial.read();
  if (c == 't') {
    Serial.println(enviarTelegram("Teste Monitor de Gas ESP32: OK!") ? "Telegram OK" : "Falha no Telegram");
  } else if (c == 's') {
    Serial.printf("WiFi: %s | IP: %s | D34 (AO): %d mV | Status: %s\n",
                  WiFi.status() == WL_CONNECTED ? "Conectado" : "Desconectado",
                  WiFi.localIP().toString().c_str(),
                  tensaoMv,
                  gasDetectado ? "RUIM" : "BOM");
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== Monitor de Gas e Fumaca - ESP32 ===");
  tLigou = millis();

  pinMode(PINO_SENSOR_GAS, INPUT);
  pinMode(PINO_BUZZER, OUTPUT);
  digitalWrite(PINO_BUZZER, LOW);

  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  garantirWifi();

  // Bipe curto indicando inicialização
  digitalWrite(PINO_BUZZER, HIGH);
  delay(120);
  digitalWrite(PINO_BUZZER, LOW);
}

void loop() {
  garantirWifi();
  tratarSerial();

  if (millis() - tUltLeitura >= INTERVALO_LEITURA_MS) {
    tUltLeitura = millis();
    tensaoMv = lerMilivolts(PINO_SENSOR_GAS);
    gasDetectado = (tensaoMv >= LIMITE_GAS_MV);

    Serial.printf("Sensor D34 (AO): %d mV (Limite: %d mV) | Status: %s%s\n",
                  tensaoMv,
                  LIMITE_GAS_MV,
                  gasDetectado ? "RUIM" : "BOM",
                  aquecendo() ? " (aquecendo)" : "");

    verificarAlertaTelegram();
  }

  if (millis() - tUltNuvem >= INTERVALO_NUVEM_MS) {
    tUltNuvem = millis();
    enviarParaSupabase();
  }

  // Buzzer ativo somente após aquecimento e se ultrapassar o limite
  if (!aquecendo() && gasDetectado) {
    digitalWrite(PINO_BUZZER, ((millis() / 300) % 2) ? HIGH : LOW);
  } else {
    digitalWrite(PINO_BUZZER, LOW);
  }

  delay(5);
}