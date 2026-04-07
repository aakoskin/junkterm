/*
 * This file is part of JunkTerm; font definitions. See the main junkterm.c
 * file for additional information.
 */
#ifndef FONT_H
#define FONT_H

struct font {
	const unsigned char *data;
	const unsigned char width;
	const unsigned char height;
};

extern const struct font font_vga;

#endif /* FONT_H */
