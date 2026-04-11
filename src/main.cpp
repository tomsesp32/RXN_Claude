#include <Arduino.h>
#include <FastLED.h>
#include <Wire.h>
#include "SparkFunLIS3DH.h"

#define LED_PIN    14
#define NUM_LEDS   64
#define BRIGHTNESS 40
#define INT_PIN    27

#ifdef ARDUINO_FEATHER_ESP32
  #define I2C_SDA 23  // Adafruit HUZZAH32
#else
  #define I2C_SDA 21  // SparkFun ESP32 Thing Plus
#endif
#define I2C_SCL 22

// LIS3DH registers
#define CTRL_REG3  0x22
#define CTRL_REG5  0x24
#define CLICK_CFG  0x38
#define CLICK_SRC  0x39
#define CLICK_THS  0x3A
#define TIME_LIMIT 0x3B

// Game colors — red and green are reserved for right/left hand cues
const CRGB COLOR_RIGHT = CRGB(255, 0, 0);    // red   = hit with right hand
const CRGB COLOR_LEFT  = CRGB(0, 255, 0);    // green = hit with left hand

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
String i2cResult = "";
volatile bool tapDetected = false;

void IRAM_ATTR onTap() {
  tapDetected = true;
}

void setup() {
  Serial.begin(115200);

  FastLED.addLeds<WS2812B, LED_PIN, GRB>(leds, NUM_LEDS);
  FastLED.setBrightness(BRIGHTNESS);
  fill_solid(leds, NUM_LEDS, CRGB::Black);
  FastLED.show();

  Wire.begin(I2C_SDA, I2C_SCL);
  delay(50);

  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      char buf[16];
      snprintf(buf, sizeof(buf), "0x%02X ", addr);
      i2cResult += buf;
    }
  }
  if (i2cResult.length() == 0) i2cResult = "none";

  if (imu.begin() != 0) {
    imuOK = false;
  } else {
    imuOK = true;
    imu.writeRegister(CLICK_CFG, 0x15);  // single tap on X, Y, Z
    imu.writeRegister(CLICK_THS, 0x0A);  // ~0.3g at ±2g range (sensitive)
    imu.writeRegister(TIME_LIMIT, 0x08); // 160ms max tap duration at 50Hz ODR
    imu.writeRegister(CTRL_REG5, 0x08);  // latch CLICK_SRC until read
    imu.writeRegister(CTRL_REG3, 0x80);  // route click interrupt to INT1 pin

    pinMode(INT_PIN, INPUT);
    attachInterrupt(digitalPinToInterrupt(INT_PIN), onTap, RISING);
  }
}

void loop() {
  static uint32_t loopCount = 0;
  Serial.printf("-- heartbeat %u | I2C: %s | LIS3DH: %s --\n",
    ++loopCount, i2cResult.c_str(), imuOK ? "OK" : "FAILED");

  if (imuOK && tapDetected) {
    tapDetected = false;
    uint8_t src = 0;
    imu.readRegister(&src, CLICK_SRC);  // clears the latched interrupt
    Serial.printf("TAP!  CLICK_SRC=0x%02X  axis:%s%s%s\n",
      src,
      (src & 0x01) ? "X " : "",
      (src & 0x02) ? "Y " : "",
      (src & 0x04) ? "Z " : "");
    fill_solid(leds, NUM_LEDS, CRGB::Red);
    FastLED.show();
    delay(200);
    fill_solid(leds, NUM_LEDS, CRGB::Black);
    FastLED.show();
  }

  delay(50);
}
