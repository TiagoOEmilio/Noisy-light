#include <Arduino.h>
#include <SoftwareSerial.h>
#include <DFRobotDFPlayerMini.h>

// ============================================================
//  SEMÁFORO COM DFPLAYER + SENSOR DE RUÍDO
//
//  COMANDO:
//   1) Liga -> LED vermelho aceso, aguardando o botão.
//   2) Botão -> motor vibra 1,5 s + toca 0001.mp3 ("fechado, aguarde").
//   3) 5 s depois do aperto -> LED verde + toca 0002.mp3 ("aberto, prossiga").
//   4) Verde fica 32 s:
//        faltando 20 s -> toca 0003.mp3
//        faltando 11 s -> toca 0004.mp3 (contagem 10..1 + "fechado")
//   5) Fim dos 32 s -> LED vermelho, volta ao passo 1.
//
//  Volume automático:
//   - O sensor de ruído (A0) mede o ambiente o tempo todo, MAS só
//     enquanto o alto-falante e o motor estão em silêncio. Assim o
//     próprio som do alto-falante não é lido como "ruído do ambiente"
//     (isso criaria um ciclo: mais volume -> mais ruído -> mais volume).
//   - Antes de tocar cada faixa, o volume é ajustado de acordo com o
//     último nível de ruído medido: mais ruído = mais alto,
//     menos ruído = mais baixo.
//
//  Os arquivos devem estar no cartão SD, dentro da pasta MP3:
//   /MP3/0001.mp3  /MP3/0002.mp3  /MP3/0003.mp3  /MP3/0004.mp3
// ============================================================

// ---------------- PINOS ----------------

const int botao = 2;

const int ledVermelho = 13;
const int ledVerde = 12;

const int rgbVermelho = 10;   // PWM
const int rgbVerde = 11;      // PWM

const int motor = 8;

const int pinoBusy = 7;       // BUSY do DFPlayer (LOW = tocando)
const int sensor = A0;        // saída analógica do sensor de ruído

// DFPlayer: pino 4 = RX do Arduino (ligar no TX do DFPlayer)
//           pino 5 = TX do Arduino (ligar no RX do DFPlayer)
SoftwareSerial comunicacaoDF(4, 5);
DFRobotDFPlayerMini player;

// ---------------- TEMPOS (ms) ----------------

const unsigned long duracaoVibracao = 1500;   // motor ligado por 1,5 s
const unsigned long esperaParaAbrir = 5000;   // contada a partir do aperto do botão
const unsigned long duracaoAberto = 32000;    // tempo com o verde aceso

const unsigned long restanteAviso = 20000;    // faltando 20 s -> faixa 3
const unsigned long restanteContagem = 11000; // faltando 11 s -> faixa 4

const unsigned long tempoDebounce = 50;

// ---------------- FAIXAS (MP3/000X.mp3) ----------------

const int faixaFechado = 1;   // "semáforo fechado, aguarde"
const int faixaAberto = 2;    // "semáforo aberto, prossiga"
const int faixaAviso = 3;     // aviso aos 20 s restantes
const int faixaContagem = 4;  // contagem 10..1 + "semáforo fechado"

// ---------------- VOLUME AUTOMÁTICO (AJUSTE AQUI) ----------------

// Faixa de volume do DFPlayer (0 a 30)
const int volumeMinimo = 12;      // volume no ambiente silencioso
const int volumeMaximo = 30;      // volume no ambiente barulhento

// Faixa de amplitude lida no sensor (veja os valores no Monitor Serial)
const int amplitudeSilencio = 10; // amplitude com o ambiente quieto
const int amplitudeMaxima = 80;   // amplitude com o ambiente bem barulhento

const unsigned long janelaMedicao = 50;      // ms de cada janela de amostragem
const float fatorSuavizacao = 0.15;          // 0 a 1 (menor = reage mais devagar)
const unsigned long silencioAposSom = 500;   // ms sem medir após alto-falante/motor

const unsigned long intervaloSerial = 3000;

// ---------------- INTENSIDADE DO RGB ----------------

const int intensidadeVermelho = 255;
const int intensidadeVerde = 120;

// ---------------- ESTADOS ----------------

enum Estado {
  AGUARDANDO_BOTAO,   // vermelho, esperando o botão
  FECHADO_AGUARDE,    // vermelho, contagem de 5 s
  ABERTO              // verde, 32 s
};

Estado estado = AGUARDANDO_BOTAO;

unsigned long inicioEstado = 0;

bool vibrando = false;
unsigned long inicioVibracao = 0;

bool avisoTocado = false;
bool contagemTocada = false;

bool dfDisponivel = false;

// Debounce do botão
bool ultimaLeituraBotao = HIGH;
bool estadoBotaoEstavel = HIGH;
unsigned long ultimaMudancaBotao = 0;

// Medição de ruído
float amplitudeRuido = 0;
bool ruidoInicializado = false;

bool janelaAtiva = false;
unsigned long inicioJanela = 0;
int maiorLeitura = 0;
int menorLeitura = 1023;

unsigned long ultimaAtividadeSonora = 0;

int volumeAtual = -1;

unsigned long ultimaImpressao = 0;

// ---------------- CONFIGURAÇÃO ----------------

