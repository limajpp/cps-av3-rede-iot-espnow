/*
  =====================================================================
  AV3 - SISTEMAS CIBERFISICOS - REDE IoT COM ESP-NOW
  No da rede mesh (e, opcionalmente, gateway parte 1: ESP-NOW -> Serial)
  Codigo compartilhado pela Equipe 04 (Kassio Arruda e Leonardo Maia) - versao 2
  =====================================================================

  O QUE ESTE NO FAZ
  1. Le temperatura e umidade do DHT11.
  2. Envia os dados em JSON via ESP-NOW (broadcast), em intervalos
     regulares com um tempo ALEATORIO somado (evita colisoes).
       {"tipo":"dado","id":"Equipe04","cont":12,"temp":25.0,"umid":60.0,"ttl":5}
  3. Retransmite as mensagens dos outros nos (rede mesh), com:
       - anti-eco: guarda (id + contador) das mensagens ja vistas e
         descarta repetidas;
       - TTL: cada retransmissao diminui o ttl; em 0 a mensagem morre.
  4. Responde ACK (confirmacao) ao no que transmitiu a mensagem:
       {"tipo":"ack","id":"<quem confirma>","para":"<dono da msg>","cont":12}
     e reenvia a propria mensagem se nao receber nenhum ACK.
  5. Monitora a rede: tabela de nos conhecidos, alerta quando um no
     para de responder, conta mensagens perdidas (buracos no contador)
     e detecta outro no usando o MESMO ID.
  6. Economia de energia: CPU a 80 MHz e Bluetooth desligado.
  7. LED indicador: pisca longo ao enviar os proprios dados,
     curto ao retransmitir, rapido sem parar se houver ID duplicado.

  MODO GATEWAY (MODO_GATEWAY = 1)
  Alem de tudo acima, cada mensagem NOVA recebida (sem repeticao) e
  enviada em uma linha JSON pela Serial2 (TX = GPIO 17) para o
  segundo ESP32 do gateway, que publica no Adafruit IO via MQTT.

  LIGACOES
  - DHT11: VCC -> 3V3 | DATA -> GPIO 4 | GND -> GND
           (modulo de 3 pinos ja tem resistor; sensor de 4 pinos precisa
            de resistor de 10k entre DATA e VCC)
  - LED:   GPIO 2 (LED azul da propria placa; LED externo opcional
           com resistor de 220R a 1k para o GND)
  - Gateway: GPIO 17 (TX2) deste ESP32 -> GPIO 16 (RX2) do ESP32 MQTT,
             e GND com GND.

  BIBLIOTECAS: "DHT sensor library" (Adafruit) + "Adafruit Unified Sensor".
  Nao precisa de biblioteca de JSON: o JSON e montado e lido aqui mesmo.
  Placa testada: pacote esp32 da Espressif versao 3.x.
*/

#include <esp_now.h>
#include <esp_wifi.h>
#include <WiFi.h>
#include <DHT.h>

// =====================================================================
// CONFIGURACOES (mude aqui)
// =====================================================================
#define NODE_ID          "10-1"      // ID UNICO da sua placa: codigo da turma + numero (ex: "10-7")
                                     // [Repositorio da equipe] PROVISORIO: trocar pelo numero dado pelo professor
#define ID_CONFIGURADO   1           // depois de trocar o NODE_ID acima, mude para 1
#if !ID_CONFIGURADO
#error "Troque o NODE_ID para o ID da sua equipe e mude ID_CONFIGURADO para 1 (linhas no topo do codigo)"
#endif
#define MODO_GATEWAY     0           // 1 = este ESP32 e o master/gateway: repassa cada mensagem nova
                                     //     pela Serial2 (2o ESP32) e pela USB com o prefixo "GW>"
                                     //     (lida pelo script gateway_usb_adafruit no notebook)
#define TEM_SENSOR       1           // 0 = no sem DHT (so retransmite)
#define MODO_TESTE_SERIAL 0          // 1 = aceita mensagens de teste digitadas no Monitor Serial
                                     //     (para testar com uma placa so; deixe 0 na apresentacao)

#define DHTPIN           4
#define DHTTYPE          DHT11
#define LED_PIN          2

#define CANAL_WIFI       1           // TODOS os nos precisam usar o mesmo canal

