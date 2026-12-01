/* Test shim: LD_PRELOAD this to make open("/dev/uinput") write raw
 * input_events to $UINPUT_OUT; uinput ioctls succeed and sleep() is skipped. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

static int ufd = -1;

int open(const char *p, int fl, ...)
{
	int (*real)(const char *, int, ...) = dlsym(RTLD_NEXT, "open");
	va_list ap;
	int mode;

	if (!strcmp(p, "/dev/uinput"))
		return ufd = real(getenv("UINPUT_OUT"), O_WRONLY | O_CREAT | O_TRUNC, 0644);
	va_start(ap, fl);
	mode = va_arg(ap, int);
	va_end(ap);
	return real(p, fl, mode);
}

int ioctl(int fd, unsigned long req, ...)
{
	int (*real)(int, unsigned long, ...) = dlsym(RTLD_NEXT, "ioctl");
	va_list ap;
	void *arg;

	va_start(ap, req);
	arg = va_arg(ap, void *);
	va_end(ap);
	return fd == ufd ? 0 : real(fd, req, arg);
}

unsigned sleep(unsigned s)
{
	(void)s;
	return 0;
}
