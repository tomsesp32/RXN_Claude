# RXN Reaction Time Game — Rules and Design

## Overview
RXN is a single player reaction time game played with physical pucks. Each puck has an 8x8 LED grid and an accelerometer. The objective is to measure reaction time and improve it with practice.  Detailed hardware specifications are in `Claude.md`.

## Equipment
- 4+ pucks, each with an ESP32, 8x8 WS2812B LED grid, and LIS3DH accelerometer.
- One puck is the **hub** the others are **spokes**
- The pucks have bidirectional communication with ESP-NOW.
- One iPhone for control and displaying stats (via WiFi AP)

## Color Cues
| Color | Meaning | Response |
|-------|---------|----------|
| Red | Right hand cue | Hit the puck with your right hand ASAP |
| Green | Left hand cue | Hit the puck with your left hand ASAP |
| Blue, Orange, Cyan, Magenta, Yellow, Purple | Distractor colors | Do NOT hit the puck |

## Gameplay
1. When the pucks are powered up, they light the LED matrix in a slow breathing mode (about 0.3 Hz) with dim red.
2. Using the iPhone, user selects the `difficulty_level`, enters a game time (in minutes), and presses **start**.  `difficulty_level` = 0 - easy; 1 - medium; 2 hard;
3. The iPad sends a start signal to the hub puck.
4. The hub puck sends a start signal to the spokes.
5. The hub and spokes will operate asynchronously.  But since they start together they will blink at about the same time.  But as the game progresses the differences in timing will increase.
6. Each puck will display an animation sort of like a wave ring expanding from a center point.  The color selection will be randomly selected.
7. The color selection is random between the pucks.  They may, by chance, pick the same color but it is not synchronized.
8. At random intervals, a puck will begin a **test**.  It will display and hold **red** or **green**.  There is no fade in during the test.
9. The average interval between tests will be `test_time`, with a standard deviation of `dev_test_time`.  The distribution should be roughly Gaussian, but this isn't important.
10. When the test starts, the puck will begin a timer.
11. The test ends when the user strikes the puck, as indicated by the interrupt signal (INT1 pin) from the LIS3DH accelerometer.
12. The puck then stops the timer and reports the `reaction_time` to the hub puck.
13. The puck displays a starburst pattern for `starburst_time`.
14. The hub puck records the reaction_time and computes and updates the `avg_rxn_time`.
15. The hub reports the `avg_rxn_time` and the iPad displays it.
16. The game ends when the user presses **stop** or the game times out.  The display holds the `avg_rxn_time` until the next game starts.
17. If **pause** is pressed on the screen the game stops in place (holding the `avg_rxn_time`) and resumes where it left off when **start** is pressed.

## Constants

`starburst_time`. 1.0 seconds
`change_diff` = [0.8, 0.6, 0.4]

## Difficulty Level
`difficulty_level` will the index of the `change_diff` vector.
`test_time` = 4.0 * `change_diff`[`difficulty_level`].  seconds
`dev_test_time` = 1.0 * `change_diff`[`difficulty_level`].  seconds

## Master/Slave Assignment
- The hub and spokes have the same hardware, but they will be hard coded differently.
- The user has no need to know which puck is the hub.

## iPhone UI
- Radio button for "Hard", "Medium", "Easy" ('difficulty_level') and will send 2, 1, 0 to the hub.
- "Start/Stop/Pause" buttons using the standard visual cues (triangle/square/two vertical lines). It will send these signals to the hub.
- A display box for time (min:sec).  Up and down arrows to the left of the box to set the time.  We only need a single digit for minutes.  The arrows only increment/degrement the minutes.
- iPhone receives the updated average reaction time from the hub and displays it in a window (milliseconds).  The old value is discarded.

## Development status

