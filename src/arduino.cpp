
#include <Arduino.h>
#include <SoftwareSerial.h>
#include <DFRobotDFPlayerMini.h>

// ============================================================
// MTMA - SEMAFORO MULTISSENSORIAL ACESSIVEL
// DFPLAYER + SENSOR DE RUIDO + BUZZER + VIBRACAO
//
// CARTAO SD - PASTA MP3:
// 0001.mp3 = Semaforo fechado, aguarde
// 0002.mp3 = Contagem 10 ate 1
// 0003.mp3 = 20 segundos
// 0004.mp3 = Semaforo aberto, 30 segundos
//
// FUNCIONAMENTO:
// 1. Liga -> vermelho, aguardando botao.
// 2. Aperta -> vibra por 1,5 segundo + audio 0001.
// 3. Apos 5 segundos -> verde + audio 0004.
// 4. Verde por 32 segundos:
//    Faltando 20s -> audio 0003.
//    Faltando 11s -> audio 0002.
// 5. Final -> vermelho + audio 0001.
//
// VIBRACAO:
// Vibra por 1,5 segundo a cada aperto,
// tanto no vermelho quanto no verde.
//
// VOLUME AUTOMATICO:
// Sensor mede continuamente.
// Volume atualizado a cada 300 ms.
// ============================================================


// ---------------- PINOS ----------------

const int botao = 2;

const int ledVermelho = 13;
const int ledVerde = 12;

const int rgbVermelho = 10;
const int rgbVerde = 11;

const int motor = 8;

const int buzzer = 9;

const int pinoBusy = 7;
const int sensor = A0;


// ---------------- DFPLAYER ----------------

SoftwareSerial comunicacaoDF(4, 5);
DFRobotDFPlayerMini player;


// ---------------- TEMPOS ----------------

const unsigned long duracaoVibracao = 1500;
const unsigned long esperaParaAbrir = 5000;
const unsigned long duracaoAberto = 32000;

const unsigned long restanteAviso = 20000;
const unsigned long restanteContagem = 11000;

const unsigned long tempoDebounce = 50;


// ---------------- FAIXAS ----------------

const int faixaFechado = 1;
const int faixaContagem = 2;
const int faixaAviso = 3;
const int faixaAberto = 4;

const bool avisarFechamento = true;


// ---------------- VOLUME AUTOMATICO ----------------

const int volumeMinimo = 12;
const int volumeMaximo = 30;

// Valores iniciais de calibracao.
// Devem ser ajustados conforme os testes reais.

const int amplitudeSilencio = 10;
const int amplitudeMaxima = 80;

// Medicao do sensor
const unsigned long janelaMedicao = 50;

// Suavizacao das leituras
const float fatorSuavizacao = 0.15;

// Atualizacao do volume
const unsigned long intervaloVolume = 300;

unsigned long ultimaAtualizacaoVolume = 0;


// ---------------- BUZZER ----------------

const unsigned int frequenciaBip = 2000;

const unsigned long intervaloBip = 500;
const unsigned long silencioAposBip = 100;

bool bipando = false;

unsigned long inicioBip = 0;
unsigned long ultimoBip = 0;
unsigned long ultimoFimBip = 0;

unsigned long duracaoBip = 20;


// ---------------- ESTADOS ----------------

enum Estado {
  AGUARDANDO_BOTAO,
  FECHADO_AGUARDE,
  ABERTO
};

Estado estado = AGUARDANDO_BOTAO;

unsigned long inicioEstado = 0;


// ---------------- VIBRACAO ----------------

bool vibrando = false;

unsigned long inicioVibracao = 0;


// ---------------- CONTROLE ----------------

bool avisoTocado = false;
bool contagemTocada = false;

bool dfDisponivel = false;


// ---------------- DEBOUNCE ----------------

bool ultimaLeituraBotao = HIGH;
bool estadoBotaoEstavel = HIGH;

unsigned long ultimaMudancaBotao = 0;


// ---------------- SENSOR DE RUIDO ----------------

float amplitudeRuido = 0;

bool ruidoInicializado = false;
bool janelaAtiva = false;

unsigned long inicioJanela = 0;

int maiorLeitura = 0;
int menorLeitura = 1023;


// ---------------- VOLUME ----------------

int volumeAtual = -1;


// ---------------- MONITOR SERIAL ----------------

unsigned long ultimaImpressao = 0;

const unsigned long intervaloSerial = 3000;


// ============================================================
// SETUP
// ============================================================

