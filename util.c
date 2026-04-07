/*
 * This file is part of JunkTerm; utility functions. See the main junkterm.c
 * file for additional information.
 */
#include <time.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#include "util.h"

int debug;

static enum {
	MSGN,
	MSGI,
	MSGD,
} prevmsg;

static void vmsgf(const char *fmt, va_list va)
{
	vfprintf(stdout, fmt, va);
	fflush(stdout);
	if (fmt[strlen(fmt) - 1] == '\n')
		prevmsg = MSGN;
}

void debugf(const char *fmt, ...)
{
	va_list args;

	if (!debug)
		return;
	if (prevmsg != MSGN)
		printf(" ");
	prevmsg = MSGD;
	va_start(args, fmt);
	vmsgf(fmt, args);
	va_end(args);
}

void infof (const char *fmt, ...)
{
	va_list args;

	if (fmt == NULL) {
		if (prevmsg == MSGN)
			return;
		printf("\n");
		return;
	} else if (prevmsg == MSGD) {
		printf("\n");
	} else if (prevmsg == MSGI) {
		printf(" ");
	}
	prevmsg = MSGI;
	va_start(args, fmt);
	vmsgf(fmt, args);
	va_end(args);
}

unsigned long long time_ms (void)
{
	struct timespec ts;

	clock_gettime(CLOCK_BOOTTIME, &ts);
	return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
