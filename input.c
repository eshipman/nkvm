/* input.c - kernel input devices: capture via evdev, injection via uinput.
 * Working below the display server is what makes nkvm indifferent to
 * X11, Wayland or a text console.
 */
#include <fcntl.h>
#include <glob.h>
#include <limits.h>
#include <poll.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/uinput.h>
#include "nkvm.h"

#define BIT(a, n) ((a)[(n) / 8] >> ((n) % 8) & 1)

static int uinput_put(sink_t *s, const ev_t *e)
{
	struct input_event in = { .type = e->type, .code = e->code, .value = e->value };
	return write(s->fd, &in, sizeof in) != sizeof in;
}

/* Create a virtual keyboard + mouse. */
sink_t uinput_sink(void)
{
	struct uinput_setup us = { { BUS_VIRTUAL, 0x6e6b, 0x766d, 1 }, "nkvm virtual input", 0 };
	int fd = open("/dev/uinput", O_WRONLY);

	if (fd < 0)
		die("/dev/uinput");
	ioctl(fd, UI_SET_EVBIT, EV_KEY);
	ioctl(fd, UI_SET_EVBIT, EV_REL);
	for (int c = 1; c <= BTN_TASK; c++)  /* keyboard keys and mouse buttons */
		if (c < BTN_MISC || c >= BTN_MOUSE)
			ioctl(fd, UI_SET_KEYBIT, c);
	ioctl(fd, UI_SET_RELBIT, REL_X);
	ioctl(fd, UI_SET_RELBIT, REL_Y);
	ioctl(fd, UI_SET_RELBIT, REL_WHEEL);
	ioctl(fd, UI_SET_RELBIT, REL_HWHEEL);
	if (ioctl(fd, UI_DEV_SETUP, &us) < 0 || ioctl(fd, UI_DEV_CREATE) < 0)
		die("uinput setup");
	sleep(1);  /* give the display server time to pick up the device */
	return (sink_t){ uinput_put, 0, fd };
}

/* Open the given devices, or every keyboard/pointer if none given. */
int open_devices(char **paths, int n, int *fds, int verbose)
{
	glob_t g = { 0 };
	int cnt = 0, any = !n;

	if (any && !glob("/dev/input/event*", 0, 0, &g))
		paths = g.gl_pathv, n = g.gl_pathc;
	for (int i = 0; i < n && cnt < MAXDEV; i++) {
		uint8_t keys[KEY_CNT / 8] = { 0 };
		char name[64] = "?";
		int fd = open(paths[i], O_RDONLY);
		ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys);
		ioctl(fd, EVIOCGNAME(sizeof name), name);
		if (fd >= 0 && (!any || BIT(keys, KEY_A) || BIT(keys, BTN_LEFT))) {
			fds[cnt++] = fd;
			if (verbose)
				printf("%s\t%s\n", paths[i], name);
		} else if (fd >= 0)
			close(fd);
	}
	globfree(&g);
	return cnt;
}

/* Map a raw event to the one we forward; 0 means drop it. Touchpad
 * absolute motion becomes relative; last[] holds the previous position. */
static int translate(int *last, const struct input_event *in, ev_t *out)
{
	*out = (ev_t){ 0, in->type, in->code, in->value };
	if (in->type == EV_KEY && in->code == BTN_TOUCH)
		last[0] = last[1] = INT_MIN;
	if (in->type == EV_ABS && in->code <= ABS_Y) {
		int was = last[in->code];
		last[in->code] = in->value;
		*out = (ev_t){ 0, EV_REL, in->code, in->value - was };
		return was != INT_MIN && out->value;
	}
	return in->type == EV_REL || (in->type == EV_KEY && in->value != 2) ||
	       (in->type == EV_SYN && in->code == SYN_REPORT);
}

/* Read local devices forever. Releasing the hotkey toggles forwarding
 * (and the exclusive grab); the hotkey itself is never forwarded. */
int capture_run(char **paths, int n, int hotkey, int grab, sink_t *out)
{
	int fds[MAXDEV], last[MAXDEV][2], cnt = open_devices(paths, n, fds, 0), alive = cnt, on = 0;
	struct pollfd pf[MAXDEV];
	keys_t k = { 0 };
	uint64_t prev = 0;

	if (!cnt)
		return fputs("nkvm: no usable input devices (permissions?)\n", stderr), -1;
	for (int i = 0; i < cnt; i++)
		pf[i] = (struct pollfd){ fds[i], POLLIN, 0 }, last[i][0] = last[i][1] = INT_MIN;
	fprintf(stderr, "nkvm: %d devices, press key %d to toggle\n", cnt, hotkey);

	while (poll(pf, cnt, -1) > 0) {
		for (int i = 0; i < cnt; i++) {
			struct input_event in;
			ev_t e;
			if (!pf[i].revents)
				continue;
			if (read(pf[i].fd, &in, sizeof in) != sizeof in) {
				pf[i].fd = -1;  /* unplugged: poll ignores it now */
				if (--alive)
					continue;
				return fputs("nkvm: all input devices gone\n", stderr), -1;
			}
			if (in.type == EV_KEY && in.code == hotkey) {
				if (in.value)
					continue;
				on = !on, prev = 0;
				for (int j = 0; grab && j < cnt; j++)
					ioctl(pf[j].fd, EVIOCGRAB, on);
				if (!on && release_all(&k, out))
					return -1;
				fprintf(stderr, "nkvm: forwarding %s\n", on ? "ON" : "off");
			} else if (on && translate(last[i], &in, &e)) {
				uint64_t t = in.input_event_sec * 1000ULL + in.input_event_usec / 1000;
				e.ms = prev ? t - prev : 0, prev = t;
				if (emit(&k, out, &e))
					return -1;
			}
		}
	}
	return -1;
}
