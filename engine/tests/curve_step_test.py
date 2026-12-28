"""The native mouse pitch stays still while the game ignores the virtual controller (runtime/curve_step.h).

A small model of the loop: the view aimed at moves by the yaw's gain times the step, and the controller is asked to
follow the view by at most one degree a read, as mouse_native.c and mouse_gyro.c do."""
import os
from pathlib import Path
import subprocess
import tempfile

runtime = Path(__file__).resolve().parents[1] / "runtime"
source = r"""
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include "curve_step.h"
#define GAIN 2.39333
static double view, ctrl, input, ask, sticks;
static CurveStep s;
static void frame(double mouse, double stick, int listens) {
    double follow = ask > 1 ? 1 : ask < -1 ? -1 : ask, dctrl = mouse + follow, was = input;
    int answered;
    ctrl += dctrl, sticks += stick;
    input = -90 + sticks + (listens ? ctrl : 0);
    view += GAIN * curve_step(&s, input, input - was, ctrl, dctrl, follow, &answered);
    ask = answered ? view / GAIN - ctrl : 0;
}
static void start(double v, double c) { s = (CurveStep){0}; view = v, ctrl = c, ask = 0, sticks = 0, input = -90 + c; }
static int near(double a, double b) { return fabs(a - b) < 1e-6; }
int main(void) {
    // the game listens: the view turns by the mouse's counts, the follow turns the controller and never the view
    start(-20, 0);
    for (int i = 0; i < 60; i++) frame(0, 0, 1);
    assert(near(view, -20) && near(ctrl, -20 / GAIN));
    for (int i = 0; i < 60; i++) frame(0.25, 0, 1);
    assert(near(view, -20 + GAIN * 15));
    for (int i = 0; i < 10; i++) frame(0, 0.5, 1);   // the stick adds to it
    assert(near(view, -20 + GAIN * 20));
    // it stops listening, with the controller away from the view or not, the mouse still or moving: the view stays
    for (int from = 0; from < 2; from++)
        for (int moving = 0; moving < 2; moving++) {
            start(-7.5, 0), input = -90;
            if (from) for (int i = 0; i < 40; i++) frame(0.1, 0, 1);
            double v = view;
            for (int i = 0; i < 200; i++) {
                frame(moving ? 0.8 * sin(i * 0.3) : 0, 0, 0);
                assert(near(view, v));
            }
            for (int i = 0; i < 5; i++) frame(0, 0.5, 0);   // the stick still turns it
            assert(near(view, v + GAIN * 2.5));
            for (int i = 0; i < 5; i++) frame(0, -0.5, 0);
            for (int i = 0; i < 20; i++) frame(0, 0, 0);
            assert(near(view, v));
            // it listens again: only the counts from then on
            frame(0.5, 0, 1);
            for (int i = 0; i < 40; i++) frame(0, 0, 1);
            printf("from %d moving %d: %g after %g\n", from, moving, view, v);
            assert(near(view, v + GAIN * 0.5));
        }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / ("curve.exe" if os.name == "nt" else "curve")
    subprocess.run([os.environ.get("CC", "clang"), "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-O2", "-I", str(runtime),
                    "-x", "c", "-", "-o", str(exe)] + ([] if os.name == "nt" else ["-lm"]),
                   input=source, text=True, check=True)
    subprocess.run([str(exe)], check=True)
print("Pitch curve step passed")
