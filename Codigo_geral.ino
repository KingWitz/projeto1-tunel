#define THINGER_SERIAL_DEBUG
#define _DISABLE_TLS_
#include <WiFi.h>
#include <ThingerESP32.h>
#include <DHT.h>
#include <ESP32Servo.h>        // Library Manager: "ESP32Servo" (usar versão recente, compatível com ESP32-C6)
#include <SPI.h>
#include <Adafruit_GFX.h>     // Library Manager: "Adafruit GFX Library"
#include <Adafruit_ST7735.h>  // Library Manager: "Adafruit ST7735 and ST7789 Library"

// 1. Dados do Thinger.io
//    Gera uma credencial NOVA no Thinger.io (a antiga ficou exposta) e cola aqui.
#define USERNAME "King_Witz"
#define DEVICE_ID "esp32_tunel"
#define DEVICE_CREDENTIAL "COLA_AQUI_A_CREDENCIAL_NOVA"

// 2. Dados do hotspot do telemóvel (banda 2,4 GHz)
#define WIFI_SSID "COLA_AQUI_O_SSID"
#define WIFI_PASSWORD "COLA_AQUI_A_PASSWORD"

// 3. Definição de Pinos (ESP32-C6)
const int PIN_MQ2_ANALOG    = 0;   // Saída analógica do MQ-2 (ADC1)
#define DHTPIN                1    // Sensor DHT22 / AM2302
#define DHTTYPE               DHT22

const int PINO_VENTOINHA    = 2;   // Sinal digital ON/OFF para o TIP120 da ventoinha (via resistência 1 kΩ)
const int PINO_BUZZER       = 5;   // Pino S do buzzer
const int PINO_LED_EMERG    = 6;   // LED de emergência
const int PINO_SEM_VERDE    = 7;   // Semáforo: Verde
const int PINO_SEM_VERMELHO = 18;  // Semáforo: Vermelho

const int PIN_IV_ENTRADA    = 21;  // Sensor IV Entrada
const int PIN_IV_SAIDA      = 15;  // Sensor IV Saída (GPIO15 = pino de strapping + LED de estado da placa: se der leituras estranhas, muda este sensor de pino)
const int PINO_BOTAO_EMERG  = 22;  // Botão físico de emergência (entre GPIO 22 e GND)

// NOVOS BOTÕES (cada um entre o GPIO e GND, usam INPUT_PULLUP)
// Na ESP32-C6 Super Mini são os pinos "TX" (GPIO16) e "RX" (GPIO17).
// Só ficam livres se em Ferramentas -> "USB CDC On Boot" estiver ATIVADO (o Serial passa a ir pelo USB).
const int PINO_BOTAO_MANUAL = 16;  // Botão 1: liga/desliga o MODO MANUAL (pino "TX")
const int PINO_BOTAO_PERIGO = 17;  // Botão 2: liga/desliga o SISTEMA DE PERIGO, só em modo manual (pino "RX")

const int PINO_SERVO_1      = 23;  // Servo 1 (Entrada)
const int PINO_SERVO_2      = 14;  // Servo 2 (Saída de emergência)

// --- Ecrã TFT ST7735 (SPI com pinos remapeados) ---
const int TFT_SCK  = 3;    // SCK / SCL
const int TFT_MOSI = 4;    // SDA / MOSI
const int TFT_CS   = 19;
const int TFT_DC   = 20;   // A0 / DC
const int TFT_RST  = -1;   // -1 = ligar o pino RST do ecrã aos 3V3. O LED/BL vai aos 3V3.

// Buzzer: true = passivo (precisa de tom PWM), false = ativo (só ON/OFF)
#define BUZZER_PASSIVO true
const int CANAL_BUZZER = 5;   // canal LEDC afastado dos canais 0/1 usados pelos servos

// Direção da seta de evacuação: 1 = direita, -1 = esquerda
const int SETA_DIR = -1;

