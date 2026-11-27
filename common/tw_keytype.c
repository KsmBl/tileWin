/*
 * Reverse keymap lookup: which key, with which modifiers, types a keysym in a
 * layout. Used to type text into a window with the keyboard layout in use.
 */
#include "tw_keytype.h"

struct search {
	xkb_layout_index_t layout;
	xkb_keysym_t sym;
	bool found;
	xkb_level_index_t level;
	xkb_keycode_t code;
	xkb_mod_mask_t mods;
};

static void visit_key(struct xkb_keymap *keymap, xkb_keycode_t code, void *data) {
	struct search *s = data;
	xkb_layout_index_t layouts = xkb_keymap_num_layouts_for_key(keymap, code);
	if (layouts == 0) {
		return;
	}
	// a key with fewer layouts than the keymap repeats its first one
	xkb_layout_index_t layout = s->layout < layouts ? s->layout : 0;
	xkb_level_index_t levels = xkb_keymap_num_levels_for_key(keymap, code, layout);
	for (xkb_level_index_t level = 0; level < levels; level++) {
		if (s->found && level >= s->level) {
			return;
		}
		const xkb_keysym_t *syms = NULL;
		int n = xkb_keymap_key_get_syms_by_level(keymap, code, layout, level, &syms);
		if (n != 1 || syms[0] != s->sym) {
			continue;
		}
		xkb_mod_mask_t masks[4];
		size_t nmasks = xkb_keymap_key_get_mods_for_level(keymap, code, layout, level,
			masks, sizeof(masks) / sizeof(masks[0]));
		if (nmasks == 0) {
			continue;
		}
		// the first mask is the plainest way to reach the level
		s->found = true;
		s->level = level;
		s->code = code;
		s->mods = masks[0];
		return;
	}
}

bool tw_keytype_find(struct xkb_keymap *keymap, xkb_layout_index_t layout,
		xkb_keysym_t sym, struct tw_keystroke *out) {
	if (!keymap || sym == XKB_KEY_NoSymbol) {
		return false;
	}
	struct search s = { .layout = layout, .sym = sym };
	xkb_keymap_key_for_each(keymap, visit_key, &s);
	if (!s.found || s.code < 8) {
		return false;
	}
	out->keycode = s.code - 8;
	out->mods = s.mods;
	return true;
}
