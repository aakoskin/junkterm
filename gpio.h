/*
 * This file is part of JunkTerm; GPIO definitions. See the main junkterm.c
 * file for additional information.
 */
#ifndef GPIO_H
#define GPIO_H

#include <linux/gpio.h>

int gpio_lines_get (const char *dev, struct gpio_v2_line_request *req);
int gpio_value_get (int fd, int pin);
int gpio_value_set (int fd, int pin, int value);

#endif /* GPIO_H */