// Posições dos servos (se algum estiver ao contrário, troca aqui)
const int S1_ABERTO   = 90;  // Servo 1 (entrada): EM PÉ = cancela aberta
const int S1_FECHADO  = 0;   // Servo 1 (entrada): DEITADO = cancela fechada
const int S2_REPOUSO  = 0;  // Servo 2 (saída): posição normal
const int S2_EMERG    = 90;   // Servo 2 (saída): posição de emergência

// 4. Limiares de Emergência e Lotação
const int LIMIAR_FUMO    = 1500;
const float TEMP_LIMITE  = 30.0;
const int MAX_CARROS     = 10;

// Anti-oscilação / robustez
const unsigned long TEMPO_AQUECIMENTO_MQ2    = 20000;
const unsigned long TEMPO_MIN_EMERG          = 5000;
const unsigned long TEMPO_MAX_CARRO_BARREIRA = 8000;

ThingerESP32 thing(USERNAME, DEVICE_ID, DEVICE_CREDENTIAL);
DHT dht(DHTPIN, DHTTYPE);
Servo servo1;
Servo servo2;
Adafruit_ST7735 tft = Adafruit_ST7735(TFT_CS, TFT_DC, TFT_RST);

// 5. Variáveis partilhadas com o Dashboard Thinger.io
float temperatura = 0.0;
float humidade = 0.0;
int nivelFumo = 0;
int carrosNoTunel = 0;
bool alertaAtivo = false;
bool ventoinhaLigada = false;
bool tunelFechado = false;
bool modoManual = false;
bool leituraDHTValida = false;
bool emergenciaBotao  = false;
bool emergenciaRemota = false;

// Valores pedidos em modo manual (ficam separados do estado real para a lotação não os "sujar")
bool ventoinhaManual = false;
bool fecharManual    = false;
bool perigoManual    = false;   // perigo ativado pelo botão 2 (só vale em modo manual)

String estadoAnteriorBucket = "NORMAL";
bool gasDetetado = false;
bool tempElevada = false;
bool sensorLatch = false;
unsigned long ultimoSensorAlto = 0;

// 6. Temporizadores
unsigned long ultimoCicloDHT = 0;
const unsigned long intervaloDHT = 2000;

unsigned long ultimoCicloSerial = 0;
const unsigned long intervaloSerial = 1000;

// Ciclo do Buzzer, LED de Emergência e TFT (1,3 s ON / 0,7 s OFF)
unsigned long tempoAnteriorAlarme = 0;
const unsigned long tempoAlarmeOn  = 1300;
const unsigned long tempoAlarmeOff = 700;
bool estadoPulsoAlarme = false;

// Contagem de carros e botões
int estadoAnteriorEntrada = HIGH;
int estadoAnteriorSaida   = HIGH;
int estadoAnteriorBotao   = HIGH;
int estadoAnteriorManual  = HIGH;
int estadoAnteriorPerigo  = HIGH;
const unsigned long TEMPO_DEBOUNCE        = 150;
const unsigned long TEMPO_DEBOUNCE_BOTAO  = 250;
unsigned long ultimoTempoEntrada = 0;
unsigned long ultimoTempoSaida   = 0;
unsigned long ultimoTempoBotao   = 0;
unsigned long ultimoTempoManual  = 0;
unsigned long ultimoTempoPerigo  = 0;

// Devolve true uma única vez por clique (flanco descendente + debounce)
bool botaoPressionado(int pino, int &estadoAnterior, unsigned long &ultimoTempo, unsigned long agora) {
  int leitura = digitalRead(pino);
  bool premido = (leitura == LOW && estadoAnterior == HIGH && (agora - ultimoTempo > TEMPO_DEBOUNCE_BOTAO));
  if (premido) ultimoTempo = agora;
  estadoAnterior = leitura;
  return premido;
}

// ======================= BUZZER =======================
void iniciarBuzzer() {
#if BUZZER_PASSIVO
  ledcAttachChannel(PINO_BUZZER, 2000, 8, CANAL_BUZZER);
#else
  pinMode(PINO_BUZZER, OUTPUT);
#endif
}

void ligarBuzzer() {
#if BUZZER_PASSIVO
  ledcWriteTone(PINO_BUZZER, 2000);
#else
  digitalWrite(PINO_BUZZER, HIGH);
#endif
}

