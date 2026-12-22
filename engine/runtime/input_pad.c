// The host gamepad: one thread owns SDL's gamepads (open, update, sensors, rumble) and publishes a PadState.
//
// Why a thread: SDL_UpdateGamepads also looks for new devices, and on Windows a device notice (any HID device that
// comes or goes, not only a gamepad) makes SDL enumerate DirectInput inside that call: 340 ms measured with SDL 3.4.20.
// The game's poll used to make the call, so a Bluetooth or virtual device going away froze the game for up to a second.
//
// Why DirectInput is off when it can be: the enumeration would still hold the gamepad's own reports back that long. The
// gamepads SDL reads through HIDAPI, GameInput or raw input do not need it, and they come before DirectInput's in SDL's
// list, so the gamepad picked is the same. It is turned on when no such gamepad is there (find_pad).
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "cfg.h"
#include "host.h"
#include "input.h"
#include "input_map.h"
#include "input_pad.h"
#include "platform/platform.h"

enum { TRIGGER_ON = 16384 };
#define PAD_TICK_NS 1000000ull       // with a gamepad: the age a state can have when the game reads it
#define PAD_IDLE_NS 16000000ull      // without one
#define PAD_MOTION_NS 4000000ull     // the sensors go into the fusion at 250 Hz
#define PAD_RESCAN_NS 1000000000ull

// Shared, under pad_lock; held for copies only, never across an SDL call.
static PlatMutex pad_lock = PLAT_MUTEX_INIT;
static PadState pad_state;
static struct { int asked, triggers; uint16_t low, high; uint32_t ms; } pad_buzz;
static int pad_started;
static volatile int32_t pad_labels[4];   // the labels of the south, east, west, north buttons (PAD_LABEL_*)
static volatile int32_t pad_motion, pad_live;

// The thread's own.
static SDL_Gamepad *pad;
static uint32_t pad_gen;
static int pad_rumbles, pad_east_a;
static SDL_JoystickID sensor_pad;    // the gamepad whose sensors were set up, 0 none
static int sensor_ok;                // ... and it has both sensors, enabled
static int sdl_up, sdl_dinput;       // the gamepad subsystem runs / with DirectInput

// SDL buttons of the gamepad inputs (input_map.h PAD_*), by position; PAD_ZL and PAD_ZR are the triggers (axes).
static const SDL_GamepadButton pad_sdl[PAD_COUNT] = {
    [PAD_SOUTH] = SDL_GAMEPAD_BUTTON_SOUTH, [PAD_EAST] = SDL_GAMEPAD_BUTTON_EAST, [PAD_WEST] = SDL_GAMEPAD_BUTTON_WEST,
    [PAD_NORTH] = SDL_GAMEPAD_BUTTON_NORTH, [PAD_LSTICK] = SDL_GAMEPAD_BUTTON_LEFT_STICK,
    [PAD_RSTICK] = SDL_GAMEPAD_BUTTON_RIGHT_STICK, [PAD_L] = SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
    [PAD_R] = SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, [PAD_START] = SDL_GAMEPAD_BUTTON_START, [PAD_BACK] = SDL_GAMEPAD_BUTTON_BACK,
    [PAD_DPAD_LEFT] = SDL_GAMEPAD_BUTTON_DPAD_LEFT, [PAD_DPAD_UP] = SDL_GAMEPAD_BUTTON_DPAD_UP,
    [PAD_DPAD_RIGHT] = SDL_GAMEPAD_BUTTON_DPAD_RIGHT, [PAD_DPAD_DOWN] = SDL_GAMEPAD_BUTTON_DPAD_DOWN,
    [PAD_LPADDLE1] = SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, [PAD_RPADDLE1] = SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1,
    [PAD_LPADDLE2] = SDL_GAMEPAD_BUTTON_LEFT_PADDLE2, [PAD_RPADDLE2] = SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2,
};

