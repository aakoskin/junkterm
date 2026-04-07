/*
 * This file is part of JunkTerm; utility function definitions. See the main
 * junkterm.c file for additional information.
 */
#ifndef UTIL_H
#define UTIL_H

extern int debug;

void infof(const char *fmt, ...);
void debugf(const char *fmt, ...);
unsigned long long time_ms(void);

#endif /* UTIL_H */
