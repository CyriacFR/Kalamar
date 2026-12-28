// The desktop's power profile while the game runs (linux.c plat_power_hold_game). The game's work is spread over many
// threads that sleep and wake all the time: each core looks half idle, and a "balanced" CPU can settle at its lowest
// clocks (measured on an i7-6700: 900 MHz and 15 fps in the plaza, 21 fps with the clock kept at 3.7 GHz).
// power-profiles-daemon (and tuned's stand-in for it) lets a program hold the performance profile; it goes back by
// itself when the connection closes, also after a crash. libdbus is loaded at run time: without it, or without the
// service, nothing changes. Only the system bus of this PC is used (a local socket).
#pragma once
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

typedef struct { const char *name, *message; unsigned bits; void *pad; } LpError;   // DBusError
typedef struct { _Alignas(16) char opaque[256]; } LpIter;                              // DBusMessageIter, with room

typedef struct {
    void (*error_init)(LpError *);
    void (*error_free)(LpError *);
    void *(*bus_get_private)(int, LpError *);
    void (*set_exit_on_disconnect)(void *, unsigned);
    void (*close)(void *);
    void (*conn_unref)(void *);
    void *(*call_new)(const char *, const char *, const char *, const char *);
    unsigned (*append_args)(void *, int, ...);
    void *(*send_block)(void *, void *, int, LpError *);
    void (*msg_unref)(void *);
    unsigned (*iter_init)(void *, LpIter *);
    int (*iter_type)(LpIter *);
    void (*iter_recurse)(LpIter *, LpIter *);
    void (*iter_get)(LpIter *, void *);
} LpApi;

static int lp_load(LpApi *a) {
    void *lib = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return 0;
    const struct { void **fn; const char *name; } syms[] = {
        {(void **)&a->error_init, "dbus_error_init"}, {(void **)&a->error_free, "dbus_error_free"},
        {(void **)&a->bus_get_private, "dbus_bus_get_private"},
        {(void **)&a->set_exit_on_disconnect, "dbus_connection_set_exit_on_disconnect"},
        {(void **)&a->close, "dbus_connection_close"}, {(void **)&a->conn_unref, "dbus_connection_unref"},
        {(void **)&a->call_new, "dbus_message_new_method_call"}, {(void **)&a->append_args, "dbus_message_append_args"},
        {(void **)&a->send_block, "dbus_connection_send_with_reply_and_block"},
        {(void **)&a->msg_unref, "dbus_message_unref"}, {(void **)&a->iter_init, "dbus_message_iter_init"},
        {(void **)&a->iter_type, "dbus_message_iter_get_arg_type"},
        {(void **)&a->iter_recurse, "dbus_message_iter_recurse"}, {(void **)&a->iter_get, "dbus_message_iter_get_basic"}};
    for (size_t i = 0; i < sizeof syms / sizeof *syms; i++)
        if (!(*syms[i].fn = dlsym(lib, syms[i].name))) return 0;   // the library stays loaded: SDL uses it too
    return 1;
}

static int lp_is(const LpError *e, const char *name) { return e->name && !strcmp(e->name, name); }
static const char *lp_name(const LpError *e) { return e->name ? e->name : "no reason given"; }

// 1: the performance profile is held until the process ends; 0: it is not, or not known to be. why says the case.
// Not on a thread of its own: libdbus keeps a global lock while it connects to a bus, so SDL would wait behind it.
static int linux_power_hold(char *why, size_t n) {
    enum { BUS_SYSTEM = 1, TIMEOUT_MS = 1000, T_STRING = 's', T_VARIANT = 'v', T_END = 0 };
    static const struct { const char *name, *path; } services[] = {
        {"org.freedesktop.UPower.PowerProfiles", "/org/freedesktop/UPower/PowerProfiles"},
        {"net.hadess.PowerProfiles", "/net/hadess/PowerProfiles"}};   // before power-profiles-daemon 0.20
    LpApi a;
    LpError e;
    if (!lp_load(&a)) {
        snprintf(why, n, "no libdbus, the desktop's power profile is left as it is");
        return 0;
    }
    a.error_init(&e);
    void *c = a.bus_get_private(BUS_SYSTEM, &e);
    if (!c) {
        snprintf(why, n, "no system bus (%.80s), the desktop's power profile is left as it is", lp_name(&e));
        a.error_free(&e);
        return 0;
    }
    a.set_exit_on_disconnect(c, 0);
    snprintf(why, n, "no power profile service, the desktop's power profile is left as it is");
    int held = 0, keep = 0;
    for (size_t i = 0; i < sizeof services / sizeof *services; i++) {
        const char *name = services[i].name, *prop = "ActiveProfile", *active = NULL;
        void *m = a.call_new(name, services[i].path, "org.freedesktop.DBus.Properties", "Get"), *r = NULL;
        if (m && a.append_args(m, T_STRING, &name, T_STRING, &prop, T_END)) r = a.send_block(c, m, TIMEOUT_MS, &e);
        if (m) a.msg_unref(m);
        if (!r) {   // the other name is worth a try in any case: a busy service may have become free
            if (!lp_is(&e, "org.freedesktop.DBus.Error.ServiceUnknown") &&
                !lp_is(&e, "org.freedesktop.DBus.Error.NameHasNoOwner"))
                snprintf(why, n, "the power profile service did not tell its profile (%.80s)", lp_name(&e));
            a.error_free(&e);
            continue;
        }
        LpIter top, in;
        if (a.iter_init(r, &top) && a.iter_type(&top) == T_VARIANT) {
            a.iter_recurse(&top, &in);
            if (a.iter_type(&in) == T_STRING) a.iter_get(&in, &active);
        }
        int saver = active && !strcmp(active, "power-saver");
        a.msg_unref(r);   // active points into it
        if (saver) {      // the player's own choice, or a low battery
            snprintf(why, n, "the desktop is set to power-saver, left as it is");
            break;
        }
        const char *profile = "performance", *reason = "Game running", *app = "kalamar";
        r = NULL;
        m = a.call_new(name, services[i].path, name, "HoldProfile");
        if (m && a.append_args(m, T_STRING, &profile, T_STRING, &reason, T_STRING, &app, T_END))
            r = a.send_block(c, m, TIMEOUT_MS, &e);
        if (m) a.msg_unref(m);
        if (r) {
            a.msg_unref(r);
            snprintf(why, n, "the desktop's performance power profile is held while the game runs");
            held = keep = 1;
        } else if (lp_is(&e, "org.freedesktop.DBus.Error.NoReply")) {
            // tuned's stand-in answers only after it has switched, which can take longer; closing would cancel the hold
            snprintf(why, n, "asked the desktop for its performance power profile, no answer yet");
            keep = 1;
        } else {
            snprintf(why, n, "the desktop refused its performance power profile (%.80s)", lp_name(&e));
        }
        a.error_free(&e);
        break;
    }
    if (!keep) {   // otherwise the connection stays open on purpose: closing it gives the profile back
        a.close(c);
        a.conn_unref(c);
    }
    return held;
}