void setup() {

  pinMode(botao, INPUT_PULLUP);

  pinMode(motor, OUTPUT);

  pinMode(ledVermelho, OUTPUT);
  pinMode(ledVerde, OUTPUT);

  pinMode(rgbVermelho, OUTPUT);
  pinMode(rgbVerde, OUTPUT);

  pinMode(pinoBusy, INPUT);

  pinMode(buzzer, OUTPUT);
  noTone(buzzer);

  digitalWrite(motor, LOW);

  semaforoVermelho();

  Serial.begin(9600);
  comunicacaoDF.begin(9600);

  // Inicializa DFPlayer

  if (player.begin(comunicacaoDF)) {

    dfDisponivel = true;

    Serial.println("DFPlayer conectado!");

  } else {

    Serial.println("DFPlayer nao encontrado.");

  }

  // CALIBRACAO INICIAL DO SENSOR

  Serial.println("Calibrando sensor de ruido...");

  unsigned long inicioCalibracao = millis();

  while (millis() - inicioCalibracao < 1000) {

    atualizarRuido();

  }

  ajustarVolume();

  estado = AGUARDANDO_BOTAO;

  Serial.println("Sistema iniciado!");
  Serial.println("Aguardando botao...");

}


// ============================================================
// LOOP PRINCIPAL
// ============================================================

void loop() {

  unsigned long agora = millis();

  // Le botao em qualquer estado

  bool apertou = botaoPressionado();

  // Vibra sempre que houver um novo aperto

  if (apertou) {

    iniciarVibracao();

  }

  atualizarVibracao();

  atualizarBips();


  switch (estado) {


    // --------------------------------------------------------
    // AGUARDANDO BOTAO
    // --------------------------------------------------------

    case AGUARDANDO_BOTAO:

      if (apertou) {

        estado = FECHADO_AGUARDE;

        inicioEstado = agora;

        tocarFaixa(faixaFechado);

        Serial.println("Semaforo fechado. Aguarde.");

      }

      break;


    // --------------------------------------------------------
    // SEMAFORO FECHADO
    // --------------------------------------------------------

    case FECHADO_AGUARDE:

      if (agora - inicioEstado >= esperaParaAbrir) {

        estado = ABERTO;

        inicioEstado = agora;

        avisoTocado = false;
        contagemTocada = false;

        semaforoVerde();

        tocarFaixa(faixaAberto);

        Serial.println("Semaforo ABERTO.");

      }

      break;


    // --------------------------------------------------------
    // SEMAFORO ABERTO
    // --------------------------------------------------------

    case ABERTO: {

      unsigned long decorrido = agora - inicioEstado;

      if (decorrido >= duracaoAberto) {

        estado = AGUARDANDO_BOTAO;

        semaforoVermelho();

        if (avisarFechamento) {

          tocarFaixa(faixaFechado);

        }

        Serial.println("Semaforo FECHADO.");

      } else {

        // Faltando 20 segundos

        if (!avisoTocado &&
            decorrido >= duracaoAberto - restanteAviso) {

          avisoTocado = true;

          tocarFaixa(faixaAviso);

        }

        // Faltando 11 segundos

        if (!contagemTocada &&
            decorrido >= duracaoAberto - restanteContagem) {

          contagemTocada = true;

          tocarFaixa(faixaContagem);

        }

      }

      break;

    }

  }


  // ----------------------------------------------------------
  // SENSOR E VOLUME AUTOMATICO
  // ----------------------------------------------------------

  // Mede continuamente, inclusive durante os audios,
  // os bips e a vibracao.

  atualizarRuido();

  // Reavalia o volume a cada 300 ms.

  atualizarVolumeAutomatico();

  monitorSerial();

}


// ============================================================
// SEMAFORO
// ============================================================

void semaforoVermelho() {

  digitalWrite(ledVermelho, HIGH);
  digitalWrite(ledVerde, LOW);

  analogWrite(rgbVermelho, 255);
  digitalWrite(rgbVerde, LOW);

}


void semaforoVerde() {

  digitalWrite(ledVermelho, LOW);
  digitalWrite(ledVerde, HIGH);

  analogWrite(rgbVermelho, 0);
  digitalWrite(rgbVerde, HIGH);

}


// ============================================================
// BOTAO COM DEBOUNCE
// ============================================================

bool botaoPressionado() {

  bool leitura = digitalRead(botao);

  unsigned long agora = millis();

  if (leitura != ultimaLeituraBotao) {

    ultimaLeituraBotao = leitura;

    ultimaMudancaBotao = agora;

  }

  if (agora - ultimaMudancaBotao >= tempoDebounce &&
      leitura != estadoBotaoEstavel) {

    estadoBotaoEstavel = leitura;

    if (estadoBotaoEstavel == LOW) {

      return true;

    }

  }

  return false;

}


// ============================================================
// VIBRACAO
// ============================================================

void iniciarVibracao() {

  digitalWrite(motor, HIGH);

  vibrando = true;

  inicioVibracao = millis();

}


void atualizarVibracao() {

  if (vibrando &&
      millis() - inicioVibracao >= duracaoVibracao) {

    digitalWrite(motor, LOW);

    vibrando = false;

  }

}


