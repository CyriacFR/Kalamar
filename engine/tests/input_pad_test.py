#!/usr/bin/env python3
"""The gamepad thread (runtime/input_pad.c) against a fake SDL: a slow SDL_UpdateGamepads never holds a reader up, a lost
gamepad releases everything, and DirectInput is on only for the gamepads that need it."""
import os
import subprocess
import tempfile
from pathlib import Path

runtime = Path(__file__).resolve().parents[1] / "runtime"
FAKE = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
typedef uint32_t SDL_JoystickID; typedef uint8_t Uint8; typedef int16_t Sint16;
typedef struct { int id; } SDL_Gamepad, SDL_Joystick; typedef struct { Uint8 data[16]; } SDL_GUID;
typedef struct { int type, naxes, nbuttons; const char *name; } SDL_VirtualJoystickDesc;
typedef enum { SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY,
    SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_GAMEPAD_AXIS_COUNT } SDL_GamepadAxis;
typedef enum { SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
    SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_DPAD_LEFT,
    SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_LEFT_PADDLE1,
    SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, SDL_GAMEPAD_BUTTON_LEFT_PADDLE2, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2,
    SDL_GAMEPAD_BUTTON_COUNT } SDL_GamepadButton;
typedef enum { SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN, SDL_GAMEPAD_BUTTON_LABEL_A, SDL_GAMEPAD_BUTTON_LABEL_B,
    SDL_GAMEPAD_BUTTON_LABEL_X, SDL_GAMEPAD_BUTTON_LABEL_Y, SDL_GAMEPAD_BUTTON_LABEL_CROSS, SDL_GAMEPAD_BUTTON_LABEL_CIRCLE,
    SDL_GAMEPAD_BUTTON_LABEL_SQUARE, SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE } SDL_GamepadButtonLabel;
