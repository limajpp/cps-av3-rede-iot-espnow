/*
  =====================================================================
  AV3 - REDE IoT COM ESP-NOW - GATEWAY PARTE 2 (Serial -> MQTT)
  Codigo compartilhado pela Equipe 04 (Kassio Arruda e Leonardo Maia)
  =====================================================================

  Este e o SEGUNDO ESP32 do gateway:
    [nos da rede] --ESP-NOW--> [ESP32 #1: no_mesh_espnow com MODO_GATEWAY 1]
                  --Serial2 (fio)--> [ESP32 #2: ESTE CODIGO] --Wi-Fi/MQTT--> Adafruit IO

  Por que dois ESP32? O ESP-NOW precisa de um canal fixo (o mesmo de
  todos os nos). Conectado no roteador, o ESP32 e obrigado a usar o canal
  do roteador. Separando, um fica so no ESP-NOW e o outro so no Wi-Fi.

  O que faz:
  - Le linhas JSON vindas do ESP32 #1 pela Serial2 (RX = GPIO 16).
  - Separa os dados por ID e publica no Adafruit IO:
      feed "<id>-temp"  (ex: equipe04-temp)
      feed "<id>-umid"  (ex: equipe04-umid)
      feed "rede-status" (avisos de no que parou de responder)
  - Respeita o limite do Adafruit IO gratuito (30 publicacoes por minuto):
    guarda so a leitura mais recente de cada no e publica uma por vez.

  LIGACOES
  - GPIO 16 (RX2) deste ESP32 <- GPIO 17 (TX2) do ESP32 #1
  - GND deste ESP32 <-> GND do ESP32 #1

  BIBLIOTECA: "Adafruit MQTT Library".
  ATENCAO: o Adafruit IO gratuito aceita no maximo 10 feeds. Cada no usa 2
  (temp e umid) + 1 de status -> cabem 4 nos. Os feeds sao criados
  automaticamente na primeira publicacao.
*/

#include <WiFi.h>
#include "Adafruit_MQTT.h"
#include "Adafruit_MQTT_Client.h"

// =====================================================================
// CONFIGURACOES (preencha com os dados da equipe)
// =====================================================================
// [Repositorio da equipe] Wi-Fi e Adafruit IO ficam em secrets.h, que NAO
// vai para o Git (repositorio publico). Copie secrets.example.h para
// secrets.h nesta mesma pasta e preencha WLAN_SSID, WLAN_PASS,
// AIO_USERNAME e AIO_KEY. Unica diferenca em relacao ao codigo da turma.
#include "secrets.h"

#define AIO_SERVER      "io.adafruit.com"
#define AIO_SERVERPORT  1883

#define GW_RX_PIN       16
#define GW_TX_PIN       17
#define LED_PIN         2

#define INTERVALO_PUBLICACAO_MS 2500   // 1 publicacao a cada 2,5 s = 24 por minuto
#define MAX_NOS                 10

// =====================================================================
WiFiClient client;
Adafruit_MQTT_Client mqtt(&client, AIO_SERVER, AIO_SERVERPORT, AIO_USERNAME, AIO_KEY);

// Ultima leitura de cada no (aguardando publicacao)
typedef struct {
  bool  usado;
  char  id[24];
  float temp;
  float umid;
  long  cont;
  bool  pendenteTemp;
  bool  pendenteUmid;
} LeituraNo;
LeituraNo leituras[MAX_NOS];
int proximoNo = 0;

// Avisos de status aguardando publicacao
#define MAX_STATUS 5
char filaStatus[MAX_STATUS][64];
int  qtdStatus = 0;

char linha[256];
int  tamLinha = 0;
unsigned long ultimaPublicacao = 0;
unsigned long ultimoPing = 0;

