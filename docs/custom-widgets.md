# Writing custom widgets

A custom widget is a widget for the taskbar and the desktop that you write
yourself, in C. It draws itself with [cairo](https://www.cairographics.org/),
updates itself as often as it likes, and answers clicks, the wheel and the
tooltip, like the widgets tileWin comes with.

You write it as **one C file** in `~/.config/tileWin/widgets/`. The taskbar
compiles it when it starts and again every time you save the file, and the
widget on the taskbar and the desktop changes at once: you can keep the file
open in your editor and watch it change as you save.

**Open widgets folder** at the end of **Add widget** (in a section of the
taskbar, or on the **Desktop** page) opens the folder in your file manager. The
widgets of the folder are in the list of Add widget too, marked "Custom widget".

The **Taskbar** page of the settings also has a **Custom widgets** section, at its end:
**Open folder** makes the folder the first time (with this guide and two
examples, `moon.c` and `pomodoro.c`) and opens it in the file manager, **How to
write one** opens this guide, and the list shows each widget of the folder with
whether it compiled and, if not, what the compiler said. To show one, pick it
under **Add widget** in a section of the taskbar, or under **Add widget…** on
the **Desktop** page; it is called by its `@title`.

## A first widget

Save this as `~/.config/tileWin/widgets/hello.c`:

```c
/*
 * @title Hello
 * @description Says hello, and counts the clicks
 */
#include <stdio.h>
#include <tilewin-widget.h>

struct hello {
	int clicks;
};

static void draw(struct tw_widget *w, void *state, cairo_t *cr, double width, double height) {
	struct hello *h = state;
	char text[64];
	snprintf(text, sizeof(text), "Hello · %d", h->clicks);
	tw_widget_set_source(w, cr, TW_COLOR_TEXT);
	tw_widget_text(w, cr, text, 0, 0, width, height, 13 * tw_widget_scale(w), TW_TEXT_CENTER);
}

static int width(struct tw_widget *w, void *state, int height) {
	return 90;
}

static bool click(struct tw_widget *w, void *state, int button, double x, double y) {
	struct hello *h = state;
	if (button != TW_BUTTON_LEFT) {
		return false; // the right button keeps the menu of the widget
	}
	h->clicks++;
	return true; // drawn again
}

TW_WIDGET_CLASS = {
	.api = TW_WIDGET_API,
	.state_size = sizeof(struct hello),
	.width = width,
	.draw = draw,
	.click = click,
};
```

Its name is `code:hello`: the name of the file without `.c` (letters, digits,
`-` and `_`). In `taskbar.conf` it goes into a section like any widget,

```
layout window {
	right code:hello tray clock
}
```

and on the desktop into `desktop_widgets` (`code:hello:2` is a second one, each
with a state of its own):

```
desktop_widgets {
	code:hello { column 0; row 0; size 2x1 }
}
```

## The widget class

Everything tileWin needs is one `TW_WIDGET_CLASS`, a `struct tw_widget_class`
(in `tilewin-widget.h`). Only `.api` is required; leave out what you don't need.

| Field | What it is for |
|---|---|
| `api` | Always `TW_WIDGET_API`: a widget written for a newer version of the header is not loaded, instead of crashing; one written for an older one still is (api 1 widgets keep working) |
| `state_size` | The size of a struct of your own: every placed widget gets one, zeroed, passed to every function as `state` |
| `interval_ms` | How often `update` is called, in milliseconds; 0 for never. The widget is drawn again after each |
| `init(w, state)` | Called once when the widget is placed (and when a new build takes over) |
| `destroy(w, state)` | Called when it goes: free what `init` allocated. tileWin frees the state itself |
| `update(w, state)` | Called every `interval_ms`, and once right after `init`: read what it shows |
| `width(w, state, height)` | Its width on the taskbar, which is `height` high. Without it, it is square |
| `draw(w, state, cr, width, height)` | Draws it from `0, 0` to `width, height` with cairo; the background is drawn already |
| `click(w, state, button, x, y)` | A button pressed on it at `x, y` from its top left corner; return true when it did something (it is then drawn again) |
| `scroll(w, state, direction)` | The wheel: -1 up, 1 down |
| `tooltip(w, state)` | The tooltip, a string allocated with `malloc` (tileWin frees it), or NULL |
| `menu(w, state, menu)` | Its own entries at the top of its right-click menu, above tileWin's (**Widget settings**, **Remove widget**, ...): `tw_menu_add` each one. Called each time the menu opens (api 2) |
| `menu_chosen(w, state, id)` | The entry of that `id` was chosen; the widget is drawn again after (api 2) |

`on_click`, `on_right_click` and the like in its block of `taskbar.conf` win
over its own handling, as for every widget; a right click that `click` does not
take opens the widget's menu, its own entries from `menu` first.

### What tileWin does for a widget

| Function | |
|---|---|
| `tw_widget_redraw(w)` | Draw it again soon, when its state changed outside of `update` (after a click it happens by itself) |
| `tw_widget_name(w)` | Its name after `code:`, e.g. `hello` or `hello:2` |
| `tw_widget_on_desktop(w)` | Whether it is drawn as a card on the desktop; false on the taskbar, and on the desktop in the style **Like on the taskbar** |
| `tw_widget_scale(w)` | 1 on the taskbar; on the desktop the size of a cell against one of 100 pixels, so `13 * scale` is text that grows with the card |
| `tw_widget_color(w, color)`, `tw_widget_set_source(w, cr, color)` | The colors of the theme where it is, `TW_COLOR_TEXT`, `DIM`, `ACCENT`, `TRACK` (the empty part of a bar), `WARNING`, `CRITICAL`: as `0xRRGGBBAA`, or as the source of `cr` |
| `tw_widget_text(w, cr, text, x, y, width, height, size, flags)` | Text in the theme's font in the color of `cr`'s source, in the middle of the box's height (`TW_TEXT_TOP`: at its top), `TW_TEXT_LEFT`, `CENTER` or `RIGHT`, `TW_TEXT_BOLD`; shortened with … when it does not fit. `size` in pixels, 0 for the size of the taskbar's text |
| `tw_widget_text_width(w, cr, text, size, flags)` | How wide that text is |
| `tw_widget_option(w, key, fallback)` | An option of its block in `taskbar.conf`, or of its entry in `desktop_widgets`, which wins |
| `tw_widget_command(w, command)` | A command as `on_click` takes them: `exec notify-send Done`, `panel calendar`, or one of the window manager |
| `tw_menu_add(menu, label, id, checked)` | In `menu`: an entry of its own, with a check mark before it when `checked`; `menu_chosen` gets its `id` |
| `tw_menu_separator(menu)` | In `menu`: a line between its entries |

Options are any words you like: `widget code:pomodoro { minutes 50 }` in
`taskbar.conf`, read with `tw_widget_option(w, "minutes", "25")`.

### On the taskbar and on the desktop

The same `draw` draws both. On the taskbar the box is as high as the taskbar
and as wide as `width` says; on the desktop it is the whole card, 2 × 2 cells of
the desktop's grid unless **Size** on the Desktop page (or `size 3x2` in its
entry) says otherwise, with the card's background drawn behind it. Use
`tw_widget_on_desktop` to draw more where there is room, and
`tw_widget_scale` for sizes, so it fits any grid. The style **Like on the
taskbar** on the Desktop page shows it on the desktop as on the taskbar instead.

