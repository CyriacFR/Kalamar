// How much of the change of the pitch curve's input is the mouse's (mouse_native.c, part 4).
//
// The curve's input is the virtual controller's pitch plus a constant (-90 degrees, measured) and the stick's offset,
// and part of the controller's turn is no mouse motion: the follow, which mouse_native.c asks for so the controller
// stays with the view. That part is taken out of the input's change, which is right only while the input answers the
// controller. While the game ignores the controller (measured in the lobby, from the greeting's dialogue on: the input
// stays at the constant whatever the controller does), the follow's turn taken out of a change that never came counted
// as a turn of the mouse the other way: it moved the view, the view moved what the follow asked for next, and the view
// went up and down on its own for as long as the dialogue lasted (2.1 degrees each way every frame with the mouse
// still, more with it moving). So a frame first tells whether the input answered.
#pragma once
#include <math.h>

#define CURVE_EPS 1e-3    // degrees the input and the controller may differ by and still agree (measured: 1e-4)
#define CURVE_BACK 3.0    // a change of an ignored controller's input past this is the controller's return, not the stick

typedef struct {
    int ignored;   // the game ignores the controller: the input did not answer its last turn
    int known;     // offset was seen
    double offset; // the input less the controller's pitch while it answers
} CurveStep;

// The mouse's and the stick's part, in degrees, of a frame's change of the input. input, ctrl: the curve's input and the
// controller's pitch now; dinput, dctrl: their changes since the previous frame; dfollow: the follow's part of dctrl.
// *answered: 0 when the change is neither the controller's turn nor an ignored controller's stillness: the caller asks
// for no follow then.
static inline double curve_step(CurveStep *s, double input, double dinput, double ctrl, double dctrl, double dfollow,
                                int *answered) {
    int turned = fabs(dctrl) > CURVE_EPS, agree = fabs(dinput - dctrl) <= CURVE_EPS;
    *answered = 1;
    if (agree && (turned || !s->ignored)) {
        if (turned) s->offset = input - ctrl, s->known = 1;
        s->ignored = 0;
        return dinput - dfollow;
    }
    // The controller is back where it answers: what it turned while it was ignored is dropped, only this frame's counts.
    // Its whole pitch then comes back at once: seen from the offset, or, without one yet, from the size of the change.
    if ((s->known && fabs(input - ctrl - s->offset) <= CURVE_EPS) ||
        (s->ignored && fabs(dinput - ctrl) <= CURVE_EPS)) {
        s->ignored = 0;
        return dctrl - dfollow;
    }
    if (fabs(dinput) <= CURVE_EPS || (s->known && !s->ignored && fabs(input - s->offset) <= CURVE_EPS)) {
        s->ignored = 1;
        return 0;
    }
    // The stick alone moves the input, or nothing told so far explains it. No turn is asked for meanwhile: one that
    // happened to equal the stick's would look like an answer.
    *answered = 0;
    if (s->ignored) {
        if (fabs(dinput) <= CURVE_BACK) return dinput;
        s->ignored = 0;
        return dctrl - dfollow;
    }
    return dinput - dfollow;
}
