#include <Arduino.h>
#include <FastLED.h>
#include <Wire.h>
#include "SparkFunLIS3DH.h"
#include <WiFi.h>
#include <esp_now.h>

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

// Timing constants
#define IDLE_TIME        5000   // ms of breathing before game starts
#define FADE_TIME         250   // ms to fade in/out palette color
#define HOLD_TIME         500   // ms to hold palette color
#define COLOR_CYCLE_TIME 5000   // ms of color cycling before test
#define STARBURST_TIME   1000   // ms for starburst animation
#define BREATH_PERIOD    3000   // ms per breath cycle (0.3 Hz)

// MAC addresses
uint8_t HUB_MAC[]   = {0xE8, 0x6B, 0xEA, 0xFC, 0xC3, 0xE0};
uint8_t SPOKE_MAC[] = {0xE8, 0x6B, 0xEA, 0xFC, 0xC1, 0x98};

// ESP-NOW message
typedef struct {
  uint8_t  puck_id;
  uint32_t reaction_time_ms;
} RxnMessage;

volatile bool rxnReceived = false;
RxnMessage rxnIncoming;

// Game colors
const CRGB COLOR_RIGHT = CRGB(255, 0, 0);
const CRGB COLOR_LEFT  = CRGB(0, 255, 0);

const CRGB palette[] = {
  CRGB(0,   0,   255),  // blue
  CRGB(255, 165, 0),    // orange
  CRGB(0,   255, 255),  // cyan
  CRGB(255, 0,   255),  // magenta
  CRGB(255, 255, 0),    // yellow
  CRGB(128, 0,   255),  // purple
};
const uint8_t PALETTE_SIZE = sizeof(palette) / sizeof(palette[0]);

CRGB leds[NUM_LEDS];
LIS3DH imu(I2C_MODE, 0x19);
bool imuOK = false;
volatile bool tapDetected = false;

enum State { IDLE, CYCLING, WAITING_FOR_TAP };
State gameState = IDLE;

// Hub reaction time tracking
uint32_t totalRxnTime = 0;
uint32_t rxnCount     = 0;

void IRAM_ATTR onTap() {
  tapDetected = true;
}

// ESP-NOW callbacks
void onSent(const uint8_t *mac, esp_now_send_status_t status) {
  // silent — could log failures if needed
}

void onReceive(const uint8_t *mac, const uint8_t *data, int len) {
  memcpy(&rxnIncoming, data, sizeof(rxnIncoming));
  rxnReceived = true;
}

// Map (col, row) to LED index — serpentine, row 0 = bottom-left
uint8_t xyToLED(uint8_t col, uint8_t row) {
  if (row % 2 == 0)
    return row * GRID_W + col;
  else
    return row * GRID_W + (GRID_W - 1 - col);
}

void fadeTo(CRGB target, uint32_t duration) {
  CRGB start = leds[0];
  uint32_t steps = duration / 10;
  for (uint32_t i = 0; i <= steps; i++) {
    uint8_t t = (i * 255) / steps;
    fill_solid(leds, NUM_LEDS, blend(start, target, t));
    FastLED.show();
    delay(10);
  }
}

void starburst() {
  uint32_t start = millis();
  float maxDist = 5.0;
  while (millis() - start < STARBURST_TIME) {
    float elapsed = (millis() - start) / (float)STARBURST_TIME;
    float waveFront = elapsed * (maxDist + 2.0);
    for (uint8_t col = 0; col < GRID_W; col++) {
      for (uint8_t row = 0; row < GRID_H; row++) {
        float dx = col - 3.5f;
        float dy = row - 3.5f;
        float dist = sqrt(dx * dx + dy * dy);
        float diff = waveFront - dist;
        uint8_t bright = (diff >= 0 && diff < 1.5) ? (uint8_t)(255 * (1.0 - diff / 1.5)) : 0;
        leds[xyToLED(col, row)] = CRGB(bright, bright, bright);
      }
    }
    FastLED.show();
    delay(20);
  }
  fill_solid(leds, NUM_LEDS, CRGB::Black);
  FastLED.show();
}

void recordReaction(uint8_t puck_id, uint32_t rxn_ms) {
  totalRxnTime += rxn_ms;
  rxnCount++;
  float avg = totalRxnTime / (float)rxnCount;
  Serial.printf("Puck %u reaction: %ums | avg: %.0fms over %u taps\n",
    puck_id, rxn_ms, avg, rxnCount);
}

void initESPNow() {
  WiFi.mode(WIFI_STA);
  Serial.printf("MAC: %s\n", WiFi.macAddress().c_str());

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init FAILED");
    return;
  }
  esp_now_register_send_cb(onSent);
  esp_now_register_recv_cb(onReceive);

  esp_now_peer_info_t peer = {};
  peer.channel = 0;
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

  initESPNow();

#ifdef IS_HUB
  Serial.println("Role: HUB");
#else
  Serial.println("Role: SPOKE");
#endif
}

void runIdle() {
  uint32_t t = millis() % BREATH_PERIOD;
  uint8_t brightness = (t < BREATH_PERIOD / 2)
    ? map(t, 0, BREATH_PERIOD / 2, 0, 40)
    : map(t, BREATH_PERIOD / 2, BREATH_PERIOD, 40, 0);
  fill_solid(leds, NUM_LEDS, CRGB(brightness, 0, 0));
  FastLED.show();
}

void runCycling() {
  uint8_t idx = random8(PALETTE_SIZE);
  fadeTo(palette[idx], FADE_TIME);
  delay(HOLD_TIME);
  fadeTo(CRGB::Black, FADE_TIME);
}

void loop() {
  static uint32_t stateStart = millis();

  // Hub: process incoming reaction times from spokes
#ifdef IS_HUB
  if (rxnReceived) {
    rxnReceived = false;
    recordReaction(rxnIncoming.puck_id, rxnIncoming.reaction_time_ms);
  }
#endif

  if (gameState == IDLE) {
    runIdle();
    if (millis() - stateStart >= IDLE_TIME) {
      fill_solid(leds, NUM_LEDS, CRGB::Black);
      FastLED.show();
      gameState = CYCLING;
      stateStart = millis();
    }

  } else if (gameState == CYCLING) {
    runCycling();
    if (millis() - stateStart >= COLOR_CYCLE_TIME) {
      Serial.println("TEST — hit RED");
      tapDetected = false;
      fill_solid(leds, NUM_LEDS, COLOR_RIGHT);
      FastLED.show();
      gameState = WAITING_FOR_TAP;
      stateStart = millis();
    }

  } else if (gameState == WAITING_FOR_TAP) {
    if (tapDetected) {
      tapDetected = false;
      uint8_t src = 0;
      imu.readRegister(&src, CLICK_SRC);
      uint32_t rxn_ms = millis() - stateStart;

#ifdef IS_HUB
      // Hub records its own reaction time directly
      recordReaction(0, rxn_ms);
#else
      // Spoke sends reaction time to hub
      RxnMessage msg;
      msg.puck_id = 1;
      msg.reaction_time_ms = rxn_ms;
      esp_now_send(HUB_MAC, (uint8_t *)&msg, sizeof(msg));
      Serial.printf("Sent reaction: %ums\n", rxn_ms);
#endif

      starburst();
      gameState = CYCLING;
      stateStart = millis();
    }
  }
}
