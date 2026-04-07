/*
 * This file is part of JunkTerm; panel definitions. See the main junkterm.c
 * file for additional information.
 */
#ifndef PANEL_H
#define PANEL_H

#include "hat.h"

struct paper_panel {
	void (*refresh_full)(struct paper_panel *);
	void (*refresh_part)(struct paper_panel *, int, int, int, int);
	void (*shutdown)(struct paper_panel *);
	int xres;
	int yres;
	unsigned char *image_new;
	unsigned char *image_old;
	size_t sz;
	unsigned int msecs_refresh;
	unsigned long long msecs_full;
	unsigned long long msecs_part;
	struct panel_hat hat;
};

int panel_setup (struct paper_panel *paper,
		 int (*hat_setup)(struct panel_hat *));

#endif /* PANEL_H */
