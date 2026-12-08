#!/usr/bin/env python3
# An app that runs once, as a task manager or VS Code do: started again, the
# second process hands over to the first over D-Bus and ends, and the first
# presents its window (asking the compositor to activate it), for the test of
# focusing an app that is opened while it runs.
#
#   single_app.py <title>
import os
import sys

import gi

gi.require_version("Gtk", "4.0")
from gi.repository import Gio, Gtk  # noqa: E402

title = sys.argv[1]
app = Gtk.Application(application_id="org.tilewin.test.Single",
                      flags=Gio.ApplicationFlags.DEFAULT_FLAGS)


def activate(app):
    windows = app.get_windows()
    if windows:
        note("presented")
        windows[0].present()
        return
    win = Gtk.ApplicationWindow(application=app, title=title)
    win.set_default_size(400, 300)
    win.present()
    note("opened")


def note(word):
    # into $SINGLE_APP_LOG: the first process's output goes where tileWin's does
    path = os.environ.get("SINGLE_APP_LOG")
    if path:
        with open(path, "a") as f:
            f.write(word + "\n")


app.connect("activate", activate)
sys.exit(app.run([sys.argv[0]]))