// ---- the thread's SDL side
static void pad_close(void) {
    if (!pad) return;
    SDL_CloseGamepad(pad);
    pad = NULL, sensor_pad = 0, sensor_ok = 0;
    for (int i = 0; i < 4; i++) plat_xchg32(&pad_labels[i], PAD_LABEL_NONE);
}

// TOTK_TEST_PAD=<lx>,<ly>,<rx>,<ry> (test runs): an SDL virtual gamepad whose sticks rest at these raw SDL axis values
// (-32768..32767, down is +y), attached at each start of the subsystem, before the scan, so it is the gamepad the game
// reads: drift and full deflection go through the same mapping and dead zone as a real pad.
static void test_pad_attach(void) {
    static SDL_Joystick *joy;   // kept open: a virtual joystick's axes are set through an open handle
    const char *e = cfg_get("TOTK_TEST_PAD");
    int v[4];
    if (!e || !*e) return;
    if (sscanf(e, "%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3]) != 4) {
        rt_log("input: TOTK_TEST_PAD=%s is not <lx>,<ly>,<rx>,<ry>; no test gamepad", e);
        return;
    }
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    d.name = "TotK test gamepad";
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
    joy = id ? SDL_OpenJoystick(id) : NULL;
    if (!joy) {
        rt_log("input: test gamepad not attached (%s)", SDL_GetError());
        return;
    }
    static const SDL_GamepadAxis axes[4] = {SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, SDL_GAMEPAD_AXIS_RIGHTX,
                                            SDL_GAMEPAD_AXIS_RIGHTY};
    for (int i = 0; i < 4; i++)
        SDL_SetJoystickVirtualAxis(joy, axes[i], (Sint16)(v[i] < -32768 ? -32768 : v[i] > 32767 ? 32767 : v[i]));
    rt_log("input: test gamepad attached, sticks at %d,%d %d,%d", v[0], v[1], v[2], v[3]);
}

// (Re)starts the gamepad subsystem, on Windows with or without DirectInput; 0 if SDL failed.
static int sdl_restart(int dinput) {
    pad_close();
    if (sdl_up) SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, dinput ? "1" : "0");   // read by SDL_Init; ignored off Windows
    sdl_dinput = dinput;
    sdl_up = SDL_Init(SDL_INIT_GAMEPAD);
    if (sdl_up) test_pad_attach();
    return sdl_up;
}

static void pad_open_first(void) {
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (int i = 0; ids && i < n && !pad; i++) pad = SDL_OpenGamepad(ids[i]);
    SDL_free(ids);
}

// 1 if SDL's list has this gamepad before every DirectInput one: the driver's letter in the GUID (SDL_CreateJoystickGUID)
// is HIDAPI's, GameInput's, raw input's or a virtual gamepad's.
static int pad_without_dinput(void) {
    uint8_t d = SDL_GetJoystickGUID(SDL_GetGamepadJoystick(pad)).data[14];
    return d == 'h' || d == 'g' || d == 'r' || d == 'v';
}

// No gamepad is open: opens the first one, without DirectInput when that finds one it is not needed for. 0 if SDL failed.
static int find_pad(void) {
#ifdef _WIN32
    if (sdl_up && sdl_dinput) {
        pad_open_first();
        if (!pad || !pad_without_dinput()) return 1;   // still none, or one that needs it
    }
    if ((!sdl_up || sdl_dinput) && !sdl_restart(0)) return 0;
    pad_open_first();
    if (pad && pad_without_dinput()) return 1;
    if (!sdl_restart(1)) return 0;
#else
    if (!sdl_up && !sdl_restart(1)) return 0;
#endif
    pad_open_first();
    return 1;
}

