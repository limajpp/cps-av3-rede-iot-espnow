// =============================================================================
//  config.h — Configuração do nó (edite ANTES de gravar em cada ESP32)
// =============================================================================
#pragma once

// ---------------------------------------------------------------------------
// Identificação do nó  ->  ID final = "<CODIGO_TURMA>-<NUMERO_NO>"  (ex.: "10-1")
// O número do nó é definido em conjunto com o professor.
// ---------------------------------------------------------------------------
#define CODIGO_TURMA   "10"   // TODO: confirmar código da turma
#define NUMERO_NO      1      // TODO: número atribuído pelo professor

// Papel do nó: 0 = nó comum (sensor + repetidor), 1 = coordenador (gateway)
#define IS_GATEWAY     0

// ---------------------------------------------------------------------------
// Rádio / ESP-NOW
// ---------------------------------------------------------------------------
// TODOS os nós da rede precisam estar no MESMO canal Wi-Fi.
#define WIFI_CHANNEL   1      // TODO: combinar canal com a turma

// ---------------------------------------------------------------------------
// Hardware
// ---------------------------------------------------------------------------
#define DHT_PIN        4      // GPIO ligado ao pino DATA do DHT
#define DHT_TYPE       DHT22  // DHT11 ou DHT22
#define LED_TX_PIN     2      // LED indicador de transmissão (LED onboard costuma ser GPIO 2)

// ---------------------------------------------------------------------------
// Temporização
// ---------------------------------------------------------------------------
// Intervalo base de envio + jitter aleatório (evita colisões de pacotes)
#define SEND_INTERVAL_MS   5000
#define SEND_JITTER_MS     2000

// Tempo sem notícias de um nó para considerá-lo "inativo" (monitoramento)
#define NODE_TIMEOUT_MS    30000