// Envio dos proprios dados: intervalo base + parte aleatoria
#define INTERVALO_BASE_MS    10000   // 10 s (para a demonstracao)
#define INTERVALO_JITTER_MS  5000    // + 0 a 5 s aleatorios

// Mesh / anti-eco
#define TTL_INICIAL          5       // quantos "saltos" uma mensagem pode dar
#define JANELA_DEDUP_MS      30000   // tempo que uma mensagem fica na memoria anti-eco
#define RETRANS_ATRASO_MIN   20      // atraso aleatorio antes de retransmitir (ms)
#define RETRANS_ATRASO_MAX   150

// ACK
#define ACK_TIMEOUT_MS       1500    // espera por ACK antes de reenviar
#define MAX_REENVIOS         2
#define ACK_SO_PRIMEIRO_SALTO 1      // 1 = ACK so para mensagens vindas direto do autor (versao 2)

// Monitoramento
#define TIMEOUT_NO_MS        (3UL * (INTERVALO_BASE_MS + INTERVALO_JITTER_MS))
#define RELATORIO_MS         30000   // imprime a tabela da rede a cada 30 s

// Gateway (Serial2 para o ESP32 MQTT)
#define GW_RX_PIN            16
#define GW_TX_PIN            17

// =====================================================================
// ESTRUTURAS E VARIAVEIS GLOBAIS
// =====================================================================
uint8_t broadcastAddress[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
DHT dht(DHTPIN, DHTTYPE);

// Pacote recebido, guardado pelo callback para ser tratado no loop()
typedef struct {
  uint8_t mac[6];   // MAC de quem transmitiu (vizinho direto)
  int     rssi;     // forca do sinal
  int     len;
  char    dados[251];
} PacoteRecebido;

QueueHandle_t filaRecebidos;

// Memoria anti-eco: mensagens ja vistas
typedef struct {
  char          id[24];
  long          cont;      // contador (ou hash, para mensagens nao-JSON)
  unsigned long quando;
  bool          usado;
} MsgVista;
#define TAM_DEDUP 40
MsgVista vistas[TAM_DEDUP];
int proxVista = 0;

// Retransmissoes agendadas (com atraso aleatorio)
typedef struct {
  bool          ativo;
  unsigned long quando;
  int           len;
  uint8_t       dados[250];
} Agendado;
#define TAM_AGENDA 8
Agendado agenda[TAM_AGENDA];

// Tabela de nos conhecidos (monitoramento)
typedef struct {
  bool          usado;
  char          id[24];
  uint8_t       mac[6];    // ultimo vizinho que entregou a mensagem
  long          ultimoCont;
  float         temp;
  float         umid;
  int           rssi;
  int           ttl;       // ttl com que chegou (TTL_INICIAL = vizinho direto)
  long          recebidas;
  long          perdidas;
  unsigned long ultimoVisto;
  bool          online;
} NoRede;
#define TAM_NOS 20
NoRede nos[TAM_NOS];

// Envio dos proprios dados
long          contador = 0;
char          ultimaMsg[250];
int           ultimaMsgLen = 0;
unsigned long proximoEnvio = 0;
unsigned long ultimoEnvioProprio = 0;
int           reenvios = 0;
int           acksRecebidos = 0;
bool          esperandoAck = false;

// LED e diagnostico
unsigned long ledAte = 0;
bool          idDuplicado = false;
unsigned long ultimoRelatorio = 0;
unsigned long ultimaChecagem = 0;

// =====================================================================
// FUNCOES AUXILIARES
// =====================================================================
String macParaTexto(const uint8_t *mac) {
  char buf[18];
  snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return String(buf);
}

// LED sem travar o programa: acende agora e apaga sozinho no loop()
void piscarLED(unsigned long duracao) {
  digitalWrite(LED_PIN, HIGH);
  ledAte = millis() + duracao;
}

// --- Leitura de JSON simples (formato que nos mesmos montamos) ---
// Copia o texto de "chave":"valor" para 'saida'. Retorna false se nao achar.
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

// Le o numero de "chave":123.4 (ou null -> NAN). Retorna false se nao achar.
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

// Hash simples (FNV-1a) para mensagens que nao sao no nosso formato JSON
long hashDados(const uint8_t *dados, int len) {
  uint32_t h = 2166136261UL;
  for (int i = 0; i < len; i++) { h ^= dados[i]; h *= 16777619UL; }
  return (long)(h & 0x7FFFFFFF);
}

// --- Anti-eco ---
// Retorna true se a mensagem (id + cont) ja foi vista na janela de tempo.
// Se for nova, registra e retorna false.
bool jaVista(const char *id, long cont) {
  unsigned long agora = millis();
  for (int i = 0; i < TAM_DEDUP; i++) {
    if (vistas[i].usado && vistas[i].cont == cont &&
        strcmp(vistas[i].id, id) == 0 &&
        agora - vistas[i].quando < JANELA_DEDUP_MS) {
      return true;
    }
  }
  strncpy(vistas[proxVista].id, id, sizeof(vistas[proxVista].id) - 1);
  vistas[proxVista].id[sizeof(vistas[proxVista].id) - 1] = '\0';
  vistas[proxVista].cont = cont;
  vistas[proxVista].quando = agora;
  vistas[proxVista].usado = true;
  proxVista = (proxVista + 1) % TAM_DEDUP;
  return false;
}

// --- Envio ---
void enviarBroadcast(const uint8_t *dados, int len) {
  esp_now_send(broadcastAddress, dados, len);
}

// Agenda uma retransmissao com atraso aleatorio (evita colisao com
// os outros nos que receberam a mesma mensagem ao mesmo tempo)
void agendarRetransmissao(const uint8_t *dados, int len) {
  for (int i = 0; i < TAM_AGENDA; i++) {
    if (!agenda[i].ativo) {
      memcpy(agenda[i].dados, dados, len);
      agenda[i].len = len;
      agenda[i].quando = millis() + random(RETRANS_ATRASO_MIN, RETRANS_ATRASO_MAX);
      agenda[i].ativo = true;
      return;
    }
  }
  Serial.println("[MESH] Fila de retransmissao cheia, mensagem descartada");
}

// Envia ACK direto (unicast) para o MAC de quem transmitiu
void enviarAck(const uint8_t *macDestino, const char *dono, long cont) {
  char ack[120];
  int len = snprintf(ack, sizeof(ack),
                     "{\"tipo\":\"ack\",\"id\":\"%s\",\"para\":\"%s\",\"cont\":%ld}",
                     NODE_ID, dono, cont);

  if (!esp_now_is_peer_exist(macDestino)) {
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, macDestino, 6);
    peer.channel = CANAL_WIFI;
    peer.encrypt = false;
    if (esp_now_add_peer(&peer) != ESP_OK) {
      // Lista de peers cheia (limite ~20): manda em broadcast, o campo
      // "para" diz de quem e o ACK
      enviarBroadcast((uint8_t *)ack, len);
      return;
    }
  }
  esp_now_send(macDestino, (uint8_t *)ack, len);
}