enum { SDL_INIT_GAMEPAD, SDL_JOYSTICK_TYPE_GAMEPAD, SDL_SENSOR_GYRO, SDL_SENSOR_ACCEL, SDL_EVENT_GAMEPAD_SENSOR_UPDATE };
#define SDL_HINT_JOYSTICK_DIRECTINPUT "di"
#define SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN "rumble"
#define SDL_INIT_INTERFACE(d) (void)(d)
extern int f_driver, f_present, f_di, f_starts, f_button, f_rumbles; extern volatile int f_slow_ms;
void plat_sleep_ms(uint32_t ms);
static SDL_Gamepad f_pad = {7};
// the fake's only gamepad: driver letter f_driver, listed by a DirectInput driver (0) only with DirectInput on
static inline bool f_seen(void) { return f_present && (f_driver || f_di); }
static inline bool SDL_SetHint(const char *n, const char *v) { (void)n; f_di = *v == '1'; return true; }
static inline bool SDL_Init(int f) { (void)f; f_starts++; return true; }
static inline void SDL_QuitSubSystem(int f) { (void)f; }
static inline const char *SDL_GetError(void) { return ""; }
static inline SDL_JoystickID *SDL_GetGamepads(int *n) { *n = f_seen(); SDL_JoystickID *p = malloc(8); *p = 7; return p; }
static inline void SDL_free(void *p) { free(p); }
static inline SDL_Gamepad *SDL_OpenGamepad(SDL_JoystickID i) { (void)i; return &f_pad; }
static inline void SDL_CloseGamepad(SDL_Gamepad *g) { (void)g; }
static inline bool SDL_GamepadConnected(SDL_Gamepad *g) { (void)g; return f_seen(); }
static inline SDL_Joystick *SDL_GetGamepadJoystick(SDL_Gamepad *g) { return (SDL_Joystick *)g; }
static inline SDL_GUID SDL_GetJoystickGUID(SDL_Joystick *j) { (void)j; SDL_GUID g = {{0}}; g.data[14] = (Uint8)f_driver; return g; }
static inline SDL_JoystickID SDL_GetGamepadID(SDL_Gamepad *g) { (void)g; return 7; }
static inline void SDL_UpdateGamepads(void) { if (f_slow_ms) plat_sleep_ms((uint32_t)f_slow_ms); }
static inline bool SDL_GetGamepadButton(SDL_Gamepad *g, SDL_GamepadButton b) { (void)g; return b == SDL_GAMEPAD_BUTTON_SOUTH && f_button; }
static inline Sint16 SDL_GetGamepadAxis(SDL_Gamepad *g, SDL_GamepadAxis a) { (void)g; return a == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER ? 30000 : (Sint16)(100 * a); }
static inline SDL_GamepadButtonLabel SDL_GetGamepadButtonLabel(SDL_Gamepad *g, SDL_GamepadButton b) { (void)g; return b == SDL_GAMEPAD_BUTTON_EAST ? SDL_GAMEPAD_BUTTON_LABEL_A : SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN; }
static inline const char *SDL_GetGamepadName(SDL_Gamepad *g) { (void)g; return "fake"; }
static inline int SDL_GetGamepadProperties(SDL_Gamepad *g) { (void)g; return 0; }
static inline bool SDL_GetBooleanProperty(int p, const char *n, bool d) { (void)p; (void)n; (void)d; return true; }
static inline bool SDL_GamepadHasSensor(SDL_Gamepad *g, int s) { (void)g; (void)s; return true; }
static inline bool SDL_SetGamepadSensorEnabled(SDL_Gamepad *g, int s, bool e) { (void)g; (void)s; return e; }
static inline void SDL_SetEventEnabled(int e, bool on) { (void)e; (void)on; }
static inline float SDL_GetGamepadSensorDataRate(SDL_Gamepad *g, int s) { (void)g; (void)s; return 250; }
static inline bool SDL_GetGamepadSensorData(SDL_Gamepad *g, int s, float *v, int n) { (void)g; (void)s; for (int i = 0; i < n; i++) v[i] = 0; return true; }
static inline bool SDL_RumbleGamepad(SDL_Gamepad *g, uint16_t l, uint16_t h, uint32_t ms) { (void)g; (void)l; (void)h; (void)ms; f_rumbles++; return true; }
static inline bool SDL_RumbleGamepadTriggers(SDL_Gamepad *g, uint16_t l, uint16_t h, uint32_t ms) { (void)g; (void)l; (void)h; (void)ms; return false; }
static inline SDL_JoystickID SDL_AttachVirtualJoystick(SDL_VirtualJoystickDesc *d) { (void)d; return 0; }
static inline SDL_Joystick *SDL_OpenJoystick(SDL_JoystickID i) { (void)i; return NULL; }
static inline bool SDL_SetJoystickVirtualAxis(SDL_Joystick *j, int a, Sint16 v) { (void)j; (void)a; (void)v; return true; }
"""
TEST = r"""
#include <assert.h>
#include <pthread.h>
#include <stdarg.h>
#include <time.h>
#include "input_pad.c"
int f_driver, f_present, f_di, f_starts, f_button, f_rumbles; volatile int f_slow_ms;
static int feeds;
static uint64_t clock_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static void nap(uint64_t ns) { struct timespec t = {(time_t)(ns / 1000000000ull), (long)(ns % 1000000000ull)}; nanosleep(&t, NULL); }
uint64_t plat_now_ns(void) { return clock_ns(); }
uint64_t kern_now_ns(void) { return clock_ns(); }
void plat_wait_ns(uint64_t ns) { nap(ns); }
void plat_sleep_ms(uint32_t ms) { nap(ms * 1000000ull); }
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;   // the file has one lock
void plat_mutex_lock(PlatMutex *x) { (void)x; pthread_mutex_lock(&m); }
void plat_mutex_unlock(PlatMutex *x) { (void)x; pthread_mutex_unlock(&m); }
static PlatThreadFn entry;
static void *run(void *a) { entry(a); return NULL; }
int plat_thread_spawn(PlatThreadFn fn, void *arg, const char *n, size_t s) { (void)n; (void)s; pthread_t t; entry = fn; return !pthread_create(&t, NULL, run, arg); }
void rt_log(const char *f, ...) { (void)f; }
void rt_fatal(const char *f, ...) { (void)f; abort(); }
const char *cfg_get(const char *n) { (void)n; return NULL; }
int input_motion_enabled(void) { return 1; }
void input_motion_axes(const float a[3], const float g[3], double x[3], double y[3]) { for (int i = 0; i < 3; i++) x[i] = a[i], y[i] = g[i]; }
MotionFusion *motion_global(void) { return NULL; }
void motion_feed(MotionFusion *f, const double a[3], const double g[3], uint64_t n) { (void)f; (void)a; (void)g; (void)n; feeds++; }

