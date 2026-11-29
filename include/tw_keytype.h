#ifndef TW_KEYTYPE_H
#define TW_KEYTYPE_H

#include <stdbool.h>
#include <stdint.h>
#include <xkbcommon/xkbcommon.h>

/* One key press that produces a keysym in a keymap: evdev keycode and the modifiers to hold. */
struct tw_keystroke {
	uint32_t keycode;     // evdev code (xkb keycode - 8)
	xkb_mod_mask_t mods;  // depressed modifiers for the level, e.g. Shift or AltGr
};

/*
 * Finds the key and the modifiers that type sym in the given layout of keymap,
 * preferring the lowest shift level (no modifiers when possible). False when
 * the layout has no key for it.
 */
bool tw_keytype_find(struct xkb_keymap *keymap, xkb_layout_index_t layout,
	xkb_keysym_t sym, struct tw_keystroke *out);

#endif
