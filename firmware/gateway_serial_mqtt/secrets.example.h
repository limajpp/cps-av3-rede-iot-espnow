// =====================================================================
//  secrets.example.h — MODELO das credenciais do gateway (ESP32 #2)
//
//  1. Copie este arquivo para "secrets.h" nesta mesma pasta.
//  2. Preencha com os dados reais.
//  3. NUNCA versione o secrets.h (ele ja esta no .gitignore).
// =====================================================================
#pragma once

// Wi-Fi 2,4 GHz e SEM pagina de login (use o roteador do celular)
#define WLAN_SSID       "NOME_DA_REDE"
#define WLAN_PASS       "SENHA_DA_REDE"

// Adafruit IO: usuario e AIO Key (icone de chave em io.adafruit.com)
#define AIO_USERNAME    "SEU_USUARIO_ADAFRUIT"
#define AIO_KEY         "SUA_CHAVE_AIO"
