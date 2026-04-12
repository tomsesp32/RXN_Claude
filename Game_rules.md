# RXN Reaction Time Game — Rules and Design

## Overview
RXN is a single player reaction time game played with physical pucks. Each puck has an 8x8 LED grid and an accelerometer. The objective is to measure reaction time and improve it with practice.  Detailed hardware specifications are in `Claude.md`.

## Equipment
- 4+ pucks, each with an ESP32, 8x8 WS2812B LED grid, and LIS3DH accelerometer.
- One puck is the **hub** the others are **spokes**
- The pucks have bidirectional communication with ESP-NOW.
- One iPad (or similar) for control and displaying stats (via WiFi AP)

## Color Cues
| Color | Meaning | Response |
|-------|---------|----------|
| Red | Right hand cue | Hit the puck with your right hand ASAP |
| Green | Left hand cue | Hit the puck with your left hand ASAP |
| Blue, Orange, Cyan, Magenta, Yellow, Purple | Distractor colors | Do NOT hit the puck |

## Gameplay
1. When the pucks are powered up, they light the LED matrix in a slow breathing mode (about 0.3 Hz) with dim red.
2. Using the iPad, user selects the `difficulty_level` and presses **start**.
3. The iPad sends a start signal to the hub puck.
4. The hub puck sends a start signal to the spokes.
5. The hub and spokes will operate asynchronously.  But since they start together they will blink at about the same time.  But as the game progresses the differences in timing will increase.
6. Each puck will randomly pick a color from the color palette. The color will fade in from zero to full at `fade_time`.  Then it will hold the color for `hold_time`.  Then it will fade back to zero in `fade_time`. 
7. The color selection is random between the pucks.  They may, by chance, pick the same color but it is not synchronized.
8. At random intervals, a puck will begin a **test**.  It will display and hold **red** or **green**.  There is no fade in during the test.
9. The average interval between tests will be `test_time`, with a standard deviation of `dev_test_time`.  The distribution should be roughly Gaussian, but this isn't important.
10. When the test starts, the puck will begin a timer.
11. The test ends when the user strikes the puck, as indicated by the interrupt signal (INT1 pin) from the LIS3DH accelerometer.
12. The puck then stops the timer and reports the `reaction_time` to the hub puck.
13. The puck displays a starburst pattern for `starburst_time`.
14. The hub puck records the reaction_time and computes and updates the `avg_rxn_time`.
15. The hub reports the `avg_rxn_time` and the iPad displays it.

## Constants
`difficulty_level`. 1. ;later versions will have this as user input that changes the times.
`fade_time`. 0.25 seconds.  ; fixed in early versions, computed from difficulty_level later
`hold_time`. 0.50 seconds   ; fixed in early versions
`test_time`. 5.0 seconds    ; fixed in early version
`dev_test_time`. 3.0 seconds  ;standard deviation to randomize the interval between tests
`starburst_time`. 1.0 seconds

## Master/Slave Assignment
- The hub and spokes have the same hardware, but they will be hard coded differently.
- The user has no need to know which puck is the hub.

## iPad UI
- Radio button for "Hard", "Medium", "Easy" ('difficulty_level') and will send 2, 1, 0 to the hub.
- "Start/Stop" button using the standard visual cues (triangle/square). It will send these signals to the hub.
- iPad receives the updated average reaction time from the hub and displays it in a window (milliseconds).  The old value is discarded.

## Development status
- The first version will ignore the input of `difficulty_level`.  In later versions of the game the timings will be adjusted depending on the difficulty selected.
