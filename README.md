# Rede IoT com ESP-NOW — AV3 de Sistemas Ciberfísicos (Unifor)

Trabalho final (AV3) da disciplina de **Sistemas Ciberfísicos**: uma rede
**descentralizada** de nós **ESP32** que se comunicam via **ESP-NOW**. Cada nó lê
**temperatura e umidade** de um sensor **DHT11/DHT22** e envia essas leituras em
**JSON** para os outros nós. Todo nó também funciona como **repetidor (mesh)**,
retransmitindo o que recebe para aumentar o alcance. Um **nó coordenador
(gateway)** é o ponto de coleta das mensagens da rede.

> 📄 O resumo dos requisitos está abaixo; o PDF do enunciado é material do professor e **não** está versionado (repositório público).
> Este README é o nosso **painel de coordenação**: marquem os checkboxes e
> coloquem o nome de quem está responsável conforme forem avançando.

---

## Sumário

- [Visão geral da arquitetura](#visão-geral-da-arquitetura)
- [Formato das mensagens](#formato-das-mensagens)
- [Hardware](#hardware)
- [Como compilar e gravar](#como-compilar-e-gravar)
- [Estrutura do repositório](#estrutura-do-repositório)
- [TODO — o que falta fazer](#todo--o-que-falta-fazer)
- [Critérios de avaliação](#critérios-de-avaliação)
- [Dicas e armadilhas conhecidas](#dicas-e-armadilhas-conhecidas)
- [Equipe](#equipe)

---

## Visão geral da arquitetura

```
   [Nó 10-1] ──ESP-NOW──> [Nó 10-2] ──ESP-NOW──> [Nó 10-3]
       │  ▲                   │  ▲                   │
       │  └──── ACK ──────────┘  └──── ACK ──────────┘
       ▼
  (broadcast + retransmissão em cada nó, com bloqueio de duplicadas)
                              │
                              ▼
                    [Gateway / Coordenador]
                     coleta tudo e mostra
                     no Serial Monitor
```

- **Nó comum:** lê o DHT em intervalos regulares **com jitter aleatório**, envia o
  JSON por broadcast, pisca o LED de TX, retransmite mensagens novas de outros nós
  e responde **ACK** a quem enviou.
- **Gateway:** recebe tudo, registra/exibe e acompanha quais nós estão ativos
  (detecção de nós que pararam de responder).
- **Identificação:** `"<código da turma>-<número do nó>"`, por exemplo `10-1`. O
  número é definido **junto com o professor**.
- **Anti-loop:** cada nó guarda os pares `(id, contador)` já vistos e **descarta**
  as mensagens repetidas, além de usar um `ttl` (número máximo de saltos).

## Formato das mensagens

Os campos **obrigatórios** pelo enunciado são: **ID**, **contador de mensagens**,
**temperatura** e **umidade**. A proposta abaixo adiciona `tipo` e `ttl` para
viabilizar ACK e o controle de retransmissão.

> ⚠️ **O esquema precisa ser combinado com a TURMA INTEIRA**, já que nós de grupos
> diferentes fazem parte da mesma rede. Enquanto não estiver fechado, o formato
> abaixo é **provisório**.

**Dados (`DATA`):**

```json
{"tipo":"DATA","id":"10-1","contador":42,"temperatura":25.3,"umidade":61.0,"ttl":3}
```

**Confirmação (`ACK`):**

```json
{"tipo":"ACK","id":"10-2","ack_id":"10-1","ack_contador":42}
```

| Campo          | Tipo    | Descrição                                               |
|----------------|---------|---------------------------------------------------------|
| `tipo`         | string  | `DATA`, `ACK` (e futuramente `HEARTBEAT`, se adotarmos) |
| `id`           | string  | ID de **origem** da mensagem (`turma-número`)           |
| `contador`     | inteiro | Crescente, incrementado a cada leitura enviada          |
| `temperatura`  | float   | °C, lido do DHT                                         |
| `umidade`      | float   | %, lido do DHT                                          |
| `ttl`          | inteiro | Saltos restantes; decrementa a cada retransmissão       |

Limite do ESP-NOW: **250 bytes por pacote**. Mantenham as chaves curtas se
precisarem adicionar campos.

## Hardware

### Material (por nó)

| Item                                   | Qtd. | Observação                                              |
|----------------------------------------|------|---------------------------------------------------------|
| ESP32 DevKit (ESP32-WROOM-32)          | 1    | Mínimo de **2** no grupo para testar comunicação        |
| Sensor DHT22 (ou DHT11)                | 1    | DHT22 é mais preciso; DHT11 é mais barato               |
| LED (indicador de transmissão)         | 1    | Pode ser o LED onboard (GPIO 2) se a placa tiver        |
| Resistor 220 Ω – 330 Ω                 | 1    | Para o LED externo                                      |
| Resistor 10 kΩ                         | 1    | Pull-up do DATA do DHT (**dispensável em módulos** de 3 pinos, que já têm) |
| Protoboard                             | 1    |                                                         |
| Jumpers macho-macho / macho-fêmea      | ~6   |                                                         |
| Cabo micro-USB (ou USB-C) **de dados** | 1    | Cabo só de carga não grava a placa!                     |
| Power bank (opcional)                  | 1    | Para a demonstração com os nós espalhados pela sala     |

### Ligação

| DHT (módulo 3 pinos) | ESP32        |
|----------------------|--------------|
| `+` / VCC            | `3V3`        |
| `OUT` / DATA         | `GPIO 4`     |
| `-` / GND            | `GND`        |

| LED                         | ESP32                  |
|-----------------------------|------------------------|
| Anodo (perna longa)         | `GPIO 2` via resistor 220 Ω |
| Catodo (perna curta)        | `GND`                  |

Os pinos podem ser mudados em `firmware/no_espnow/config.h`.
**Evitem** GPIOs 6–11 (flash interna) e 34–39 (só entrada) para o LED.

## Como compilar e gravar

1. Instalar a **Arduino IDE 2.x**.
2. Em *Preferences → Additional boards manager URLs* adicionar:
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
3. *Boards Manager* → instalar **esp32 by Espressif Systems** (versão **3.x**).
4. *Library Manager* → instalar **DHT sensor library** (Adafruit) e aceitar a
   dependência **Adafruit Unified Sensor**.
5. Abrir `firmware/no_espnow/no_espnow.ino`.
6. Editar `config.h`: `CODIGO_TURMA`, `NUMERO_NO`, `IS_GATEWAY`, `WIFI_CHANNEL`,
   `DHT_TYPE` e pinos.
7. Placa: **ESP32 Dev Module** → selecionar a porta → **Upload**.
8. Serial Monitor em **115200 baud**.

> No Linux, se a porta não aparecer: adicionar o usuário ao grupo `dialout`
> (`sudo usermod -aG dialout $USER`, depois relogar). Algumas placas precisam
> do driver **CP210x** ou **CH340** no Windows/macOS.

Via CLI (opcional):

```bash
arduino-cli compile --fqbn esp32:esp32:esp32 firmware/no_espnow
arduino-cli upload  --fqbn esp32:esp32:esp32 -p /dev/ttyUSB0 firmware/no_espnow
```

## Estrutura do repositório

```
.
├── firmware/
│   └── no_espnow/          # Sketch único do nó (comum ou gateway via config.h)
│       ├── no_espnow.ino
│       └── config.h        # ID, papel, canal, pinos e tempos
├── docs/                   # Esquemáticos, fotos, relatório
├── LICENSE
└── README.md
```

Usamos **um único firmware** para todos os nós; o papel de gateway é escolhido
por `IS_GATEWAY` em `config.h`. Se ficar complexo, dá para separar depois em
`firmware/gateway/`.

---

## TODO — o que falta fazer

Coloquem o nome de quem pegou cada item ao lado (ex.: `— @fulano`).

### 0. Organização

- [ ] Definir os integrantes do grupo e preencher a seção [Equipe](#equipe)
- [ ] Dividir os itens abaixo entre os integrantes
- [ ] Adicionar todos como colaboradores do repositório
- [ ] Combinar a regra de trabalho no Git (branch por tarefa + Pull Request para `main`)
- [ ] Anotar a data da demonstração em sala: `__/__/____`

### 1. Hardware

- [ ] Conseguir/comprar os ESP32 (pelo menos **2** no grupo)
- [ ] Conseguir/comprar os sensores **DHT22** (ou DHT11) — um por nó
- [ ] Conseguir LEDs + resistores 220 Ω (e 10 kΩ se o DHT não for módulo)
- [ ] Protoboard, jumpers e **cabos USB de dados**
- [ ] Testar cada ESP32 isoladamente (sketch *Blink* + leitura do MAC)
- [ ] Testar cada DHT isoladamente (exemplo `DHTtester` da biblioteca)
- [ ] Montar o circuito de cada nó (DHT + LED) conforme [Ligação](#ligação)
- [ ] **Etiquetar cada placa** com o ID do nó e o MAC address
- [ ] Preencher a [tabela de nós](#tabela-de-nós) com MAC e ID
- [ ] Desenhar o esquemático (Fritzing / Wokwi / foto legível) e salvar em `docs/`
- [ ] Providenciar alimentação para a demo (power banks / cabos longos)
- [ ] Testar alcance entre placas na sala (e com obstáculos)

### 2. Ambiente de desenvolvimento

- [ ] Arduino IDE + core ESP32 3.x instalados em todas as máquinas
- [ ] Bibliotecas DHT instaladas
- [ ] Todos conseguem compilar e gravar o scaffold atual

### 3. Atividade 1 — Comunicação unidirecional

- [ ] Um ESP32 como transmissor e outro como receptor
- [ ] Envio e recebimento de mensagens simples
- [ ] Mensagens recebidas impressas no Serial Monitor

### 4. Atividade 2 — Bidirecional com ACK

- [ ] Cada ESP32 envia confirmação (ACK) após receber
- [ ] Exibir no Serial os **MACs** de quem envia e de quem recebe
- [ ] Configurar múltiplos ESP32 como nós com IDs distintos
- [ ] Evitar reenvio cíclico (cada nó processa cada mensagem só uma vez)

### 5. Firmware do nó (trabalho final)

- [ ] **ID** no formato `turma-número` vindo de `config.h` *(base pronta no scaffold — validar no hardware)*
- [ ] **Leitura do DHT** com tratamento de leitura inválida *(base pronta no scaffold — validar no hardware)*
- [ ] **JSON** com `id`, `contador`, `temperatura`, `umidade` *(base pronta no scaffold — formato provisório)*
- [ ] **Contador** crescente por mensagem enviada *(base pronta no scaffold — validar no hardware)*
- [ ] **Envio periódico com intervalo aleatório** (jitter) *(base pronta no scaffold — validar no hardware)*
- [ ] **LED** pisca a cada transmissão *(base pronta no scaffold — tornar não-bloqueante)*
- [ ] Mesmo **canal Wi-Fi** fixo em todos os nós *(base pronta no scaffold — validar no hardware)*
- [ ] **Parse do JSON** recebido (ArduinoJson ou parser simples)
- [ ] **Cache de mensagens vistas** `(id, contador)` — buffer circular
- [ ] **Bloqueio de duplicadas / anti-eco** (inclusive as próprias mensagens que voltam)
- [ ] **Retransmissão (relay)** de mensagens novas de outros nós, com `ttl`
- [ ] **ACK** para o nó que transmitiu (unicast para o MAC de origem — exige `esp_now_add_peer` dinâmico)
- [ ] **Retentativa** de envio quando não chega ACK (opcional, mas bom)
- [ ] Lógica para **evitar IDs duplicados** na rede (ex.: detectar mesmo `id` vindo de MACs diferentes e alertar)
- [ ] **Monitoramento**: tabela de nós com “último visto” e alerta quando passar de `NODE_TIMEOUT_MS`
- [ ] **Economia de energia**: avaliar modem sleep / light sleep (cuidado: o nó precisa continuar ouvindo para retransmitir)
- [ ] Respeitar o limite de **20 peers** do ESP-NOW (reaproveitar/remover peers de ACK)

### 6. Gateway / coordenador

- [ ] Modo gateway via `IS_GATEWAY = 1`
- [ ] Exibir as leituras de todos os nós de forma organizada no Serial
- [ ] Tabela de nós ativos / inativos (diagnóstico de falhas)
- [ ] (Opcional) Script no PC que lê a serial e gera gráfico / CSV
- [ ] (Opcional) Dashboard web ou envio para a nuvem

### 7. Integração com a turma

- [ ] Fechar com a turma o **esquema do JSON** (nomes das chaves, `tipo`, `ttl`, ACK)
- [ ] Fechar o **canal Wi-Fi** comum
- [ ] Receber do professor o **número de cada nó**
- [ ] Teste conjunto com nós de outros grupos antes da demo

### 8. Testes

- [ ] 2 nós lado a lado: envio, recepção e ACK
- [ ] 3+ nós em linha (A ↔ B ↔ C, A fora do alcance de C): retransmissão funcionando
- [ ] Verificar que **não há eco** (mensagens duplicadas não são retransmitidas)
- [ ] Desligar um nó e verificar se o monitoramento detecta
- [ ] Teste de estresse: vários nós enviando ao mesmo tempo

### 9. Entrega

- [ ] Código limpo e comentado (clareza conta na nota)
- [ ] Atualizar este README com o funcionamento final
- [ ] Fotos/vídeo dos nós montados em `docs/`
- [ ] Roteiro da **demonstração em sala** (quem fala o quê, ordem dos testes)
- [ ] Ensaio da demonstração

### Tabela de nós

| ID     | Responsável | MAC address         | Sensor | Papel   |
|--------|-------------|---------------------|--------|---------|
| `10-?` |             | `__:__:__:__:__:__` | DHT22  | Nó      |
| `10-?` |             | `__:__:__:__:__:__` | DHT22  | Gateway |

---

## Critérios de avaliação

- Implementação correta do protocolo **ESP-NOW** e comunicação entre os nós
- Identificação correta dos nós no formato **código-da-turma-número**
- Funcionamento da transmissão de mensagens **JSON** (temperatura, umidade e contador)
- **Bloqueio de retransmissão de mensagens duplicadas** (evitar eco)
- **Clareza do código** e estrutura do projeto
- **Demonstração funcional** do sistema em sala de aula

## Dicas e armadilhas conhecidas

- O Wi-Fi precisa estar em modo **STA** e no canal certo **antes** de `esp_now_init()`.
- **Todos os nós no mesmo canal.** Se um nó conectar num roteador, o canal muda junto.
- Alcance típico: ~30 m em ambiente interno, até ~200 m em área aberta. Paredes
  grossas e metal atrapalham; dá para ajustar a potência com `esp_wifi_set_max_tx_power()`.
- ESP-NOW aceita **no máximo 20 peers** cadastrados; broadcast (`FF:FF:FF:FF:FF:FF`)
  conta como um.
- Os callbacks do ESP-NOW rodam na **task do Wi-Fi**: façam o mínimo possível
  dentro deles (copiem o pacote para uma fila e processem no `loop()`).
- O status de envio no callback de **broadcast** sempre é “sucesso” — não serve de
  ACK; por isso o ACK precisa ser implementado na aplicação.
- O DHT22 só aceita uma leitura a cada ~2 s (DHT11: ~1 s).
- Assinaturas dos callbacks mudaram no core **3.x**. Exemplos antigos da internet
  (core 2.x) usam `onDataRecv(const uint8_t *mac, ...)` e não compilam.

## Documentos

- `docs/` — esquemáticos, fotos, diagramas e relatório. **Não** subam o PDF do enunciado (material do professor, repositório público).

## Equipe

| Nome | GitHub | Responsabilidades |
|------|--------|-------------------|
|      |        |                   |
|      |        |                   |
|      |        |                   |

## Licença

Distribuído sob a licença MIT. Veja [`LICENSE`](LICENSE).
