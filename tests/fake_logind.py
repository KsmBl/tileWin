#!/usr/bin/env python3
"""logind as far as tileWin's power handling sees it, for the tests, on the
bus of DBUS_SYSTEM_BUS_ADDRESS (a private one): org.freedesktop.login1 with
Inhibit, which hands out a pipe as the lock, the Can* questions, answered
"no", and the PrepareForSleep signal, sent when the test calls
org.tilewin.test.Sleep(b) (true going to sleep, false woken up).

usage: fake_logind.py <dir>
  <dir>/calls   every method called, one a line ("Inhibit handle-lid-switch")
  <dir>/ready   there once the name is owned
"""
import os
import sys

from gi.repository import Gio, GLib

DIR = sys.argv[1]
PATH = "/org/freedesktop/login1"
XML = """<node>
<interface name='org.freedesktop.login1.Manager'>
  <method name='Inhibit'>
    <arg type='s' direction='in'/><arg type='s' direction='in'/>
    <arg type='s' direction='in'/><arg type='s' direction='in'/>
    <arg type='h' direction='out'/>
  </method>
  <method name='CanHibernate'><arg type='s' direction='out'/></method>
  <method name='CanHybridSleep'><arg type='s' direction='out'/></method>
  <method name='CanSuspend'><arg type='s' direction='out'/></method>
  <signal name='PrepareForSleep'><arg type='b'/></signal>
</interface>
<interface name='org.tilewin.test'>
  <method name='Sleep'><arg type='b' direction='in'/></method>
</interface>
</node>"""

held = []  # the ends of the inhibitor pipes logind would keep
conn = None


def log(line):
    with open(os.path.join(DIR, "calls"), "a") as f:
        f.write(line + "\n")


def call(connection, sender, path, interface, method, params, invocation):
    log(" ".join([method] + [str(p) for p in params.unpack()[:1]]))
    if method == "Inhibit":
        read_end, write_end = os.pipe()
        held.append(read_end)
        fds = Gio.UnixFDList.new()
        index = fds.append(write_end)
        os.close(write_end)
        invocation.return_value_with_unix_fd_list(GLib.Variant("(h)", (index,)), fds)
    elif method.startswith("Can"):
        invocation.return_value(GLib.Variant("(s)", ("no",)))
    elif method == "Sleep":
        connection.emit_signal(None, PATH, "org.freedesktop.login1.Manager",
            "PrepareForSleep", GLib.Variant("(b)", params.unpack()))
        invocation.return_value(None)


def acquired(connection, name):
    open(os.path.join(DIR, "ready"), "w").close()


def bus_ready(connection, name):
    global conn
    conn = connection
    for iface in Gio.DBusNodeInfo.new_for_xml(XML).interfaces:
        connection.register_object(PATH, iface, call, None, None)


Gio.bus_own_name(Gio.BusType.SYSTEM, "org.freedesktop.login1", Gio.BusNameOwnerFlags.NONE,
    bus_ready, acquired, None)
GLib.MainLoop().run()