static void pad_opened(void) {
    pad_gen++;
    pad_rumbles = SDL_GetBooleanProperty(SDL_GetGamepadProperties(pad), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
    pad_east_a = SDL_GetGamepadButtonLabel(pad, SDL_GAMEPAD_BUTTON_EAST) == SDL_GAMEPAD_BUTTON_LABEL_A;
    for (int i = 0; i < 4; i++) {
        SDL_GamepadButtonLabel lb = SDL_GetGamepadButtonLabel(pad, pad_sdl[PAD_SOUTH + i]);
        plat_xchg32(&pad_labels[i], lb == SDL_GAMEPAD_BUTTON_LABEL_A          ? PAD_LABEL_A
                                            : lb == SDL_GAMEPAD_BUTTON_LABEL_B        ? PAD_LABEL_B
                                            : lb == SDL_GAMEPAD_BUTTON_LABEL_X        ? PAD_LABEL_X
                                            : lb == SDL_GAMEPAD_BUTTON_LABEL_Y        ? PAD_LABEL_Y
                                            : lb == SDL_GAMEPAD_BUTTON_LABEL_CROSS    ? PAD_LABEL_CROSS
                                            : lb == SDL_GAMEPAD_BUTTON_LABEL_CIRCLE   ? PAD_LABEL_CIRCLE
                                            : lb == SDL_GAMEPAD_BUTTON_LABEL_SQUARE   ? PAD_LABEL_SQUARE
                                            : lb == SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE ? PAD_LABEL_TRIANGLE
                                                                                      : PAD_LABEL_NONE);
    }
    int motion = SDL_GamepadHasSensor(pad, SDL_SENSOR_GYRO) && SDL_GamepadHasSensor(pad, SDL_SENSOR_ACCEL);
    rt_log("input: gamepad \"%s\" (%s, %s, east button %s)", SDL_GetGamepadName(pad), pad_rumbles ? "rumble" : "no rumble",
           motion ? "gyro and accelerometer" : "no motion sensors", pad_east_a ? "labelled A" : "not labelled A");
}

// (Re)enables the sensors when the open gamepad changed; 1 if it has both and they are on.
static int sensors_ready(void) {
    SDL_JoystickID id = SDL_GetGamepadID(pad);
    if (id == sensor_pad) return sensor_ok;
    sensor_pad = id;
    // Nothing drains the SDL event queue: no event per sample (the data still updates, SDL_SendJoystickSensor)
    SDL_SetEventEnabled(SDL_EVENT_GAMEPAD_SENSOR_UPDATE, false);
    sensor_ok = SDL_GamepadHasSensor(pad, SDL_SENSOR_GYRO) && SDL_GamepadHasSensor(pad, SDL_SENSOR_ACCEL) &&
                SDL_SetGamepadSensorEnabled(pad, SDL_SENSOR_GYRO, true) &&
                SDL_SetGamepadSensorEnabled(pad, SDL_SENSOR_ACCEL, true);
    if (sensor_ok) rt_log("input: motion sensors on (gyro %.0f Hz, accelerometer %.0f Hz)",
                          (double)SDL_GetGamepadSensorDataRate(pad, SDL_SENSOR_GYRO),
                          (double)SDL_GetGamepadSensorDataRate(pad, SDL_SENSOR_ACCEL));
    else rt_log("input: \"%s\" has no gyro and accelerometer: the six-axis sensor reads a controller at rest",
                SDL_GetGamepadName(pad));
    return sensor_ok;
}

static void pad_publish(void) {
    PadState s = {0};
    if (pad) {
        s.connected = 1, s.gen = pad_gen, s.rumble = pad_rumbles, s.east_a = pad_east_a;
        for (int p = PAD_SOUTH; p < PAD_COUNT; p++)
            if (p != PAD_ZL && p != PAD_ZR) s.pd[p] = SDL_GetGamepadButton(pad, pad_sdl[p]);   // false without paddles
        s.pd[PAD_ZL] = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > TRIGGER_ON;
        s.pd[PAD_ZR] = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > TRIGGER_ON;
        s.lx = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), s.ly = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
        s.rx = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX), s.ry = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY);
    }
    plat_mutex_lock(&pad_lock);
    pad_state = s;
    plat_mutex_unlock(&pad_lock);
}

