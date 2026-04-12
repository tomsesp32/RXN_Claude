#include <Arduino.h>
#include <FastLED.h>
#include <Wire.h>
#include "SparkFunLIS3DH.h"
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

#ifdef IS_HUB
#include <WebServer.h>
#include <ESPmDNS.h>
#endif

// ── Hardware ────────────────────────────────────────────────────────────────
#define LED_PIN    14
#define NUM_LEDS   64
#define GRID_W     8
#define GRID_H     8
#define BRIGHTNESS 20
#define INT_PIN    27

#ifdef ARDUINO_FEATHER_ESP32
  #define I2C_SDA 23
#else
  #define I2C_SDA 21
#endif
#define I2C_SCL 22

// LIS3DH registers
#define CTRL_REG3  0x22
#define CTRL_REG5  0x24
#define CLICK_CFG  0x38
#define CLICK_SRC  0x39
#define CLICK_THS  0x3A
#define TIME_LIMIT 0x3B

// ── WiFi / ESP-NOW ───────────────────────────────────────────────────────────
#define ESPNOW_CHANNEL 1
#define AP_SSID        "RXN-Hub"
#define AP_PASS        "rxn12345"

uint8_t HUB_MAC[]   = {0xE8, 0x6B, 0xEA, 0xFC, 0xC3, 0xE0};
uint8_t SPOKE_MAC[] = {0xE8, 0x6B, 0xEA, 0xFC, 0xC1, 0x98};

enum MsgType : uint8_t {
  MSG_RXN_TIME  = 0,  // spoke → hub: reaction time report
  MSG_START     = 1,  // hub → spoke: start game
  MSG_STOP      = 2,  // hub → spoke: stop game
};

typedef struct {
  MsgType  type;
  uint8_t  puck_id;
  uint32_t reaction_time_ms;
} RxnMessage;

volatile bool       rxnReceived = false;
RxnMessage          rxnIncoming;

// ── Game timing ──────────────────────────────────────────────────────────────
#define FADE_TIME         250    // ms to fade in/out palette color
#define HOLD_TIME         500    // ms to hold palette color
#define STARBURST_TIME   1000    // ms for starburst animation
#define BREATH_PERIOD    3000    // ms per breath cycle (0.3 Hz)
#define TEST_TIME_MS     5000    // mean interval between tests (ms)
#define DEV_TEST_TIME_MS 3000    // std deviation of test interval (ms)

// ── Shared game state (volatile: accessed from multiple cores/ISRs) ──────────
volatile bool    gameRunning  = false;
volatile uint8_t difficulty   = 1;      // 0=Easy 1=Medium 2=Hard (unused in v1)
volatile float   avgRxnTime   = 0;
volatile uint32_t rxnCount    = 0;
uint32_t         totalRxnTime = 0;

// ── Colors ───────────────────────────────────────────────────────────────────
const CRGB COLOR_RIGHT = CRGB(255, 0, 0);
const CRGB COLOR_LEFT  = CRGB(0, 255, 0);

const CRGB palette[] = {
  CRGB(0,   0,   255),
  CRGB(255, 165, 0),
  CRGB(0,   255, 255),
  CRGB(255, 0,   255),
  CRGB(255, 255, 0),
  CRGB(128, 0,   255),
};
const uint8_t PALETTE_SIZE = sizeof(palette) / sizeof(palette[0]);

CRGB leds[NUM_LEDS];
LIS3DH imu(I2C_MODE, 0x19);
bool imuOK = false;
volatile bool tapDetected = false;

enum State { IDLE, CYCLING, WAITING_FOR_TAP };
volatile State gameState = IDLE;