// --- Saida do gateway ---
// Cada mensagem nova vai em uma linha JSON pela Serial2 (para o 2o ESP32)
// e pela USB com o prefixo "GW>" (para o script no notebook, que ignora
// as outras linhas de diagnostico).
#if MODO_GATEWAY
void saidaGateway(const char *linha) {
  Serial2.println(linha);
  Serial.print("GW>");
  Serial.println(linha);
}
#endif

// --- Monitoramento ---
NoRede *buscarNo(const char *id, bool criar) {
  for (int i = 0; i < TAM_NOS; i++) {
    if (nos[i].usado && strcmp(nos[i].id, id) == 0) return &nos[i];
  }
  if (!criar) return NULL;
  for (int i = 0; i < TAM_NOS; i++) {
    if (!nos[i].usado) {
      memset(&nos[i], 0, sizeof(NoRede));
      nos[i].usado = true;
      strncpy(nos[i].id, id, sizeof(nos[i].id) - 1);
      nos[i].ultimoCont = -1;
      return &nos[i];
    }
  }
  return NULL;  // tabela cheia
}

void atualizarNo(const char *id, long cont, float temp, float umid,
                 int rssi, int ttl, const uint8_t *mac) {
  NoRede *n = buscarNo(id, true);
  if (!n) return;

  if (n->ultimoCont >= 0) {
    if (cont > n->ultimoCont + 1) {
      n->perdidas += cont - n->ultimoCont - 1;   // buraco no contador
    } else if (cont < n->ultimoCont) {
      Serial.printf("[MONITOR] %s reiniciou (contador voltou para %ld)\n", id, cont);
    }
  }
  if (!n->online && n->ultimoCont >= 0) {
    Serial.printf("[MONITOR] %s voltou a responder\n", id);
  }
  n->ultimoCont  = cont;
  n->temp        = temp;
  n->umid        = umid;
  n->rssi        = rssi;
  n->ttl         = ttl;
  n->recebidas++;
  n->ultimoVisto = millis();
  n->online      = true;
  memcpy(n->mac, mac, 6);
}