void desligarBuzzer() {
#if BUZZER_PASSIVO
  ledcWriteTone(PINO_BUZZER, 0);
  ledcWrite(PINO_BUZZER, 0);
#else
  digitalWrite(PINO_BUZZER, LOW);
#endif
}

// ======================= BUCKET =======================
void registarEventoBucket(String estado, String motivo) {
  pson evento;
  evento["estado"]      = estado;
  evento["motivo"]      = motivo;
  evento["temperatura"] = temperatura;
  evento["humidade"]    = humidade;
  evento["fumo"]        = nivelFumo;
  evento["carros"]      = carrosNoTunel;
  evento["ventoinha"]   = ventoinhaLigada ? "LIGADA" : "DESLIGADA";
  evento["tunel"]       = tunelFechado ? "FECHADO" : "ABERTO";

  thing.write_bucket("eventos_tunel", evento);
  Serial.println(">>> EVENTO REGISTADO NO BUCKET: " + estado + " (" + motivo + ")");
}

// ======================= SERVOS =======================
// fecharEntrada: true quando o túnel está fechado (emergência, lotação OU modo manual)
// abrirSaidaEmerg: true só em emergência
// carroDebaixoBarreira: true enquanto o IV de entrada vê um carro (a cancela espera)
void atualizarServos(bool abrirSaidaEmerg, bool fecharEntrada, bool carroDebaixoBarreira) {
  static int posAtualS1 = -1;
  static int posAtualS2 = -1;

  int alvoS2 = abrirSaidaEmerg ? S2_EMERG : S2_REPOUSO;

  int alvoS1;
  if (fecharEntrada) {
    alvoS1 = carroDebaixoBarreira ? S1_ABERTO : S1_FECHADO;  // espera o carro passar antes de fechar
  } else {
    alvoS1 = S1_ABERTO;
  }

  if (alvoS1 != posAtualS1) {
    servo1.write(alvoS1);
    posAtualS1 = alvoS1;
  }
  if (alvoS2 != posAtualS2) {
    servo2.write(alvoS2);
    posAtualS2 = alvoS2;
  }
}

// ======================= TFT =======================
void linhaGrossa(int x1, int y1, int x2, int y2, int esp, uint16_t cor) {
  int meio = esp / 2;
  for (int dx = -meio; dx <= meio; dx++) {
    for (int dy = -meio; dy <= meio; dy++) {
      tft.drawLine(x1 + dx, y1 + dy, x2 + dx, y2 + dy, cor);
    }
  }
}

void textoCentrado(const char* txt, int y, uint16_t cor) {
  int16_t bx, by;
  uint16_t w, h;
  tft.setTextSize(2);
  tft.setTextColor(cor);
  tft.getTextBounds(txt, 0, 0, &bx, &by, &w, &h);
  tft.setCursor((tft.width() - w) / 2, y);
  tft.print(txt);
}

void sinal_perigo() {
  tft.fillScreen(ST77XX_BLACK);

  linhaGrossa(80, 12, 40, 92, 3, ST77XX_RED);
  linhaGrossa(40, 92, 120, 92, 3, ST77XX_RED);
  linhaGrossa(120, 92, 80, 12, 3, ST77XX_RED);

  tft.fillRect(78, 47, 5, 24, ST77XX_WHITE);
  tft.fillRect(78, 76, 5, 5, ST77XX_WHITE);

  textoCentrado("PERIGO!", 100, ST77XX_RED);
}

void sinal_evacuar() {
  tft.fillScreen(ST77XX_BLACK);

  const int cx = 80, cy = 54;
  int xa = cx - SETA_DIR * 40;
  int xb = cx + SETA_DIR * 8;
  tft.fillRect(min(xa, xb), cy - 14, abs(xb - xa), 28, ST77XX_GREEN);
  tft.fillTriangle(xb, cy - 36, xb, cy + 36, cx + SETA_DIR * 48, cy, ST77XX_GREEN);

  textoCentrado("EVACUAR", 100, ST77XX_GREEN);
}

