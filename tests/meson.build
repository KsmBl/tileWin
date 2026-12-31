glib = dependency('glib-2.0')

test(
	'twconf',
	executable(
		'test-twconf',
		'test_twconf.c',
		include_directories: sway_inc,
		link_with: lib_sway_common,
		dependencies: [cairo, gdk_pixbuf, pango, pangocairo, rsvg, math],
	),
	suite: 'unit',
)

test(
	'accent',
	executable(
		'test-accent',
		'test_accent.c',
		include_directories: sway_inc,
		link_with: lib_sway_common,
		dependencies: [cairo, gdk_pixbuf, pango, pangocairo, rsvg, math],
	),
	env: { 'TILEWIN_DATADIR': meson.project_source_root() },
	suite: 'unit',
)

test(
	'search',
	executable(
		'test-search',
		'test_search.c',
		include_directories: sway_inc,
		link_with: lib_sway_common,
		dependencies: [cairo, gdk_pixbuf, pango, pangocairo, rsvg, math],
	),
	suite: 'unit',
)

test(
	'kernel-auto',
	executable(
		'test-kernel-auto',
		'test_kernel_auto.c',
		include_directories: [sway_inc],
		link_with: [lib_sway_common],
	),
	suite: 'unit',
)

test(
	'ports',
	executable(
		'test-ports',
		'test_ports.c',
		include_directories: [sway_inc],
		link_with: [lib_sway_common],
	),
	suite: 'unit',
)

test(
	'load',
	executable(
		'test-load',
		'test_load.c',
		include_directories: [sway_inc],
		link_with: [lib_sway_common],
	),
	suite: 'unit',
)

test(
	'news',
	executable(
		'test-news',
		'test_news.c',
		include_directories: [sway_inc],
		link_with: [lib_sway_common],
	),
	args: [meson.project_source_root() / 'NEWS.md', meson.project_version()],
	suite: 'unit',
)

test(
	'command',
	executable(
		'test-command',
		'test_command.c',
		include_directories: [sway_inc],
		link_with: [lib_sway_common],
		dependencies: [math],
	),
	suite: 'unit',
)

test(
	'textedit',
	executable(
		'test-textedit',
		'test_textedit.c',
		include_directories: [sway_inc],
		dependencies: [cairo, pango, pangocairo, xkbcommon],
		link_with: [lib_sway_common],
	),
	suite: 'unit',
)

test(
	'shortcuts-text',
	executable(
		'test-shortcuts-text',
		['test_shortcuts_text.c', '../panel/shortcuts_text.c'],
		include_directories: include_directories('../panel'),
	),
	suite: 'unit',
)

