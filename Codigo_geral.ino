#define THINGER_SERIAL_DEBUG
#define _DISABLE_TLS_
#include <WiFi.h>
#include <ThingerESP32.h>
#include <DHT.h>
#include <ESP32Servo.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

// ======================= CONFIGURAÇÃO =======================
// 1. Thinger.io (gera uma credencial NOVA, a antiga ficou exposta)
#define USERNAME "King_Witz"
#define DEVICE_ID "esp32_tunel"
#define DEVICE_CREDENTIAL "COLA_AQUI_A_CREDENCIAL_NOVA"

// 2. Hotspot do telemóvel (2,4 GHz)
#define WIFI_SSID "COLA_AQUI_O_SSID"
#define WIFI_PASSWORD "COLA_AQUI_A_PASSWORD"

// 3. Pinos (ESP32-C6)
const int PIN_MQ2_ANALOG    = 0;
#define DHTPIN                1
#define DHTTYPE               DHT22

const int PINO_VENTOINHA    = 2;
const int PINO_BUZZER       = 5;
const int PINO_LED_EMERG    = 6;
const int PINO_SEM_VERDE    = 7;
const int PINO_SEM_VERMELHO = 18;
const int PINO_LED_MANUAL   = 8;   // LED amarelo: aceso em modo manual (GPIO8 = strapping; se der problema, usa outro pino livre)

const int PIN_IV_ENTRADA    = 21;
const int PIN_IV_SAIDA      = 15;  // GPIO15 = strapping + LED da placa: se der leituras estranhas, muda de pino
const int PINO_BOTAO_EMERG  = 22;
const int PINO_BOTAO_MANUAL = 16;  // pino "TX" (precisa de USB CDC On Boot ATIVADO)
const int PINO_BOTAO_PERIGO = 17;  // pino "RX"

const int PINO_SERVO_1      = 23;  // Cancela de entrada
const int PINO_SERVO_2      = 14;  // Saída de emergência

// Ecrã TFT ST7735
const int TFT_SCK  = 3;
const int TFT_MOSI = 4;
const int TFT_CS   = 19;
const int TFT_DC   = 20;
const int TFT_RST  = -1;

#define BUZZER_PASSIVO true
const int CANAL_BUZZER = 5;

const int SETA_DIR = -1;           // 1 = direita, -1 = esquerda

// Posições dos servos
const int S1_ABERTO   = 90;
const int S1_FECHADO  = 0;
const int S2_REPOUSO  = 5;
const int S2_EMERG    = 90;

// 4. Limiares
const int LIMIAR_FUMO    = 2000;
const float TEMP_LIMITE  = 30.0;
const int MAX_CARROS     = 10;

const unsigned long TEMPO_AQUECIMENTO_MQ2    = 20000;
const unsigned long TEMPO_MIN_EMERG          = 1500;
const unsigned long TEMPO_MAX_CARRO_BARREIRA = 8000;

// ======================= OBJETOS =======================
ThingerESP32 thing(USERNAME, DEVICE_ID, DEVICE_CREDENTIAL);
DHT dht(DHTPIN, DHTTYPE);
Servo servo1;
Servo servo2;
Adafruit_ST7735 tft = Adafruit_ST7735(TFT_CS, TFT_DC, TFT_RST);

// ======================= VARIÁVEIS GLOBAIS =======================
unsigned long agora = 0;

// Sensores
float temperatura = 0.0;
float humidade = 0.0;
int nivelFumo = 0;
bool leituraDHTValida = false;
bool gasDetetado = false;
bool tempElevada = false;
bool sensorLatch = false;
unsigned long ultimoSensorAlto = 0;

// Lotação
int carrosNoTunel = 0;
bool lotacaoExcedida = false;
bool carroNaEntrada = false;        // com temporizador de segurança (sensor preso)
bool carroNaEntradaBruto = false;   // leitura real do IV, sem temporizador
bool cancelaFechada = false;        // true = a cancela está a ser mandada fechar (nada entra)
bool janelaCapturaAtiva = false;    // true = dentro dos 2 s em que o IV ainda pode "capturar" um carro
int leituraEntrada = HIGH;
int leituraSaida = HIGH;

