// =============================================================================
//  no_espnow.ino — Nó da rede IoT ESP-NOW (AV3 — Sistemas Ciberfísicos / Unifor)
//
//  SCAFFOLD INICIAL: já faz o básico (lê o DHT, monta o JSON e envia por
//  broadcast via ESP-NOW, imprimindo o que recebe). As partes marcadas com
//  TODO são o trabalho do grupo; ver README.md para a lista completa.
//
//  Testado contra o core ESP32 para Arduino 3.3.x (callbacks no formato IDF 5.x).
//  Bibliotecas: "DHT sensor library" (Adafruit) + "Adafruit Unified Sensor".
// =============================================================================
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <DHT.h>

#include "config.h"

// -----------------------------------------------------------------------------
// Constantes e estado global
// -----------------------------------------------------------------------------
static const uint8_t BROADCAST_ADDR[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static const size_t  MAX_PAYLOAD       = 250;  // limite do ESP-NOW (v1)

static char     nodeId[16];          // ex.: "10-1"
static uint32_t msgCounter = 0;      // contador crescente de mensagens enviadas
static uint32_t nextSendAt = 0;      // millis() do próximo envio

DHT dht(DHT_PIN, DHT_TYPE);

// -----------------------------------------------------------------------------
// Utilitários
// -----------------------------------------------------------------------------
static void macToStr(const uint8_t *mac, char *out, size_t len) {
  snprintf(out, len, "%02X:%02X:%02X:%02X:%02X:%02X",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

static void blinkTx() {
  // TODO: trocar por um blink não-bloqueante se atrapalhar a temporização
  digitalWrite(LED_TX_PIN, HIGH);
  delay(30);
  digitalWrite(LED_TX_PIN, LOW);
}

static uint32_t randomInterval() {
  return SEND_INTERVAL_MS + (esp_random() % (SEND_JITTER_MS + 1));
}

// -----------------------------------------------------------------------------
// Callbacks ESP-NOW (assinaturas do core 3.3.x)
// -----------------------------------------------------------------------------
static void onDataSent(const esp_now_send_info_t *info, esp_now_send_status_t status) {
  (void)info;
  Serial.printf("[TX] status: %s\n", status == ESP_NOW_SEND_SUCCESS ? "OK" : "FALHA");
}

static void onDataRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  char mac[18];
  macToStr(info->src_addr, mac, sizeof(mac));

  char buf[MAX_PAYLOAD + 1];
  size_t n = min((size_t)len, MAX_PAYLOAD);
  memcpy(buf, data, n);
  buf[n] = '\0';

  Serial.printf("[RX] de %s (%d bytes): %s\n", mac, len, buf);

  // TODO (dedup):      extrair (id, contador) e descartar se já visto (cache circular)
  // TODO (ACK):        se for DATA, responder {"tipo":"ACK",...} ao MAC de origem
  // TODO (relay):      se for nova e TTL > 0, decrementar TTL e retransmitir
  // TODO (monitor):    atualizar "último visto" do nó de origem
  // TODO (gateway):    se IS_GATEWAY, imprimir/coletar em formato fácil de parsear
}

// -----------------------------------------------------------------------------
// Inicialização ESP-NOW
// -----------------------------------------------------------------------------
static bool setupEspNow() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();

  // Fixa o canal: todos os nós precisam estar no mesmo
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(WIFI_CHANNEL, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);

  if (esp_now_init() != ESP_OK) {
    Serial.println("[ERRO] esp_now_init falhou");
    return false;
  }
  esp_now_register_send_cb(onDataSent);
  esp_now_register_recv_cb(onDataRecv);

  // Peer de broadcast: todos os nós no alcance recebem
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BROADCAST_ADDR, 6);
  peer.channel = WIFI_CHANNEL;
  peer.encrypt = false;
  if (esp_now_add_peer(&peer) != ESP_OK) {
    Serial.println("[ERRO] falha ao adicionar peer de broadcast");
    return false;
  }
  return true;
}

// -----------------------------------------------------------------------------
// Envio da leitura do sensor
// -----------------------------------------------------------------------------
static void sendReading() {
  float temp = dht.readTemperature();
  float umid = dht.readHumidity();
  if (isnan(temp) || isnan(umid)) {
    Serial.println("[DHT] leitura inválida, pulando envio");
    return;
  }

  msgCounter++;

  // Formato provisório — o esquema final precisa ser COMBINADO COM A TURMA,
  // já que nós de grupos diferentes vão conversar entre si.
  char json[MAX_PAYLOAD];
  int len = snprintf(json, sizeof(json),
                     "{\"tipo\":\"DATA\",\"id\":\"%s\",\"contador\":%lu,"
                     "\"temperatura\":%.1f,\"umidade\":%.1f,\"ttl\":3}",
                     nodeId, (unsigned long)msgCounter, temp, umid);

  esp_err_t err = esp_now_send(BROADCAST_ADDR, (const uint8_t *)json, len);
  Serial.printf("[TX] %s -> %s\n", json, err == ESP_OK ? "enfileirado" : esp_err_to_name(err));
  blinkTx();

  // TODO (dedup): registrar (nodeId, msgCounter) no cache para não retransmitir o próprio eco
}

// -----------------------------------------------------------------------------
// setup / loop
// -----------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(200);

  pinMode(LED_TX_PIN, OUTPUT);
  digitalWrite(LED_TX_PIN, LOW);
  dht.begin();

  snprintf(nodeId, sizeof(nodeId), "%s-%d", CODIGO_TURMA, NUMERO_NO);

  if (!setupEspNow()) {
    Serial.println("[ERRO] ESP-NOW não iniciou; reiniciando em 5 s");
    delay(5000);
    ESP.restart();
  }

  Serial.printf("\n=== Nó %s %s | MAC %s | canal %d ===\n",
                nodeId, IS_GATEWAY ? "(GATEWAY)" : "",
                WiFi.macAddress().c_str(), WIFI_CHANNEL);

  nextSendAt = millis() + randomInterval();
}

void loop() {
  uint32_t now = millis();

  if (!IS_GATEWAY && (int32_t)(now - nextSendAt) >= 0) {
    sendReading();
    nextSendAt = now + randomInterval();
  }

  // TODO (monitor): varrer tabela de nós e avisar quem passou de NODE_TIMEOUT_MS
  // TODO (energia): avaliar modem sleep / light sleep entre envios
}