void checarNosParados() {
  unsigned long agora = millis();
  for (int i = 0; i < TAM_NOS; i++) {
    if (nos[i].usado && nos[i].online && agora - nos[i].ultimoVisto > TIMEOUT_NO_MS) {
      nos[i].online = false;
      Serial.printf("[ALERTA] No %s parou de responder (sem dados ha %lu s)\n",
                    nos[i].id, (agora - nos[i].ultimoVisto) / 1000);
#if MODO_GATEWAY
      char st[80];
      snprintf(st, sizeof(st), "{\"tipo\":\"status\",\"id\":\"%s\",\"online\":0}", nos[i].id);
      saidaGateway(st);
#endif
    }
  }
}

void imprimirRelatorio() {
  unsigned long agora = millis();
  Serial.println();
  Serial.printf("=========== REDE (vista por %s) ===========\n", NODE_ID);
  Serial.println("ID          | status  | cont | temp | umid | RSSI | saltos | perdidas | visto ha");
  for (int i = 0; i < TAM_NOS; i++) {
    if (!nos[i].usado) continue;
    Serial.printf("%-11s | %-7s | %4ld | %4.1f | %4.1f | %4d | %6d | %8ld | %lus\n",
                  nos[i].id, nos[i].online ? "online" : "OFFLINE",
                  nos[i].ultimoCont, nos[i].temp, nos[i].umid, nos[i].rssi,
                  TTL_INICIAL - nos[i].ttl + 1, nos[i].perdidas,
                  (agora - nos[i].ultimoVisto) / 1000);
  }
  Serial.println("============================================\n");
}

// --- Envio dos proprios dados ---
void montarEEnviarProprios() {
  float temp = NAN, umid = NAN;
#if TEM_SENSOR
  temp = dht.readTemperature();
  umid = dht.readHumidity();
#endif

  contador++;
  char tTxt[12], uTxt[12];
  if (isnan(temp)) strcpy(tTxt, "null"); else snprintf(tTxt, sizeof(tTxt), "%.1f", temp);
  if (isnan(umid)) strcpy(uTxt, "null"); else snprintf(uTxt, sizeof(uTxt), "%.1f", umid);

  ultimaMsgLen = snprintf(ultimaMsg, sizeof(ultimaMsg),
      "{\"tipo\":\"dado\",\"id\":\"%s\",\"cont\":%ld,\"temp\":%s,\"umid\":%s,\"ttl\":%d}",
      NODE_ID, contador, tTxt, uTxt, TTL_INICIAL);

  if (isnan(temp) || isnan(umid)) {
    Serial.println("[DHT] Falha na leitura: enviando null (confira a ligacao do sensor)");
  }

  jaVista(NODE_ID, contador);  // registra a propria mensagem no anti-eco
  enviarBroadcast((uint8_t *)ultimaMsg, ultimaMsgLen);
  piscarLED(300);
  Serial.printf("[ENVIO] %s\n", ultimaMsg);

#if MODO_GATEWAY
  saidaGateway(ultimaMsg);   // o gateway tambem publica os proprios dados
#endif

  ultimoEnvioProprio = millis();
  esperandoAck = true;
  acksRecebidos = 0;
  reenvios = 0;
}

// =====================================================================
// CALLBACKS ESP-NOW (rodam na tarefa do Wi-Fi: so copiam e saem rapido)
// =====================================================================
void OnDataRecv(const esp_now_recv_info_t *info, const uint8_t *incomingData, int len) {
  PacoteRecebido p;
  if (len <= 0 || len > 250) return;
  memcpy(p.mac, info->src_addr, 6);
  p.rssi = info->rx_ctrl ? info->rx_ctrl->rssi : 0;
  p.len = len;
  memcpy(p.dados, incomingData, len);
  p.dados[len] = '\0';
  xQueueSend(filaRecebidos, &p, 0);  // se a fila estiver cheia, descarta
}

