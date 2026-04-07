/*
 * This file is part of JunkTerm; HAT definitions. See the main junkterm.c file
 * for additional information.
 */
#ifndef HAT_H
#define HAT_H

struct panel_hat {
	int (*busy)(struct panel_hat *);
	void (*cmd)(struct panel_hat *, unsigned char);
	void (*data_send)(struct panel_hat *, unsigned char);
	void (*dc)(struct panel_hat *, int);
	void (*power)(struct panel_hat *, int);
	void (*reset)(struct panel_hat *);
	void (*shutdown)(struct panel_hat *);
};

int rpi_hat_setup (struct panel_hat *hat);

#endif /* HAT_H */
