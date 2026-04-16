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

uint8_t HUB_MAC[]    = {0xE8, 0x6B, 0xEA, 0xFC, 0xC3, 0xE0};
uint8_t SPOKE1_MAC[] = {0xE8, 0x6B, 0xEA, 0xFC, 0xC1, 0x98};
uint8_t SPOKE2_MAC[] = {0xF0, 0x24, 0xF9, 0x54, 0x21, 0x3C};
uint8_t SPOKE3_MAC[] = {0xF0, 0x24, 0xF9, 0x54, 0x0C, 0x24};

uint8_t *ALL_SPOKES[] = {SPOKE1_MAC, SPOKE2_MAC, SPOKE3_MAC};
const uint8_t NUM_SPOKES = 3;

#ifndef PUCK_ID
#define PUCK_ID 1
#endif

enum MsgType : uint8_t {
  MSG_RXN_TIME  = 0,  // spoke → hub: reaction time report
  MSG_START     = 1,  // hub → spoke: start game
  MSG_STOP      = 2,  // hub → spoke: stop game
  MSG_PAUSE     = 3,  // hub → spoke: pause game
};

typedef struct {
  MsgType  type;
  uint8_t  puck_id;
  uint32_t reaction_time_ms;
} RxnMessage;

volatile bool       rxnReceived = false;
RxnMessage          rxnIncoming;

// ── Game timing ──────────────────────────────────────────────────────────────
#define WAVE_CYCLE_MS    4000    // ms for one color's ring wave to travel center→edge
#define WAVE_WIDTH        2.0f   // ring-widths thick the wave appears
#define STARBURST_TIME   1000    // ms for starburst animation
#define BREATH_PERIOD    3000    // ms per breath cycle (0.3 Hz)

// Difficulty scaling: index 0=Easy, 1=Medium, 2=Hard
// test_time = 4.0 * change_diff[level] seconds
// dev_test_time = 1.0 * change_diff[level] seconds
const float CHANGE_DIFF[] = {0.8f, 0.6f, 0.4f};

// ── Shared game state (volatile: accessed from multiple cores/ISRs) ──────────
volatile bool    gameRunning  = false;
volatile bool    gamePaused   = false;
volatile uint8_t difficulty   = 1;      // 0=Easy 1=Medium 2=Hard
volatile float   avgRxnTime   = 0;
volatile uint32_t rxnCount    = 0;
uint32_t         totalRxnTime = 0;

// ── Hub-only countdown state ─────────────────────────────────────────────────
#ifdef IS_HUB
volatile uint32_t gameDurationMs = 180000;  // default 3 min; set via /timer
volatile uint32_t gameElapsedMs  = 0;       // accumulated play time (pauses excluded)
volatile uint32_t gameResumeMs   = 0;       // millis() when game last started/resumed
#endif

