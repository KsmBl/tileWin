#!/usr/bin/env python3
# A game controller made through /dev/uinput, for the tests: it has a south
# button and two sticks (0..255, at rest at 128), so udev marks it as a
# joystick, and it plays the steps it is given, then goes away:
#   press          the south button down and up
#   stick <x>      the left stick to x (its y stays)
#   wait <ms>
# usage: gamepad_tool.py <name> <steps...>
# Exit status 77 when /dev/uinput cannot be opened.
import fcntl, os, struct, sys, time

EV_SYN, EV_KEY, EV_ABS = 0, 1, 3
BTN_SOUTH, ABS_X, ABS_Y, ABS_RX, ABS_RY = 0x130, 0, 1, 3, 4
UI_DEV_CREATE, UI_DEV_DESTROY = 0x5501, 0x5502
UI_SET_EVBIT, UI_SET_KEYBIT, UI_SET_ABSBIT = 0x40045564, 0x40045565, 0x40045567
UI_DEV_SETUP, UI_ABS_SETUP = 0x405C5503, 0x401C5504

name = sys.argv[1]
steps = sys.argv[2:]
try:
	fd = os.open("/dev/uinput", os.O_WRONLY | os.O_NONBLOCK)
except OSError as e:
	print("no /dev/uinput:", e)
	sys.exit(77)

fcntl.ioctl(fd, UI_SET_EVBIT, EV_KEY)
fcntl.ioctl(fd, UI_SET_EVBIT, EV_ABS)
fcntl.ioctl(fd, UI_SET_KEYBIT, BTN_SOUTH)
for code in (ABS_X, ABS_Y, ABS_RX, ABS_RY):
	fcntl.ioctl(fd, UI_SET_ABSBIT, code)
	# code, then value, minimum, maximum, fuzz, flat, resolution
	fcntl.ioctl(fd, UI_ABS_SETUP, struct.pack("<Hxxiiiiii", code, 128, 0, 255, 0, 0, 0))
# bus USB, vendor, product, version; the name; no force feedback
fcntl.ioctl(fd, UI_DEV_SETUP,
	struct.pack("<HHHH80sI", 0x03, 0x1209, 0x7357, 1, name.encode()[:79], 0))
fcntl.ioctl(fd, UI_DEV_CREATE)

def emit(type_, code, value):
	os.write(fd, struct.pack("<qqHHi", 0, 0, type_, code, value))

def sync():
	emit(EV_SYN, 0, 0)

try:
	i = 0
	while i < len(steps):
		step = steps[i]
		if step == "press":
			emit(EV_KEY, BTN_SOUTH, 1)
			sync()
			time.sleep(0.05)
			emit(EV_KEY, BTN_SOUTH, 0)
			sync()
		elif step == "stick":
			i += 1
			emit(EV_ABS, ABS_X, int(steps[i]))
			sync()
		elif step == "wait":
			i += 1
			time.sleep(int(steps[i]) / 1000)
		else:
			print("unknown step", step)
			sys.exit(2)
		i += 1
finally:
	fcntl.ioctl(fd, UI_DEV_DESTROY)
	os.close(fd)