// =====================================================================
// LEITURA DE JSON (mesmo formato montado pelos nos)
// =====================================================================
bool jsonTexto(const char *json, const char *chave, char *saida, size_t tam) {
  char padrao[32];
  snprintf(padrao, sizeof(padrao), "\"%s\":\"", chave);
  const char *p = strstr(json, padrao);
  if (!p) return false;
  p += strlen(padrao);
  size_t i = 0;
  while (*p && *p != '"' && i < tam - 1) saida[i++] = *p++;
  saida[i] = '\0';
  return *p == '"';
}

bool jsonNumero(const char *json, const char *chave, double *saida) {
  char padrao[32];
  snprintf(padrao, sizeof(padrao), "\"%s\":", chave);
  const char *p = strstr(json, padrao);
  if (!p) return false;
  p += strlen(padrao);
  if (strncmp(p, "null", 4) == 0) { *saida = NAN; return true; }
  char *fim;
  *saida = strtod(p, &fim);
  return fim != p;
}

// Nome de feed valido no Adafruit IO: minusculas, numeros e '-'
void nomeFeed(const char *id, const char *sufixo, char *saida, size_t tam) {
  char base[24];
  size_t i = 0;
  for (; id[i] && i < sizeof(base) - 1; i++) {
    char c = tolower(id[i]);
    base[i] = (isalnum(c) || c == '-') ? c : '-';
  }
  base[i] = '\0';
  snprintf(saida, tam, "%s/feeds/%s-%s", AIO_USERNAME, base, sufixo);
}

// =====================================================================
// WI-FI E MQTT
// =====================================================================
void conectarWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  Serial.printf("Conectando no Wi-Fi %s", WLAN_SSID);
  WiFi.begin(WLAN_SSID, WLAN_PASS);
  unsigned long inicio = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - inicio < 15000) {
    delay(500);
    Serial.print(".");
  }
  Serial.println(WiFi.status() == WL_CONNECTED ? " OK" : " FALHOU (tento de novo depois)");
}

bool conectarMQTT() {
  if (mqtt.connected()) return true;
  Serial.print("Conectando no Adafruit IO... ");
  int8_t ret = mqtt.connect();
  if (ret != 0) {
    Serial.println(mqtt.connectErrorString(ret));
    mqtt.disconnect();
    return false;
  }
  Serial.println("OK");
  return true;
}

// =====================================================================
// RECEBIMENTO PELA SERIAL2
// =====================================================================
void tratarLinha(const char *json) {
  char tipo[12] = "", id[24] = "";
  if (!jsonTexto(json, "tipo", tipo, sizeof(tipo)) || !jsonTexto(json, "id", id, sizeof(id))) {
    Serial.printf("[GW] Linha ignorada: %s\n", json);
    return;
  }

  if (strcmp(tipo, "status") == 0) {
    if (qtdStatus < MAX_STATUS) {
      snprintf(filaStatus[qtdStatus++], 64, "%s parou de responder", id);
    }
    Serial.printf("[GW] Status: %s parou de responder\n", id);
    return;
  }
  if (strcmp(tipo, "dado") != 0) return;

  double cont = 0, temp = NAN, umid = NAN;
  jsonNumero(json, "cont", &cont);
  jsonNumero(json, "temp", &temp);
  jsonNumero(json, "umid", &umid);

  // Procura o no pelo ID (separacao por ID)
  LeituraNo *l = NULL;
  for (int i = 0; i < MAX_NOS; i++) {
    if (leituras[i].usado && strcmp(leituras[i].id, id) == 0) { l = &leituras[i]; break; }
  }
  if (!l) {
    for (int i = 0; i < MAX_NOS; i++) {
      if (!leituras[i].usado) {
        l = &leituras[i];
        l->usado = true;
        strncpy(l->id, id, sizeof(l->id) - 1);
        l->id[sizeof(l->id) - 1] = '\0';
        break;
      }
    }
  }
  if (!l) { Serial.println("[GW] Tabela de nos cheia"); return; }

  l->cont = (long)cont;
  if (!isnan(temp)) { l->temp = temp; l->pendenteTemp = true; }
  if (!isnan(umid)) { l->umid = umid; l->pendenteUmid = true; }
  Serial.printf("[GW] %s #%ld: %.1f C, %.1f %%\n", id, (long)cont, temp, umid);
}