test(
	'update',
	find_program('update.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'unit',
	timeout: 60,
)

test(
	'deps',
	find_program('deps.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'unit',
	timeout: 60,
)

test(
	'install-debian',
	find_program('install_debian.sh'),
	args: [meson.project_source_root()],
	suite: 'unit',
	timeout: 60,
)

test(
	'pam-setup',
	find_program('pam_setup.sh'),
	args: [meson.project_source_root()],
	suite: 'unit',
)

test(
	'dm-config',
	executable(
		'test-dm-config',
		['test_dm_config.c', '../dm/config.c', '../dm/sessions.c'],
		include_directories: include_directories('../dm'),
	),
	suite: 'unit',
)

test(
	'dm-apply',
	find_program('dm_apply.sh'),
	args: [meson.project_build_root()],
	suite: 'unit',
)

test(
	'brightness-boost',
	executable(
		'test-brightness-boost',
		'test_brightness_boost.c',
		include_directories: sway_inc,
		link_with: lib_sway_common,
		dependencies: [cairo, gdk_pixbuf, pango, pangocairo, rsvg, math],
	),
	suite: 'unit',
)

test(
	'grid',
	executable(
		'test-grid',
		['test_grid.c', '../common/tw_grid.c'],
		include_directories: sway_inc,
		dependencies: [math],
	),
	suite: 'unit',
)

test(
	'chart-scale',
	executable(
		'test-chart-scale',
		['test_chart_scale.c', '../panel/draw.c'],
		include_directories: [sway_inc, include_directories('../panel')],
		link_with: lib_sway_common,
		dependencies: [cairo, pango, pangocairo, math],
	),
	suite: 'unit',
)

test(
	'text-size',
	executable(
		'test-text-size',
		['test_text_size.c', '../panel/draw.c'],
		include_directories: [sway_inc, include_directories('../panel')],
		link_with: lib_sway_common,
		dependencies: [cairo, pango, pangocairo, math],
	),
	suite: 'unit',
)

test(
	'cpu-topology',
	executable(
		'test-cpu-topology',
		['test_cputopology.c', '../panel/cputopology.c'],
		include_directories: include_directories('../panel'),
	),
	suite: 'unit',
)

test(
	'keyboards',
	executable(
		'test-keyboards',
		['test_keyboards.c', '../panel/keyboards.c'],
		include_directories: include_directories('../panel'),
		dependencies: [jsonc],
	),
	suite: 'unit',
)

test(
	'frame-strips',
	executable(
		'test-frame-strips',
		['test_frame_strips.c', '../sway/wm/styles.c'],
		include_directories: sway_inc,
		link_with: lib_sway_common,
		dependencies: [cairo, gdk_pixbuf, jsonc, pango, pangocairo, rsvg, math,
			wlroots.partial_dependency(compile_args: true, includes: true)],
	),
	env: {
		'TILEWIN_DATADIR': meson.project_source_root(),
		'XDG_CONFIG_HOME': meson.current_build_dir() / 'no-config',
	},
	suite: 'unit',
)

test(
	'themes',
	executable(
		'test-themes',
		'test_themes.c',
		include_directories: sway_inc,
		link_with: lib_sway_common,
		dependencies: [cairo, gdk_pixbuf, pango, pangocairo, rsvg, math],
	),
	# the themes of the source tree, and no user themes beside them
	env: {
		'TILEWIN_DATADIR': meson.project_source_root(),
		'XDG_CONFIG_HOME': meson.current_build_dir() / 'no-config',
	},
	suite: 'unit',
)

test(
	'confdoc',
	executable(
		'test-confdoc',
		['test_confdoc.c', '../settings/confdoc.c'],
		include_directories: [sway_inc, include_directories('../settings')],
		link_with: lib_sway_common,
		dependencies: [glib, cairo, gdk_pixbuf, pango, pangocairo, rsvg, math],
	),
	suite: 'unit',
)

test(
	'disks',
	executable(
		'test-disks',
		'test_disks.c',
		include_directories: sway_inc,
		link_with: lib_sway_common,
		dependencies: [cairo, gdk_pixbuf, pango, pangocairo, rsvg, math],
	),
	suite: 'unit',
)

test(
	'netusage',
	executable(
		'test-netusage',
		'test_netusage.c',
		include_directories: sway_inc,
		link_with: lib_sway_common,
		dependencies: [cairo, gdk_pixbuf, pango, pangocairo, rsvg, math],
	),
	suite: 'unit',
)

test(
	'battery-history',
	executable(
		'test-battery-history',
		'test_battery_history.c',
		include_directories: sway_inc,
		link_with: lib_sway_common,
		dependencies: [cairo, gdk_pixbuf, pango, pangocairo, rsvg, math],
	),
	suite: 'unit',
)

test(
	'agent-accounts',
	executable(
		'test-agent-accounts',
		'test_agent_accounts.c',
		include_directories: sway_inc,
		link_with: lib_sway_common,
		dependencies: [jsonc, math, glib],
	),
	suite: 'unit',
)

test(
	'icon-cache',
	executable(
		'test-icon-cache',
		['test_icon_cache.c', '../panel/apps.c', wl_protos_src],
		include_directories: [sway_inc, include_directories('../panel')],
		link_with: lib_sway_common,
		link_args: ['-Wl,--wrap=tw_icon_load', '-Wl,--wrap=tw_icon_load_for_app'],
		dependencies: [cairo, gdk_pixbuf, jsonc, math, glib, pango, pangocairo, rsvg, wayland_client, xkbcommon],
	),
	suite: 'unit',
)

test(
	'agent-resume',
	executable(
		'test-agent-resume',
		['test_agent_resume.c', '../panel/agentresume.c', wl_protos_src],
		include_directories: [sway_inc, include_directories('../panel')],
		link_with: lib_sway_common,
		dependencies: [cairo, gdk_pixbuf, jsonc, math, glib, pango, pangocairo, rsvg, wayland_client, xkbcommon],
	),
	suite: 'unit',
)

test(
	'keytype',
	executable(
		'test-keytype',
		'test_keytype.c',
		include_directories: sway_inc,
		link_with: lib_sway_common,
		dependencies: [xkbcommon],
	),
	suite: 'unit',
)

test(
	'claude-window',
	executable(
		'test-claude-window',
		'test_claude_window.c',
		include_directories: sway_inc,
		link_with: lib_sway_common,
		dependencies: [jsonc, math, glib],
	),
	suite: 'unit',
)

test(
	'codex-usage',
	executable(
		'test-codex-usage',
		'test_codex_usage.c',
		include_directories: sway_inc,
		link_with: lib_sway_common,
		dependencies: [jsonc, math, glib],
	),
	suite: 'unit',
)

test(
	'usage-forecast',
	executable(
		'test-usage-forecast',
		'test_usage_forecast.c',
		include_directories: sway_inc,
		link_with: lib_sway_common,
		dependencies: [jsonc, math, glib],
	),
	suite: 'unit',
)

test(
	'widgets',
	executable(
		'test-widgets',
		'test_widgets.c',
		include_directories: sway_inc,
		link_with: lib_sway_common,
		dependencies: [cairo, gdk_pixbuf, pango, pangocairo, rsvg, math],
	),
	suite: 'unit',
)

# the savers as the programs find them: the directories built here
saver_gui_env = ['TILEWIN_SAVERS=' + meson.project_build_root() / 'screensaver' / 'savers']
saver_test_env = ['HOME=/nonexistent', 'XDG_CONFIG_HOME=/nonexistent',
	'XDG_DATA_HOME=/nonexistent', 'TILEWIN_DATADIR=/nonexistent',
	'TILEWIN_SAVERS=' + meson.project_build_root() / 'screensaver' / 'savers']
test(
	'savers',
	executable(
		'test-savers',
		'test_savers.c',
		include_directories: [sway_inc, saver_inc],
		link_whole: [lib_saver_kit],
		link_with: [lib_sway_common],
		dependencies: saver_deps,
		export_dynamic: true,
	),
	args: [files('../config/taskbar.conf')],
	env: saver_test_env,
	depends: saver_modules,
	suite: 'unit',
)

# a directory of a saver of one's own, dropped next to them, is found, listed and runs
test(
	'saver-directories',
	executable(
		'test-saver-directories',
		'test_saver_directories.c',
		include_directories: [sway_inc, saver_inc],
		link_whole: [lib_saver_kit],
		link_with: [lib_sway_common],
		dependencies: saver_deps,
		export_dynamic: true,
	),
	args: [meson.project_build_root() / 'screensaver' / 'savers',
		meson.project_build_root() / 'screensaver' / 'example', screensaver_exe],
	env: ['HOME=/nonexistent', 'XDG_CONFIG_HOME=/nonexistent', 'TILEWIN_DATADIR=/nonexistent'],
	depends: saver_modules + [example_saver],
	suite: 'unit',
)

test(
	'blizzard',
	executable(
		'test-blizzard',
		['test_blizzard.c', doomsday_sources],
		include_directories: [sway_inc, saver_inc, include_directories('../screensaver/savers/doomsday')],
		link_with: [lib_saver_kit, lib_sway_common],
		dependencies: saver_deps,
	),
	env: saver_test_env,
	suite: 'unit',
	timeout: 120,
)

test(
	'doomsday-decay-jungle',
	executable(
		'test-doomsday',
		['test_doomsday.c', doomsday_sources],
		include_directories: [sway_inc, saver_inc, include_directories('../screensaver/savers/doomsday')],
		link_with: [lib_saver_kit, lib_sway_common],
		dependencies: saver_deps,
	),
	env: saver_test_env,
	suite: 'unit',
	timeout: 240,
)

test(
	'focus-priority',
	executable(
		'test-priority',
		['test_priority.c', '../sway/wm/priority.c'],
		include_directories: sway_inc,
	),
	suite: 'unit',
)

test(
	'reorder',
	executable(
		'test-reorder',
		['test_reorder.c', '../settings/reorder.c'],
		include_directories: include_directories('../settings'),
		dependencies: [glib],
	),
	suite: 'unit',
)

test(
	'displays-conf',
	executable(
		'test-displays-conf',
		['test_displays_conf.c', '../settings/displays_conf.c'],
		include_directories: include_directories('../settings'),
		dependencies: [glib],
	),
	suite: 'unit',
)

virtual_keyboard_xml = '../protocols/virtual-keyboard-unstable-v1.xml'
keyboard_tool = executable(
	'keyboard-tool',
	[
		'keyboard_tool.c',
		custom_target(
			'virtual_keyboard_client_h',
			input: virtual_keyboard_xml,
			output: '@BASENAME@-client-protocol.h',
			command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
		),
		custom_target(
			'virtual_keyboard_c',
			input: virtual_keyboard_xml,
			output: '@BASENAME@-protocol.c',
			command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
		),
	],
	dependencies: [wayland_client, xkbcommon],
)

virtual_pointer_xml = '../protocols/wlr-virtual-pointer-unstable-v1.xml'
pointer_tool = executable(
	'pointer-tool',
	[
		'pointer_tool.c',
		custom_target(
			'wlr_virtual_pointer_client_h',
			input: virtual_pointer_xml,
			output: '@BASENAME@-client-protocol.h',
			command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
		),
		custom_target(
			'wlr_virtual_pointer_c',
			input: virtual_pointer_xml,
			output: '@BASENAME@-protocol.c',
			command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
		),
	],
	dependencies: [wayland_client],
)

test(
	'gravity-mode',
	find_program('gravity_mode.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	env: saver_gui_env,
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 300,
)

test(
	'desktop-order',
	find_program('desktop_order.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 120,
)

test(
	'named-desktops',
	find_program('named_desktops.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 300,
)

test(
	'multi-screen',
	find_program('multi_screen.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	env: saver_gui_env,
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 300,
)

test(
	'alttab-screens',
	find_program('alttab_screens.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 300,
)

test(
	'color-scheme',
	find_program('color_scheme.sh'),
	args: [meson.project_build_root()],
	suite: 'unit',
)

test(
	'qt-platform-theme',
	find_program('qt_platform_theme.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 60,
)

test(
	'restart-helpers',
	find_program('restart_helpers.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 90,
)

test(
	'screen-choice',
	find_program('screen_choice.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 300,
)

test(
	'git-terminal-windows',
	find_program('git_terminal_windows.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'gui',
	timeout: 120,
)

test(
	'gamepad-idle',
	find_program('gamepad_idle.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'gui',
	timeout: 90,
)

test(
	'lid-lost-open',
	find_program('lid_lost_open.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [keyboard_tool],
	suite: 'gui',
	timeout: 60,
)

test(
	'git-widget',
	find_program('git_widget.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 300,
)

test(
	'focus-priority-session',
	find_program('focus_priority.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 120,
)

test(
	'restart-keeps-windows',
	find_program('restart_keeps_windows.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 300,
)

test(
	'compositor-options',
	find_program('compositor_options.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 300,
)

test(
	'clipboard-split',
	find_program('clipboard_split.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 300,
)

# works the settings app, so it needs a compositor to drive:
#   meson test -C build --suite gui
test(
	'settings-custom-app',
	find_program('settings_custom_app.sh'),
	args: [meson.project_build_root()],
	depends: [pointer_tool, keyboard_tool],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 300,
)

test(
	'settings-switches-save',
	find_program('settings_switches.sh'),
	args: [meson.project_build_root()],
	depends: [pointer_tool],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 300,
)

test(
	'settings-presets-save',
	find_program('settings_presets.sh'),
	args: [meson.project_build_root()],
	depends: [pointer_tool],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 300,
)

test(
	'settings-numbers-save',
	find_program('settings_numbers.sh'),
	args: [meson.project_build_root()],
	depends: [pointer_tool],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 300,
)

test(
	'settings-menu-themes',
	find_program('settings_menu_themes.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 300,
)

test(
	'settings-snap-layouts',
	find_program('settings_snap_layouts.sh'),
	args: [meson.project_build_root()],
	depends: [pointer_tool],
	env: saver_gui_env,
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 300,
)

test(
	'settings-drag-widget',
	find_program('settings_drag_widget.sh'),
	args: [meson.project_build_root()],
	depends: [pointer_tool],
	env: saver_gui_env,
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 300,
)

if gdk_pixbuf.found()
	count_content = executable(
		'count-content',
		'count_content.c',
		dependencies: [gdk_pixbuf],
	)

	# needs a compositor and grim, so it is not part of the default run:
	#   meson test -C build --suite gui
	# the pages in groups, one test each, so that they are drawn side by side
	page_groups = 5
	foreach group : range(1, page_groups + 1)
		test(
			'settings-pages-draw-@0@'.format(group),
			find_program('render_pages.sh'),
			args: [meson.project_build_root(), meson.project_source_root(),
				group.to_string(), page_groups.to_string()],
			depends: [count_content],
			env: saver_gui_env,
			suite: 'gui',
			priority: 10, # one of the longest: started first, not left for the end
			timeout: 300,
		)
	endforeach

	test(
		'desktop-widgets',
		find_program('desktop_widgets.sh'),
		args: [meson.project_build_root(), meson.project_source_root()],
		depends: [pointer_tool, count_content],
		env: saver_gui_env,
		suite: 'gui',
		priority: 10, # one of the longest: started first, not left for the end
			timeout: 300,
	)

	test(
		'screensaver',
		find_program('screensaver.sh'),
		args: [meson.project_build_root(), meson.project_source_root()],
		depends: [pointer_tool, count_content],
		env: saver_gui_env,
		suite: 'gui',
			timeout: 120,
	)

	test(
		'screensaver-locked',
		find_program('screensaver_locked.sh'),
		args: [meson.project_build_root(), meson.project_source_root()],
		depends: [keyboard_tool, count_content],
		env: saver_gui_env,
		suite: 'gui',
		priority: 10, # one of the longest: started first, not left for the end
			timeout: 120,
	)

	test(
		'display-power',
		find_program('display_power.sh'),
		args: [meson.project_build_root(), meson.project_source_root()],
		depends: [keyboard_tool],
		suite: 'gui',
		timeout: 120,
	)

	test(
		'screen-off-lock',
		find_program('screen_off_lock.sh'),
		args: [meson.project_build_root(), meson.project_source_root()],
		depends: [keyboard_tool, count_content],
		suite: 'gui',
			timeout: 120,
	)

	# the Blizzard, and the other kinds, side by side
	foreach part : ['blizzard', 'others']
		test(
			'doomsday-' + part,
			find_program('doomsday.sh'),
			args: [meson.project_build_root(), meson.project_source_root(), part],
			depends: [pointer_tool, count_content],
			env: saver_gui_env,
			suite: 'gui',
			priority: 10, # one of the longest: started first, not left for the end
			timeout: 240,
		)
	endforeach

	test(
		'desktop-widget-styles',
		find_program('desktop_widget_styles.sh'),
		args: [meson.project_build_root(), meson.project_source_root()],
		depends: [count_content],
		env: saver_gui_env,
		suite: 'gui',
			timeout: 300,
	)
endif

test(
	'network-root',
	find_program('network_root.sh'),
	args: [meson.project_build_root()],
	suite: 'unit',
	timeout: 30,
)

# the Network page and the two parts of the DNS page side by side
foreach part : ['network', 'dns', 'rewire']
	test(
		'settings-network-' + part,
		find_program('settings_network.sh'),
		args: [meson.project_build_root(), part],
		depends: [pointer_tool],
		env: saver_gui_env,
		suite: 'gui',
		timeout: 120,
	)
endforeach

test(
	'panel-idle',
	find_program('panel_idle.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 120,
)

test(
	'settings-theme-look',
	find_program('settings_theme_look.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 180,
)

test(
	'settings-saver-color',
	find_program('settings_saver_color.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 120,
)

test(
	'settings-icon',
	find_program('settings_icon.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 120,
)

test(
	'network-chart',
	find_program('network_chart.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	env: saver_gui_env,
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 240,
)

test(
	'desktop-links',
	find_program('desktop_links.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool, keyboard_tool],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 120,
)

test(
	'desktop-properties',
	find_program('desktop_properties.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool, keyboard_tool],
	env: saver_gui_env,
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 150,
)

test(
	'fullscreen-scheduler',
	find_program('fullscreen_scheduler.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 120,
)

test(
	'desktop-alt-f4',
	find_program('desktop_alt_f4.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool, keyboard_tool],
	env: saver_gui_env,
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 150,
)

test(
	'settings-backup',
	find_program('settings_backup.sh'),
	args: [meson.project_build_root()],
	suite: 'unit',
)

# the scripts of the updates widget, with stand-ins for the package manager:
# nothing of this computer is asked or changed
test(
	'updates-rules',
	find_program('updates_rules.sh'),
	args: [meson.project_source_root() / 'updates' / 'org.tilewin.updates-auto.rules'],
	suite: 'unit',
)

test(
	'updates-tools',
	find_program('updates_tools.sh'),
	args: [tilewin_updates, tilewin_updates_root, tilewin_updates_auto],
	suite: 'unit',
	timeout: 60,
)

# the FUSE file systems that stopped answering cut off before sleeping, with a
# fusectl, mountinfo, umount and systemctl of its own
test(
	'sleep-unstick',
	find_program('sleep_unstick.sh'),
	args: [tilewin_sleep_unstick],
	suite: 'unit',
	timeout: 60,
)

python = find_program('python3', required: false)
if python.found()
	# a kernel tree, a mirror, a root and boot loaders of its own: nothing is
	# built for real and nothing of this computer is touched
	test(
		'kernel-tools',
		find_program('kernel_tools.sh'),
		args: [tilewin_kernel, tilewin_kernel_root, meson.project_source_root()],
		suite: 'unit',
		priority: 10, # one of the longest: started first, not left for the end
		timeout: 120,
	)

	# a sysfs, udev database and kernel log of its own: nothing of this computer is
	# read or changed
	test(
		'devices',
		find_program('devices.sh'),
		args: [tilewin_settings, tilewin_devices_root],
		suite: 'unit',
		timeout: 60,
	)

	# fake DNS servers, block lists and NetworkManager files of its own
	test(
		'dns-apply',
		find_program('dns_apply.sh'),
		args: [tilewin_dns_apply],
		suite: 'unit',
	)

	test(
		'dns-service',
		python,
		args: [files('dns_service.py'), tilewin_dnsd],
		suite: 'unit',
		priority: 10, # one of the longest: started first, not left for the end
		timeout: 300,
	)

	test(
		'settings-coverage',
		python,
		args: [files('settings_coverage.py'), meson.project_source_root()],
		suite: 'unit',
	)
endif

test(
	'app-windows',
	find_program('app_windows.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool, keyboard_tool],
	suite: 'gui',
	timeout: 180,
)

test(
	'x11-titlebar',
	find_program('x11_titlebar.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 60,
)

test(
	'portal-pages',
	executable(
		'test-portal',
		'test_portal.c',
		link_with: lib_portal,
		dependencies: dependency('libcurl'),
	),
	suite: 'unit',
)

test(
	'portal',
	find_program('portal.py'),
	args: [join_paths(meson.project_build_root(), 'portal', 'tilewin-portal')],
	suite: 'unit',
	timeout: 180,
)

test(
	'file-dialogs',
	find_program('file_dialogs.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 60,
)

test(
	'saver-fps',
	find_program('saver_fps.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 60,
)

test(
	'activate-running',
	find_program('activate_running.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [keyboard_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'menu-open-buttons',
	find_program('menu_open_buttons.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 60,
)

test(
	'taskbar-badges',
	find_program('taskbar_badges.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 90,
)

test(
	'taskbar-sound',
	find_program('taskbar_sound.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'window-bar',
	find_program('window_bar.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'jump-list',
	find_program('jump_list.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool, keyboard_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'snap-layouts',
	find_program('snap_layouts.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 120,
)

# the two kinds of animation side by side
test(
	'fullscreen-focus',
	find_program('fullscreen_focus.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 90,
)
test(
	'agents-accounts',
	find_program('agents_accounts.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'gui',
	timeout: 120,
)

test(
	'anim-frames',
	find_program('anim_frames.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'gui',
	timeout: 90,
)

foreach expensive : ['no', 'yes']
	test(
		'snap-animated-' + (expensive == 'yes' ? 'expensive' : 'picture'),
		find_program('snap_animated.sh'),
		args: [meson.project_build_root(), meson.project_source_root(), expensive],
		env: saver_gui_env,
		depends: [pointer_tool],
		suite: 'gui',
		timeout: 120,
	)
endforeach

test(
	'edge-buttons',
	find_program('edge_buttons.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'snip-text',
	find_program('snip_text.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'win3-extras',
	find_program('win3_extras.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'taskview-desktops',
	find_program('taskview_desktops.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool, keyboard_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'xp-start-button',
	find_program('xp_start_button.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 120,
)

test(
	'sticky-notes',
	find_program('sticky_notes.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool, keyboard_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'workspaces-widget',
	find_program('workspaces_widget.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 120,
)

test(
	'panel-config-appears',
	find_program('panel_config_appears.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 120,
)

test(
	'startmenu-styles',
	find_program('startmenu_styles.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 180,
)

test(
	'start-search',
	find_program('start_search.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [keyboard_tool],
	suite: 'gui',
	timeout: 180,
)

test(
	'shortcuts-list',
	find_program('shortcuts_list.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [keyboard_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'flyout-keyboard',
	find_program('flyout_keyboard.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [keyboard_tool],
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 120,
)

test(
	'settings-theme-cards',
	find_program('settings_theme_cards.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 120,
)

test(
	'welcome',
	find_program('welcome.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool, keyboard_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'settings-problem',
	find_program('settings_problem.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'fractional-scale',
	find_program('fractional_scale.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'dark-schedule',
	find_program('dark_schedule.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 90,
)

test(
	'settings-update',
	find_program('settings_update.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

# The daemon with the stand-in for PAM: built here only, and never installed.
dm_fake = executable(
	'tilewin-display-manager-test',
	['../dm/main.c', '../dm/config.c', '../dm/sessions.c', 'dm_fake_backend.c'],
	include_directories: include_directories('../dm'),
)

test(
	'display-manager',
	find_program('display_manager.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [dm_fake, keyboard_tool, pointer_tool],
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 180,
)

test(
	'settings-login',
	find_program('settings_login.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	# not beside the others (fails or hangs when many run at once): alone, at the end
	is_parallel: false,
	priority: -100,
	timeout: 120,
)

test(
	'dm-looks',
	find_program('dm_looks.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'unit',
	timeout: 60,
)

test(
	'emoji-picker',
	find_program('emoji_picker.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool, keyboard_tool],
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 120,
)

test(
	'taskview-chrome',
	find_program('taskview_chrome.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'alttab-flip',
	find_program('alttab_flip.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [keyboard_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'frame-resize',
	find_program('frame_resize.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'gui',
	timeout: 120,
)

test(
	'thumbnail-colors',
	find_program('thumbnail_colors.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'media-buttons',
	find_program('media_buttons.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'battery-chart',
	find_program('battery_chart.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 120,
)

test(
	'battery-saver',
	find_program('battery_saver.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 90,
)

test(
	'keep-awake',
	find_program('keep_awake.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	env: saver_gui_env,
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 120,
)

test(
	'snap-resize',
	find_program('snap_resize.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'new-window-size',
	find_program('new_window_size.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	suite: 'gui',
	timeout: 60,
)

test(
	'multi-screen-panel',
	find_program('multi_screen_panel.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	env: saver_gui_env,
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

if gdk_pixbuf.found()
	test(
		'pointer-trail',
		find_program('pointer_trail.sh'),
		args: [meson.project_build_root(), meson.project_source_root()],
		env: saver_gui_env,
		depends: [pointer_tool, count_content],
		suite: 'gui',
			timeout: 60,
	)

	# the themes in two halves, side by side
	foreach part : ['1', '2']
		test(
			'polkit-themes-' + part,
			find_program('polkit_themes.sh'),
			args: [meson.project_build_root(), meson.project_source_root(), part + '/2'],
			depends: [keyboard_tool, count_content],
			env: saver_gui_env,
			suite: 'gui',
			priority: 10, # one of the longest: started first, not left for the end
			timeout: 300,
		)
	endforeach

	test(
		'polkit-agent',
		find_program('polkit_agent.sh'),
		args: [meson.project_build_root(), meson.project_source_root()],
		depends: [keyboard_tool, count_content],
		env: saver_gui_env,
		suite: 'gui',
			timeout: 120,
	)

	test(
		'settings-bluetooth',
		find_program('settings_bluetooth.sh'),
		args: [meson.project_build_root(), meson.project_source_root()],
		depends: [count_content, pointer_tool],
		env: saver_gui_env,
		suite: 'gui',
		# not beside the others (fails or hangs when many run at once): alone, at the end
		is_parallel: false,
		priority: -100,
			timeout: 60,
	)

	test(
		'bluetooth-widget',
		find_program('bluetooth_widget.sh'),
		args: [meson.project_build_root(), meson.project_source_root()],
		depends: [count_content, pointer_tool],
		env: saver_gui_env,
		suite: 'gui',
			timeout: 60,
	)

	test(
		'notification-area',
		find_program('notification_area.sh'),
		args: [meson.project_build_root(), meson.project_source_root()],
		depends: [count_content],
		env: saver_gui_env,
		suite: 'gui',
			timeout: 60,
	)
endif

test(
	'startmenu-closes',
	find_program('startmenu_closes.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [keyboard_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'settings-widget-open',
	find_program('settings_widget_open.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'gui',
	timeout: 120,
)

test(
	'settings-widget-size',
	find_program('settings_widget_size.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'taskview-desk-close',
	find_program('taskview_desk_close.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 60,
)

test(
	'settings-status-icons',
	find_program('settings_status_icons.sh'),
	args: [meson.project_build_root()],
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'status-widget',
	find_program('status_widget.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [keyboard_tool, pointer_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'quicksettings-looks',
	find_program('quicksettings_looks.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [keyboard_tool, pointer_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'startmenu-fullscreen',
	find_program('startmenu_fullscreen.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [keyboard_tool],
	suite: 'gui',
	timeout: 60,
)

test(
	'showdesktop-fullscreen',
	find_program('showdesktop_fullscreen.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [keyboard_tool],
	suite: 'gui',
	timeout: 60,
)

test(
	'settings-gpu',
	find_program('settings_gpu.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'gui',
	timeout: 90,
)

test(
	'settings-add-widget',
	find_program('settings_add_widget.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool, keyboard_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'settings-claude',
	find_program('settings_claude.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'kernel-widget',
	find_program('kernel_widget.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 180,
)

test(
	'ports-widget',
	find_program('ports_widget.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

# apps started in the background when the computer is idle
test(
	'idle-start',
	find_program('idle_start.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'gui',
	timeout: 120,
)

# a theme's own layout keeps the widgets of the user's
test(
	'theme-layout-widgets',
	find_program('theme_layout_widgets.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'gui',
	timeout: 120,
)

test(
	'updates-check',
	find_program('updates_check.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'gui',
	timeout: 60,
)

test(
	'updates-widget',
	find_program('updates_widget.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 120,
)

test(
	'port-guard',
	find_program('port_guard.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'gui',
	timeout: 120,
)

test(
	'polkit-screen-back',
	find_program('polkit_screen_back.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [keyboard_tool, count_content],
	suite: 'gui',
	timeout: 60,
)

test(
	'live-wallpaper',
	find_program('live_wallpaper.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'quick-web',
	find_program('quick_web.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [keyboard_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'workspaces-drag',
	find_program('workspaces_drag.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'code-widget',
	find_program('code_widget.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool, keyboard_tool],
	suite: 'gui',
	timeout: 240,
)

test(
	'app-popup',
	find_program('app_popup.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool, keyboard_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'wifi-radar',
	find_program('wifi_radar.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool, keyboard_tool],
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 90,
)

test(
	'command-center',
	find_program('command_center.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [keyboard_tool],
	suite: 'gui',
	timeout: 90,
)

test(
	'agent-children',
	find_program('agent_children.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'gui',
	timeout: 120,
)

test(
	'agents-usage',
	find_program('agents_usage.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 120,
)

test(
	'agents-charts',
	find_program('agents_charts.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'agent-resume-gui',
	find_program('agent_resume.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 90,
)

test(
	'claude-usage',
	find_program('claude_usage.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'codex-usage-widget',
	find_program('codex_usage.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'run-complete',
	find_program('run_complete.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [keyboard_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'fingerprint',
	find_program('fingerprint.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'settings-cpu',
	find_program('settings_cpu.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [pointer_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'gtk3-dialogs',
	find_program('gtk3_dialogs.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [keyboard_tool, pointer_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'volume-boost',
	find_program('volume_boost.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [keyboard_tool, pointer_tool],
	suite: 'gui',
	timeout: 120,
)

test(
	'brightness-boost-gui',
	find_program('brightness_boost.sh'),
	args: [meson.project_build_root(), meson.project_source_root()],
	depends: [keyboard_tool, pointer_tool],
	suite: 'gui',
	priority: 10, # one of the longest: started first, not left for the end
	timeout: 120,
)
