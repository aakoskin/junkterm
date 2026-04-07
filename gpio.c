/*
 * This file is part of JunkTerm; GPIO helpers. See the main junkterm.c file
 * for additional information.
 */
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>

#include "gpio.h"

int gpio_lines_get (const char *dev, struct gpio_v2_line_request *req)
{
	int fd;

	fd = open(dev, 0);
	if (fd == -1)
		return -errno;
	if (ioctl(fd, GPIO_V2_GET_LINE_IOCTL, req) == -1) {
		close(fd);
		return -errno;
	}
	close(fd);
	return req->fd;
}

int gpio_value_get (int fd, int pin)
{
	struct gpio_v2_line_values val = {
		.mask = 1 << pin,
	};

	if (ioctl(fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &val) == -1)
		return -errno;
	return val.bits & (1 << pin);
}

int gpio_value_set (int fd, int pin, int value)
{
	struct gpio_v2_line_values val = {
		.bits = !!value << pin,
		.mask = 1 << pin,
	};

	if (ioctl(fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &val) == -1)
		return -errno;
	return val.bits & (1 << pin);
}