static void pad_buzz_send(void) {
    plat_mutex_lock(&pad_lock);
    int asked = pad_buzz.asked, triggers = pad_buzz.triggers;
    uint16_t low = pad_buzz.low, high = pad_buzz.high;
    uint32_t ms = pad_buzz.ms;
    pad_buzz.asked = 0;
    plat_mutex_unlock(&pad_lock);
    if (!asked || !pad || !pad_rumbles) return;
    SDL_RumbleGamepad(pad, low, high, ms);
    if (triggers) SDL_RumbleGamepadTriggers(pad, high, high, ms);   // unsupported pads return false: ignored
}

static void pad_sensors(void) {
    float a[3], g[3];
    int have = pad && pad_motion && sensors_ready() && SDL_GetGamepadSensorData(pad, SDL_SENSOR_ACCEL, a, 3) &&
               SDL_GetGamepadSensorData(pad, SDL_SENSOR_GYRO, g, 3) && input_motion_enabled();
    plat_xchg32(&pad_live, have);
    if (!have) return;
    double acc[3], gyro[3];
    input_motion_axes(a, g, acc, gyro);
    motion_feed(motion_global(), acc, gyro, kern_now_ns());
}

// One turn of the thread at now; 0 when SDL has no gamepad support here.
static int pad_tick(uint64_t now) {
    static uint64_t next_scan, next_motion;
    if (pad && !SDL_GamepadConnected(pad)) {
        pad_close();
        next_scan = 0;
        rt_log("input: gamepad disconnected");
        pad_publish();   // before the search: nothing stays held meanwhile
    }
    if (!pad && now >= next_scan) {
        static int told;
        next_scan = now + PAD_RESCAN_NS;
        if (!find_pad()) return 0;
        if (pad) pad_opened();
        else if (!told) rt_log("input: no gamepad (keyboard only until one is connected)");
        told = 1;
    }
    SDL_UpdateGamepads();
    pad_publish();
    pad_buzz_send();
    if (now >= next_motion) {
        next_motion = now + PAD_MOTION_NS;
        pad_sensors();
    }
    return 1;
}

static void pad_main(void *arg) {
    (void)arg;
    while (pad_tick(plat_now_ns())) plat_wait_ns(pad ? PAD_TICK_NS : PAD_IDLE_NS);
    rt_log("input: SDL gamepad init failed (%s), keyboard only", SDL_GetError());
}

// ---- any thread
void pad_start(void) {
    plat_mutex_lock(&pad_lock);
    int first = !pad_started;
    pad_started = 1;
    plat_mutex_unlock(&pad_lock);
    if (first && !plat_thread_spawn(pad_main, NULL, "gamepad", 0)) rt_fatal("input: cannot start the gamepad thread");
}

void pad_get(PadState *s) {
    plat_mutex_lock(&pad_lock);
    *s = pad_state;
    plat_mutex_unlock(&pad_lock);
}

void pad_rumble(uint16_t low, uint16_t high, uint32_t ms, int triggers) {
    plat_mutex_lock(&pad_lock);
    pad_buzz.asked = 1, pad_buzz.triggers = triggers, pad_buzz.low = low, pad_buzz.high = high, pad_buzz.ms = ms;
    plat_mutex_unlock(&pad_lock);
}

void pad_motion_on(void) { plat_xchg32(&pad_motion, 1); }
int pad_gyro_live(void) { return __atomic_load_n(&pad_live, __ATOMIC_RELAXED) != 0; }

int input_pad_label(int pad_id) {
    if (pad_id < PAD_SOUTH || pad_id > PAD_NORTH) return PAD_LABEL_NONE;
    return (int)plat_cas32(&pad_labels[pad_id - PAD_SOUTH], 0, 0);
}