void OnDataSent(const wifi_tx_info_t *info, esp_now_send_status_t status) {
  // Para unicast (ACK), status indica se o vizinho recebeu no nivel do radio.
  // Para broadcast, sempre "sucesso" (ninguem confirma broadcast).
}

// =====================================================================
// TRATAMENTO DAS MENSAGENS RECEBIDAS (chamado no loop)
// =====================================================================
void tratarPacote(PacoteRecebido &p) {
  const char *json = p.dados;
  char tipo[12] = "", id[24] = "";

  // ---- Mensagem que nao esta no nosso formato JSON ----
  // (ex: struct de outro grupo). Mesmo assim e retransmitida 1 vez,
  // usando um hash do conteudo como "identidade" no anti-eco.
  if (json[0] != '{' || !jsonTexto(json, "tipo", tipo, sizeof(tipo)) ||
      !jsonTexto(json, "id", id, sizeof(id))) {
    long h = hashDados((uint8_t *)p.dados, p.len);
    if (!jaVista("?", h)) {
      Serial.printf("[MESH] Pacote fora do formato (%d bytes) de %s: retransmitindo\n",
                    p.len, macParaTexto(p.mac).c_str());
      agendarRetransmissao((uint8_t *)p.dados, p.len);
    }
    return;
  }

  // ---- ACK ----
  if (strcmp(tipo, "ack") == 0) {
    char para[24] = "";
    double cont = -1;
    jsonTexto(json, "para", para, sizeof(para));
    jsonNumero(json, "cont", &cont);
    if (strcmp(para, NODE_ID) == 0 && (long)cont == contador) {
      acksRecebidos++;
      esperandoAck = false;
      Serial.printf("[ACK] %s confirmou minha msg #%ld (MAC %s, RSSI %d)\n",
                    id, (long)cont, macParaTexto(p.mac).c_str(), p.rssi);
    } else if (strcmp(para, NODE_ID) == 0 && (long)cont < contador) {
      Serial.printf("[ACK] %s confirmou minha msg antiga #%ld\n", id, (long)cont);
    } else if (strcmp(para, NODE_ID) == 0) {
      Serial.printf("[ACK] %s confirmou a msg #%ld, que eu ainda nao enviei: ignorado\n",
                    id, (long)cont);
    } else {
      // ACK de uma mensagem de outro no que eu retransmiti
      Serial.printf("[ACK] %s confirmou a msg #%ld de %s (que eu retransmiti)\n",
                    id, (long)cont, para);
    }
    return;  // ACK nao e retransmitido nem confirmado
  }

  // ---- Status (enviado pelo gateway) ----
  if (strcmp(tipo, "dado") != 0) return;

  double cont = -1, temp = NAN, umid = NAN, ttl = 0;
  jsonNumero(json, "cont", &cont);
  jsonNumero(json, "temp", &temp);
  jsonNumero(json, "umid", &umid);
  jsonNumero(json, "ttl", &ttl);

  // ---- Mensagem com o MEU id ----
  if (strcmp(id, NODE_ID) == 0) {
    // Minha propria mensagem voltando por outro no: so ignora.
    // Mas se chegou com ttl cheio, veio direto de quem criou -> e OUTRO
    // aparelho usando o mesmo ID!
    if ((int)ttl == TTL_INICIAL && !idDuplicado) {
      idDuplicado = true;
      Serial.printf("[ALERTA] OUTRO no esta usando o ID %s (MAC %s)! Troque um dos IDs.\n",
                    NODE_ID, macParaTexto(p.mac).c_str());
    }
    return;
  }

  // ---- Confirma o recebimento para quem transmitiu (mesmo se repetida,
  //      assim quem reenviou para de reenviar) ----
  // Versao otimizada (ACK_SO_PRIMEIRO_SALTO 1): so confirma quando a mensagem
  // veio direto do autor (ttl cheio). Os repetidores nao esperam ACK, entao
  // confirmar cada copia retransmitida so gerava trafego: na simulacao com
  // 20 nos isso reduziu os ACKs de 256 para 21 por mensagem.
  if (!ACK_SO_PRIMEIRO_SALTO || (int)ttl == TTL_INICIAL) {
    enviarAck(p.mac, id, (long)cont);
  }

  // ---- Anti-eco ----
  if (jaVista(id, (long)cont)) {
    Serial.printf("[ECO] Msg #%ld de %s repetida (via %s): descartada\n",
                  (long)cont, id, macParaTexto(p.mac).c_str());
    return;
  }

  // ---- Mensagem nova ----
  Serial.printf("[RECEBIDO] %s #%ld | %.1f C | %.1f %% | via %s | RSSI %d | ttl %d\n",
                id, (long)cont, temp, umid, macParaTexto(p.mac).c_str(), p.rssi, (int)ttl);
  atualizarNo(id, (long)cont, temp, umid, p.rssi, (int)ttl, p.mac);

#if MODO_GATEWAY
  saidaGateway(json);  // repassa para o ESP32 MQTT e para o notebook (USB)
#endif

  // ---- Retransmite com ttl - 1 ----
  if ((int)ttl > 1) {
    char tTxt[12], uTxt[12], nova[250];
    if (isnan(temp)) strcpy(tTxt, "null"); else snprintf(tTxt, sizeof(tTxt), "%.1f", temp);
    if (isnan(umid)) strcpy(uTxt, "null"); else snprintf(uTxt, sizeof(uTxt), "%.1f", umid);
    int len = snprintf(nova, sizeof(nova),
        "{\"tipo\":\"dado\",\"id\":\"%s\",\"cont\":%ld,\"temp\":%s,\"umid\":%s,\"ttl\":%d}",
        id, (long)cont, tTxt, uTxt, (int)ttl - 1);
    agendarRetransmissao((uint8_t *)nova, len);
  } else {
    Serial.printf("[MESH] Msg #%ld de %s chegou com ttl 1: nao retransmite\n", (long)cont, id);
  }
}

