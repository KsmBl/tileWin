updates_conf = configuration_data()
updates_conf.set('libexecdir', join_paths(prefix, get_option('libexecdir')))
updates_conf.set('bindir', join_paths(prefix, get_option('bindir')))

tilewin_updates = configure_file(
	input: 'tilewin-updates.in',
	output: 'tilewin-updates',
	configuration: updates_conf,
	install_dir: get_option('bindir'),
	install_mode: 'rwxr-xr-x',
)

tilewin_updates_root = configure_file(
	input: 'tilewin-updates-root.in',
	output: 'tilewin-updates-root',
	configuration: updates_conf,
	install_dir: get_option('libexecdir'),
	install_mode: 'rwxr-xr-x',
)

tilewin_updates_auto = configure_file(
	input: 'tilewin-updates-auto.in',
	output: 'tilewin-updates-auto',
	configuration: updates_conf,
	install_dir: get_option('libexecdir'),
	install_mode: 'rwxr-xr-x',
)
install_data(
	'org.tilewin.updates-auto.rules',
	install_dir: '/usr/share/polkit-1/rules.d',
)

# polkit reads its actions only from here; installing always asks for the
# password (kept for a few minutes, so that Install and Clean up ask once)
configure_file(
	input: 'org.tilewin.updates.policy.in',
	output: 'org.tilewin.updates.policy',
	configuration: updates_conf,
	install_dir: '/usr/share/polkit-1/actions',
)
