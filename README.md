# Rede IoT com ESP-NOW — AV3 de Sistemas Ciberfísicos (Unifor)

Trabalho final (AV3) da disciplina de **Sistemas Ciberfísicos Colaborativos**: uma
rede **descentralizada** de nós **ESP32** que se comunicam via **ESP-NOW**. Cada nó
lê **temperatura e umidade** de um sensor **DHT11** e envia essas leituras em
**JSON** para os outros nós. Todo nó também funciona como **repetidor (mesh)**,
retransmitindo o que recebe para aumentar o alcance. Um **gateway** coleta as
mensagens da rede e as publica no **Adafruit IO** via **MQTT**.

> 🤝 **Código padronizado da turma.** O firmware deste repositório é o código
> compartilhado pela **Equipe 04 (Kassio Arruda e Leonardo Maia)** e adotado por
> **todas as equipes**, para que no dia da apresentação as placas formem uma única
> rede funcional, que também recebe os dados transmitidos pelo professor.
> **Não alterem o protocolo** (nomes dos campos do JSON, canal, TTL): uma placa
> com formato diferente continua sendo retransmitida, mas ninguém consegue ler os
> dados dela.
>
> 📄 O PDF do enunciado e o guia de uso da turma **não** estão versionados
> (repositório público). Este README é o nosso **painel de coordenação**: marquem os
> checkboxes e coloquem o nome de quem está responsável.

---

## Sumário