// Junta os caracteres ate o fim da linha e trata a linha completa
void processarCaractere(char c, char *buf, int &tam, int tamMax) {
  if (c == '\n') {
    buf[tam] = '\0';
    if (tam > 0 && buf[tam - 1] == '\r') buf[tam - 1] = '\0';
    if (buf[0] == '{') tratarLinha(buf);
    tam = 0;
  } else if (tam < tamMax - 1) {
    buf[tam++] = c;
  } else {
    tam = 0;  // linha grande demais: descarta
  }
}

// Linhas digitadas no Monitor Serial (USB) tambem sao aceitas:
// permite testar o envio ao Adafruit IO com uma placa so
char linhaUsb[256];
int  tamLinhaUsb = 0;

void lerSerial2() {
  while (Serial2.available()) {
    processarCaractere(Serial2.read(), linha, tamLinha, sizeof(linha));
  }
  while (Serial.available()) {
    processarCaractere(Serial.read(), linhaUsb, tamLinhaUsb, sizeof(linhaUsb));
  }
}

// =====================================================================
// PUBLICACAO (uma por vez, respeitando o limite)
// =====================================================================
void publicarProximo() {
  char topico[96], valor[64];

  // Avisos de status primeiro
  if (qtdStatus > 0) {
    snprintf(topico, sizeof(topico), "%s/feeds/rede-status", AIO_USERNAME);
    if (mqtt.publish(topico, filaStatus[0])) Serial.printf("[MQTT] %s <- %s\n", topico, filaStatus[0]);
    for (int i = 1; i < qtdStatus; i++) strcpy(filaStatus[i - 1], filaStatus[i]);
    qtdStatus--;
    return;
  }

  // Depois as leituras, passando pelos nos em rodizio
  for (int k = 0; k < MAX_NOS; k++) {
    LeituraNo *l = &leituras[(proximoNo + k) % MAX_NOS];
    if (!l->usado || (!l->pendenteTemp && !l->pendenteUmid)) continue;

    if (l->pendenteTemp) {
      nomeFeed(l->id, "temp", topico, sizeof(topico));
      snprintf(valor, sizeof(valor), "%.1f", l->temp);
      l->pendenteTemp = false;
    } else {
      nomeFeed(l->id, "umid", topico, sizeof(topico));
      snprintf(valor, sizeof(valor), "%.1f", l->umid);
      l->pendenteUmid = false;
      proximoNo = (proximoNo + k + 1) % MAX_NOS;  // proximo no na proxima vez
    }

    if (mqtt.publish(topico, valor)) {
      Serial.printf("[MQTT] %s <- %s\n", topico, valor);
      digitalWrite(LED_PIN, HIGH);
      delay(30);
      digitalWrite(LED_PIN, LOW);
    } else {
      Serial.printf("[MQTT] Falha ao publicar em %s\n", topico);
    }
    return;
  }
}

// =====================================================================
void setup() {
  Serial.begin(115200);
  Serial2.setRxBufferSize(2048);  // guarda as linhas enquanto conecta no Wi-Fi
  Serial2.begin(115200, SERIAL_8N1, GW_RX_PIN, GW_TX_PIN);
  pinMode(LED_PIN, OUTPUT);

  WiFi.mode(WIFI_STA);
  conectarWiFi();
  Serial.println("Gateway MQTT pronto, aguardando dados do ESP32 #1...");
}

void loop() {
  lerSerial2();

  unsigned long agora = millis();
  if (agora - ultimaPublicacao >= INTERVALO_PUBLICACAO_MS) {
    ultimaPublicacao = agora;
    conectarWiFi();
    if (WiFi.status() == WL_CONNECTED && conectarMQTT()) {
      publicarProximo();
    }
  }

  // Mantem a conexao MQTT viva
  if (mqtt.connected() && agora - ultimoPing > 60000) {
    if (!mqtt.ping()) mqtt.disconnect();
    ultimoPing = agora;
  }
}
