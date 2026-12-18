"""The Linux power profile hold (runtime/platform/linux_power.h) against a stand-in service on a private bus.

Needs a C compiler, dbus-daemon, and Python's dbus and gi modules; skipped without them. Never touches the real bus.
"""
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest

ENGINE = pathlib.Path(__file__).resolve().parents[1]
HARNESS = '''
#define _GNU_SOURCE
#include "platform/linux_power.h"
#include <unistd.h>
int main(void) {
    char why[160];
    int r = linux_power_hold(why, sizeof why);
    printf("%d %s\\n", r, why);
    fflush(stdout);
    getchar();       // held until the test closes the pipe
    _exit(0);        // no goodbye: the bus must notice by itself
}
'''
SERVICE = '''
import sys, time
import dbus, dbus.service, dbus.mainloop.glib
from gi.repository import GLib
NAME, PROFILE, MODE = sys.argv[1:4]
PATH = "/" + NAME.replace(".", "/")
dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
bus = dbus.bus.BusConnection(sys.argv[4])
def say(*a): print(*a, flush=True)
class Denied(dbus.DBusException):
    _dbus_error_name = "org.freedesktop.DBus.Error.AccessDenied"
class Profiles(dbus.service.Object):
    @dbus.service.method("org.freedesktop.DBus.Properties", in_signature="ss", out_signature="v")
    def Get(self, iface, prop):
        assert (iface, prop) == (NAME, "ActiveProfile")
        if MODE == "mute": raise Denied("not authorized")
        return PROFILE
    @dbus.service.method(NAME, in_signature="sss", out_signature="u", sender_keyword="sender")
    def HoldProfile(self, profile, reason, app, sender=None):
        if MODE == "refuse": raise Denied("not authorized")
        say("hold", profile)
        bus.watch_name_owner(sender, lambda owner: owner or say("released"))
        if MODE == "slow":   # like tuned-ppd: the hold is registered, the switch blocks the service, then it answers
            time.sleep(2)
            GLib.timeout_add(500, say, "half a second later")
        return dbus.UInt32(1)
Profiles(bus, PATH)
bus.request_name(NAME)
say("ready")
GLib.MainLoop().run()
'''


def available():
    if not sys.platform.startswith('linux') or not shutil.which('dbus-daemon'):
        return False
    return not subprocess.run([sys.executable, '-c', 'import dbus, gi'], capture_output=True).returncode


@unittest.skipUnless(available(), 'needs Linux, dbus-daemon and the dbus and gi modules')
class PowerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = pathlib.Path(cls.tmp.name)
        (cls.dir / 'h.c').write_text(HARNESS)
        cls.cc = shutil.which('clang') or shutil.which('cc')
        subprocess.run([cls.cc, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-I', str(ENGINE / 'runtime'),
                        str(cls.dir / 'h.c'), '-o', str(cls.dir / 'h'), '-ldl'], check=True)
        (cls.dir / 'bus.conf').write_text(textwrap.dedent(f'''\
            <busconfig><type>session</type><listen>unix:dir={cls.dir}</listen><auth>EXTERNAL</auth>
            <policy context="default"><allow send_destination="*" eavesdrop="true"/>
            <allow eavesdrop="true"/><allow own="*"/></policy></busconfig>'''))
        cls.bus = subprocess.Popen(['dbus-daemon', f'--config-file={cls.dir / "bus.conf"}', '--nofork',
                                    '--print-address'], stdout=subprocess.PIPE, text=True)
        cls.address = cls.bus.stdout.readline().strip()

    @classmethod
    def tearDownClass(cls):
        cls.bus.kill()
        cls.bus.wait()
        cls.bus.stdout.close()
        cls.tmp.cleanup()

    def serve(self, name, profile, mode='allow'):
        p = subprocess.Popen([sys.executable, '-c', SERVICE, name, profile, mode, self.address],
                             stdout=subprocess.PIPE, text=True)
        self.addCleanup(lambda: (p.kill(), p.wait(), p.stdout.close()))
        self.assertEqual(p.stdout.readline(), 'ready\n')
        return p

    def game(self, **env):
        p = subprocess.Popen([str(self.dir / 'h')], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
                             env={**os.environ, 'DBUS_SYSTEM_BUS_ADDRESS': self.address, **env})
        self.addCleanup(lambda: (p.kill(), p.wait(), p.stdin.close(), p.stdout.close()))
        result, why = p.stdout.readline().strip().split(' ', 1)
        return p, int(result), why

    def test_held_until_the_game_is_gone(self):
        for name in ('org.freedesktop.UPower.PowerProfiles', 'net.hadess.PowerProfiles'):
            with self.subTest(name=name):
                s = self.serve(name, 'balanced')
                p, result, why = self.game()
                self.assertEqual(result, 1, why)
                self.assertEqual(s.stdout.readline(), 'hold performance\n')
                p.kill()   # a crash gives it back too
                self.assertEqual(s.stdout.readline(), 'released\n')
                s.kill()
                s.wait()

    def test_power_saver_is_left_alone(self):
        s = self.serve('org.freedesktop.UPower.PowerProfiles', 'power-saver')
        _, result, why = self.game()
        self.assertEqual(result, 0)
        self.assertIn('power-saver', why)
        s.kill()
        self.assertEqual(s.stdout.read(), '', 'nothing was held')

    def test_a_refusal_is_named(self):
        self.serve('org.freedesktop.UPower.PowerProfiles', 'balanced', 'refuse')
        _, result, why = self.game()
        self.assertEqual(result, 0)
        self.assertIn('refused', why)
        self.assertIn('AccessDenied', why)

    def test_a_slow_answer_keeps_the_hold(self):
        s = self.serve('org.freedesktop.UPower.PowerProfiles', 'balanced', 'slow')
        p, result, why = self.game()
        self.assertEqual(result, 0)
        self.assertIn('no answer yet', why)
        self.assertEqual(s.stdout.readline(), 'hold performance\n')
        self.assertEqual(s.stdout.readline(), 'half a second later\n', 'given back while the game runs')
        p.kill()
        self.assertEqual(s.stdout.readline(), 'released\n')

    def test_an_unreadable_profile_is_named(self):
        s = self.serve('org.freedesktop.UPower.PowerProfiles', 'balanced', 'mute')
        _, result, why = self.game()
        self.assertEqual(result, 0)
        self.assertIn('did not tell its profile', why)
        self.assertIn('AccessDenied', why)
        s.kill()
        self.assertEqual(s.stdout.read(), '', 'nothing was held')

    def test_no_service(self):
        _, result, why = self.game()
        self.assertEqual(result, 0)
        self.assertIn('no power profile service', why)

    def test_no_system_bus(self):
        _, result, why = self.game(DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={self.dir / "nobody"}')
        self.assertEqual(result, 0)
        self.assertIn('no system bus (org.freedesktop.DBus.Error.', why)

    def test_no_libdbus(self):
        # An empty library of that name, found first, stands for a missing one.
        stub = self.dir / 'stub'
        stub.mkdir()
        (stub / 'empty.c').write_text('')
        subprocess.run([self.cc, '-shared', '-fPIC', str(stub / 'empty.c'), '-o', str(stub / 'libdbus-1.so.3')],
                       check=True)
        _, result, why = self.game(LD_LIBRARY_PATH=str(stub))
        self.assertEqual(result, 0)
        self.assertIn('no libdbus', why)


if __name__ == '__main__':
    unittest.main()