- [Visão geral da arquitetura](#visão-geral-da-arquitetura)
- [Formato das mensagens (padrão da turma)](#formato-das-mensagens-padrão-da-turma)
- [Hardware](#hardware)
- [Como compilar e gravar](#como-compilar-e-gravar)
- [Configuração](#configuração)
- [Gateway e Adafruit IO](#gateway-e-adafruit-io)
- [O que aparece no Monitor Serial](#o-que-aparece-no-monitor-serial)
- [Estrutura do repositório](#estrutura-do-repositório)
- [TODO — o que falta fazer](#todo--o-que-falta-fazer)
- [Roteiro da demonstração](#roteiro-da-demonstração)
- [Testes de alcance (para o relatório)](#testes-de-alcance-para-o-relatório)
- [Critérios de avaliação](#critérios-de-avaliação)
- [Dicas e problemas comuns](#dicas-e-problemas-comuns)
- [Equipe](#equipe)

---

## Visão geral da arquitetura

```
 CAMADA DE BORDA                                                 CAMADA DE NUVEM
 ───────────────────────────────────────────────────────────    ─────────────────────
 [Nó A] ⇄ [Nó B] ⇄ [Nó C] ⇄ ...      (ESP-NOW, broadcast, canal 1)
    │ cada nó: lê DHT11, envia JSON, retransmite (TTL),
    │ responde ACK, descarta duplicadas e monitora a rede
    ▼
 [ESP32 #1 do gateway]  ──Serial2 (fio TX17→RX16)──>  [ESP32 #2 do gateway] ──Wi-Fi/MQTT──> Adafruit IO
  no_mesh_espnow                                        gateway_serial_mqtt                 (feeds + dashboard)
  MODO_GATEWAY 1
```

- **Nó comum (`no_mesh_espnow`):** lê o DHT11 a cada **10 s + 0–5 s aleatórios**,
  envia o JSON por broadcast, retransmite mensagens novas dos outros nós (com
  atraso aleatório de 20–150 ms e TTL decrementado), responde **ACK** a quem
  entregou a mensagem e reenvia a própria mensagem (até 2×) se não receber ACK.
- **Anti-eco:** cada nó guarda os pares `(id, cont)` vistos nos últimos 30 s e
  descarta repetições; o `ttl` (5 saltos) garante que nada circule para sempre.
  Pacotes fora do formato JSON (ex.: struct de outro código) são retransmitidos
  **uma vez**, identificados por um hash do conteúdo.
- **Monitoramento:** tabela de nós com último contador, RSSI, saltos e mensagens
  perdidas (buracos no contador); alerta quando um nó fica **45 s** sem dados e
  quando ele volta. Detecta **ID duplicado** (LED pisca rápido sem parar).
- **Energia:** CPU a 80 MHz e Bluetooth desligado. O rádio fica ligado porque o
  nó precisa ouvir para retransmitir (por isso não há deep sleep).
- **Gateway em duas placas:** o ESP-NOW exige canal fixo, mas ao conectar num
  roteador o ESP32 é obrigado a usar o canal dele. Por isso o ESP32 #1 fica só no
  ESP-NOW e repassa cada mensagem nova pela Serial2; o ESP32 #2 fica só no Wi-Fi e
  publica no Adafruit IO.
- **Identificação:** `"<código da turma>-<número>"`, por exemplo `10-7`. O número
  é definido **junto com o professor** e conferido na lista da turma.

## Formato das mensagens (padrão da turma)

**Dados** (enviado por broadcast; `ttl` diminui a cada retransmissão):

```json
{"tipo":"dado","id":"10-7","cont":12,"temp":25.0,"umid":60.0,"ttl":5}
```

**Confirmação** (unicast para o MAC do vizinho que entregou a mensagem):

```json
{"tipo":"ack","id":"<quem confirma>","para":"<dono da msg>","cont":12}
```

**Status** (só na Serial2, do ESP32 #1 para o #2 do gateway):

```json
{"tipo":"status","id":"10-7","online":0}
```

| Campo  | Tipo           | Descrição                                                   |
|--------|----------------|-------------------------------------------------------------|
| `tipo` | string         | `dado`, `ack` ou `status`                                   |
| `id`   | string         | ID de **origem** (`turma-número`); no ACK, quem confirma    |
| `cont` | inteiro        | Contador crescente de mensagens do nó de origem             |
| `temp` | float ou `null`| °C, lido do DHT11 (`null` se a leitura falhar)              |
| `umid` | float ou `null`| %, lido do DHT11 (`null` se a leitura falhar)               |
| `ttl`  | inteiro        | Saltos restantes (começa em 5)                              |
| `para` | string         | Só no ACK: dono da mensagem confirmada                      |

Limite do ESP-NOW: **250 bytes por pacote**. O JSON é montado e lido pelo próprio
código, sem biblioteca externa.

## Hardware

### Material (por nó)

| Item                                   | Qtd. | Observação                                              |
|----------------------------------------|------|---------------------------------------------------------|
| ESP32 DevKit (ESP32-WROOM-32)          | 1    | Mínimo de **2** no grupo para testar; gateway usa mais 2 |
| Módulo DHT11 de 3 pinos                | 1    | Padrão da turma (`DHTTYPE DHT11`)                       |
| LED (indicador de transmissão)         | 1    | Pode ser o LED azul da placa (GPIO 2)                   |
| Resistor 220 Ω – 1 kΩ                  | 1    | Para o LED externo                                      |
| Resistor 10 kΩ                         | 1    | Só para DHT de 4 pinos (o módulo de 3 pinos já tem)     |
| Protoboard e jumpers                   | –    |                                                         |
| Cabo USB **de dados**                  | 1    | Cabo só de carga não grava a placa!                     |
| Power bank                             | 1    | Para os testes de alcance e a demonstração              |

### Ligação

| De                         | Para                                  |
|----------------------------|---------------------------------------|
| `3V3` do ESP32             | Linha lateral `+` da protoboard       |
| `GND` do ESP32             | Linha lateral `-` da protoboard       |
| DHT11 `S` (sinal)          | `GPIO 4`                              |
| DHT11 `+` / `-`            | Linhas `+` / `-` (as **mesmas** do ESP32) |
| LED anodo (perna maior)    | `GPIO 2`                              |
| LED catodo (perna menor)   | Resistor → linha `-`                  |

**Gateway:** `GPIO 17 (TX2)` do ESP32 #1 → `GPIO 16 (RX2)` do ESP32 #2, e `GND` ↔ `GND`.

Use **3V3**, não 5V. Leiam as marcações `S`, `+`, `-` do sensor antes de ligar
(inverter pode queimá-lo). As linhas laterais de um lado da protoboard **não** se
ligam às do outro lado — esse erro causa `"temp":null`.

## Como compilar e gravar

1. Instalar a **Arduino IDE 2.x**.
2. *Boards Manager* → instalar **esp32 by Espressif Systems**, versão **3.x**
   (o código da turma foi compilado com a **3.3.12**; a 2.x não compila).
3. *Library Manager* → instalar:
   - **DHT sensor library** (Adafruit), aceitando *Instalar tudo* (traz a
     **Adafruit Unified Sensor**);
   - **Adafruit MQTT Library** (só para o ESP32 #2 do gateway).
4. Ferramentas: **ESP32 Dev Module**, porta COM correta, **Upload Speed: 115200**
   (evita o erro *Checksum error*).
5. Abrir `firmware/no_mesh_espnow/no_mesh_espnow.ino` e ajustar a
   [configuração](#configuração).
6. **Carregar**. Se travar em `Connecting....`, segurar o botão **BOOT**.
7. Monitor Serial em **115200 baud**, final de linha **"Nova linha"**. Apertar
   **EN/RST**: a primeira linha mostra o ID e o **MAC** (anotem para o relatório).

Via CLI (opcional):

```bash
arduino-cli compile --fqbn esp32:esp32:esp32 firmware/no_mesh_espnow
arduino-cli upload  --fqbn esp32:esp32:esp32 -p COM3 firmware/no_mesh_espnow
```

## Configuração

No topo de `no_mesh_espnow.ino`:

```cpp
#define NODE_ID          "10-1"            // ID único da placa (PROVISÓRIO, ver abaixo)
#define ID_CONFIGURADO   1                 // trava de segurança: 0 impede a compilação
#define MODO_GATEWAY     0                 // 1 só no ESP32 #1 do gateway
#define TEM_SENSOR       1                 // 0 se a placa não tiver DHT11 (só retransmite)
#define MODO_TESTE_SERIAL 0                // 1 só para testar com uma placa (ver abaixo)
#define CANAL_WIFI       1                 // NÃO mude: todos os nós no mesmo canal
```

No código da turma o ID vem como `TROQUE_ESTE_ID` com `ID_CONFIGURADO 0`, o que
**impede a compilação de propósito**: duas placas com o mesmo ID atrapalham a rede
da turma inteira. Neste repositório já deixamos **`10-1` como ID provisório**, só
para o código compilar nos testes.

> ⚠️ **Troquem o `10-1` pelo número dado pelo professor antes do teste conjunto
> com a turma e da apresentação**, e confiram na lista da turma que ninguém usa o
> mesmo. Se a equipe tiver mais de uma placa, cada uma precisa de um ID diferente
> (ex.: `10-7` e `10-7b`) — gravem a segunda placa com o ID dela sem fazer commit,
> e anotem todos na [tabela de nós](#tabela-de-nós).

### Teste com uma placa só (`MODO_TESTE_SERIAL 1`)

O que for digitado no Monitor Serial é tratado como mensagem de um vizinho falso
(`10-9`, MAC `AA:BB:CC:00:00:01`):

| Digitar                                                                 | Resultado esperado             |
|-------------------------------------------------------------------------|--------------------------------|
| `{"tipo":"dado","id":"10-9","cont":1,"temp":28.0,"umid":70.0,"ttl":5}`  | `[RECEBIDO]` e `[RETRANSMITIDO]` |
| A mesma linha de novo (em menos de 30 s)                                | `[ECO]` — descartada           |
| `{"tipo":"dado","id":"10-9","cont":3,"temp":28.5,"umid":70.0,"ttl":1}`  | Recebe, mas não retransmite    |
| `ack` (logo depois de um `[ENVIO]`)                                     | `[ACK] 10-9 confirmou...`      |
| `dup`                                                                   | Alerta de ID duplicado         |

## Gateway e Adafruit IO

| Placa    | Código                 | Configuração                                           |
|----------|------------------------|--------------------------------------------------------|
| ESP32 #1 | `no_mesh_espnow`       | `MODO_GATEWAY 1` (e `TEM_SENSOR 0` se não tiver DHT11) |
| ESP32 #2 | `gateway_serial_mqtt`  | Credenciais em `secrets.h` (ver abaixo)                |

1. Criar conta em [io.adafruit.com](https://io.adafruit.com) e copiar o usuário e
   a **AIO Key** (ícone de chave).
2. Em `firmware/gateway_serial_mqtt/`, copiar `secrets.example.h` para
   **`secrets.h`** e preencher Wi-Fi e Adafruit IO. O `secrets.h` está no
   `.gitignore` — **nunca** coloquem a AIO Key no repositório nem no WhatsApp.
   *(Essa separação é a única mudança no gateway em relação ao código da turma.)*
3. Wi-Fi precisa ser **2,4 GHz e sem página de login** — o da universidade não
   serve; usem o roteador do celular.
4. Os feeds são criados na primeira publicação: `<id>-temp`, `<id>-umid` (ex.:
   `10-7-temp`) e `rede-status`.
5. Montar um **Dashboard** com um gráfico de linha por feed e um bloco de texto
   para o `rede-status`.

**Limites da conta grátis:** 30 publicações/minuto (o gateway publica uma a cada
2,5 s) e **10 feeds** — com 2 feeds por nó + 1 de status, **cabem só 4 nós** no
painel.

> ✅ O gateway e o dashboard da apresentação já foram montados por outra pessoa da
> turma; esta seção fica como referência.

Teste com uma placa só: gravar o `gateway_serial_mqtt`, abrir o Monitor Serial e
colar `{"tipo":"dado","id":"10-7","cont":1,"temp":30.5,"umid":60.0,"ttl":5}`.

## O que aparece no Monitor Serial

| Mensagem                      | Significado                                                       |
|-------------------------------|-------------------------------------------------------------------|
| `[ENVIO]`                     | Enviou os próprios dados (a cada 10–15 s); LED pisca longo        |
| `[RECEBIDO]`                  | Mensagem nova de outro nó, com MAC de quem entregou, RSSI e TTL   |
| `[RETRANSMITIDO]`             | Repassou a mensagem com TTL − 1; LED pisca curto                  |
| `[ECO]`                       | Cópia repetida descartada (anti-eco funcionando)                  |
| `[ACK] ... confirmou`         | Um vizinho confirmou o recebimento                                |
| `[ACK] Nenhum ACK ... reenvio`| Ninguém confirmou; reenvia até 2× (normal com a placa sozinha)    |
| `[ALERTA] ... parou de responder` | Nó ficou mais de 45 s sem dados                               |
| `[MONITOR] ... voltou a responder` | O nó voltou                                                  |
| `[DHT] Falha na leitura`      | Sensor não respondeu (ver [problemas comuns](#dicas-e-problemas-comuns)) |
| Tabela `REDE` (a cada 30 s)   | Nós conhecidos: status, contador, temp, umid, RSSI, saltos, perdidas |

## Estrutura do repositório

```
.
├── firmware/
│   ├── no_mesh_espnow/            # Nó da rede (e ESP32 #1 do gateway com MODO_GATEWAY 1)
│   │   └── no_mesh_espnow.ino
│   └── gateway_serial_mqtt/       # ESP32 #2 do gateway: Serial2 -> MQTT -> Adafruit IO
│       ├── gateway_serial_mqtt.ino
│       └── secrets.example.h      # Modelo das credenciais (copiar para secrets.h)
├── docs/                          # Esquemáticos, fotos, prints e relatório
├── LICENSE
└── README.md
```

A IDE exige que cada `.ino` fique numa pasta com o mesmo nome — não renomeiem.

---

## TODO — o que falta fazer

Coloquem o nome de quem pegou cada item ao lado (ex.: `— @fulano`). Situação
atualizada em 08/12/2026 a partir dos testes registrados no relatório.

### 0. Organização

- [x] Preencher a seção [Equipe](#equipe) e a capa do relatório
- [ ] Adicionar todos como colaboradores do repositório
- [ ] Anotar a data da demonstração em sala: `__/__/____`

### 1. Hardware

- [x] 2 ESP32, 2 módulos **DHT11**, LEDs + resistores de 330 Ω, protoboards e cabos
- [x] Circuito dos dois nós montado conforme [Ligação](#ligação)
- [x] Foto da montagem com os componentes identificados (está no relatório)
- [x] Copiar fotos e prints do relatório para `docs/`
- [x] Preencher a [tabela de nós](#tabela-de-nós) com os MACs
- [ ] **Etiquetar cada placa** com o ID e o MAC
- [ ] Power banks carregados para a demo

### 2. Ambiente

- [x] Arduino IDE 2.3.11 + core ESP32 **3.x** + bibliotecas DHT
- [x] Compilar e gravar o `no_mesh_espnow` nas duas placas

### 3. Firmware (código da turma)

O código padronizado já implementa todos os requisitos de software do enunciado,
**inclusive a detecção de ID duplicado** — não há código a escrever.

- [ ] Receber o **número do nó** do professor e conferir na lista da turma que não se repete
      (`10-1` é o exemplo do próprio enunciado: risco alto de outra equipe usar o mesmo)
- [ ] Trocar o `NODE_ID` provisório (`10-1`/`10-2`) pelos definitivos e regravar
- [x] Testar com uma placa só
- [ ] Conferir que **as duas** placas estão gravadas com `MODO_TESTE_SERIAL 0` (já é o valor no repositório)

| Requisito do enunciado                     | Onde está no código                        | Validado? |
|--------------------------------------------|--------------------------------------------|-----------|
| ID `turma-número` único                    | `NODE_ID` + trava `ID_CONFIGURADO`          | [x] (IDs provisórios) |
| JSON com ID, contador, temperatura, umidade| `montarEEnviarProprios()`                   | [x]       |
| Envio em intervalos regulares + aleatórios | `loop()` passo 3 (`INTERVALO_*`)            | [x]       |
| Retransmissão (mesh)                       | `tratarPacote()` + `agendarRetransmissao()` | [x] 1 salto; multi-salto na aula |
| Bloqueio de duplicadas (anti-eco)          | `jaVista()` + `ttl`                         | [x]       |
| ACK para quem transmitiu                   | `enviarAck()` + reenvio no `loop()` passo 4 | [x]       |
| Evitar IDs duplicados                      | Alerta em `tratarPacote()` + LED            | [ ] testar na aula |
| Detecção de nó que parou                   | `checarNosParados()` + tabela `REDE`        | [x]       |
| Economia de energia                        | `setCpuFrequencyMhz(80)` + `btStop()`       | [x]       |
| LED de transmissão                         | `piscarLED()` (não bloqueante)              | [x]       |

### 4. Atividades práticas do enunciado

- [x] **Atividade 1:** um ESP32 transmite, outro recebe (10-2 ainda sem sensor recebendo do 10-1)
- [x] **Atividade 2:** ACK e **MACs** no Serial (Figuras 5 e 6 do relatório)
- [x] `[ECO]` aparecendo (duplicadas não são retransmitidas)
- [x] Nó desligado aparece como `OFFLINE` e volta a `online`
- [ ] 3+ placas em linha: mensagens chegando com **saltos ≥ 2** — **na aula, com as placas da turma**
- [ ] (Opcional) Investigar o ACK que só chega depois do 1º reenvio

### 5. Gateway e nuvem

O gateway e o dashboard do Adafruit IO da turma já foram montados por outra
pessoa — **não precisamos de conta nem de `secrets.h`**.

- [ ] Na aula: ver os feeds dos nossos IDs no dashboard e tirar print para o relatório

### 6. Integração com a turma

- [ ] Confirmar a lista de IDs da turma (ninguém repetido)
- [x] `CANAL_WIFI 1` e o formato de JSON da turma (código sem alterações)
- [ ] Teste conjunto com os nós das outras equipes (na aula)

### 7. Relatório

Antes da aula:

- [x] Nomes da equipe na capa
- [x] Link do repositório no lugar de `[inserir link]`
- [x] Seção 3: parágrafo sobre a **detecção de ID duplicado**
- [x] Seção 3: canal (`CANAL_WIFI 1`) e por que não há light/deep sleep
- [ ] Atualizar o sumário no Google Docs (clicar nele → ↻)
- [ ] (Opcional) Figura 1 sem “(projeto da turma)”
- [ ] Se os IDs mudarem: avisar que `10-1`/`10-2` foram provisórios nos testes iniciais

Depois da aula:

- [ ] Resultados: prints e um parágrafo sobre o **gateway/dashboard**, a **retransmissão
      com saltos ≥ 2** e o **alerta de ID duplicado**
- [ ] Apagar “não foi testada nas duas placas desta equipe” (3.3) e “o alcance em múltiplos
      saltos não foi testado” (Análise); tirar “apenas dois nós” e “ausência de teste do
      gateway” das limitações da conclusão
- [ ] Atualizar o sumário (Ctrl+A, F9) e exportar

### 8. Apresentação

- [ ] Ensaiar o [roteiro da demonstração](#roteiro-da-demonstração)

### Tabela de nós

| ID     | Responsável | MAC address         | Sensor | Papel   |
|--------|-------------|---------------------|--------|---------|
| `10-1` *(provisório)* |  | `4C:C3:82:E5:18:38` | DHT11  | Nó      |
| `10-2` *(provisório)* |  | `38:3E:51:6F:EC:40` | DHT11  | Nó      |

---

## Roteiro da demonstração

**Antes de sair de casa:** IDs definitivos gravados, `MODO_TESTE_SERIAL 0` nas duas
placas, teste rápido com as duas juntas, power banks carregados, notebook com a IDE e
o sketch abertos, Serial Monitor em 115200.

1. **Montagem (1 min)** — ESP32, DHT11 no GPIO 4, LED no GPIO 2 com 330 Ω; dizer os IDs
   no formato turma-número.
2. **Nó sozinho** — `[ENVIO]` com o JSON (`id`, `cont`, `temp`, `umid`, `ttl`), contador
   subindo, LED piscando, intervalo de 10–15 s; sem vizinho → `Nenhum ACK` e reenvio.
3. **Dois nós** — ligar o segundo: `[RECEBIDO]`, `[ACK] ... confirmou` com o MAC,
   `[ECO] ... descartada` (critério “bloqueio de duplicadas”), `[RETRANSMITIDO]` com
   `ttl` 5 → 4, tabela `REDE`.
4. **Rede da turma** — juntar às placas das outras equipes: outros IDs na tabela; afastar
   um nó e mostrar **saltos ≥ 2**. **Print.**
5. **Gateway** — nossos feeds (`<id>-temp`, `<id>-umid`) no dashboard da turma. **Print.**
6. **Falha** — desligar um nó, esperar ~45 s: `[ALERTA] ... parou de responder` e
   `OFFLINE` (e o `rede-status` no dashboard); religar → `voltou a responder`.
7. **ID duplicado** — regravar uma placa com o ID da outra: a que ficou intacta mostra
   `[ALERTA] OUTRO no esta usando o ID ...` com o MAC da outra e o LED pisca rápido.
   Regravar com o ID certo. **Print.** Plano B se faltar tempo: placa com
   `MODO_TESTE_SERIAL 1` e digitar `dup`.
8. **Fechamento (1 min)** — economia de energia (80 MHz, Bluetooth desligado),
   resultados de alcance, limitações (atraso do ACK) e próximos passos.

---

## Testes de alcance (para o relatório)

Duas placas com IDs diferentes e `MODO_TESTE_SERIAL 0`, mesma altura, uma no
power bank e outra no notebook. Em cada distância, esperar **duas tabelas REDE**
(~1 min) e anotar o RSSI e as perdidas. Se a placa aparecer como `OFFLINE`, essa é
a distância limite. Por volta de −50 dBm o sinal é forte; abaixo de −85 dBm
começam as perdas. Tirem foto de cada local.

**Resultados obtidos** (recebidos pelo nó 10-2; distâncias aproximadas — ver relatório):

| Teste | Condição                                         | RSSI (dBm)  | Perdidas | Status |
|-------|--------------------------------------------------|-------------|----------|--------|
| Referência | Lado a lado                                 | −33 a −18   | 0        | online |
| 1: linha reta | Cerca de 5 m                             | −83 a −75   | 0        | online |
| 2: obstáculo | Cerca de 7 m, fora do quarto e depois de uma sala | −97 a −92 | 1 | online |

- [ ] (Opcional) Repetir em distâncias medidas e com uma 3ª placa como repetidor

## Critérios de avaliação

- Implementação correta do protocolo **ESP-NOW** e comunicação entre os nós
- Identificação correta dos nós no formato **código-da-turma-número**
- Funcionamento da transmissão de mensagens **JSON** (temperatura, umidade e contador)
- **Bloqueio de retransmissão de mensagens duplicadas** (evitar eco)
- **Clareza do código** e estrutura do projeto
- **Demonstração funcional** do sistema em sala de aula

## Dicas e problemas comuns

| Problema                                    | Solução                                                                 |
|---------------------------------------------|-------------------------------------------------------------------------|
| `#error "Troque o NODE_ID..."`              | `ID_CONFIGURADO` está em `0`: conferir o `NODE_ID` e pôr `1`            |
| `Checksum error` / falha ao gravar          | Upload Speed 115200, segurar BOOT, trocar cabo/porta; tirar fios dos GPIOs 2 e 5 ao gravar |
| `"temp":null` / `[DHT] Falha na leitura`    | Conferir alimentação e sinal no GPIO 4; a 1ª leitura pode falhar        |
| `fatal error: secrets.h`                    | Copiar `secrets.example.h` para `secrets.h` (só no gateway)             |
| Nenhum `[RECEBIDO]` com duas placas         | IDs diferentes? Ambas com `CANAL_WIFI 1`? Ambas com `no_mesh_espnow`?   |
| LED piscando rápido sem parar               | ID duplicado: trocar o `NODE_ID` de uma das placas e apertar EN/RST     |
| Gateway não conecta                         | Wi-Fi 2,4 GHz sem página de login; conferir usuário e AIO Key           |
| `Multiple libraries were found for "WiFi.h"`| Só um aviso, pode ignorar                                               |

- Alcance típico: ~30 m em ambiente interno, até ~200 m em área aberta; paredes
  grossas e metal atrapalham.
- ESP-NOW aceita **no máximo 20 peers**; quando a lista enche, o código manda o ACK
  por broadcast (o campo `para` diz de quem é).
- Os callbacks do ESP-NOW só copiam o pacote para uma fila; o tratamento é no `loop()`.
- O status de envio de **broadcast** é sempre “sucesso” — por isso o ACK é feito
  na aplicação.

## Equipe

| Nome                                 | GitHub     |
|--------------------------------------|------------|
| João Pedro Cavalcante Araripe e Lima | `limajpp`  |
| Tiago Pascoal Vieira                 |            |

## Créditos

Firmware (`no_mesh_espnow` e `gateway_serial_mqtt`) escrito pela **Equipe 04 —
Kassio Arruda e Leonardo Maia** e padronizado pela turma. A única alteração local é
a leitura das credenciais do gateway a partir de `secrets.h`, além do `NODE_ID`
provisório já preenchido no nó.

## Licença

Distribuído sob a licença MIT. Veja [`LICENSE`](LICENSE). O código da turma pertence
aos seus autores; confirmem com eles antes de redistribuí-lo fora da disciplina.
