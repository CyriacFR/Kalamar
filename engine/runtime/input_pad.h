// The host gamepad (input_pad.c): a thread of its own makes every SDL gamepad call and publishes the newest state, so
// the game's input poll never waits for SDL. input.c maps the state to Switch buttons and sticks.
#pragma once
#include <stdint.h>

#include "input_map.h"

typedef struct {
    int connected;
    uint32_t gen;             // counts the gamepads opened: a change means another gamepad (or the same one again)
    int rumble;               // has rumble motors
    int east_a;               // labels its east face button A (Nintendo layout under TOTK_PAD_LAYOUT=auto)
    uint8_t pd[PAD_COUNT];    // inputs by position (input_map.h PAD_*), != 0 held; the triggers are PAD_ZL and PAD_ZR
    int16_t lx, ly, rx, ry;   // raw SDL stick axes, y down
} PadState;

void pad_start(void);         // starts the thread, once
void pad_get(PadState *s);    // the newest state; all 0 without a connected gamepad. Any thread, never blocks on SDL
void pad_rumble(uint16_t low, uint16_t high, uint32_t ms, int triggers);   // handed to the thread; the last one wins
void pad_motion_on(void);     // from now on the gamepad's gyro and accelerometer feed motion_global()
int pad_gyro_live(void);      // ... and they do
