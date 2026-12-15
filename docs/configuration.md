# Configuring tileWin

Everything the settings app sets is plain text in `~/.config/tileWin/`, and can be written by hand too. This is the reference of those files; the
[README](../README.md) is the short tour, [features.md](features.md) describes what tileWin does.

## The files


All configuration lives in `~/.config/tileWin/` and is plain text:

| File | Purpose |
|---|---|
| `common.conf` | Settings shared by both modes: programs, outputs, inputs, wallpaper, autostart |
| `tilemode.conf` | Tile mode: a normal sway config (`man 5 sway`) |
| `windowmode.conf` | Window mode: same syntax, with Windows-style shortcuts |
| `taskbar.conf` | Taskbar layouts, widgets, menus and start menu |
| `quickweb.conf` | The words of the keys of Quick web (the Quick web page) |
| `popups.conf` | App popups: apps that come and go with a shortcut (the Popups page) |
| `widgets/<name>.c` | Custom widgets: widgets you write in C, compiled by the taskbar whenever they are saved ([custom-widgets.md](custom-widgets.md)) |
| `current-theme` | Name of the active theme (managed by `tilewin-theme`) |
| `themes/<name>/` | Your own themes |

Both mode configs `include common.conf`. Missing files fall back to the installed defaults in `/usr/local/share/tileWin/config/`. Reload with `Super+Shift+C` or `tilewinmsg reload`. The taskbar reloads its config automatically when you save it.

## Commands added by tileWin

Use these in configs, key bindings, menus, or with `tilewinmsg <command>`. Window commands act on the focused window or on `[criteria]`.