// ── Web UI HTML (hub only) ───────────────────────────────────────────────────
#ifdef IS_HUB
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>RXN</title>
  <style>
    body { font-family: sans-serif; text-align: center; padding: 30px;
           background: #111; color: #eee; }
    h1   { color: #f44; font-size: 48px; margin-bottom: 10px; }
    .diff { margin: 20px 0; }
    .diff label { font-size: 22px; margin: 0 14px; }
    .btn { padding: 20px 50px; font-size: 26px; border: none;
           border-radius: 12px; cursor: pointer; margin: 10px; }
    #startBtn { background: #3a3; color: #fff; }
    #stopBtn  { background: #a33; color: #fff; }
    .stat-label { font-size: 20px; color: #aaa; margin-top: 30px; }
    .stat-value { font-size: 72px; font-weight: bold; color: #ff0; }
    .tap-count  { font-size: 22px; color: #aaa; margin-top: 10px; }
  </style>
</head>
<body>
  <h1>RXN</h1>
  <div class="diff">
    <label><input type="radio" name="diff" value="0" onchange="setDiff(0)"> Easy</label>
    <label><input type="radio" name="diff" value="1" checked onchange="setDiff(1)"> Medium</label>
    <label><input type="radio" name="diff" value="2" onchange="setDiff(2)"> Hard</label>
  </div>
  <br>
  <button class="btn" id="startBtn" onclick="startGame()">&#9654; Start</button>
  <button class="btn" id="stopBtn"  onclick="stopGame()">&#9632; Stop</button>
  <div class="stat-label">Avg Reaction Time</div>
  <div class="stat-value" id="avgTime">—</div>
  <div class="stat-label">ms</div>
  <div class="tap-count">Taps: <span id="tapCount">0</span></div>
  <script>
    function setDiff(v) { fetch('/difficulty?level=' + v); }
    function startGame() { fetch('/start'); }
    function stopGame()  { fetch('/stop');  }
    setInterval(() => {
      fetch('/stats').then(r => r.json()).then(d => {
        document.getElementById('avgTime').innerText =
          d.count > 0 ? Math.round(d.avg_rxn_ms) : '\u2014';
        document.getElementById('tapCount').innerText = d.count;
      }).catch(() => {});
    }, 1000);
  </script>
</body>
</html>
)rawliteral";

WebServer server(80);

void handleRoot() {
  server.send(200, "text/html", INDEX_HTML);
}

void handleStart() {
  totalRxnTime = 0;
  rxnCount     = 0;
  avgRxnTime   = 0;
  gameRunning  = true;
  server.send(200, "text/plain", "OK");
  Serial.println("Game START from iPad — stats reset");
  RxnMessage msg = {MSG_START, 0, 0};
  esp_now_send(SPOKE_MAC, (uint8_t *)&msg, sizeof(msg));
}

void handleStop() {
  gameRunning = false;
  gameState   = IDLE;
  server.send(200, "text/plain", "OK");
  Serial.println("Game STOP from iPad");
  RxnMessage msg = {MSG_STOP, 0, 0};
  esp_now_send(SPOKE_MAC, (uint8_t *)&msg, sizeof(msg));
}

void handleDifficulty() {
  if (server.hasArg("level"))
    difficulty = server.arg("level").toInt();
  server.send(200, "text/plain", "OK");
  Serial.printf("Difficulty set to %u\n", (uint8_t)difficulty);
}

void handleStats() {
  char buf[80];
  snprintf(buf, sizeof(buf),
    "{\"avg_rxn_ms\":%.1f,\"count\":%u,\"running\":%s}",
    (float)avgRxnTime, (uint32_t)rxnCount,
    gameRunning ? "true" : "false");
  server.send(200, "application/json", buf);
}

void webServerTask(void *parameter) {
  server.on("/",           handleRoot);
  server.on("/start",      handleStart);
  server.on("/stop",       handleStop);
  server.on("/difficulty", handleDifficulty);
  server.on("/stats",      handleStats);
  server.begin();
  Serial.println("Web server started — http://rxn.local");
  for (;;) {
    server.handleClient();
    delay(2);
  }
}
#endif  // IS_HUB

// ── ISR ──────────────────────────────────────────────────────────────────────
void IRAM_ATTR onTap() {
  tapDetected = true;
}

// ── ESP-NOW callbacks ────────────────────────────────────────────────────────
void onSent(const uint8_t *mac, esp_now_send_status_t status) {}

void onReceive(const uint8_t *mac, const uint8_t *data, int len) {
  RxnMessage msg;
  memcpy(&msg, data, sizeof(msg));
#ifdef IS_HUB
  // Hub receives reaction times from spokes
  if (msg.type == MSG_RXN_TIME) {
    memcpy((void*)&rxnIncoming, &msg, sizeof(msg));
    rxnReceived = true;
  }
#else
  // Spoke receives start/stop from hub
  if (msg.type == MSG_START) {
    gameRunning = true;
    Serial.println("START received from hub");
  } else if (msg.type == MSG_STOP) {
    gameRunning = false;
    gameState   = IDLE;
    Serial.println("STOP received from hub");
  }
#endif
}

// ── LED helpers ──────────────────────────────────────────────────────────────
uint8_t xyToLED(uint8_t col, uint8_t row) {
  return (row % 2 == 0) ? row * GRID_W + col
                        : row * GRID_W + (GRID_W - 1 - col);
}

void fadeTo(CRGB target, uint32_t duration) {
  CRGB start = leds[0];
  uint32_t steps = duration / 10;
  for (uint32_t i = 0; i <= steps; i++) {
    fill_solid(leds, NUM_LEDS, blend(start, target, (uint8_t)((i * 255) / steps)));
    FastLED.show();
    delay(10);
  }
}

void starburst() {
  uint32_t start = millis();
  while (millis() - start < STARBURST_TIME) {
    float elapsed   = (millis() - start) / (float)STARBURST_TIME;
    float waveFront = elapsed * 7.0;
    for (uint8_t col = 0; col < GRID_W; col++) {
      for (uint8_t row = 0; row < GRID_H; row++) {
        float dx = col - 3.5f, dy = row - 3.5f;
        float dist = sqrt(dx*dx + dy*dy);
        float diff = waveFront - dist;
        uint8_t b = (diff >= 0 && diff < 1.5) ? (uint8_t)(255*(1.0-diff/1.5)) : 0;
        leds[xyToLED(col, row)] = CRGB(b, b, b);
      }
    }
    FastLED.show();
    delay(20);
  }
  fill_solid(leds, NUM_LEDS, CRGB::Black);
  FastLED.show();
}

// Approximate Gaussian random interval using sum of 3 uniforms (central limit theorem)
// Returns a value roughly centered on TEST_TIME_MS with std dev DEV_TEST_TIME_MS
// Clamped to [1000, TEST_TIME_MS * 3] ms
uint32_t randomTestInterval() {
  float u = ((float)random(1000) + random(1000) + random(1000)) / 1000.0f - 1.5f;
  int32_t interval = (int32_t)(TEST_TIME_MS + u * DEV_TEST_TIME_MS * 2);
  if (interval < 1000) interval = 1000;
  if (interval > TEST_TIME_MS * 3) interval = TEST_TIME_MS * 3;
  return (uint32_t)interval;
}

// ── Reaction time recording (hub only) ──────────────────────────────────────
void recordReaction(uint8_t puck_id, uint32_t rxn_ms) {
  totalRxnTime += rxn_ms;
  rxnCount++;
  avgRxnTime = totalRxnTime / (float)rxnCount;
  Serial.printf("Puck %u: %ums | avg: %.0fms (%u taps)\n",
    puck_id, rxn_ms, (float)avgRxnTime, (uint32_t)rxnCount);
}

// ── Init ─────────────────────────────────────────────────────────────────────
void initWiFiAndESPNow() {
#ifdef IS_HUB
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, AP_PASS, ESPNOW_CHANNEL);
  Serial.printf("AP started — SSID: %s  IP: %s\n",
    AP_SSID, WiFi.softAPIP().toString().c_str());
  if (MDNS.begin("rxn"))
    Serial.println("mDNS: http://rxn.local");
#else
  WiFi.mode(WIFI_STA);
  esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
#endif

  Serial.printf("MAC: %s\n", WiFi.macAddress().c_str());

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init FAILED");
    return;
  }
  esp_now_register_send_cb(onSent);
  esp_now_register_recv_cb(onReceive);

  esp_now_peer_info_t peer = {};
  peer.channel = ESPNOW_CHANNEL;
  peer.encrypt = false;
#ifdef IS_HUB
  memcpy(peer.peer_addr, SPOKE_MAC, 6);
#else
  memcpy(peer.peer_addr, HUB_MAC, 6);
#endif
  if (esp_now_add_peer(&peer) != ESP_OK)
    Serial.println("Add peer FAILED");
  else
    Serial.println("ESP-NOW ready");
}

// ── Setup ────────────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);

  FastLED.addLeds<WS2812B, LED_PIN, GRB>(leds, NUM_LEDS);
  FastLED.setBrightness(BRIGHTNESS);
  fill_solid(leds, NUM_LEDS, CRGB::Black);
  FastLED.show();

  Wire.begin(I2C_SDA, I2C_SCL);
  delay(50);

  if (imu.begin() != 0) {
    Serial.println("LIS3DH: FAILED");
  } else {
    imuOK = true;
    Serial.println("LIS3DH: OK");
    imu.writeRegister(CLICK_CFG, 0x15);
    imu.writeRegister(CLICK_THS, 0x0A);
    imu.writeRegister(TIME_LIMIT, 0x08);
    imu.writeRegister(CTRL_REG5, 0x08);
    imu.writeRegister(CTRL_REG3, 0x80);
    pinMode(INT_PIN, INPUT);
    attachInterrupt(digitalPinToInterrupt(INT_PIN), onTap, RISING);
  }

  initWiFiAndESPNow();

#ifdef IS_HUB
  Serial.println("Role: HUB");
  xTaskCreatePinnedToCore(webServerTask, "WebServer", 8192, NULL, 1, NULL, 0);
#else
  Serial.println("Role: SPOKE");
#endif
}

// ── Game loop (core 1) ───────────────────────────────────────────────────────
void runIdle() {
  uint32_t t = millis() % BREATH_PERIOD;
  uint8_t b = (t < BREATH_PERIOD / 2)
    ? map(t, 0, BREATH_PERIOD / 2, 0, 40)
    : map(t, BREATH_PERIOD / 2, BREATH_PERIOD, 40, 0);
  fill_solid(leds, NUM_LEDS, CRGB(b, 0, 0));
  FastLED.show();
}

void runCycling() {
  fadeTo(palette[random8(PALETTE_SIZE)], FADE_TIME);
  delay(HOLD_TIME);
  fadeTo(CRGB::Black, FADE_TIME);
}

void loop() {
  static uint32_t stateStart = millis();

#ifdef IS_HUB
  if (rxnReceived) {
    rxnReceived = false;
    recordReaction(rxnIncoming.puck_id, rxnIncoming.reaction_time_ms);
  }
#endif

  if (!gameRunning) {
    runIdle();
    gameState  = IDLE;
    stateStart = millis();
    return;
  }

  if (gameState == IDLE) {
    fill_solid(leds, NUM_LEDS, CRGB::Black);
    FastLED.show();
    gameState  = CYCLING;
    stateStart = millis();

  } else if (gameState == CYCLING) {
    static uint32_t nextTestInterval = TEST_TIME_MS;
    runCycling();
    if (millis() - stateStart >= nextTestInterval) {
      bool isRed = random(2);  // 50/50 red or green
      CRGB testColor = isRed ? COLOR_RIGHT : COLOR_LEFT;
      Serial.printf("TEST — hit %s\n", isRed ? "RED (right)" : "GREEN (left)");
      tapDetected = false;
      fill_solid(leds, NUM_LEDS, testColor);
      FastLED.show();
      nextTestInterval = randomTestInterval();
      Serial.printf("Next test interval: %ums\n", nextTestInterval);
      gameState  = WAITING_FOR_TAP;
      stateStart = millis();
    }

  } else if (gameState == WAITING_FOR_TAP) {
    if (tapDetected) {
      tapDetected = false;
      uint8_t src = 0;
      imu.readRegister(&src, CLICK_SRC);
      uint32_t rxn_ms = millis() - stateStart;

#ifdef IS_HUB
      recordReaction(0, rxn_ms);
#else
      RxnMessage msg = {MSG_RXN_TIME, 1, rxn_ms};
      esp_now_send(HUB_MAC, (uint8_t *)&msg, sizeof(msg));
      Serial.printf("Sent reaction: %ums\n", rxn_ms);
#endif

      starburst();
      gameState  = CYCLING;
      stateStart = millis();
    }
  }
}
