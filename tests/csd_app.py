#!/usr/bin/env python3
# A GTK 3 window with a header bar of its own (client-side decorations), as
# AyuGram's or GNOME's apps, for the test of the tileWin window bar.
#
#   csd_app.py <title>
import sys

import gi

gi.require_version("Gtk", "3.0")
from gi.repository import Gtk  # noqa: E402

win = Gtk.Window(title=sys.argv[1])
win.set_default_size(500, 300)
bar = Gtk.HeaderBar(title=sys.argv[1], show_close_button=True)
win.set_titlebar(bar)
win.connect("destroy", Gtk.main_quit)
win.show_all()
Gtk.main()