void sinal_smile() {
  tft.fillScreen(ST77XX_BLACK);

  tft.fillCircle(80, 52, 32, ST77XX_YELLOW);
  tft.fillCircle(68, 42, 4, ST77XX_BLACK);
  tft.fillCircle(92, 42, 4, ST77XX_BLACK);

  const int cx = 80, cy = 50, raio = 21, passos = 10;
  for (int i = 0; i < passos; i++) {
    float a1 = (25.0 + (130.0 * i) / passos) * 3.1415926 / 180.0;
    float a2 = (25.0 + (130.0 * (i + 1)) / passos) * 3.1415926 / 180.0;
    linhaGrossa(cx + cos(a1) * raio, cy + sin(a1) * raio,
                cx + cos(a2) * raio, cy + sin(a2) * raio, 3, ST77XX_BLACK);
  }

  textoCentrado("SORRIA!", 100, ST77XX_YELLOW);
}

// Emergência: ecrã pisca em sincronia com o buzzer/LED e alterna PERIGO <-> EVACUAR
// Normal: mostra o smile. Só redesenha quando o estado muda.
void atualizarTFT(bool emergencia, bool pulsoLigado) {
  static int ultimoEstado = -1;   // 0 = smile, 1 = sinal visível, 2 = ecrã apagado
  static int sinalAtual = 1;

  int estado = !emergencia ? 0 : (pulsoLigado ? 1 : 2);
  if (estado == ultimoEstado) return;
  ultimoEstado = estado;

  if (estado == 0) {
    sinal_smile();
  } else if (estado == 1) {
    sinalAtual = (sinalAtual == 0) ? 1 : 0;
    if (sinalAtual == 0) sinal_perigo(); else sinal_evacuar();
  } else {
    tft.fillScreen(ST77XX_BLACK);
  }
}

// ======================= SETUP =======================
void setup() {
  Serial.begin(115200);
  delay(1000);

  // 9 = BROWNOUT (queda de tensão). Se vires 9 aqui, o problema é a alimentação.
  Serial.printf("Motivo do ultimo reset: %d (1=power-on, 9=BROWNOUT)\n", (int)esp_reset_reason());

  analogReadResolution(12);

  pinMode(PIN_IV_ENTRADA, INPUT);
  pinMode(PIN_IV_SAIDA, INPUT);
  pinMode(PINO_BOTAO_EMERG, INPUT_PULLUP);
  pinMode(PINO_BOTAO_MANUAL, INPUT_PULLUP);
  pinMode(PINO_BOTAO_PERIGO, INPUT_PULLUP);

  pinMode(PINO_VENTOINHA, OUTPUT);
  pinMode(PINO_LED_EMERG, OUTPUT);
  pinMode(PINO_SEM_VERDE, OUTPUT);
  pinMode(PINO_SEM_VERMELHO, OUTPUT);

  // Evita contar um "carro" falso no arranque
  estadoAnteriorEntrada = digitalRead(PIN_IV_ENTRADA);
  estadoAnteriorSaida   = digitalRead(PIN_IV_SAIDA);

  // 1. Servos primeiro (canais LEDC 0 e 1)
  servo1.setPeriodHertz(50);
  servo2.setPeriodHertz(50);
  servo1.attach(PINO_SERVO_1, 500, 2400);
  servo2.attach(PINO_SERVO_2, 500, 2400);

  // 2. Buzzer num canal/timer separado (canal 5)
  iniciarBuzzer();
  desligarBuzzer();

  digitalWrite(PINO_VENTOINHA, LOW);
  digitalWrite(PINO_LED_EMERG, LOW);
  digitalWrite(PINO_SEM_VERDE, HIGH);
  digitalWrite(PINO_SEM_VERMELHO, LOW);
  atualizarServos(false, false, false);

  // 3. TFT
  SPI.begin(TFT_SCK, -1, TFT_MOSI, TFT_CS);
  tft.initR(INITR_BLACKTAB);
  tft.setRotation(3);             // se aparecer rodado, tenta 0, 1 ou 2
  tft.fillScreen(ST77XX_BLACK);
  atualizarTFT(false, false);

  dht.begin();
  Serial.println("=== A iniciar Sistema Completo do Tunel + Thinger.io ===");

  thing.add_wifi(WIFI_SSID, WIFI_PASSWORD);

  thing["tunel"] >> [](pson& out) {
    out["temperatura"]  = temperatura;
    out["humidade"]     = humidade;
    out["fumo"]         = nivelFumo;
    out["carros"]       = carrosNoTunel;
    out["alerta"]       = alertaAtivo;
    out["ventoinha"]    = ventoinhaLigada;
    out["fechado"]      = tunelFechado;
    out["botao_emerg"]  = emergenciaBotao;
    out["emerg_remota"] = emergenciaRemota;
    out["manual"]       = modoManual;
    out["perigo_manual"] = perigoManual;
  };

  thing["fumo_direto"] >> [](pson& out) {
    out = nivelFumo;
  };

  thing["controlo_manual"] << [](pson& in) {
    if (in.is_empty()) {
      in["ativo"]        = modoManual;
      in["ventoinha"]    = ventoinhaManual;
      in["fechar_tunel"] = fecharManual;
    } else {
      modoManual = in["ativo"];
      if (modoManual) {
        ventoinhaManual = in["ventoinha"];
        fecharManual    = in["fechar_tunel"];
      }
    }
  };

  thing["reset_carros"] << [](pson& in) {
    if (in.is_empty()) {
      in = false;
    } else {
      if ((bool)in) {
        carrosNoTunel = 0;
        Serial.println(">>> CONTAGEM DE CARROS REPOSTA A ZERO");
      }
      in = false;
    }
  };

  thing["emergencia_remota"] << [](pson& in) {
    if (in.is_empty()) {
      in = emergenciaRemota;
    } else {
      emergenciaRemota = (bool)in;
    }
  };
}

