#include <Arduino.h>
#include <FastLED.h>

#define LED_PIN    14
#define NUM_LEDS   64
#define GRID_W      8
#define GRID_H      8
#define BRIGHTNESS 20

// Timing — tweak these
#define WAVE_CYCLE_MS  4000    // ms for one color's wave to travel center→edge
#define WAVE_WIDTH      2.0f   // ring-widths thick the wave appears

CRGB leds[NUM_LEDS];

const CRGB palette[] = {
  CRGB(0,   0,   255),   // blue
  CRGB(255, 165,   0),   // orange
  CRGB(0,   255, 255),   // cyan
  CRGB(255,   0, 255),   // magenta
  CRGB(255, 255,   0),   // yellow
  CRGB(128,   0, 255),   // purple
};
const uint8_t PALETTE_SIZE = sizeof(palette) / sizeof(palette[0]);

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

// Brightness of a pixel at ring r given a wavefront at position wave
uint8_t waveBrightness(float wave, float r) {
  float diff = wave - r;
  if (diff >= 0.0f && diff < WAVE_WIDTH)
    return (uint8_t)(255.0f * (1.0f - diff / WAVE_WIDTH));
  return 0;
}

// Render one frame with two simultaneous waves.
// wave1/color1 = outgoing color expanding toward edge
// wave2/color2 = incoming color expanding from center (wave2 = wave1 - 3.0)
// The two waves never overlap the same pixel at the same time, so no blending occurs.
void renderFrame(float wave1, CRGB c1, float wave2, CRGB c2) {
  for (uint8_t col = 0; col < GRID_W; col++) {
    for (uint8_t row = 0; row < GRID_H; row++) {
      float   r  = (float)ringOf(col, row);
      uint8_t b1 = waveBrightness(wave1, r);
      uint8_t b2 = waveBrightness(wave2, r);
      leds[xyToLED(col, row)] = CRGB(
        (uint8_t)(((uint16_t)c1.r * b1 + (uint16_t)c2.r * b2) / 255),
        (uint8_t)(((uint16_t)c1.g * b1 + (uint16_t)c2.g * b2) / 255),
        (uint8_t)(((uint16_t)c1.b * b1 + (uint16_t)c2.b * b2) / 255)
      );
    }
  }
  FastLED.show();
}

void setup() {
  Serial.begin(115200);
  FastLED.addLeds<WS2812B, LED_PIN, GRB>(leds, NUM_LEDS);
  FastLED.setBrightness(BRIGHTNESS);
  fill_solid(leds, NUM_LEDS, CRGB::Black);
  FastLED.show();
  Serial.println("Ring test running");
}

void loop() {
  for (uint8_t i = 0; i < PALETTE_SIZE; i++) {
    CRGB cur  = palette[i];
    CRGB next = palette[(i + 1) % PALETTE_SIZE];

    uint32_t start = millis();
    while (millis() - start < WAVE_CYCLE_MS) {
      float t     = (millis() - start) / (float)WAVE_CYCLE_MS;
      float wave1 = t * (3.0f + WAVE_WIDTH);   // outgoing: 0 → 5
      float wave2 = wave1 - 3.0f;              // incoming: starts at center when wave1 hits ring 3
      renderFrame(wave1, cur, wave2, next);
      delay(16);
    }
  }
}