// Estado do sistema
bool alerta = false;            // alerta ativo (antes: alertaAtivo)
bool ventoinhaLigada = false;
bool tunelFechado = false;
bool modoManual = false;
bool emergenciaBotao  = false;
bool emergenciaRemota = false;
bool perigoManual = false;
bool perigoManualAtivo = false;
bool emergenciaMantida = false;   // emergência por sensores que continua depois de entrar em modo manual
bool modoManualAnterior = false;

// Pedidos em modo manual
bool ventoinhaManual = false;
bool fecharManual    = false;

// Bucket
String estadoAnteriorBucket = "NORMAL";

// Temporizadores
long tempoInicial = 0;                       // último ciclo de leitura do DHT
const long tempoDetetar_alerta = 2000;       // intervalo entre leituras do DHT

unsigned long ultimoCicloSerial = 0;
const unsigned long intervaloSerial = 1000;

// Ciclo do alarme (1,3 s ON / 0,7 s OFF)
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

// ======================= FUNÇÕES AUXILIARES =======================
// true uma única vez por clique (flanco descendente + debounce)
bool botaoPressionado(int pino, int &estadoAnterior, unsigned long &ultimoTempo) {
  int leitura = digitalRead(pino);
  bool premido = (leitura == LOW && estadoAnterior == HIGH && (agora - ultimoTempo > TEMPO_DEBOUNCE_BOTAO));
  if (premido) ultimoTempo = agora;
  estadoAnterior = leitura;
  return premido;
}

// --- Buzzer ---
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

// --- TFT: desenho dos sinais ---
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

// Só redesenha quando o estado muda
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

