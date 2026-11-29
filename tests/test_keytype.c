#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon.h>
#include "tw_keytype.h"

static int failures;

static void check(bool ok, const char *msg) {
	printf("%s %s\n", ok ? "ok  " : "FAIL", msg);
	if (!ok) {
		failures++;
	}
}

static struct xkb_keymap *keymap_for(struct xkb_context *ctx, const char *layout) {
	struct xkb_rule_names names = { .layout = layout };
	return xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
}

static bool find(struct xkb_keymap *km, xkb_layout_index_t layout, xkb_keysym_t sym,
		uint32_t want_code, bool want_shift) {
	struct tw_keystroke k;
	if (!tw_keytype_find(km, layout, sym, &k)) {
		return false;
	}
	xkb_mod_index_t shift = xkb_keymap_mod_get_index(km, XKB_MOD_NAME_SHIFT);
	bool shifted = (k.mods & (1u << shift)) != 0;
	return k.keycode == want_code && shifted == want_shift;
}

int main(void) {
	struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	struct xkb_keymap *us = ctx ? keymap_for(ctx, "us") : NULL;
	struct xkb_keymap *de = ctx ? keymap_for(ctx, "de") : NULL;
	if (!us || !de) {
		printf("xkb keymaps us/de unavailable: skipping\n");
		return 77;
	}

	check(find(us, 0, XKB_KEY_c, KEY_C, false), "us: c is KEY_C without Shift");
	check(find(us, 0, XKB_KEY_C, KEY_C, true), "us: C is KEY_C with Shift");
	check(find(us, 0, XKB_KEY_y, KEY_Y, false), "us: y is KEY_Y");
	check(find(de, 0, XKB_KEY_y, KEY_Z, false), "de: y is on the key of KEY_Z");
	check(find(de, 0, XKB_KEY_z, KEY_Y, false), "de: z is on the key of KEY_Y");
	check(find(us, 0, XKB_KEY_slash, KEY_SLASH, false), "us: / is KEY_SLASH");
	check(find(de, 0, XKB_KEY_slash, KEY_7, true), "de: / is Shift+7");
	check(find(us, 0, XKB_KEY_Return, KEY_ENTER, false), "us: Return is KEY_ENTER");
	check(find(us, 0, XKB_KEY_space, KEY_SPACE, false), "us: space is KEY_SPACE");

	struct tw_keystroke k;
	check(tw_keytype_find(de, 0, XKB_KEY_at, &k) && k.keycode == KEY_Q && k.mods != 0,
		"de: @ is AltGr+Q");
	check(!tw_keytype_find(us, 0, XKB_KEY_Cyrillic_a, &k), "us: a keysym not in the layout is not found");

	// several layouts: the second one (index 1) is searched when it is in use
	struct xkb_rule_names both = { .layout = "us,de" };
	struct xkb_keymap *usde = xkb_keymap_new_from_names(ctx, &both, XKB_KEYMAP_COMPILE_NO_FLAGS);
	check(usde && find(usde, 1, XKB_KEY_y, KEY_Z, false), "us,de with de in use: y is on KEY_Z");
	check(usde && find(usde, 0, XKB_KEY_y, KEY_Y, false), "us,de with us in use: y is on KEY_Y");

	xkb_keymap_unref(usde);
	xkb_keymap_unref(us);
	xkb_keymap_unref(de);
	xkb_context_unref(ctx);
	if (failures) {
		printf("%d check(s) failed\n", failures);
		return 1;
	}
	printf("all checks passed\n");
	return 0;
}