// ============================================================
// DFPLAYER
// ============================================================

bool vozTocando() {

  if (!dfDisponivel) {

    return false;

  }

  return digitalRead(pinoBusy) == LOW;

}


void tocarFaixa(int faixa) {

  Serial.print("Tocando faixa: ");

  Serial.println(faixa);

  if (!dfDisponivel) {

    return;

  }

  noTone(buzzer);

  bipando = false;

  ultimoBip = millis();

  ultimoFimBip = ultimoBip;

  // Ajusta volume antes de iniciar a faixa

  ajustarVolume();

  player.playMp3Folder(faixa);

}


// ============================================================
// BIPS DE LOCALIZACAO
// ============================================================

void atualizarBips() {

  unsigned long agora = millis();

  // Nao mistura bips com a voz

  if (vozTocando()) {

    if (bipando) {

      noTone(buzzer);

      bipando = false;

      ultimoFimBip = agora;

    }

    ultimoBip = agora;

    return;

  }


  // Encerra o bipe

  if (bipando) {

    if (agora - inicioBip >= duracaoBip) {

      noTone(buzzer);

      bipando = false;

      ultimoBip = agora;

      ultimoFimBip = agora;

    }

    return;

  }


  // Intervalo entre bipes

  if (agora - ultimoBip >= intervaloBip) {

    duracaoBip = map(
      constrain((int)amplitudeRuido, 0, 120),
      0, 120,
      20, 100
    );

    tone(buzzer, frequenciaBip);

    bipando = true;

    inicioBip = agora;

  }

}


// ============================================================
// CALCULO DO VOLUME
// ============================================================

int calcularVolumeAlvo() {

  float proporcao =
    (amplitudeRuido - amplitudeSilencio) /
    (float)(amplitudeMaxima - amplitudeSilencio);

  proporcao = constrain(proporcao, 0.0, 1.0);

  int volume =
    volumeMinimo +
    (int)(proporcao * (volumeMaximo - volumeMinimo) + 0.5);

  return constrain(volume, volumeMinimo, volumeMaximo);

}


// ============================================================
// AJUSTAR VOLUME
// ============================================================

void ajustarVolume() {

  if (!dfDisponivel) {

    return;

  }

  int alvo = calcularVolumeAlvo();

  if (alvo != volumeAtual) {

    player.volume(alvo);

    volumeAtual = alvo;

    Serial.print("Volume ajustado: ");

    Serial.println(volumeAtual);

    delay(30);

  }

}


// ============================================================
// VOLUME AUTOMATICO EM TEMPO REAL
// ============================================================

void atualizarVolumeAutomatico() {

  unsigned long agora = millis();

  // Atualiza a cada 300 ms

  if (agora - ultimaAtualizacaoVolume >= intervaloVolume) {

    ultimaAtualizacaoVolume = agora;

    if (!dfDisponivel) {

      return;

    }

    int alvo = calcularVolumeAlvo();

    // Envia comando somente se o volume mudou

    if (alvo != volumeAtual) {

      player.volume(alvo);

      volumeAtual = alvo;

      Serial.print("Volume atualizado em tempo real: ");

      Serial.println(volumeAtual);

    }

  }

}


// ============================================================
// MEDICAO CONTINUA DO RUIDO
// ============================================================

void atualizarRuido() {

  unsigned long agora = millis();

  // Inicia uma nova janela de medicao

  if (!janelaAtiva) {

    janelaAtiva = true;

    inicioJanela = agora;

    maiorLeitura = 0;

    menorLeitura = 1023;

  }


  // Leitura continua do sensor A0

  int leitura = analogRead(sensor);

  if (leitura > maiorLeitura) {

    maiorLeitura = leitura;

  }

  if (leitura < menorLeitura) {

    menorLeitura = leitura;

  }


  // Fecha janela de 50 ms

  if (agora - inicioJanela >= janelaMedicao) {

    int amplitude = maiorLeitura - menorLeitura;

    if (!ruidoInicializado) {

      amplitudeRuido = amplitude;

      ruidoInicializado = true;

    } else {

      // Suavizacao para evitar oscilacoes bruscas

      amplitudeRuido +=
        fatorSuavizacao * (amplitude - amplitudeRuido);

    }

    janelaAtiva = false;

  }

}


// ============================================================
// MONITOR SERIAL
// ============================================================

void monitorSerial() {

  unsigned long agora = millis();

  if (agora - ultimaImpressao >= intervaloSerial) {

    ultimaImpressao = agora;

    Serial.print("Ruido (amplitude): ");

    Serial.print(amplitudeRuido, 1);

    Serial.print(" | Volume alvo: ");

    Serial.print(calcularVolumeAlvo());

    Serial.print(" | Volume atual: ");

    Serial.println(volumeAtual);

  }

}