uint32_t getTestTimeMs()    { return (uint32_t)(4000.0f * CHANGE_DIFF[difficulty]); }
uint32_t getDevTestTimeMs() { return (uint32_t)(1000.0f * CHANGE_DIFF[difficulty]); }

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
  <meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
  <title>RXN</title>
  <style>
    *{box-sizing:border-box;margin:0;padding:0}
    body{font-family:-apple-system,sans-serif;background:#111;color:#eee;
         text-align:center;padding:28px 20px 20px}
    h1{color:#f44;font-size:56px;font-weight:800;margin-bottom:18px}
    .diff{display:flex;justify-content:center;margin-bottom:18px}
    .diff-btn{flex:1;max-width:100px;padding:12px 0;font-size:16px;
              background:#333;color:#aaa;border:1px solid #555;cursor:pointer}
    .diff-btn:first-child{border-radius:8px 0 0 8px}
    .diff-btn:last-child{border-radius:0 8px 8px 0}
    .diff-btn.active{background:#a33;color:#fff;border-color:#a33}
    .controls{display:flex;justify-content:center;gap:10px;margin-bottom:22px}
    .btn{flex:1;max-width:90px;height:58px;font-size:26px;
         border:none;border-radius:12px;cursor:pointer}
    #startBtn{background:#3a3;color:#fff}
    #stopBtn{background:#a33;color:#fff}
    #pauseBtn{background:#a70;color:#fff}
    .timer-row{display:flex;align-items:center;justify-content:center;
               gap:14px;margin-bottom:22px}
    .arr-col{display:flex;flex-direction:column;gap:6px}
    .arr-btn{width:44px;height:44px;font-size:20px;
             background:#333;color:#eee;border:none;border-radius:8px;cursor:pointer}
    #timerDisplay{font-size:58px;font-weight:700;color:#eee;
                  font-variant-numeric:tabular-nums;min-width:130px;letter-spacing:1px}
    .stat-label{font-size:16px;color:#888;margin-bottom:4px}
    .stat-value{font-size:80px;font-weight:800;color:#ff0;line-height:1}
    .stat-unit{font-size:16px;color:#888;margin-bottom:14px}
    .tap-count{font-size:18px;color:#888}
    @media(min-width:768px){
      h1{font-size:72px}
      #timerDisplay{font-size:72px}
      .stat-value{font-size:96px}
      .btn{max-width:120px;height:64px}
    }
  </style>
</head>
<body>
  <h1>RXN</h1>
  <div class="diff">
    <button class="diff-btn" onclick="setDiff(0,this)">Easy</button>
    <button class="diff-btn active" onclick="setDiff(1,this)">Medium</button>
    <button class="diff-btn" onclick="setDiff(2,this)">Hard</button>
  </div>
  <div class="controls">
    <button class="btn" id="startBtn" onclick="startGame()">&#9654;</button>
    <button class="btn" id="stopBtn" onclick="stopGame()">&#9632;</button>
    <button class="btn" id="pauseBtn" onclick="pauseGame()">&#9646;&#9646;</button>
  </div>
  <div class="timer-row">
    <div class="arr-col">
      <button class="arr-btn" onclick="adjMins(1)">&#9650;</button>
      <button class="arr-btn" onclick="adjMins(-1)">&#9660;</button>
    </div>
    <div id="timerDisplay">3:00</div>
  </div>
  <div class="stat-label">Avg Reaction Time</div>
  <div class="stat-value" id="avgTime">&#8212;</div>
  <div class="stat-unit">ms</div>
  <div class="tap-count">Taps: <span id="tapCount">0</span></div>
  <script>
    var gameMins=3,isRunning=false,isPaused=false;
    function setDiff(v,b){
      document.querySelectorAll('.diff-btn').forEach(function(x){x.classList.remove('active')});
      b.classList.add('active');
      fetch('/difficulty?level='+v);
    }
    function startGame(){fetch('/start')}
    function stopGame(){fetch('/stop')}
    function pauseGame(){fetch('/pause')}
    function adjMins(d){
      if(isRunning||isPaused)return;
      gameMins=Math.max(1,Math.min(9,gameMins+d));
      fetch('/timer?minutes='+gameMins);
      document.getElementById('timerDisplay').innerText=gameMins+':00';
    }
    function fmtTime(ms){
      if(ms<=0)return'0:00';
      var s=Math.ceil(ms/1000),m=Math.floor(s/60),sc=s%60;
      return m+':'+(sc<10?'0':'')+sc;
    }
    setInterval(function(){
      fetch('/stats').then(function(r){return r.json()}).then(function(d){
        document.getElementById('avgTime').innerText=
          d.count>0?Math.round(d.avg_rxn_ms):'\u2014';
        document.getElementById('tapCount').innerText=d.count;
        isRunning=d.running;isPaused=d.paused;
        document.getElementById('timerDisplay').innerText=
          (isRunning||isPaused)?fmtTime(d.remaining_ms):gameMins+':00';
      }).catch(function(){});
    },500);
  </script>
</body>
</html>
)rawliteral";

WebServer server(80);

void handleRoot() {
  server.send(200, "text/html", INDEX_HTML);
}

void handleStart() {
  if (gamePaused) {
    // Resume from pause — preserve stats and elapsed time
    gamePaused   = false;
    gameRunning  = true;
    gameResumeMs = millis();
    server.send(200, "text/plain", "OK");
    Serial.println("Game RESUMED");
  } else {
    // Fresh start — reset stats
    totalRxnTime  = 0;
    rxnCount      = 0;
    avgRxnTime    = 0;
    gameElapsedMs = 0;
    gameResumeMs  = millis();
    gameRunning   = true;
    server.send(200, "text/plain", "OK");
    Serial.println("Game START — stats reset");
  }
  RxnMessage msg = {MSG_START, (uint8_t)difficulty, 0};
  for (uint8_t i = 0; i < NUM_SPOKES; i++)
    esp_now_send(ALL_SPOKES[i], (uint8_t *)&msg, sizeof(msg));
}

void handleStop() {
  gameRunning   = false;
  gamePaused    = false;
  gameElapsedMs = 0;
  gameState     = IDLE;
  server.send(200, "text/plain", "OK");
  Serial.println("Game STOP");
  RxnMessage msg = {MSG_STOP, 0, 0};
  for (uint8_t i = 0; i < NUM_SPOKES; i++)
    esp_now_send(ALL_SPOKES[i], (uint8_t *)&msg, sizeof(msg));
}

void handlePause() {
  if (gameRunning) {
    gameElapsedMs += millis() - gameResumeMs;
    gameRunning    = false;
    gamePaused     = true;
    server.send(200, "text/plain", "OK");
    Serial.println("Game PAUSED");
    RxnMessage msg = {MSG_PAUSE, 0, 0};
    for (uint8_t i = 0; i < NUM_SPOKES; i++)
      esp_now_send(ALL_SPOKES[i], (uint8_t *)&msg, sizeof(msg));
  } else {
    server.send(200, "text/plain", "OK");
  }
}

void handleDifficulty() {
  if (server.hasArg("level"))
    difficulty = server.arg("level").toInt();
  server.send(200, "text/plain", "OK");
  Serial.printf("Difficulty set to %u\n", (uint8_t)difficulty);
}

void handleTimer() {
  if (server.hasArg("minutes")) {
    uint32_t mins = server.arg("minutes").toInt();
    if (mins < 1) mins = 1;
    if (mins > 9) mins = 9;
    gameDurationMs = mins * 60000UL;
  }
  server.send(200, "text/plain", "OK");
  Serial.printf("Game duration set to %u min\n", (uint32_t)(gameDurationMs / 60000));
}

void handleStats() {
  uint32_t elapsed = gameElapsedMs;
  if (gameRunning) elapsed += millis() - gameResumeMs;
  uint32_t remaining = (elapsed >= gameDurationMs) ? 0 : (gameDurationMs - elapsed);
  char buf[160];
  snprintf(buf, sizeof(buf),
    "{\"avg_rxn_ms\":%.1f,\"count\":%u,\"running\":%s,\"paused\":%s,"
    "\"remaining_ms\":%u,\"duration_ms\":%u}",
    (float)avgRxnTime, (uint32_t)rxnCount,
    gameRunning ? "true" : "false",
    gamePaused  ? "true" : "false",
    remaining, (uint32_t)gameDurationMs);
  server.send(200, "application/json", buf);
}

void webServerTask(void *parameter) {
  server.on("/",           handleRoot);
  server.on("/start",      handleStart);
  server.on("/stop",       handleStop);
  server.on("/pause",      handlePause);
  server.on("/timer",      handleTimer);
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
  // Spoke receives start/stop/pause from hub
  if (msg.type == MSG_START) {
    difficulty  = msg.puck_id;   // hub encodes difficulty in puck_id field
    gamePaused  = false;
    gameRunning = true;
    Serial.printf("START received — difficulty %u\n", (uint8_t)difficulty);
  } else if (msg.type == MSG_STOP) {
    gameRunning = false;
    gamePaused  = false;
    gameState   = IDLE;
    Serial.println("STOP received from hub");
  } else if (msg.type == MSG_PAUSE) {
    gameRunning = false;
    gamePaused  = true;
    Serial.println("PAUSE received from hub");
  }
#endif
}

// ── LED helpers ──────────────────────────────────────────────────────────────
uint8_t xyToLED(uint8_t col, uint8_t row) {
  return (row % 2 == 0) ? row * GRID_W + col
                        : row * GRID_W + (GRID_W - 1 - col);
}

// Ring 0 = center 2x2, Ring 3 = outer border
uint8_t ringOf(uint8_t col, uint8_t row) {
  int8_t dc = max((int8_t)(3 - (int8_t)col), max((int8_t)((int8_t)col - 4), (int8_t)0));
  int8_t dr = max((int8_t)(3 - (int8_t)row), max((int8_t)((int8_t)row - 4), (int8_t)0));
  return (uint8_t)max(dc, dr);
}

uint8_t waveBrightness(float wave, float r) {
  float diff = wave - r;
  if (diff >= 0.0f && diff < WAVE_WIDTH)
    return (uint8_t)(255.0f * (1.0f - diff / WAVE_WIDTH));
  return 0;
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
  uint32_t testMs = getTestTimeMs();
  uint32_t devMs  = getDevTestTimeMs();
  float u = ((float)random(1000) + random(1000) + random(1000)) / 1000.0f - 1.5f;
  int32_t interval = (int32_t)(testMs + u * devMs * 2);
  if (interval < 1000)              interval = 1000;
  if (interval > (int32_t)(testMs * 3)) interval = testMs * 3;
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
  WiFi.softAP(AP_SSID, nullptr, ESPNOW_CHANNEL);
  Serial.printf("AP started — SSID: %s  IP: %s\n",
    AP_SSID, WiFi.softAPIP().toString().c_str());
  if (MDNS.begin("rxn"))
    Serial.println("mDNS: http://rxn.local");
#else
  WiFi.mode(WIFI_STA);
  esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
#endif

  Serial.printf("MAC: %s\n", WiFi.macAddress().c_str());

  // Seed both RNGs from the device-specific MAC bytes so each puck runs a unique sequence
  uint8_t mac[6];
  WiFi.macAddress(mac);
  uint32_t seed = ((uint32_t)mac[3] << 16) | ((uint32_t)mac[4] << 8) | mac[5];
  randomSeed(seed);
  random16_set_seed((uint16_t)seed);
  Serial.printf("RNG seed: 0x%06X\n", seed);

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
  for (uint8_t i = 0; i < NUM_SPOKES; i++) {
    memcpy(peer.peer_addr, ALL_SPOKES[i], 6);
    if (esp_now_add_peer(&peer) != ESP_OK)
      Serial.printf("Add peer %u FAILED\n", i + 1);
    else
      Serial.printf("Peer %u added\n", i + 1);
  }
  Serial.println("ESP-NOW ready");
#else
  memcpy(peer.peer_addr, HUB_MAC, 6);
  if (esp_now_add_peer(&peer) != ESP_OK)
    Serial.println("Add peer FAILED");
  else
    Serial.println("ESP-NOW ready");
#endif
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

// Non-blocking ring animation. Call resetCycling=true once when entering CYCLING state.
// Each call renders one frame; the game loop can interrupt at any time for a test.
void runCycling(bool reset = false) {
  static uint32_t cycleStart = 0;
  static uint8_t  colorIdx   = 0;

  if (reset) {
    cycleStart = millis();
    colorIdx   = random8(PALETTE_SIZE);
    return;
  }

  uint32_t elapsed = millis() - cycleStart;
  if (elapsed >= WAVE_CYCLE_MS) {
    cycleStart = millis();
    colorIdx   = (colorIdx + 1) % PALETTE_SIZE;
    elapsed    = 0;
  }

  float t     = elapsed / (float)WAVE_CYCLE_MS;
  float wave1 = t * (3.0f + WAVE_WIDTH);
  float wave2 = wave1 - 3.0f;
  CRGB  cur   = palette[colorIdx];
  CRGB  next  = palette[(colorIdx + 1) % PALETTE_SIZE];

  for (uint8_t col = 0; col < GRID_W; col++) {
    for (uint8_t row = 0; row < GRID_H; row++) {
      float   r  = (float)ringOf(col, row);
      uint8_t b1 = waveBrightness(wave1, r);
      uint8_t b2 = waveBrightness(wave2, r);
      leds[xyToLED(col, row)] = CRGB(
        (uint8_t)(((uint16_t)cur.r * b1 + (uint16_t)next.r * b2) / 255),
        (uint8_t)(((uint16_t)cur.g * b1 + (uint16_t)next.g * b2) / 255),
        (uint8_t)(((uint16_t)cur.b * b1 + (uint16_t)next.b * b2) / 255)
      );
    }
  }
  FastLED.show();
  delay(16);
}

void loop() {
  static uint32_t stateStart        = millis();
  static uint32_t nextTestInterval  = 0;

#ifdef IS_HUB
  if (rxnReceived) {
    rxnReceived = false;
    recordReaction(rxnIncoming.puck_id, rxnIncoming.reaction_time_ms);
  }
  // Auto-stop when countdown expires
  if (gameRunning && (gameElapsedMs + (millis() - gameResumeMs)) >= gameDurationMs) {
    gameRunning   = false;
    gamePaused    = false;
    gameElapsedMs = 0;
    gameState     = IDLE;
    Serial.println("Game ended — time expired");
    RxnMessage msg = {MSG_STOP, 0, 0};
    for (uint8_t i = 0; i < NUM_SPOKES; i++)
      esp_now_send(ALL_SPOKES[i], (uint8_t *)&msg, sizeof(msg));
  }
#endif

  if (!gameRunning) {
    if (gamePaused) return;   // hold current LED state while paused
    runIdle();
    gameState  = IDLE;
    stateStart = millis();
    return;
  }

  if (gameState == IDLE) {
    fill_solid(leds, NUM_LEDS, CRGB::Black);
    FastLED.show();
    gameState        = CYCLING;
    stateStart       = millis();
    nextTestInterval = randomTestInterval();
    runCycling(true);  // reset color index and cycle timer

  } else if (gameState == CYCLING) {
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
    } else {
      runCycling();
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
      RxnMessage msg = {MSG_RXN_TIME, PUCK_ID, rxn_ms};
      esp_now_send(HUB_MAC, (uint8_t *)&msg, sizeof(msg));
      Serial.printf("Sent reaction: %ums\n", rxn_ms);
#endif

      starburst();
      gameState  = CYCLING;
      stateStart = millis();
    }
  }
}