int main(void) {
    PadState s;
    uint64_t t = 10000000000ull;
#ifdef _WIN32
    // none: DirectInput is on while a gamepad is searched for
    assert(pad_tick(t)); pad_get(&s); assert(!s.connected && f_di);
    // one of HIDAPI's comes: DirectInput goes off, and stays off without another restart
    f_present = 1, f_driver = 'h', f_button = 1;
    t += PAD_RESCAN_NS; assert(pad_tick(t)); pad_get(&s);
    assert(s.connected && !f_di && s.gen == 1 && s.rumble && s.east_a);
    int starts = f_starts;
    assert(pad_tick(t + 1)); assert(f_starts == starts);
    // it goes: everything is released at once, and DirectInput is back for the search
    f_present = 0; assert(pad_tick(t + 2)); pad_get(&s); assert(!s.connected && !s.pd[PAD_SOUTH] && f_di);
    // one only DirectInput lists: found, DirectInput stays on
    f_present = 1, f_driver = 0;
    t += 2 * PAD_RESCAN_NS; assert(pad_tick(t)); pad_get(&s); assert(s.connected && f_di && s.gen == 2);
    f_present = 0; assert(pad_tick(t + 1));
    // XInput's come after DirectInput's in SDL's list: DirectInput on, as before
    f_present = 1, f_driver = 'x';
    t += 2 * PAD_RESCAN_NS; assert(pad_tick(t)); pad_get(&s); assert(s.connected && f_di);
    f_present = 0; assert(pad_tick(t + 1));
#endif
    f_present = 1, f_driver = 'h', f_button = 1;
    t += 5 * PAD_RESCAN_NS; assert(pad_tick(t)); pad_get(&s);
    assert(s.connected && s.pd[PAD_SOUTH] && !s.pd[PAD_EAST] && s.pd[PAD_ZR] && !s.pd[PAD_ZL]);
    assert(s.lx == 0 && s.ly == 100 && s.rx == 200 && s.ry == 300);
    assert(input_pad_label(PAD_EAST) == PAD_LABEL_A && input_pad_label(PAD_SOUTH) == PAD_LABEL_NONE);
    // motion only once asked for; a rumble goes out once
    assert(!feeds && !pad_gyro_live()); pad_motion_on(); pad_rumble(1, 2, 3, 0);
    t += PAD_MOTION_NS; assert(pad_tick(t)); assert(pad_tick(t + 1)); assert(feeds == 1 && pad_gyro_live() && f_rumbles == 1);
    // the thread: SDL blocks for 300 ms at a time, the readers never wait and see the last state
    pad_start(); pad_start(); f_slow_ms = 300; nap(50000000);
    uint64_t worst = 0;
    for (int i = 0; i < 400; i++) {
        uint64_t a = clock_ns(); pad_get(&s); pad_rumble(1, 1, 1, 0); uint64_t d = clock_ns() - a;
        if (d > worst) worst = d;
        assert(s.connected && s.pd[PAD_SOUTH]); nap(1000000);
    }
    assert(worst < 100000000ull);
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    (Path(tmp) / "SDL3").mkdir()
    (Path(tmp) / "SDL3" / "SDL.h").write_text("#pragma once\n" + FAKE)
    exe = Path(tmp) / ("pad.exe" if os.name == "nt" else "pad")
    subprocess.run([os.environ.get("CC", "clang"), "-std=gnu11", "-O1", "-Wall", "-I", tmp, "-I", str(runtime), "-x", "c",
                    "-", "-o", str(exe), "-pthread"], input=TEST, text=True, check=True)
    subprocess.run([str(exe)], check=True)
print("The gamepad thread passed")