// =====================================================================
// MODO DE TESTE COM UMA PLACA SO (MODO_TESTE_SERIAL = 1)
// Digite no Monitor Serial (final de linha "Nova linha") uma mensagem
// JSON; ela entra no mesmo caminho de uma mensagem recebida pelo radio,
// vinda de um vizinho falso com MAC AA:BB:CC:00:00:01.
// Atalhos: "ack" (confirma minha ultima mensagem) e "dup" (simula ID duplicado).
// =====================================================================
#if MODO_TESTE_SERIAL
char linhaTeste[251];
int  tamLinhaTeste = 0;

void lerTesteSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\r') continue;
    if (c != '\n') {
      if (tamLinhaTeste < 250) linhaTeste[tamLinhaTeste++] = c;
      continue;
    }
    linhaTeste[tamLinhaTeste] = '\0';

    // Atalhos de teste:
    //   ack -> ACK do vizinho falso para a minha ultima mensagem
    //   dup -> mensagem de outro aparelho usando o MEU ID
    if (strcmp(linhaTeste, "ack") == 0) {
      tamLinhaTeste = snprintf(linhaTeste, sizeof(linhaTeste),
          "{\"tipo\":\"ack\",\"id\":\"10-9\",\"para\":\"%s\",\"cont\":%ld}", NODE_ID, contador);
    } else if (strcmp(linhaTeste, "dup") == 0) {
      tamLinhaTeste = snprintf(linhaTeste, sizeof(linhaTeste),
          "{\"tipo\":\"dado\",\"id\":\"%s\",\"cont\":999,\"temp\":1.0,\"umid\":1.0,\"ttl\":%d}",
          NODE_ID, TTL_INICIAL);
    }

    if (tamLinhaTeste > 0) {
      PacoteRecebido p;
      const uint8_t macFalso[6] = {0xAA, 0xBB, 0xCC, 0x00, 0x00, 0x01};
      memcpy(p.mac, macFalso, 6);
      p.rssi = 0;
      p.len = tamLinhaTeste;
      memcpy(p.dados, linhaTeste, tamLinhaTeste + 1);
      Serial.printf("[TESTE] Simulando recebimento: %s\n", linhaTeste);
      tratarPacote(p);
    }
    tamLinhaTeste = 0;
  }
}
#endif