void setup() {

  pinMode(botao, INPUT_PULLUP);

  pinMode(motor, OUTPUT);
  pinMode(ledVermelho, OUTPUT);
  pinMode(ledVerde, OUTPUT);
  pinMode(rgbVermelho, OUTPUT);
  pinMode(rgbVerde, OUTPUT);

  pinMode(pinoBusy, INPUT);

  digitalWrite(motor, LOW);

  // Vermelho aceso logo ao ligar
  semaforoVermelho();

  Serial.begin(9600);
  comunicacaoDF.begin(9600);

  if (player.begin(comunicacaoDF)) {
    dfDisponivel = true;
    Serial.println("DFPlayer conectado!");
  } else {
    Serial.println("DFPlayer nao encontrado.");
  }

  // Calibração inicial: mede o ambiente por cerca de 1 s
  // (ignora o primeiro 0,5 s para evitar o "estalo" do DFPlayer ao ligar)
  ultimaAtividadeSonora = millis();

  unsigned long inicioCalibracao = millis();
  while (millis() - inicioCalibracao < 1000) {
    atualizarRuido();
  }

  ajustarVolume();

  estado = AGUARDANDO_BOTAO;

  Serial.println("Sistema iniciado. Aguardando botao...");
}

// ---------------- LOOP PRINCIPAL ----------------

void loop() {

  unsigned long agora = millis();

  // Lê o botão sempre, assim apertos durante o ciclo são descartados
  bool apertou = botaoPressionado();

  atualizarVibracao();

  switch (estado) {

    case AGUARDANDO_BOTAO:

      if (apertou) {
        estado = FECHADO_AGUARDE;
        inicioEstado = agora;

        iniciarVibracao();
        tocarFaixa(faixaFechado);

        Serial.println("Botao apertado: semaforo fechado, aguarde.");
      }
      break;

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

    case ABERTO: {

      unsigned long decorrido = agora - inicioEstado;

      if (decorrido >= duracaoAberto) {

        estado = AGUARDANDO_BOTAO;
        semaforoVermelho();

        Serial.println("Semaforo FECHADO. Aguardando botao...");

      } else {

        // Faltando 20 s
        if (!avisoTocado &&
            decorrido >= duracaoAberto - restanteAviso) {
          avisoTocado = true;
          tocarFaixa(faixaAviso);
        }

        // Faltando 11 s
        if (!contagemTocada &&
            decorrido >= duracaoAberto - restanteContagem) {
          contagemTocada = true;
          tocarFaixa(faixaContagem);
        }
      }
      break;
    }
  }

  atualizarRuido();
  monitorSerial();
}

// ---------------- SEMÁFORO ----------------

void semaforoVermelho() {

  digitalWrite(ledVermelho, HIGH);
  digitalWrite(ledVerde, LOW);

  analogWrite(rgbVermelho, intensidadeVermelho);
  analogWrite(rgbVerde, 0);
}

void semaforoVerde() {

  digitalWrite(ledVermelho, LOW);
  digitalWrite(ledVerde, HIGH);

  analogWrite(rgbVermelho, 0);
  analogWrite(rgbVerde, intensidadeVerde);
}

// ---------------- BOTÃO (com debounce) ----------------
// Retorna true uma única vez a cada aperto.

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

// ---------------- VIBRAÇÃO ----------------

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

// ---------------- DFPLAYER ----------------

bool vozTocando() {

  if (!dfDisponivel) {
    return false;
  }

  return digitalRead(pinoBusy) == LOW;
}

void tocarFaixa(int faixa) {

  Serial.print("Tocando faixa ");
  Serial.println(faixa);

  if (!dfDisponivel) {
    return;
  }

  // Ajusta o volume ao ruído do ambiente antes de tocar
  ajustarVolume();

  player.playMp3Folder(faixa);

  // Marca que o alto-falante vai começar a tocar (BUSY demora a descer)
  ultimaAtividadeSonora = millis();
}

// ---------------- VOLUME AUTOMÁTICO ----------------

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

void ajustarVolume() {

  if (!dfDisponivel) {
    return;
  }

  int alvo = calcularVolumeAlvo();

  if (alvo != volumeAtual) {

    player.volume(alvo);
    volumeAtual = alvo;

    Serial.print("Volume ajustado para ");
    Serial.println(alvo);

    // Pequena pausa para o DFPlayer processar antes do próximo comando
    delay(30);
  }
}

// ---------------- MEDIÇÃO DO RUÍDO ----------------
// Amostra o sensor em janelas de 50 ms (sem travar o programa)
// e usa a diferença entre o maior e o menor valor lido (amplitude).
// Não mede enquanto o alto-falante toca ou o motor vibra.

void atualizarRuido() {

  unsigned long agora = millis();

  if (vozTocando() || vibrando) {
    ultimaAtividadeSonora = agora;
  }

  // Aguarda um tempo de "silêncio" após alto-falante/motor
  if (agora - ultimaAtividadeSonora < silencioAposSom) {
    janelaAtiva = false;
    return;
  }

  if (!janelaAtiva) {
    janelaAtiva = true;
    inicioJanela = agora;
    maiorLeitura = 0;
    menorLeitura = 1023;
  }

  int leitura = analogRead(sensor);

  if (leitura > maiorLeitura) {
    maiorLeitura = leitura;
  }

  if (leitura < menorLeitura) {
    menorLeitura = leitura;
  }

  if (agora - inicioJanela >= janelaMedicao) {

    int amplitude = maiorLeitura - menorLeitura;

    if (!ruidoInicializado) {
      amplitudeRuido = amplitude;
      ruidoInicializado = true;
    } else {
      amplitudeRuido += fatorSuavizacao * (amplitude - amplitudeRuido);
    }

    janelaAtiva = false;
  }
}

// ---------------- MONITOR SERIAL ----------------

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