// --- Servos ---
// fecharEntrada: túnel fechado (emergência, lotação ou manual)
// abrirSaidaEmerg: só em emergência
// carroDebaixoBarreira: a cancela espera que o carro passe
void atualizarServos(bool abrirSaidaEmerg, bool fecharEntrada, bool carroDebaixoBarreira) {
  static int posAtualS1 = -1;
  static int posAtualS2 = -1;

  int alvoS2 = abrirSaidaEmerg ? S2_EMERG : S2_REPOUSO;
  int alvoS1 = S1_ABERTO;
  if (fecharEntrada) {
    alvoS1 = carroDebaixoBarreira ? S1_ABERTO : S1_FECHADO;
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

// --- Bucket ---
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

// ======================= FORÇAR REPOUSO =======================
// Cancela qualquer emergência e põe o sistema em repouso. Fica em modo manual para que
// os sensores (que ainda podem estar altos) não voltem a disparar o alarme de imediato.
// Para voltar ao automático, carrega no botão do modo manual.
void ForcarRepouso() {
  emergenciaBotao   = false;
  emergenciaRemota  = false;
  perigoManual      = false;
  emergenciaMantida = false;
  ventoinhaManual   = false;
  fecharManual      = false;
  modoManual        = true;
  modoManualAnterior = true;   // evita que a entrada em manual volte a "herdar" a emergência
  Serial.println(">>> REPOUSO FORCADO (modo manual ativo)");
}

// ======================= BOTÕES =======================
void LerBotoes() {
  // Botão de emergência (toggle)
  if (botaoPressionado(PINO_BOTAO_EMERG, estadoAnteriorBotao, ultimoTempoBotao)) {
    emergenciaBotao = !emergenciaBotao;
    Serial.print(">>> BOTAO DE EMERGENCIA FISICO: ");
    Serial.println(emergenciaBotao ? "ATIVADO" : "DESATIVADO");
  }

  // Botão 1: liga/desliga o MODO MANUAL
  if (botaoPressionado(PINO_BOTAO_MANUAL, estadoAnteriorManual, ultimoTempoManual)) {
    modoManual = !modoManual;
    perigoManual = false;
    if (modoManual) {
      ventoinhaManual = ventoinhaLigada;   // mantém o estado atual
      fecharManual    = tunelFechado;
    }
    Serial.print(">>> BOTAO MODO MANUAL: ");
    Serial.println(modoManual ? "MANUAL ATIVO" : "AUTOMATICO");
  }

  // Botão 2 (mudança de estado):
  //  - com emergência ativa (seja qual for a causa): força o sistema para REPOUSO
  //  - sem emergência e em modo manual: ativa o PERIGO manual
  if (botaoPressionado(PINO_BOTAO_PERIGO, estadoAnteriorPerigo, ultimoTempoPerigo)) {
    if (alerta) {
      ForcarRepouso();
    } else if (modoManual) {
      perigoManual = true;
      Serial.println(">>> BOTAO PERIGO MANUAL: ATIVADO");
    } else {
      Serial.println(">>> BOTAO PERIGO IGNORADO: ativa primeiro o modo manual");
    }
  }

  // Se o modo manual desligar (botão ou dashboard), o perigo manual desliga também
  if (!modoManual) perigoManual = false;
}

// ======================= SISTEMA DE LOTAÇÃO =======================
// Conta os carros no túnel (sensores IV de entrada e saída)
void SistemaLotacao() {
  leituraEntrada = digitalRead(PIN_IV_ENTRADA);
  leituraSaida   = digitalRead(PIN_IV_SAIDA);

  if (leituraEntrada == LOW && estadoAnteriorEntrada == HIGH && (agora - ultimoTempoEntrada > TEMPO_DEBOUNCE)) {
    // Só entra um carro se a cancela estiver aberta (ou se a captura o deixar passar)
    if (!cancelaFechada || janelaCapturaAtiva) carrosNoTunel++;
    ultimoTempoEntrada = agora;
  }
  if (leituraSaida == LOW && estadoAnteriorSaida == HIGH && (agora - ultimoTempoSaida > TEMPO_DEBOUNCE)) {
    if (carrosNoTunel > 0) carrosNoTunel--;
    ultimoTempoSaida = agora;
  }
  estadoAnteriorEntrada = leituraEntrada;
  estadoAnteriorSaida   = leituraSaida;

  lotacaoExcedida = (carrosNoTunel > MAX_CARROS);

  // Carro debaixo da cancela (se o IV ficar preso em LOW, não bloqueia para sempre)
  static unsigned long inicioCarroEntrada = 0;
  carroNaEntradaBruto = (leituraEntrada == LOW);
  carroNaEntrada = carroNaEntradaBruto;
  if (carroNaEntrada) {
    if (inicioCarroEntrada == 0) inicioCarroEntrada = agora;
    if (agora - inicioCarroEntrada > TEMPO_MAX_CARRO_BARREIRA) carroNaEntrada = false;
  } else {
    inicioCarroEntrada = 0;
  }
}

// ======================= DETEÇÃO DE ALERTA =======================
// Lê MQ-2 e DHT22 e devolve:  1 = perigo detetado | 0 = normal | -1 = erro de sensor
int DetetarAlerta() {
  int aux = 0;

  // MQ-2: média de 8 amostras + histerese + tempo de aquecimento
  long soma = 0;
  for (int i = 0; i < 8; i++) soma += analogRead(PIN_MQ2_ANALOG);
  nivelFumo = soma / 8;

  if (agora < TEMPO_AQUECIMENTO_MQ2) {
    gasDetetado = false;
  } else if (nivelFumo > LIMIAR_FUMO) {
    gasDetetado = true;
  } else if (nivelFumo < (LIMIAR_FUMO - 50)) {
    gasDetetado = false;
  }

  // DHT22: só lê a cada tempoDetetar_alerta
  if (millis() - tempoInicial >= tempoDetetar_alerta) {
    tempoInicial = millis();
    float h = dht.readHumidity();
    float t = dht.readTemperature();

    if (isnan(h)) {
      Serial.println("ERRO AO LER HUMIDADE!!!");
      leituraDHTValida = false;
    } else if (isnan(t)) {
      Serial.println("ERRO AO LER TEMPERATURA!!!");
      leituraDHTValida = false;
    } else {
      humidade = h;
      temperatura = t;
      leituraDHTValida = true;
    }
  }

  // Temperatura com histerese
  if (leituraDHTValida) {
    if (temperatura > TEMP_LIMITE) {
      tempElevada = true;
    } else if (temperatura < (TEMP_LIMITE - 0.5)) {
      tempElevada = false;
    }
  } else {
    tempElevada = false;
  }

  // Alarme por sensores fica "preso" pelo menos TEMPO_MIN_EMERG
  if (gasDetetado || tempElevada) {
    sensorLatch = true;
    ultimoSensorAlto = agora;
  } else if (sensorLatch && (agora - ultimoSensorAlto > TEMPO_MIN_EMERG)) {
    sensorLatch = false;
  }

  if (!leituraDHTValida) aux = -1;
  else if (sensorLatch)  aux = 1;
  else                   aux = 0;

  return aux;
}

// ======================= DECISÃO DE ESTADO =======================
// Junta sensores, botões, dashboard, modo manual e lotação
void AvaliarEstado() {
  // Ao entrar em modo manual, uma emergência por sensores que já estava ativa é MANTIDA
  // (não é cancelada). Ao voltar ao automático, os sensores voltam a mandar.
  if (modoManual && !modoManualAnterior) emergenciaMantida = sensorLatch;
  if (!modoManual) emergenciaMantida = false;
  modoManualAnterior = modoManual;

  perigoManualAtivo = (modoManual && perigoManual);

  // Em automático mandam os sensores; em manual só conta a emergência que já vinha de trás
  // (novas leituras de fumo/temperatura são ignoradas)
  bool sensoresAtivos = modoManual ? emergenciaMantida : sensorLatch;

  bool emergenciaTotal  = (sensoresAtivos || emergenciaBotao || emergenciaRemota || perigoManualAtivo);
  bool forcarEmergencia = (emergenciaBotao || emergenciaRemota || perigoManualAtivo ||
                           (modoManual && emergenciaMantida));

  alerta = emergenciaTotal;

  if (!modoManual || forcarEmergencia) {
    ventoinhaLigada = emergenciaTotal;
    tunelFechado    = (emergenciaTotal || lotacaoExcedida);
  } else {
    // Modo manual (sem emergência forçada): ventoinha e cancela seguem o pedido manual
    // e os sensores são ignorados; só a lotação continua a fechar o túnel
    ventoinhaLigada = ventoinhaManual;
    tunelFechado    = (fecharManual || lotacaoExcedida);
  }
}

// ======================= SISTEMA DE SINALIZAÇÃO =======================
// Semáforo, LED de emergência, buzzer e TFT
void SistemaSinalizacao() {
  // LED amarelo: aceso enquanto o modo manual estiver ativo (botão ou dashboard)
  digitalWrite(PINO_LED_MANUAL, modoManual ? HIGH : LOW);

  // Semáforo: vermelho em emergência, lotação máxima ou túnel fechado
  if (tunelFechado || alerta || lotacaoExcedida) {
    digitalWrite(PINO_SEM_VERDE, LOW);
    digitalWrite(PINO_SEM_VERMELHO, HIGH);
  } else {
    digitalWrite(PINO_SEM_VERDE, HIGH);
    digitalWrite(PINO_SEM_VERMELHO, LOW);
  }

  // Buzzer + LED de emergência (1,3 s ON / 0,7 s OFF)
  if (alerta) {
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

  // TFT sincronizado com o buzzer/LED
  atualizarTFT(alerta, estadoPulsoAlarme);
}

// ======================= SISTEMA DE REAÇÃO A PERIGO =======================
// Cancelas e ventoinha
// A sinalização arranca logo; as cancelas e a ventoinha entram depois, de forma
// escalonada, para os picos de corrente não coincidirem (evita brownout/reset).
// Ajusta estes tempos se necessário (0 = sem atraso).
const unsigned long ATRASO_SERVOS     = 600;    // ms depois do início do alerta
const unsigned long ATRASO_VENTOINHA  = 1200;   // ms depois do início do alerta

// Em emergência ou lotação máxima, o IV de entrada só é "ouvido" durante este tempo
// depois de o fecho começar. Se detetar algo nesta janela, a cancela fica aberta até
// o IV deixar de detetar. Se não detetar nada, a cancela fecha e ignora o IV até o
// fecho automático acabar.
const unsigned long JANELA_CARRO_EMERG = 2000;  // ms

unsigned long inicioAlerta = 0;
bool alertaAnterior = false;
unsigned long inicioFecho = 0;      // início do fecho automático (emergência OU lotação)
bool fechoAutoAnterior = false;
bool carroRetido = false;   // true = o IV apanhou algo na janela inicial e a cancela espera que saia
unsigned long inicioRetencao = 0;
// Segurança: se o IV ficar a detetar durante todo este tempo, a cancela fecha na mesma
// (evita ficar aberta para sempre com um sensor avariado). Aumenta se quiseres.
const unsigned long TEMPO_MAX_RETENCAO_EMERG = 30000;  // ms

void SistemaReacaoPerigo() {
  // Regista o instante em que o alerta começou
  if (alerta && !alertaAnterior) {
    inicioAlerta = agora;
  }
  alertaAnterior = alerta;

  // Fecho automático = emergência OU lotação máxima.
  // Quando começa (túnel passa de aberto a fechado), abre-se a janela de captura do IV.
  bool fechoAuto = (alerta || lotacaoExcedida);
  if (fechoAuto && !fechoAutoAnterior) {
    inicioFecho = agora;
    carroRetido = false;
  }
  fechoAutoAnterior = fechoAuto;

  // Sem alerta não há atraso nenhum (modo manual e lotação reagem logo)
  bool servosProntos    = !alerta || (agora - inicioAlerta >= ATRASO_SERVOS);
  bool ventoinhaPronta  = !alerta || (agora - inicioAlerta >= ATRASO_VENTOINHA);

  // Ventoinha
  digitalWrite(PINO_VENTOINHA, (ventoinhaLigada && ventoinhaPronta) ? HIGH : LOW);

  // Servos: enquanto espera, a saída de emergência não abre e a cancela só
  // fica fechada se já havia motivo anterior (lotação ou pedido manual)
  bool abrirSaida   = alerta && servosProntos;
  bool fecharCancela = servosProntos ? tunelFechado
                                     : (lotacaoExcedida || (modoManual && fecharManual));

  // Em emergência ou lotação máxima:
  //  - se o IV detetar algo dentro da janela inicial, a cancela fica aberta até o IV libertar
  //  - se não detetar nada na janela, qualquer deteção posterior é ignorada
  bool carroSegura;
  if (fechoAuto) {
    bool dentroDaJanela = (agora - inicioFecho <= JANELA_CARRO_EMERG);
    // Usa a leitura bruta: um obstáculo que já lá estava antes do alerta conta na mesma
    if (!carroRetido && dentroDaJanela && carroNaEntradaBruto) {
      carroRetido = true;                // apanhou algo a tempo
      inicioRetencao = agora;
    }
    // Liberta quando o obstáculo sai (ou, por segurança, se o IV ficar preso demasiado tempo)
    if (carroRetido && (!carroNaEntradaBruto || (agora - inicioRetencao > TEMPO_MAX_RETENCAO_EMERG))) {
      carroRetido = false;
    }
    carroSegura = carroRetido;
  } else {
    carroRetido = false;
    carroSegura = carroNaEntrada;   // fora de emergência: comportamento normal
  }

  // Estados usados pela contagem de carros no próximo ciclo do loop
  cancelaFechada     = fecharCancela && !carroSegura;
  janelaCapturaAtiva = fechoAuto && (agora - inicioFecho <= JANELA_CARRO_EMERG);

  atualizarServos(abrirSaida, fecharCancela, carroSegura);
}

// ======================= BUCKET (no fim do loop) =======================
// Só regista quando o estado muda. Fica no fim para que o pedido de rede
// não atrase os atuadores.
void GerirBucket() {
  String estadoAtual = "NORMAL";
  String motivoAtual = "Condicoes normais";

  if (!modoManual && gasDetetado) {
    estadoAtual = "ALARME_FUMO";
    motivoAtual = "Fumo/Gas acima do limite";
  } else if (!modoManual && tempElevada) {
    estadoAtual = "ALARME_TEMP";
    motivoAtual = "Temperatura acima de " + String(TEMP_LIMITE, 0) + "C";
  } else if (emergenciaBotao) {
    estadoAtual = "EMERG_BOTAO";
    motivoAtual = "Botao fisico de emergencia ativado";
  } else if (emergenciaRemota) {
    estadoAtual = "EMERG_REMOTA";
    motivoAtual = "Emergencia ativada no Dashboard";
  } else if (perigoManualAtivo) {
    estadoAtual = "PERIGO_MANUAL";
    motivoAtual = "Perigo ativado pelo botao em modo manual";
  } else if ((!modoManual && sensorLatch) || (modoManual && emergenciaMantida)) {
    estadoAtual = "ALARME_MANTIDO";
    motivoAtual = "Alarme mantido (tempo minimo de emergencia)";
  } else if (lotacaoExcedida) {
    estadoAtual = "LOTACAO_MAX";
    motivoAtual = "Mais de " + String(MAX_CARROS) + " carros no tunel";
  } else if (modoManual) {
    estadoAtual = "MODO_MANUAL";
    motivoAtual = "Controlo manual ativo";
  }

  if (estadoAtual != estadoAnteriorBucket) {
    registarEventoBucket(estadoAtual, motivoAtual);
    estadoAnteriorBucket = estadoAtual;
  }
}

// ======================= SERIAL MONITOR =======================
void MostrarSerial() {
  if (agora - ultimoCicloSerial < intervaloSerial) return;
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
  Serial.println(alerta ? "SIM" : "NAO");
}

// ======================= SETUP =======================
void setup() {
  Serial.begin(115200);
  delay(1000);

  // 9 = BROWNOUT (queda de tensão): se vires 9, o problema é a alimentação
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
  pinMode(PINO_LED_MANUAL, OUTPUT);
  digitalWrite(PINO_LED_MANUAL, LOW);

  // Evita contar um "carro" falso no arranque
  estadoAnteriorEntrada = digitalRead(PIN_IV_ENTRADA);
  estadoAnteriorSaida   = digitalRead(PIN_IV_SAIDA);

  // Servos primeiro (canais LEDC 0 e 1)
  servo1.setPeriodHertz(50);
  servo2.setPeriodHertz(50);
  servo1.attach(PINO_SERVO_1, 500, 2400);
  servo2.attach(PINO_SERVO_2, 500, 2400);

  // Buzzer noutro canal/timer
  iniciarBuzzer();
  desligarBuzzer();

  digitalWrite(PINO_VENTOINHA, LOW);
  digitalWrite(PINO_LED_EMERG, LOW);
  digitalWrite(PINO_SEM_VERDE, HIGH);
  digitalWrite(PINO_SEM_VERMELHO, LOW);
  atualizarServos(false, false, false);

  // TFT
  SPI.begin(TFT_SCK, -1, TFT_MOSI, TFT_CS);
  tft.initR(INITR_BLACKTAB);
  tft.setRotation(3);             // se aparecer rodado, tenta 0, 1 ou 2
  tft.fillScreen(ST77XX_BLACK);
  atualizarTFT(false, false);

  dht.begin();
  tempoInicial = millis();
  Serial.println("=== A iniciar Sistema Completo do Tunel + Thinger.io ===");

  thing.add_wifi(WIFI_SSID, WIFI_PASSWORD);

  thing["tunel"] >> [](pson& out) {
    out["temperatura"]   = temperatura;
    out["humidade"]      = humidade;
    out["fumo"]          = nivelFumo;
    out["carros"]        = carrosNoTunel;
    out["alerta"]        = alerta;
    out["ventoinha"]     = ventoinhaLigada;
    out["fechado"]       = tunelFechado;
    out["botao_emerg"]   = emergenciaBotao;
    out["emerg_remota"]  = emergenciaRemota;
    out["manual"]        = modoManual;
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
  agora = millis();

  LerBotoes();

  // Sistema de lotação (contagem de carros)
  SistemaLotacao();

  // Deteção de perigo
  static bool avisouManutencao = false;
  int estadoSensores = DetetarAlerta();
  if (estadoSensores < 0) {
    if (!avisouManutencao) {
      Serial.println("Chamar Manutencao");
      avisouManutencao = true;
    }
  } else {
    avisouManutencao = false;
  }

  // Decide alerta / ventoinha / túnel fechado
  AvaliarEstado();

  // Sistema de sinalização (TFT, semáforo, LED, buzzer)
  SistemaSinalizacao();

  // Sistema de reação a perigo (cancelas, ventoinha)
  SistemaReacaoPerigo();

  // Registo no Thinger.io (por último: o pedido de rede não atrasa os atuadores)
  GerirBucket();

  MostrarSerial();
}