// =====================================================================
// SETUP
// =====================================================================
void setup() {
  Serial.begin(115200);
  delay(300);

  // Economia de energia (o radio precisa ficar ligado para retransmitir,
  // entao nao usamos deep sleep; reduzimos o consumo do resto)
  setCpuFrequencyMhz(80);
  btStop();

  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

#if TEM_SENSOR
  dht.begin();
#endif
#if MODO_GATEWAY
  Serial2.begin(115200, SERIAL_8N1, GW_RX_PIN, GW_TX_PIN);
#endif

  filaRecebidos = xQueueCreate(10, sizeof(PacoteRecebido));

  // Wi-Fi em modo estacao, sem conectar em roteador, no canal fixo
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_channel(CANAL_WIFI, WIFI_SECOND_CHAN_NONE);

  if (esp_now_init() != ESP_OK) {
    Serial.println("Erro ao iniciar ESP-NOW");
    return;
  }
  esp_now_register_recv_cb(OnDataRecv);
  esp_now_register_send_cb(OnDataSent);

  esp_now_peer_info_t peerInfo = {};
  memcpy(peerInfo.peer_addr, broadcastAddress, 6);
  peerInfo.channel = CANAL_WIFI;
  peerInfo.encrypt = false;
  if (esp_now_add_peer(&peerInfo) != ESP_OK) {
    Serial.println("Erro ao adicionar peer de broadcast");
    return;
  }

  randomSeed(esp_random());
  proximoEnvio = millis() + random(1000, INTERVALO_BASE_MS);

  Serial.println();
  Serial.printf("No %s iniciado | MAC %s | canal %d | %s\n",
                NODE_ID, WiFi.macAddress().c_str(), CANAL_WIFI,
                MODO_GATEWAY ? "MODO GATEWAY" : "modo no");
}

// =====================================================================
// LOOP
// =====================================================================
void loop() {
  unsigned long agora = millis();

  // 1) Trata tudo que chegou pelo radio
  PacoteRecebido p;
  while (xQueueReceive(filaRecebidos, &p, 0) == pdTRUE) {
    tratarPacote(p);
  }

#if MODO_TESTE_SERIAL
  // 1b) Teste com uma placa so: uma linha JSON digitada no Monitor Serial
  //     e tratada como se tivesse chegado pelo radio de um "vizinho falso"
  lerTesteSerial();
#endif

  // 2) Retransmissoes agendadas
  for (int i = 0; i < TAM_AGENDA; i++) {
    if (agenda[i].ativo && (long)(agora - agenda[i].quando) >= 0) {
      enviarBroadcast(agenda[i].dados, agenda[i].len);
      agenda[i].ativo = false;
      piscarLED(50);
      Serial.printf("[RETRANSMITIDO] %.*s\n", agenda[i].len, (char *)agenda[i].dados);
    }
  }

  // 3) Envio dos proprios dados em intervalo regular + aleatorio
#if TEM_SENSOR
  if ((long)(agora - proximoEnvio) >= 0) {
    montarEEnviarProprios();
    proximoEnvio = agora + INTERVALO_BASE_MS + random(0, INTERVALO_JITTER_MS);
  }

  // 4) Sem ACK? reenvia a mesma mensagem (mesmo contador)
  if (esperandoAck && agora - ultimoEnvioProprio > ACK_TIMEOUT_MS) {
    if (reenvios < MAX_REENVIOS) {
      reenvios++;
      enviarBroadcast((uint8_t *)ultimaMsg, ultimaMsgLen);
      piscarLED(300);
      ultimoEnvioProprio = agora;
      Serial.printf("[ACK] Nenhum ACK da msg #%ld: reenvio %d de %d\n",
                    contador, reenvios, MAX_REENVIOS);
    } else {
      esperandoAck = false;
      Serial.printf("[ACK] Msg #%ld sem confirmacao (nenhum vizinho por perto?)\n", contador);
    }
  }
#endif

  // 5) Monitoramento
  if (agora - ultimaChecagem > 2000) {
    checarNosParados();
    ultimaChecagem = agora;
  }
  if (agora - ultimoRelatorio > RELATORIO_MS) {
    imprimirRelatorio();
    ultimoRelatorio = agora;
  }

  // 6) LED
  if (idDuplicado) {
    digitalWrite(LED_PIN, (agora / 100) % 2);   // pisca rapido sem parar
  } else if (ledAte && (long)(agora - ledAte) >= 0) {
    digitalWrite(LED_PIN, LOW);
    ledAte = 0;
  }

  delay(5);
}