// ======================= LOOP =======================
void loop() {
  thing.handle();

  unsigned long agora = millis();

  // 1a. Botão físico de emergência (toggle)
  if (botaoPressionado(PINO_BOTAO_EMERG, estadoAnteriorBotao, ultimoTempoBotao, agora)) {
    emergenciaBotao = !emergenciaBotao;
    Serial.print(">>> BOTAO DE EMERGENCIA FISICO: ");
    Serial.println(emergenciaBotao ? "ATIVADO" : "DESATIVADO");
  }

  // 1b. NOVO - Botão 1: liga/desliga o MODO MANUAL
  if (botaoPressionado(PINO_BOTAO_MANUAL, estadoAnteriorManual, ultimoTempoManual, agora)) {
    modoManual = !modoManual;
    perigoManual = false;                 // ao entrar ou sair do manual, o perigo manual começa desligado
    if (modoManual) {
      ventoinhaManual = ventoinhaLigada;  // mantém o estado atual em vez de mudar de repente
      fecharManual    = tunelFechado;
    }
    Serial.print(">>> BOTAO MODO MANUAL: ");
    Serial.println(modoManual ? "MANUAL ATIVO" : "AUTOMATICO");
  }

  // 1c. NOVO - Botão 2: liga/desliga o SISTEMA DE PERIGO (só em modo manual)
  if (botaoPressionado(PINO_BOTAO_PERIGO, estadoAnteriorPerigo, ultimoTempoPerigo, agora)) {
    if (modoManual) {
      perigoManual = !perigoManual;
      Serial.print(">>> BOTAO PERIGO MANUAL: ");
      Serial.println(perigoManual ? "ATIVADO" : "DESATIVADO");
    } else {
      Serial.println(">>> BOTAO PERIGO IGNORADO: ativa primeiro o modo manual");
    }
  }

  // Se o modo manual for desligado (botão ou dashboard), o perigo manual desliga também
  if (!modoManual) perigoManual = false;

  // 2. MQ-2: média de 8 amostras + histerese + tempo de aquecimento
  long soma = 0;
  for (int i = 0; i < 8; i++) soma += analogRead(PIN_MQ2_ANALOG);
  nivelFumo = soma / 8;

  if (agora < TEMPO_AQUECIMENTO_MQ2) {
    gasDetetado = false;
  } else if (nivelFumo > LIMIAR_FUMO) {
    gasDetetado = true;
  } else if (nivelFumo < (LIMIAR_FUMO - 100)) {
    gasDetetado = false;
  }

  // 3. Contagem de carros
  int leituraEntrada = digitalRead(PIN_IV_ENTRADA);
  int leituraSaida   = digitalRead(PIN_IV_SAIDA);

  if (leituraEntrada == LOW && estadoAnteriorEntrada == HIGH && (agora - ultimoTempoEntrada > TEMPO_DEBOUNCE)) {
    carrosNoTunel++;
    ultimoTempoEntrada = agora;
  }
  if (leituraSaida == LOW && estadoAnteriorSaida == HIGH && (agora - ultimoTempoSaida > TEMPO_DEBOUNCE)) {
    if (carrosNoTunel > 0) carrosNoTunel--;
    ultimoTempoSaida = agora;
  }
  estadoAnteriorEntrada = leituraEntrada;
  estadoAnteriorSaida   = leituraSaida;

  // 4. DHT22 a cada 2 s
  if (agora - ultimoCicloDHT >= intervaloDHT) {
    ultimoCicloDHT = agora;
    float h = dht.readHumidity();
    float t = dht.readTemperature();
    if (isnan(h) || isnan(t)) {
      leituraDHTValida = false;
    } else {
      humidade = h;
      temperatura = t;
      leituraDHTValida = true;
    }
  }

  // 5. Lógica de decisão
  if (leituraDHTValida) {
    if (temperatura > TEMP_LIMITE) {
      tempElevada = true;
    } else if (temperatura < (TEMP_LIMITE - 2.0)) {
      tempElevada = false;
    }
  } else {
    tempElevada = false;
  }

  // Emergência por sensores fica "presa" pelo menos TEMPO_MIN_EMERG
  if (gasDetetado || tempElevada) {
    sensorLatch = true;
    ultimoSensorAlto = agora;
  } else if (sensorLatch && (agora - ultimoSensorAlto > TEMPO_MIN_EMERG)) {
    sensorLatch = false;
  }

  bool perigoManualAtivo = (modoManual && perigoManual);
  bool emergenciaTotal   = (sensorLatch || emergenciaBotao || emergenciaRemota || perigoManualAtivo);
  bool lotacaoExcedida   = (carrosNoTunel > MAX_CARROS);

  // Estas emergências mandam sempre, mesmo em modo manual
  bool forcarEmergencia = (emergenciaBotao || emergenciaRemota || perigoManualAtivo);

  if (!modoManual || forcarEmergencia) {
    alertaAtivo     = emergenciaTotal;
    ventoinhaLigada = emergenciaTotal;
    tunelFechado    = (emergenciaTotal || lotacaoExcedida);
  } else {
    // Modo manual sem perigo forçado: ventoinha e cancela seguem o pedido manual,
    // mas a lotação continua a fechar o túnel e os sensores continuam a dar alarme
    alertaAtivo     = emergenciaTotal;
    ventoinhaLigada = ventoinhaManual;
    tunelFechado    = (fecharManual || lotacaoExcedida);
  }

  // 6. Semáforo e servos
  if (tunelFechado || alertaAtivo) {
    digitalWrite(PINO_SEM_VERDE, LOW);
    digitalWrite(PINO_SEM_VERMELHO, HIGH);
  } else {
    digitalWrite(PINO_SEM_VERDE, HIGH);
    digitalWrite(PINO_SEM_VERMELHO, LOW);
  }

  // Se o IV de entrada ficar preso em LOW, não bloqueia a cancela para sempre
  static unsigned long inicioCarroEntrada = 0;
  bool carroNaEntrada = (leituraEntrada == LOW);
  if (carroNaEntrada) {
    if (inicioCarroEntrada == 0) inicioCarroEntrada = agora;
    if (agora - inicioCarroEntrada > TEMPO_MAX_CARRO_BARREIRA) carroNaEntrada = false;
  } else {
    inicioCarroEntrada = 0;
  }
  atualizarServos(alertaAtivo, tunelFechado, carroNaEntrada);

  // 7. Data Bucket (só quando o estado muda)
  String estadoAtualBucket = "NORMAL";
  String motivoAtualBucket = "Condicoes normais";

  if (gasDetetado) {
    estadoAtualBucket = "ALARME_FUMO";
    motivoAtualBucket = "Fumo/Gas acima do limite";
  } else if (tempElevada) {
    estadoAtualBucket = "ALARME_TEMP";
    motivoAtualBucket = "Temperatura acima de " + String(TEMP_LIMITE, 0) + "C";
  } else if (emergenciaBotao) {
    estadoAtualBucket = "EMERG_BOTAO";
    motivoAtualBucket = "Botao fisico de emergencia ativado";
  } else if (emergenciaRemota) {
    estadoAtualBucket = "EMERG_REMOTA";
    motivoAtualBucket = "Emergencia ativada no Dashboard";
  } else if (perigoManualAtivo) {
    estadoAtualBucket = "PERIGO_MANUAL";
    motivoAtualBucket = "Perigo ativado pelo botao em modo manual";
  } else if (sensorLatch) {
    estadoAtualBucket = "ALARME_MANTIDO";
    motivoAtualBucket = "Alarme mantido (tempo minimo de emergencia)";
  } else if (lotacaoExcedida) {
    estadoAtualBucket = "LOTACAO_MAX";
    motivoAtualBucket = "Mais de " + String(MAX_CARROS) + " carros no tunel";
  } else if (modoManual) {
    estadoAtualBucket = "MODO_MANUAL";
    motivoAtualBucket = "Controlo manual ativo";
  }

  if (estadoAtualBucket != estadoAnteriorBucket) {
    registarEventoBucket(estadoAtualBucket, motivoAtualBucket);
    estadoAnteriorBucket = estadoAtualBucket;
  }

  // 8. Buzzer + LED de emergência (1,3 s ON / 0,7 s OFF)
  if (alertaAtivo) {
    if (estadoPulsoAlarme) {
      if (agora - tempoAnteriorAlarme >= tempoAlarmeOn) {
        desligarBuzzer();
        digitalWrite(PINO_LED_EMERG, LOW);
        estadoPulsoAlarme = false;
        tempoAnteriorAlarme = agora;
      }
    } else {
      if (agora - tempoAnteriorAlarme >= tempoAlarmeOff) {
        ligarBuzzer();
        digitalWrite(PINO_LED_EMERG, HIGH);
        estadoPulsoAlarme = true;
        tempoAnteriorAlarme = agora;
      }
    }
  } else {
    if (estadoPulsoAlarme) {
      desligarBuzzer();
    }
    digitalWrite(PINO_LED_EMERG, LOW);
    estadoPulsoAlarme = false;
    tempoAnteriorAlarme = agora - tempoAlarmeOff;
  }

  // 9. TFT sincronizado com o buzzer/LED
  atualizarTFT(alertaAtivo, estadoPulsoAlarme);

  // 10. Ventoinha
  digitalWrite(PINO_VENTOINHA, ventoinhaLigada ? HIGH : LOW);

  // 11. Serial Monitor
  if (agora - ultimoCicloSerial >= intervaloSerial) {
    ultimoCicloSerial = agora;

    Serial.print("Fumo: ");
    Serial.print(nivelFumo);
    Serial.print(" | Temp: ");
    Serial.print(temperatura);
    Serial.print(" C | Hum: ");
    Serial.print(humidade);
    Serial.print(" % | Carros: ");
    Serial.print(carrosNoTunel);
    Serial.print(lotacaoExcedida ? " (CHEIO)" : "");
    Serial.print(" | IV entrada: ");
    Serial.print(leituraEntrada == LOW ? "OBSTRUIDO" : "livre");
    Serial.print(" | Modo: ");
    Serial.print(modoManual ? "MANUAL" : "AUTO");
    Serial.print(" | Perigo manual: ");
    Serial.print(perigoManual ? "SIM" : "NAO");
    Serial.print(" | Alerta: ");
    Serial.println(alertaAtivo ? "SIM" : "NAO");
  }
}