| Command | Description |
|---|---|
| `wm_mode tile\|window\|toggle` | Switch mode (`tilewinmsg mode ...` is a shortcut) |
| `theme <name>` | Switch theme |
| `color_scheme light\|dark\|toggle` | Light or dark variant of the theme; also runs `tilewin-color-scheme` for GTK, GNOME and KDE apps. GTK 3 apps such as Thunar get a dark GTK theme: the dark variant of yours, or for Adwaita one made in `~/.local/share/themes/Adwaita-dark` from the dark Adwaita built into GTK. Qt apps follow it through `QT_QPA_PLATFORMTHEME=xdgdesktopportal`, which the session sets unless you set a platform theme of your own (such as `qt6ct`) |
| `accent wallpaper\|theme` | The accent color of the themes (Windows 10 and 11) from the most striking color of the wallpaper, or the theme's own |
| `session_restore yes\|no` | Reopen the apps of the last session at login (default yes, set in `common.conf`) |
| `maximize [enable\|disable\|toggle]` | Maximize a floating window |
| `minimize [enable\|disable\|toggle]` | Minimize to the taskbar (tile mode: scratchpad) |
| `snap left\|right\|up\|down\|topleft\|topright\|bottomleft\|bottomright\|restore` | Snap a window |
| `snap left\|right\|topleft\|topright\|bottomleft\|bottomright <fraction> [<fraction>]` | Snap a window into that part of a layout whose lines are at those fractions of the screen (`snap left 0.66`: two thirds) |
| `snap_layouts enable\|disable` | Resting on the maximize button offers layouts to snap into (default enable) |
| `battery_saver off\|<percent>` | On battery at or below that level (default 20, 100: always on battery) the animations, the pointer trail and the background charts of the taskbar widgets stop until the computer is plugged in; the taskbar says so in a notification |
| `battery_warning off\|<percent>` | On battery at or below that level (default 10) a notification says the battery is low, and at half of it an urgent one, also with the battery saver off. |
| `dark_schedule off\|<from> <to>` | Dark mode between two times, like `21:00 07:00`. A change by hand lasts until the next of them. |
| `keep_awake on\|off\|toggle` | Keep awake, for a download or anything else that has to run on: until it is turned off again the idle timers rest (no dimming, no screen saver, the screen stays on and unlocked, the computer does not go to sleep) and the battery saver stays off however low the battery is. The switch "Keep awake" in the power flyout of the battery widget does the same. Not for the config file: it is kept in memory only, so a new session always starts without it. Closing the lid and the power key do what they always do. |
| `arrange cascade\|vertical\|horizontal\|optimal` | Arrange the windows of the focused workspace. Tile mode uses the matching split layouts. |
| `showdesktop` | Minimize all windows / restore them |
| `always_on_top [enable\|disable\|toggle]` | Keeps a floating window over the other ones; also in the right-click menu of a window |
| `alttab next\|prev\|commit\|cancel` | Window switcher |
| `taskview [toggle\|open\|close]` | Task view (Win+Tab) |
| `desktop new\|close\|rename [name]\|move left\|move right` | Create a desktop, close the current one (its windows move to the desktop before it), give it a name (`rename` with nothing after it takes the name away again), or move it one place in the desktop order |
| `restart [panel\|session\|relaunch-apps]` | Restart the taskbar, or tileWin. Plain `restart` keeps the session and the windows open, also after an update (a new compositor binary then starts with the next login); `session` ends the session to start it now and `relaunch-apps` also starts the apps again afterwards |
| `panel <action>` | Taskbar actions: `startmenu [toggle\|search\|close]`, `run`, `calendar`, `network`, `volume`, `power`, `shutdown [logoff]`, `memory`, `desktop refresh\|new folder\|new text\|new shortcut\|folder\|terminal`, `activate <n>`, `window_menu`, `menu <name>`, `reload` |
| `launcher` | Open the application launcher |
| `launcher_command builtin\|<command>` | Launcher to use: the built-in one, or e.g. `rofi -show drun` |
| `panel_command <cmd>\|none` | Taskbar program started and restarted by tileWin |
| `wallpaper theme\|none\|solid <color>\|gradient <c1> <c2> [vertical\|horizontal]\|image <path> [fill\|fit\|stretch\|center\|tile]` | Wallpaper drawn by the compositor (`tile` repeats the picture over the screen) |
| `output_wallpaper <screen> <wallpaper>\|default` | A wallpaper of its own for one screen, with the arguments of `wallpaper`; the screen is its name (`DP-1`) or `"make model serial"`. `default` gives it the wallpaper of every screen again |
| `main_output <screen>\|auto` | The main display: it gets the desktop icons and the taskbar that `outputs main` fills with the windows of every screen, and the dialogs of programs with no window open and the popups of other programs that name no screen. `auto` (default) takes the screen at the top left |
| `idle_timeout dim\|screen_off\|lock\|sleep\|screensaver <seconds>\|never` | After that long without input: dim the screen, turn it off (which locks it too, so it comes on again locked), lock it (`lock_command`), sleep, or start the screen saver (`screensaver_command`), which input ends again. The screen saver also comes on while the screen is locked, over the lock screen, and input brings the lock screen back. Apps that keep the screen on (videos) pause it. |
| `focus_priority off\|raised\|high\|highest\|<nice>` | The process of the focused window (all its threads) runs at a lower nice value, so it gets the processor first and draws fast: raised is -5, high -10, highest -15, or a value from -20 to 0; when another window gets the focus, the one before gets its own nice value back, and a process running lower already keeps its value (default off; the Window behavior page, "Priority of the focused window"). Lowering a nice value takes CAP_SYS_NICE: `install.sh` gives it to `tilewin` (`sudo setcap cap_sys_nice=ep $(which tilewin)` by hand); without it the setting does nothing and says so once in the log. With it tileWin also runs itself with the round-robin scheduling sway uses when it may |
| `live_wallpaper yes\|no` | (taskbar.conf) The moving wallpaper of a theme that has one, the Starship Console's sensor (the Wi-Fi radar) and readouts, over the theme's own wallpaper (default yes) |
| `screensaver_lock yes\|no` | Lock the screen when someone comes back to the screen saver, like "On resume, display the logon screen": the lock screen (`lock_command`) starts under the saver, so it is there the moment the saver ends (default no) |
| `screensaver_command <command>` | The screen saver program (default `tilewin-screensaver`); which saver it shows is the `screensaver { name <saver> }` block of `taskbar.conf`, with `speed`, `stats` (frames a second and CPU use in a corner), `text` (3D Text; `time` shows the clock), `photos` (a folder) and `photo_seconds`, and each saver's own settings as `<saver>_<setting> <value>` (e.g. `pipes_joints balls`, `matrix_color "#ff4d4d"`, `doomsday_kind blizzard`; the commented `taskbar.conf` lists them all, and the Screen saver page of the settings shows those of the saver picked). `tilewin-screensaver --list` lists the savers |
| `screensaver start\|stop` | Starts the screen saver right away, as if the computer had been left alone (the keys that ran the command do not end it), or ends it |
| `lid_action closed\|docked default\|nothing\|sleep\|hibernate\|hybrid_sleep\|lock\|screen_off\|shutdown` | What closing the laptop lid does, without and with an external screen: `sleep` stands by in RAM, `hibernate` saves to disk and turns off, `hybrid_sleep` does both, `screen_off` turns the screens off and locks the session (docked, only the built-in screen goes off, without locking); a screen plugged in while the lid is closed comes on and takes over, the built-in screen staying off. Anything but `default` takes over lid handling from logind. Where the computer cannot hibernate (logind's CanHibernate, e.g. no swap partition or file on disk as big as the memory, only zram), `hibernate` and `hybrid_sleep` sleep instead. When the screens are off for the lid and its opening was never reported (firmware that loses the event), a key, the pointer or waking from sleep reads the lid as the firmware tells it now (`/proc/acpi/button/lid`) and turns the screens on again, locked. `tilewinmsg lid closed\|open` tells tileWin the lid's state by hand. |
| `power_key_action default\|nothing\|sleep\|hibernate\|hybrid_sleep\|lock\|screen_off\|shutdown` | What pressing the power key does, also on the lock screen. The key does nothing while the computer goes to sleep and for 5 seconds after it wakes, so the press that woke it does not send it back to sleep. `screen_off` turns the screens off and locks the session. Anything but `default` takes over the power key from logind. `hibernate` and `hybrid_sleep` sleep where the computer cannot hibernate, like for the lid. |
| `lock_on_sleep yes\|no` | Lock the screen (`lock_command`) before the computer sleeps, hibernates or goes into hybrid sleep, however that was asked for: the power key, the lid, a menu, idle time or `systemctl`. tileWin holds logind back until the lock screen is up, at most 3 seconds (default yes) |
| `animations enable\|disable` | Animations of opening, closing, minimizing, maximizing and snapping windows and of switching desktops (default enable) |
| `animation_speed <factor>` | Faster (e.g. `2`) or slower (e.g. `0.5`) animations |
| `expensive_calculations on` | While a window is snapped, maximized or resized, lay it out again for every frame instead of stretching a picture of it: never the wrong shape, at the cost of a redraw per frame |
| `animation open\|close\|minimize\|maximize\|desktop <style> [enable\|disable]` | Style of one animation, or turn it off. open: `rise` (default), `fade`, `zoom`, `pop`, `drop`; close: `shrink`, `fade`, `grow`, `drop`, `explode` (shatters with fire, smoke, sparks and a shock wave); minimize: `taskbar`, `fade`, `shrink`, `drop`; maximize (also snapping): `morph`, `bounce`, `fade`; desktop: `slide`, `vertical`, `fade`, `zoom` |
| `window_gravity enable\|disable` | Gravity mode: a window let go of while it is still moving carries on sliding and comes back off the edges of the screen. Not a pull downwards; it behaves like a flat thing pushed across a table (default disable) |
| `window_gravity_drag <factor>` | How quickly a sliding window comes to rest, 0.5 to 10 (default 3) |
| `window_gravity_bounce <factor>` | How much speed it keeps at an edge, 0 to 1 (default 0.5) |
| `window_stick enable\|disable` | Moved and resized windows stick to the edges of other windows and of the screen (default enable) |
| `window_stick_distance <pixels>` | How close an edge has to come to stick (default 12) |
| `window_snap enable\|disable` | Dragging a window to a screen edge or corner snaps it (default enable) |
| `window_stretch enable\|disable` | Double-clicking a side of a window stretches it (default enable) |
| `window_stretch_mode both\|side` | Whether stretching pulls the window out on both sides of that axis or only towards the side that was clicked (default both) |
| `window_group_modifier <key>\|none` | Held while dragging a window, the windows touching it move along, snapped ones in the size they have (default `Shift`; e.g. `Alt`, `Ctrl+Alt`) |
| `touch_edge_swipe enable\|disable` | On a touchscreen, swiping in from the left edge of the screen opens Task view, from the right edge the notifications (default enable) |
| `alttab_style theme\|icons\|flip3d` | What the Alt+Tab switcher shows: what the theme has (default), a grid of icons, or a 3D stack of the windows themselves |
| `pointer_shake enable\|disable` | Shaking the mouse quickly back and forth makes the pointer grow, like on KDE (default disable) |
| `pointer_shake_max <percent>` | How big it gets, in percent of the normal pointer, 100 to 100000 (default 5000) |
| `pointer_shake_rate <percent>` | How fast it grows and shrinks again, in percent per second, 10 to 5000 (default 400) |
| `pointer_shake_shakes <count>` | Changes of direction per second before it starts growing (default 6) |
| `pointer_locate theme\|enable\|disable` | Tapping Ctrl on its own draws rings that shrink onto the pointer; `theme` (default) leaves it to `pointer { locate }` of the theme |
| `not_responding enable\|disable` | Show apps that do not answer as "(Not Responding)" and offer to end them when they are closed (default enable) |
| `end_task` | Ends the app of the window at once (SIGKILL), as "Close the program" of the not-responding dialog does; `[con_id=…] end_task` for another window |
| `window_bar tilewin\|app\|toggle` | The app of the window gets tileWin's title bar instead of drawing its own (`tilewin`), or its own again (`app`); remembered for all its windows in `~/.config/tileWin/window-bar`, an app_id a line. The taskbar's window menu has it as "Use the tileWin window bar" |
| `type_text <text>` | Types the text into the window (`[con_id=…] type_text continue`) without focusing, raising or restoring it, also while the screen is locked: the window gets the keyboard for exactly these keys and the one it was with (the lock screen too) gets it back in the same step, so no real key reaches the window; the keys are found in the keyboard layout in use. The AI agent usage widget resumes agents with it while the screen is locked |
| `type_key <key>` | Presses one key by its xkb name the same way, e.g. `[con_id=…] type_key Return` |
| `pause_minimized off\|<seconds>\|<n>m` | Stop apps all of whose windows have been minimized that long, until one is shown again (default off) |
| `pause_minimized_sound keep\|pause` | Whether minimized apps playing sound keep running (default keep; asks `pactl`) |
| `pause_minimized_except <app>...` | Apps that never stop, by desktop id (`firefox.desktop`) or app id; `none` empties the list |
| `remember_windows enable\|disable` | Apps open where their window was last closed (default enable) |
| `remember_windows_except <app>...` | Apps that open as new windows do; `none` empties the list |
| `popup toggle <name>` | Shows the app popup of that name in `popups.conf` (starting the app when it does not run), or hides it when it has the focus |
| `peek <con_id>\|desktop\|off` | Shows only that window, or only the desktop, the other windows as outlines, until `peek off` or a click (the taskbar uses it) |
| `magnifier Alt\|Super\|Ctrl\|Shift\|off` | The key that zooms the screen with the scroll wheel (default Alt) |
| `magnify in\|out\|off\|<factor>` | Zooms the screen around the pointer, 1 to 32 |
| `pointer_trail <ms>` | Copies of the pointer stay behind it while it moves, like the mouse trails of Windows; each copy fades away that many milliseconds after it was left, 0 to 2000 (default 0, off). While `pointer_shake` has the pointer grown, the copies it leaves are grown as well |
| `double_click_time <ms>` | How long after the first click the second one still makes a double-click, in title bars, on window frames and on the desktop (default 400) |
| `exec --background [--app <app id>] <command>` | Start a program whose windows open minimized and do not take the focus (for two minutes, and twenty seconds after its first window: a splash and then the main window). They are its windows when its process or one it started shows them, or, with `--app`, when they have that app id |
| `xdg_autostart enable\|disable` | Start the apps of `~/.config/autostart` and `/etc/xdg/autostart` when tileWin starts (default enable). Programs that already run are not started twice. |
| `polkit_agent enable\|disable` | Start `tilewin-polkit`, which asks for the password when an app needs an administrator (default enable); disable it to run another polkit agent |
| `lock_command <command>` | Lock screen used by `idle_timeout lock`, `lid_action ... lock`, `power_key_action lock` and `lock_on_sleep` (default `tilewin-lock -f`) |

- `tilewinmsg -t get_tilewin` prints the current mode, theme, panel pid and main display.
- `tilewinmsg -t get_bindings` prints the key bindings of the current mode.
- IPC clients can subscribe to `["tilewin"]` events.
- The `get_tree` output has `minimized` and `maximized` fields.

## The taskbar: taskbar.conf

`~/.config/tileWin/taskbar.conf` uses sway-style blocks. The installed file is fully commented; the short version:

```
layout window {
    position bottom
    left start search taskbar
    right tray keyboard volume network battery clock notifications showdesktop
}
layout tile {
    position top
    height 26
    left workspaces title
    right tray cpu memory clock modeswitch
}

widget clock { format "%H:%M\n%d.%m.%Y"; on_click panel calendar }
widget code:moon { hemisphere south }   # a custom widget, ~/.config/tileWin/widgets/moon.c

menu taskbar {
    item "Cascade windows" arrange cascade
    item "Show windows stacked" arrange vertical
    item "Show windows side by side" arrange horizontal
    item "Arrange windows optimally" arrange optimal
    separator
    submenu "Tools" { item "htop" exec xfce4-terminal -e htop }
}
```

**Widgets:**

| Widget | Options |
|---|---|
| `start` | `label`, `width` |
| `taskbar` | `icons_only theme\|yes\|no`, `group`, `workspaces current\|all`, `outputs current\|all\|main` (the windows of the bar's own screen, of every screen, or of every screen on the main display's bar and the own ones elsewhere, as on Windows), `middle_click close\|new`, `max_width`, `thumbnails yes\|no` (live window previews when hovering a button, instead of the title tooltip; theme key `taskbar.thumbnails`), `peek yes\|no` (resting on a preview shows only its window; theme key `taskbar.peek`) |
| `quicklaunch` | `item <desktop-id or command> [icon]`; in the settings of the quick launch widget (its gear button on the Taskbar page), Apps has **Add app…** and **Add command…** (a command of your own, then its icon), and the button beside an entry changes its icon |
| `workspaces` | `show screens\|names` (`names`: only a button with the name of each desktop, as sway's bar; the theme's `workspaces` block styles them: `style pill`, `pill_radius`, `padding`, `inset`, `active_fg`, `hover_bg`, `urgent_fg`, `icon { 1 <label>; urgent <label> }`), `labels yes\|no` (the number or name of each desktop behind its windows), `icons yes\|no` (the app icons of the windows) |
| `title` | `max_width`; click for the window: its desktop, screen and process, and Minimize, Maximize and Close |
| `tray` | (none) |
| `clock` | `format`, `tooltip_format` (strftime), `settings` (command of the flyout's "Change date and time" link); click opens the clock flyout: an analog and a digital clock, the calendar (the wheel and ←/→ change the month) and that link |
| `notifications` | `always yes` shows the button also in the 95/XP/7 themes when there are no new notifications |
| `status` | The status icons: network, Bluetooth, volume, battery and brightness in one widget. `show network bluetooth volume battery` says which and in what order (brightness is left out by default; one with nothing to show, as Bluetooth without an adapter, leaves no gap); `popup one` makes a click on any of them open quick settings, `popup each` the icon's own flyout, `popup theme` (the default) what the theme does (`panel.quick_settings`). Each icon keeps the settings of its own block (`widget battery { format "{capacity}%" }`). On the desktop: `style list` (a line for each, the default), `row` (big icons in a row) or `compact`. In the widget's settings the icons are ticked and dragged into their order by their handle, and the gear of an icon opens the settings of its widget, the same as of that widget on its own (a change there is seen in both). A theme can set both in a `status { show ...; popup ... }` block (Windows 11: network, volume and battery, one popup, lit as one button); a layout that brings the status icons adds no network, Bluetooth, volume or battery of the user's layout a second time, nor the other way round |
| `volume` | `format "{volume}%"`, `mixer`, `step`, left click opens the volume flyout (`mixer` is its link) |
| `network` | `interface`, `interval`, `settings` (command of the flyout's settings link), left click opens the Wi-Fi flyout (a wired connection shows the speed and duplex the link runs at, e.g. "1 Gbit/s, full duplex"; a saved network has a **Show password** button: it finds the saved connection of the network even when the connection was given another name, reads the WPA key, the WEP key or the 802.1X password, NetworkManager may ask for authorization first, and clicking the password copies it) |
| `bluetooth` | `format "{device}"` with `{device}` (the first connected device), `{count}` and `{icon}`, `format_connected`, `format_off`, `icons "<off> <on> <connected>"`, `quick_settings`; shows only where there is an adapter and `bluetoothd` runs; left click opens the Bluetooth flyout |
| `battery` | `device`, `format "{capacity}% {status}"`, `interval`, `settings` (adds a link to the flyout), left click opens the power flyout |
| `cpu` | `format "CPU {usage}%"`, `style text\|graph`, `interval`, `task_manager <command>`; click for a popup with the usage of the last minute, the cores, each with a bar per thread (on hybrid processors in two groups, performance and efficient cores), load, up time and the processes using the most CPU (`panel cpu` opens it too) |
| `memory` | `format "{used_percent}% {used}/{total} GiB"`, `interval`, `task_manager <command>`; click for a flyout with the usage of the last minute, what the memory is made up of, the swap and the processes holding the most of it (`panel memory` opens it too) |
| `gpu` | Load of a graphics card: `device card0`, or `command <cmd>` for cards that report nothing in `/sys` (e.g. `nvidia-smi --query-gpu=utilization.gpu --format=csv,noheader,nounits`), `format "GPU {usage}%"`, `interval`; click for a flyout with the load of the last minute, video memory, temperature, power and clock where the card tells them (from `nvidia-smi` for cards that tell `/sys` nothing) |
| `net` | What goes through a network interface: `device wlan0` (the busiest one by default), `format "↓ {down} ↑ {up}"` with `{down}`, `{up}`, `{total}` and `{device}`, `max_rate <KiB/s>` for the scale of the chart (default 12500), `interval`; click for a flyout with down and up over the last minute, each connection with its address, and what went in and out since they came up |
| `storage` | How full a file system is: `path /home` (default `/`), `format "{path} {used_percent}%"` with `{used}`, `{free}` and `{total}` in GiB, `interval`; click for every drive with how full it is (clicking one opens it) |
| `updates` | The system updates (when they are checked and installed: the keys `updates_*` below, the Updates page): `text full\|short\|none`, `hide_none yes\|no` (nothing while all is up to date), `ok_fg`, `warning_fg`, `critical_fg`; on the desktop the style `list` (a line for each update) with `text_size`; click for the updates, Install updates, Check now and Clean up |
| `power` | Watts the computer is drawing: `device BAT0`, `format "{watts} W"`, `max_watts` for the scale (default 60), `interval`; click for a flyout with the draw of the last minute and the battery: charge, state, energy, time left, health and charge cycles (RAPL measures the processor where there is no battery) |
| `disk` | A round LED that lights up while the disks are busy, like the drive lamp of a PC; while they are idle it stays a dark lens. `devices nvme0n1` picks the disk it watches (empty watches every whole disk, no partitions; several names separated by spaces also work). The settings app offers the disks of the machine in a dropdown, with their model and size. `threshold <KiB/s>` before it lights up (default 50), `interval` (default 1), `format "{rate}"` (`{rate}` is e.g. `1.2 MB/s`, `{kbps}` the plain number; empty shows only the lamp). Themes color the lit lamp with `disk { active_fg }`; click for a flyout with reading and writing over the last minute, each disk and what was read and written since the computer started |

The usage widgets (`cpu`, `memory`, `gpu`, `net`, `storage`, `power`) all take `style text|graph|bar` (text, a chart of the last measurements, or a bar), `width` for the chart and the bar, `warning` and `critical` levels in percent with `warning_fg` and `critical_fg` colors, and `fg` for the normal color; without them the theme's `<type>.warning`, `<type>.critical` and `<type>.fg` decide. Several of the same kind can be used at once by naming them `gpu:1`, `net:wlan0`, `storage:home` and so on.
| `brightness` | (none; scroll changes it via brightnessctl; over 100% it shows and changes the gamma boost of the night light, see usage.md) |
| `keyboard` | (none); click for the layouts to pick from, middle click switches to the next one straight away |
| `modeswitch` | (none) |
| `showdesktop` | `width`, `peek yes\|no` (resting on it shows the desktop through the windows) |
| `search` | `label`, `width` |
| `separator` | `width` |
| `spacer` | `width <px>\|expand` |
| `code:<name>` | A custom widget: `~/.config/tileWin/widgets/<name>.c`, written in C and compiled by the taskbar whenever it is saved; it draws itself on the taskbar and the desktop (style `own`, or `compact` for its taskbar look) and takes the options it reads itself. How to write one: [custom-widgets.md](custom-widgets.md) |

**Custom scripts** print one line per update: plain text, or JSON such as `{"text": "...", "tooltip": "...", "icon": "..."}`.

Every widget that shows something opens a flyout when clicked. The git widget's flyout shows the branch, how far it is from its upstream, what is staged, changed and untracked and the latest commits, with **Open a terminal here** and **Open the folder** (a click used to open the terminal straight away).

All widgets are described in one place, `common/tw_widgets.c`: their names, what they are, whether they can go on the taskbar, on the desktop or both, and their options. The taskbar and the settings app both read that list, so a widget and its options are never described twice.

**Widgets on the desktop:**

```
desktop_widgets {
    clock { style analog; column -1; row 0 }   # the last two columns, at the top
    clock:digital { style digital; column -3; row 2 }
    cpu { style chart }                        # the first free cells at the upper right
    power { style chart; size 4x2 }
    code:moon { column 0; row -1; output all }
}
```

| Option | |
|---|---|
| `style` | How it looks; the first is the default. Every widget: `compact` (as on the taskbar, drawn bigger) and `tile` (with its name under it). The meters `cpu`, `memory`, `gpu`, `net`, `storage` and `power`: `chart` (3x2 cells), `gauge` (2x2), `ring` (2x2), `bar` (3x1). `volume`, `network`, `battery` and `brightness`: `ring`, `gauge`, `bar`. `disk`: `chart`. `clock`: `digital` (3x2), `analog` (2x2), `binary` (3x2) |
| `column`, `row` | The cell of its upper left corner in the grid of the desktop icons, counted from 0; negative numbers count from the right and the bottom, `-1` being the last column or row. Without them a widget takes the free cells closest to the upper right corner. Two cards never cover each other: one put onto another moves to the closest free cells |
| `size` | Cells it takes, `<columns>x<rows>`; the style decides by default, and `compact` is as wide as it needs |
| `seconds` | `yes` or `no`: the analog clock has a second hand and the binary clock shows the seconds (default `yes`); the digital clock shows them only with `yes` |
| `output` | `main` (the main display, default), `all`, or a screen by name |
| `background` | `yes` (default) or `no`: the card. Without it the widget is drawn in white with a shadow, like the icon labels |

The size of the cells is `desktop_icon_width` and `desktop_icon_height`, so bigger cells make the widgets bigger too. Any option of the widget itself can be given here too and then only applies on the desktop. A widget can be on the desktop more than once under names of its own (`clock:digital`, `cpu:2`). A right click on a card without a menu of its own offers **Put back in its place**, the settings and **Remove widget**, which takes its entry out of `desktop_widgets` (the rest of the file stays as it is).

All styles and their sizes are listed with the widgets in `common/tw_widgets.c`; `panel/gadgets.c` draws them.

**System updates** (the Updates page of the settings): the taskbar checks for them itself, whether the `updates` widget is placed or not.
- `updates_check yes|no`: look for updates by itself (default `yes`).
- `updates_check_every 6`: hours between checks, 1 to 168, or minutes with an `m` (`30m`, at least `15m`); a failed check is tried again after a quarter of an hour.
- `updates_notify yes|no`: a notification of updates not seen before.
- Installing them by themselves is a switch of the system, not of this file: `tilewin-updates auto on|off` (the password is asked) makes or removes `/etc/tilewin/updates-auto`.

**Commands and menus:**
- A `themes` line in a submenu (`submenu "Theme" { themes }`, the default in the taskbar's right-click menu) lists every installed theme, the current one checked; the Menus settings add it with "Add theme list".
- Every widget accepts `on_click`, `on_middle_click`, `on_right_click`, `on_scroll_up`, `on_scroll_down` and a `menu { ... }` block.
- Commands are tileWin commands (`exec ...`, `arrange cascade`, ...) or `panel <action>`.
- `menu taskbar` is the right-click menu of the empty taskbar area.
- `menu start` is the right-click menu of the start button.
- `menu window` adds entries to the menu of taskbar buttons. `{id}` is replaced with the window's con_id.
- `menu desktop` adds entries to the right-click menu of the empty desktop.

The `startmenu { }` block sets the style of the menu (`layout theme|classic|twocolumn|list|tiles|centered|progman|desk|blocks`, `theme` being the one the current theme asks for; `desk` is the Desk menu of the Atari ST, words alone in black on white, and `blocks` the column of coloured blocks of Starship Console, both in any theme), pinned apps (`pinned <desktop ids>`), `place "Label" <icon> <command>` links and `power "Label" <command>` entries.

### Accent color

A theme writes `$accent` where Windows uses its accent color, `$accent_light` and `$accent_dark` for lighter and darker shades, each with an optional alpha (`$accent/d0`). It is the theme's `accent { color #0078d7 }`, or with `accent wallpaper` (the switch on the Theme page of the settings) the most striking color of the wallpaper of the first screen, worked out whenever the wallpaper changes and kept in `~/.cache/tileWin/accent`.

### Snap layouts

The layouts on a window's maximize button, in order (up to eight). Without the block the layouts of Windows 11 show. The Window behavior page of the settings edits the list.

```
snap_layouts {
    layout columns 0.66              # two side by side, the line at two thirds
    layout quarters 0.5 0.5          # four quarters
    layout left_quarters 0.5 0.5     # one on the left, two on the right
    layout quarters_right 0.66 0.5   # two on the left, one on the right
}
```

The numbers are where the line down and the line across go, 0.1 to 0.9 of the screen.

## App popups: popups.conf

An app popup is an app that comes and goes with a shortcut, at a place and size of its own, over the rest of the screen darkened, like the drop-down terminals of old: mail sliding in on the right, a terminal from the top. The **App popups** page of the settings (under Windows) makes them; each is a block of `~/.config/tileWin/popups.conf`:

```
popup thunderbird {
    app org.mozilla.Thunderbird.desktop  # the app: how it starts and which windows are its
    exec thunderbird --some-flag          # instead of the command of the desktop entry (optional)
    app_id thunderbird                    # windows of this app_id are its too (optional)
    position right                        # left, right, top, bottom or center
    width 70%                             # of the work area (the screen without the taskbar), or pixels
    height 100%
    dim 50                                # how dark the rest gets, in percent; 0 for not at all
    animation slide                       # slides in from its side and out again; none appears at once
    everywhere yes                        # opening the app anywhere (taskbar, start menu...) opens the popup
}
```

and its shortcut is a line in both mode files (after their own shortcuts, so it takes keys over): `bindsym $mod+Shift+m popup toggle thunderbird`. The shortcut shows the app's window there without a frame (no title bar or borders, and the app is asked to leave off its own; apps that always draw their own header bar, like GTK 4 ones, keep that), on the screen with the focus, in a layer above the taskbar; when the app does not run, it is started and its first window is taken, and a window of it that was open already is taken in as it is. The shortcut again, a click on the darkened rest or another app getting the focus hides it to the scratchpad, where it keeps running for the next time. Its dialogs (saving an attachment, a question) come up over it; another window of the app (a message being written) sends it back and is a normal window. Its windows are known by the desktop entry their app_id leads to, by `app_id`, and while it starts by being started from it.

## Login pages of Wi-Fi: portal.conf

`~/.config/tileWin/portal.conf`, read by `tilewin-portal` each time a network comes up (the Network page sets `accept`):

```
accept yes                 # accept login pages by themselves (no: only say there is one)
check_url http://nmcheck.gnome.org/check_network_status.txt
check_text NetworkManager is online
browser chromium           # for pages made by scripts: a name, a path, or none
```

The check URL has to be plain HTTP, as a network can only show its login page instead of a page that is not encrypted; a network answers it with a redirect or a page of its own while it wants a login. Without `browser` the first of Chromium, Chrome, Brave, Edge and Vivaldi found is used. Login pages often have certificates of their own, so theirs are not checked: nothing is sent to them but the forms of their own pages. `tilewin-portal check [name]` checks the network now, does what it would do and says so (exit status 0 online, 2 a page for you, 1 failed, 3 no network); `TILEWIN_PORTAL_DEBUG=1` makes the one tileWin starts say what it does.

## The DNS service: /etc/tileWin/dns.conf

`tilewin-dnsd` (the systemd service `tilewin-dnsd.service`) answers on `127.0.0.153`. Turning it on (the switch on the DNS page, or `pkexec /usr/local/libexec/tilewin-dns-apply enable`) sends the DNS of the computer there, the way the computer does DNS:

- with systemd-resolved, `/etc/systemd/resolved.conf.d/tilewin-dns.conf` makes the service resolved's server for all names (`DNS=`, `Domains=~.`, and `Cache=no`, as the service has the cache). NetworkManager then hands resolved no servers of its own (`dns=none` in `/etc/NetworkManager/conf.d/zz-tilewin-dns.conf`; its DNS for all networks would not do, as it leaves out loopback servers), and the networks of systemd-networkd get `DNSDefaultRoute=no` in drop-ins of their own;
- without resolved, `/etc/resolv.conf` is put aside in `/var/lib/tilewin-dns/` and replaced by one naming the service, and NetworkManager no longer writes it.

`disable` undoes all of it and puts the old `resolv.conf` back. The servers of the networks stay known to the service, from NetworkManager, resolved, or the `resolv.conf` it replaced. Every half minute until it works, then every five, the service looks up a name of its own the way every program does; the DNS page says when that look-up does not arrive, with a button to send the DNS through it again. The config, readable by all, written as root:

```
servers 1.1.1.1 9.9.9.9 8.8.8.8   # for all networks; none: those of each network
doh 1.1.1.1 https://cloudflare-dns.com/dns-query   # this one over HTTPS (DNS over HTTPS)
fastest 2                         # ask the 2 fastest at once; 0: all in order
test_interval 3600                # seconds between timing the servers

cache yes
cache_min 0                       # keep an answer at least this long (0: as it says)
cache_max 86400                   # and at most this long (0: as it says)
cache_size 10000

prefetch yes
prefetch_percent 5                # the top 5% of the names asked for ...
prefetch_days 7                   # ... in the last 7 days
prefetch_add example.com          # always prefetched
prefetch_skip example.org         # never, with the names below it

blocking yes
block_answer null                 # 0.0.0.0 and ::, or nxdomain
blocklist https://raw.githubusercontent.com/StevenBlack/hosts/master/hosts
blocklist file:/var/lib/tilewin-dns/imported/mine.list
block ads.example.com             # with the names below it
allow good.example.com            # never blocked, with the names below it
```

A server with a `doh` line is asked over HTTPS (RFC 8484, over HTTP/2 where the server speaks it) instead of plain DNS: the connection goes to the server's address as written, so no name is looked up first, and the certificate has to be valid for the host name of the https:// address, checked against the system's certificates. A server whose certificate does not fit is not asked; the next one is, and `doh_error <server> <why>` in the status says what went wrong. The connections are kept open between questions. The same `doh` line also applies where that address is a server of a single network.

Which servers are asked: a network with DNS servers of its own (NetworkManager's `ipv4.dns` with `ignore-auto-dns`, set on the DNS page) uses them; else the `servers` above; else the servers the network hands out. The servers the network hands out are asked as well when the others cannot help: a name they say does not exist (a router's page such as `fritz.box`, the names of a local network) and a question none of them answers within 2 seconds (a public Wi-Fi that lets no DNS out before its login page is done). When they answer what the others could not, they are asked first for the next 30 seconds (`network_first 1` in the status); their answers are not cached, as a login page answers every name with itself until it is done. Block lists may be hosts files (`0.0.0.0 name`), one name per line, `*.name` for a name and those below it, or adblock rules (`||name^`; exceptions and rules with paths are skipped). Only the questions of apps are counted for prefetching, kept per day in `/var/lib/tilewin-dns/stats`; the prefetches are not.

What the service is doing is in `/run/tilewin-dns/status`, the names it prefetches in `/run/tilewin-dns/prefetch` and the last 500 names it blocked in `/run/tilewin-dns/blocked` (`time count type list|hand name`, newest first; both readable by the group wheel). `systemctl reload tilewin-dnsd` reads the config again; `tilewin-dns-apply test` times the servers now and `update-lists` downloads the lists now.

## Your own themes: theme.conf

A theme is a directory with:
- `theme.conf`: decorations, taskbar, menus, start menu, Alt+Tab, wallpaper
- `tile.conf`: sway `client.*` colors and font for tile mode
- `icons/`: the theme's own icons (optional); `icons { set <theme> }` takes those of another theme, `icons { dir <folder> }` another folder of the set, e.g. `dark { icons { dir icons-dark } }` for the dark scheme (the Atari ST theme's white-on-black icons)

To make your own:
1. Create `~/.config/tileWin/themes/mytheme/theme.conf` starting with `inherit win10`.
2. Override only the keys you want, e.g. `decoration { active { title_bg #202020; title_fg #ffffff } }`.
3. Look at the built-in theme files for all available keys.

Keys for the widgets on the desktop:
- `desktop_widget { look classic|luna|aero|metro|flat|fluent }` picks how the cards and their charts, gauges and clocks are drawn; by default it follows `style` (win95, winxp, win7, win8, win10, win11).
- `desktop_widget { bg; bg2; fg; dim; accent; accent2; border; track; grid; face; warning; critical; radius; font }` sets their colors; `bg2` is the lower end of the gradient of the XP and 7 looks, `accent2` the green of their progress bars, `face` the face of charts and gauges. Put them in the `dark { }` block for the dark scheme. Without them each look has colors of its own for light and dark; the Windows 8 look gives every widget a tile color of its own. The Sway theme colors them like its bar.

Keys for the flyouts of the taskbar widgets (CPU, memory, network, volume, battery, Bluetooth, clock, quick settings, notifications and the others):
- `flyout { bg; fg; disabled_fg; border; radius; field_bg; field_fg; font }` color the box; without them it takes the `menu { }` colors. `bg_gradient` fills it with a gradient instead.
- `flyout { frame_width 4; frame <color>; frame_gradient "..."; frame_gloss "..."; inner_border <color> }` draws a frame around the content: the Luna blue of Windows XP, the glass of Windows 7.
- `flyout { accent; link; bar }` color switches and buttons, the links at the bottom and the filled part of usage bars; `chart_bg; chart_grid; chart_line; chart_radius` the charts of the last minute (green on black, as the Task Manager drew them, in the 95 and XP themes); `chart_charging` the times the battery charged on the chart of the battery flyout (green, yellow where the line is green already); `boost` the part of the brightness slider and popup over 100% (amber). On Windows 95 the charts are sunken and the bars filled with blocks.
- `flyout { quick_settings_look fluent|tiles|charms|mobility|taskpane|dialog|gem|console }` chooses how the quick settings (Win+A) are laid out. Without it each era has its own: the Action Center tiles of Windows 10 (and of themes without a style), the Settings charm of 8, the Mobility Center of Vista and 7, the task pane of XP, a dialog with group boxes for 95, 3 and 1, GEM's for the Atari ST, blocks of colour for the console, and the buttons over sliders of 11 for the others.
- Every built-in theme sets them to match its taskbar and Start menu: the dark panes of Windows 8 and 10, glass on 7, the Luna frame on XP, the raised grey box on 95. Put them in the `dark { }` block for the dark scheme.

Keys for a whole theme:
- `scheme dark` (or `light`) makes a theme one of a single scheme: its `dark { }` colors are always used, and apps (GTK, GNOME, KDE) follow it while it is on, whatever scheme is chosen in the settings; switching to another theme brings the chosen one back. Windows XP (dark) uses it.
- `dialog { bg; fg; heading_fg; field_bg; field_fg; field_border; button_gradient; button_fg; button_border; default_border }` color the Run and "not responding" dialogs; the Windows XP ones take the title bar and frame of the theme's windows.
- `startmenu { divider; header_line; right_hl_bg; separator; dim }` color the lines, the highlight of the right column and the second lines of the two-column (XP and 7) Start menu; `shutdown { line_gradient; middle_gradient }` the XP shut down dialog.

Keys for Alt+Tab:
- `alttab { style flip3d }` shows the windows themselves as a 3D stack that flies past, like Flip 3D on Windows 7, instead of the grid of icons. `alttab { wash <color> }` is what the desktop behind it is covered with. The Windows 7 theme uses it; the others show icons (`style icons`).

Keys for the pointer:
- `pointer { locate yes }` draws gray rings shrinking onto the pointer when Ctrl is tapped on its own, like "Show location of pointer when I press the CTRL key" on Windows. `pointer { locate_color <color> }` colors them. Ctrl held as part of a shortcut or a Ctrl+click does nothing. The Windows XP, 7, 8, 10 and 11 themes turn it on.

Keys for a bar like waybar (see `themes/sway/theme.conf`):
- `panel { margin 20; margin_side 20 }` keeps the bar away from the screen edges.
- `panel { groups yes; group_bg <color>; group_border <color>; group_radius 14; group_inset 3; group_padding 6 }` draws a rounded background behind the left, center and right widgets instead of one full bar.
- `workspaces { fg; active_bg; urgent_bg; radius; margin }` colors the small screens of the workspaces widget, fills the one shown, rounds them and keeps space around them.
- `<widget> { fg <color>; format "..." }` sets the text color and default format of a widget type, e.g. `cpu { fg #7eb8f7; format "󰍛 {usage}%" }`. A `format` in `taskbar.conf` wins unless the theme sets `panel { theme_formats yes }`.
- Like waybar's `format-icons`, volume, battery, brightness, network and bluetooth take `format "{icon} {volume}%"` with `icons "<low> ... <high>"` (text icons replace the drawn glyph), plus `format_muted`, `format_charging`, `format_full`, `format_plugged`, `format_disconnected`, `format_ethernet`, `format_connected` and `format_off`.
- `cpu`, `memory` and `battery` take `warning`/`critical` levels and `warning_fg`/`critical_fg` colors (for the battery the levels count down).
- `start { icon "<text>"; icon_font "<font>" }` shows a text icon such as a Nerd Font logo on the start button (flat and fluent styles).
- `shutdown { style classic|luna|security|tiles }` picks the shut down dialog (default: from the theme style). `tint`, `bg`, `fg`, `accent`, `button_bg`, `hover_bg`, `border`, `radius` and `font` color the security and tiles looks, `scale` enlarges the XP dialog, `title_bg`, `header_bg` and `footer_bg` color the 95 and XP dialogs. `startmenu { power_dialog yes|no }` decides whether the start menu's power button opens it or a menu (default: yes for Windows 95 and XP).
- `panel { item_padding 12; item_inset 5; item_radius 12 }` sets the space around widgets and their hover shape; `tooltip { radius 12 }` rounds tooltips.
- `layout { tile { position top; height 44; left ...; center ...; right ... } window { ... } }` gives the theme its own taskbar layouts; the status widgets of yours that it lacks (the updates, open ports, AI agent usage, a script) stay, next to the widget they are next to in yours. `theme_layout no` in `taskbar.conf` keeps yours as it is.
- `panel { alignment center }` centers the start button and the windows (Windows 11), with the start menu over them; `alignment left` or `alignment center` in `taskbar.conf` (the Taskbar page's **Taskbar alignment**) overrides the theme, as Windows 11's own setting does.
- `decoration { frame_width 3 }` draws thicker window frames with the Windows 11 style.
