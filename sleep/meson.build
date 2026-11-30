# before sleeping or hibernating, the file systems in user space (gvfs, sshfs,
# ...) that stopped answering are cut off: a program waiting for one cannot be
# stopped, and the kernel would give up sleeping
sleep_conf = configuration_data()
sleep_conf.set('libexecdir', join_paths(prefix, get_option('libexecdir')))

tilewin_sleep_unstick = configure_file(
	input: 'tilewin-sleep-unstick.in',
	output: 'tilewin-sleep-unstick',
	configuration: sleep_conf,
	install_dir: get_option('libexecdir'),
	install_mode: 'rwxr-xr-x',
)

sleep_unit_dir = join_paths(prefix, 'lib', 'systemd', 'system')
configure_file(
	input: 'tilewin-sleep-unstick.service.in',
	output: 'tilewin-sleep-unstick.service',
	configuration: sleep_conf,
	install_dir: sleep_unit_dir,
)
# wanted by sleep.target as installed, nothing to switch on
install_symlink(
	'tilewin-sleep-unstick.service',
	pointing_to: '../tilewin-sleep-unstick.service',
	install_dir: join_paths(sleep_unit_dir, 'sleep.target.wants'),
)
