# RXN Reaction Time Game — Rules and Design

## Overview
RXN is a single player reaction time game played with physical pucks. Each puck has an 8x8 LED grid and an accelerometer. 

## Equipment
- 4+ pucks, each with an ESP32, 8x8 WS2812B LED grid, and LIS3DH accelerometer.
- One puck is the **master** the others are **slaves**
- The pucks have bidirectional communication with ESP Now.
- One iPad (or similar) for control and displaying stats (via WiFi AP)

## Color Cues
| Color | Meaning | Response |
|-------|---------|----------|
| Red | Right hand cue | Hit the puck with your right hand ASAP |
| Green | Left hand cue | Hit the puck with your left hand ASAP |
| Blue, Orange, Cyan, Magenta, Yellow, Purple | Distractor colors | Do NOT hit the puck |

## Gameplay
1. When the pucks are powered up, they light the LED matrix in a slow breathing mode with dim red.
2. Using the iPad, user selects the **difficulty_level**, the **game_time** (seconds) and presses **start**.
3. The iPad sends a start signal to the master puck and the game_time.
4. The master puck sends a start signal to the slaves.
5. The master and slaves will operate asynchronously.  But since they start together they will blink at
    about the same time.
6. Each puck will randomly pick a color from the color palette. The color will fade in from zero to full
    at **fade_time**.  Then it will hold the color for **hold_time**.  Then it will fade back to zero in **fade_time**. 
7. The color selection is random between the pucks.  They may, by chance, pick the same color but it is
    not synchronized.
8. At random intervals, a puck will begin a **test**.  It will display and hold **red** or **green**. 
     The average interval between tests will be **test_time**, with a standard deviation of **dev_test_time**.  The distribution should be roughly Gaussian, but this isn't important.
9. When the test starts, the puck will begin a timer.
10. The test ends when the user strikes the puck, as indicated by the interrupt signal from the LIS3DH accelerometer.
11. The puck then stops the timer and reports the **reaction_time** to the master puck.
12. The master puck records the reaction_time and updates the **avg_rxn_time**.
13. The master reports the avg_rxn_time and the iPad displays it.

## Constants
**difficulty_level**. 1
**fade_time**. 0.25 seconds
**hold_time**. 0.50 seconds
**test_time**. 5.0 seconds
**dev_test_time**. 3.0 seconds


## Master/Slave Assignment
- The master puck is the same hardware, but will be hard coded to be the master.  Similarly for the slaves
- The user has no need to know which puck is the master.

## Stats Display
- The iPad has radio button for "Hard", "Medium", "Easy" (** difficulty_level**) and will send 2, 1, 0 to the master.
- It also has a "Start/Stop" button using the standard visual cues. It will send these signals to the master.
- iPad receives the updated average reaction time from the master and displays it in a window.  The old value is discarded.

## Development status
- The first version will ignore the input of **difficulty_level**.  In later versions of the game the timings will be adjusted depending on the difficulty selected.
