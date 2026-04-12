# RXN Reaction Time Game

## Hardware
- SparkFun ESP32 Thing Plus (WROOM chip, CH340C USB) — port: `/dev/cu.usbserial-110`
- Adafruit HUZZAH32 ESP32 Feather (CP2104 USB) — port: `/dev/cu.usbserial-022B0B13`
- 8x8 WS2812B LED grid, 64 LEDs, serpentine pattern, `GPIO 14`
- SN74AHCT125N level shifter between GPIO 14 and LED grid data line
- 330 ohm resistor in series on data line
- LIS3DH accelerometer breakout (SparkFun), I2C via Qwiic. Accelerometer INT `GPIO 27`
- Mac development machine

## Project Structure
- PlatformIO with Arduino framework
- Two build environments in `platformio.ini`:
  - `env:sparkfun` → esp32thing_plus, SDA=GPIO 21
  - `env:adafruit` → featheresp32, SDA=GPIO 23
- Upload commands: `pio run -e sparkfun --target upload` / `pio run -e adafruit --target upload`
- Single `main.cpp` with `#ifdef ARDUINO_FEATHER_ESP32` for SDA pin difference

## Game Description
Multiplayer reaction time game with 4+ pucks.
- Each puck: ESP32 + 8x8 WS2812B grid + LIS3DH tap detection
- Pucks communicate via ESP-NOW, one puck is hub, the rest are spokes
- Colors cycle randomly from a palette during play
- Solid Red = hit with right hand ASAP, Green = left hand
- Master records tap timestamps vs color-change timestamps = reaction time
- iPad displays stats via WiFi AP.
- Battery powered (18650/LiPo) in final version, USB-C for now
- Detailed rules are in Game_rules.md

## Current Status
Full game loop working on hub and spoke:
- Idle breathing (dim red, 0.3 Hz) → color cycling → red test → starburst on tap → repeat
- ESP-NOW communication confirmed — spoke sends reaction time to hub
- Hub tracks and prints running average reaction time to serial
- Current draw confirmed <150mA at brightness 40 with red LEDs (testing at brightness 20)

## Hardware Notes (hard-won)
- LIS3DH I2C address: `0x19` (SA0 tied high on SparkFun breakout, not 0x18)
- I2C pins: SDA=`GPIO 21`, SCL=`GPIO 22` (Qwiic connector)
- Must call `Wire.begin(21, 22)` explicitly before `imu.begin()` — the library's internal `Wire.begin()` alone is insufficient
- Second I2C device at `0x36` also present on bus (unknown, not used)
- Tap detection uses hardware interrupt on GPIO 27 (INT1). ISR sets a volatile flag; loop reads `CLICK_SRC` to unlatch. CTRL_REG3=0x80 routes click to INT1, CTRL_REG5=0x08 latches until read. Threshold `0x0A` (~0.3g at ±2g range)
- LEDs powered from separate USB-C (not the Thing Plus USB). Brightness 40, red = <150mA total

## Next Steps
- Tune tap sensitivity if needed (CLICK_THS: lower = more sensitive, current 0x0A)
- Add green (left hand) test cues in addition to red
- Randomize test intervals (Gaussian distribution around test_time)
- iPad stats display via WiFi AP
- Add more spokes (Adafruit HUZZAH32 boards)