## The source's own lines

Lines of the source's comments that start with `@`:

| Line | |
|---|---|
| `@title Moon phase` | Its name in the settings' lists; the file's name without it |
| `@description …` | What it is, under its name there |
| `@packages libcurl json-c` | More [pkg-config](https://www.freedesktop.org/wiki/Software/pkg-config/) packages it is built with (`cairo` always is) |
| `@cflags -DDEBUG -lsqlite3` | More for the compiler: defines, libraries without a pkg-config file |

## How it is compiled

The taskbar runs, in the background and at a low priority,

```sh
${CC:-cc} -std=gnu17 -O2 -g -Wall -fPIC -shared -I /usr/local/share/tileWin/widgets \
    -I ~/.config/tileWin/widgets -o ~/.cache/tileWin/widgets/<name>.so <name>.c \
    <@cflags> $(pkg-config --cflags --libs cairo <@packages>) -lm
```

- **When:** when the taskbar starts, for every widget whose build is older than
  its source; and whenever a `.c` file of the folder is saved, a quarter of a
  second after the editor is done writing it. One saved while it is being
  compiled is compiled again afterwards. Saving a header (`.h`) of the folder
  compiles them all: the way to share code between widgets.
- **When it compiles:** every placed widget of it goes over to the new build at
  once: `destroy` with the old one, then a new state and `init` with the new
  one. The state does not survive the change; keep what must in a file.
- **When it does not compile:** the build before stays, the widget's tooltip
  says why, and what the compiler said is in
  `~/.cache/tileWin/widgets/<name>.errors` and on the Taskbar page. A widget
  that never compiled shows ⚠ and its name.
- **When the file is deleted** (or moved out of the folder), its build goes and
  its placed widgets show ⚠ until they are removed.

You need a C compiler and cairo's development files: on Arch `base-devel` and
`cairo`, on Debian and Ubuntu `build-essential` and `libcairo2-dev`. The folder
has a `compile_flags.txt`, so editors that use clangd find
`tilewin-widget.h` and cairo.

## Rules a widget has to keep

The widget runs inside the taskbar's process, on its only thread:

- **Never block.** No `sleep`, no waiting for the network or a slow program:
  the whole taskbar would hang meanwhile. Read files in `/proc` and `/sys`
  freely; for anything slow, let a program do it in the background
  (`tw_widget_command(w, "exec sh -c 'curl ... > /tmp/weather'")`) and read its
  result in a later `update`.
- **Don't crash.** A widget that crashes takes the taskbar with it. tileWin
  marks it (`<name>.crashed` beside the build) and starts the taskbar again
  without it; it is loaded again only once its file is saved again.
- **Be cheap in `draw`.** It is called whenever the taskbar is drawn; do the
  work in `update` and only draw in `draw`.
- **Free in `destroy`** what `init` and `update` allocated: a new build, a
  change of the taskbar's config or of the theme destroys and makes the widget
  anew.
- Keep global variables out of it, or know that they are shared by all placed
  widgets of the file (the taskbar and every desktop card); the `state` is each
  one's own.

## The examples

- **`moon.c`**: the phase of the moon drawn as it is tonight, how much of it is
  lit, on the desktop also its name and the days to the next full and new moon;
  updated every ten minutes. `widget code:moon { hemisphere south }` draws it as
  seen from the south. It shows drawing with paths and the two sizes of `draw`.
- **`pomodoro.c`**: a focus timer: a click starts and pauses it, the right
  button sets it back, the wheel sets the minutes, a ring shows the time left
  and a notification says when it is over (`widget code:pomodoro { minutes 50 }`
  for another length). It shows clicks, the wheel, options and commands.

They are installed to `/usr/local/share/tileWin/widgets/` with
`tilewin-widget.h`; the folder gets a copy of them when the settings make it.

## Finding out what went wrong

- `~/.cache/tileWin/widgets/<name>.errors`: the compiler's messages of the last
  attempt that failed.
- The tooltip of the widget says why it shows nothing.
- tileWin's log (`~/.local/state/tileWin/tilewin.log`) gets a line for each
  widget that does not compile, and what a widget prints to `stderr`.
- A crash: `coredumpctl debug tilewin-panel` shows where; the build has `-g`.
