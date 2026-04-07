/*
 * JunkTerm - VT102 terminal for cheap e-paper
 *
 * Copyright (C) 2026 Aaro Koskinen <aaro.koskinen@iki.fi>
 *
 * This work is licensed under the 0BSD license. See included LICENSE.
 *
 * The main program implements all hardware independent stuff like the terminal
 * emulation and framebuffer handling and update requests.
 *
 * References:
 *      - [VT102] VT102 Video Terminal User Guide, Digital, 3rd Edition, 2nd
 *	  Printing, June 1982, Digital Equipment Corporation, Maynard,
 *	  Massachusetts.
 */
#include <pty.h>
#include <poll.h>
#include <ctype.h>
#include <stdio.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <termios.h>
#include <sys/wait.h>
#include <sys/param.h>

#include "panel.h"
#include "util.h"
#include "font.h"

static const char *banner = "JunkTerm v0.01. "
	"This is free software with ABSOLUTELY NO WARRANTY.\r\n";

#define VT_LINES 24
#define VT_NORMAL 80
#define VT_WIDE 132

static struct junkterm {
	struct paper_panel paper;
	struct canvas {
		struct font const *font;
		char *image;
		int xres;
		int yres;
		int line_sp;
	} canvas;
	unsigned char esc;
	char esc_seq;
	char esc_intmed[64];
	char response[64];
	int col;
	int row;
	int max_col;
	int max_row;
	int cur_col;
	int cur_row;
	int origin;
	int margin_top;
	int margin_bottom;
	enum {
		ATTR_BOLD = 0x1,
		ATTR_UNDR = 0x2,
		ATTR_REVR = 0x4,
		ATTR_CURS = 0x8,
		ATTR_NEWL = 0x10,
		ATTR_ORIG = 0x20,
	} attributes;
	pid_t pid;
	char tabs[VT_WIDE];
} term;

static sig_atomic_t raw_set, exiting;
static struct termios raw_copy;

enum {
	ESC = 27,
	SP = 32
};

#define REFRESH_FAST_MSECS (1*1000)
#define REFRESH_SEMI_MSECS (5*1000)
#define REFRESH_SLOW_MSECS (30*1000)
#define REFRESH_FULL_MSECS (60*60*1000)

static int refresh_image_partial (struct paper_panel *paper)
{
	int endx, endy, ln, startx, starty, diff;

	ln = paper->xres / 8;
	for (starty = 0; starty < paper->yres; starty++) {
		if (memcmp(&paper->image_new[starty * ln],
			   &paper->image_old[starty * ln], ln))
			break;
	}
	if (starty == paper->yres)
		return 0;
	for (endy = paper->yres - 1; endy >= 0; endy--) {
		if (memcmp(&paper->image_new[endy * ln],
			   &paper->image_old[endy * ln], ln))
			break;
	}
	for (diff = 0, startx = 0; startx < paper->xres && !diff;
	     startx += 8) {
		int i;

		for (i = starty; i <= endy && !diff; i++) {
			diff = paper->image_new[i * ln + startx / 8] !=
			       paper->image_old[i * ln + startx / 8];
		}
	}
	startx -= 8;
	for (diff = 0, endx = paper->xres - 8;
	     endx > startx && !diff;
	     endx -= 8) {
		int i;

		for (i = starty; i <= endy && !diff; i++) {
			diff = paper->image_new[i * ln + endx / 8] !=
			       paper->image_old[i * ln + endx / 8];
		}
	}
	endx += 8 * 2;
	memcpy(paper->image_old, paper->image_new, paper->sz);
	paper->refresh_part(paper, startx, starty, endx - 1, endy);
	paper->msecs_part = time_ms();

	return 1;
}

static int pixel_get (struct canvas *canvas, int x, int y)
{
	int pos;

	pos = y * (canvas->xres / 8) + x / 8;
	return canvas->image[pos] & (0x80 >> (x % 8));
}

static void image_set (struct paper_panel *paper, int x, int y, int value)
{
	int pos;

	pos = y * (paper->xres / 8) + x / 8;
	if (value)
		paper->image_new[pos] |= (0x80 >> (x % 8));
	else
		paper->image_new[pos] &= ~(0x80 >> (x % 8));
}

static void image_scale (struct junkterm *term)
{
	int x, y;

	for (x = 0; x < term->paper.xres; x++) {
		int sx = (float)x / term->paper.xres * term->canvas.xres;

		for (y = 0; y < term->paper.yres; y++) {
			int sy = (float)y / term->paper.yres *
				 term->canvas.yres;
			int p = pixel_get(&term->canvas,
					  MIN(sx, term->canvas.xres - 1),
					  MIN(sy, term->canvas.yres - 1));

			image_set(&term->paper, x, y, p);
		}
	}
}

static void refresh_image (struct junkterm *term)
{
	unsigned long long now = time_ms();

	image_scale(term);
	/* The first update is always full, then there'a forced periodic full
	 * update regardless of the image content. */
	if (!term->paper.msecs_full ||
	    (now - term->paper.msecs_full >= REFRESH_FULL_MSECS)) {
		memcpy(term->paper.image_old, term->paper.image_new,
		       term->paper.sz);
		term->paper.refresh_full(&term->paper);
		term->paper.msecs_full = time_ms();
		term->paper.msecs_part = term->paper.msecs_full;
		return;
	}
	/* Allow trying partial updates only at specified intervals. */
	if (now - term->paper.msecs_part < term->paper.msecs_refresh)
		return;
	if (!refresh_image_partial(&term->paper))
		return;
	/* Throttle the next update. */
	if (term->paper.msecs_refresh < REFRESH_SEMI_MSECS)
		term->paper.msecs_refresh = REFRESH_SEMI_MSECS;
	else if (term->paper.msecs_refresh < REFRESH_SLOW_MSECS)
		term->paper.msecs_refresh = REFRESH_SLOW_MSECS;
}

static int paper_setup (struct paper_panel *paper)
{
	if (panel_setup(paper, rpi_hat_setup))
		return -1;

	paper->msecs_refresh = REFRESH_FAST_MSECS;
	memset(paper->image_new, 0xff, paper->sz);

	return 0;
}

static void pixel_set (struct canvas *canvas, int x, int y, int value)
{
	int pos;

	pos = y * (canvas->xres / 8) + x / 8;
	if (value)
		canvas->image[pos] |= (0x80 >> (x % 8));
	else
		canvas->image[pos] &= ~(0x80 >> (x % 8));
}

static void pixel_rev (struct canvas *canvas, int x, int y)
{
	pixel_set(canvas, x, y, !pixel_get(canvas, x, y));
}

static void pixel_set_area (struct canvas *canvas, int startx, int starty,
			    int endx, int endy, int value)
{
	int x, y;

	for (y = starty; y <= endy; y++)
		for (x = startx; x <= endx; x++)
			pixel_set(canvas, x, y, value);
}

static void pixel_char (struct canvas *canvas, int x, int y, unsigned char ch)
{
	int i, j;

	for (i = 0; i < canvas->font->height; i++) {
		for (j = canvas->font->width - 1; j >= 0; j--) {
			int val;

			val = canvas->font->data[ch *
						 canvas->font->height + i] &
				(1 << j);
			if (val)
				pixel_set(canvas,
					  x + canvas->font->width - j - 1,
					  y + i, 0);
		}
	}
}

static void pixel_char_rev (struct canvas *canvas, int x, int y)
{
	int i, j;

	for (i = 0; i < canvas->font->height; i++)
		for (j = canvas->font->width - 1; j >= 0; j--)
			pixel_rev(canvas, x + canvas->font->width - j - 1,
				  y + i);
}

static void pixel_char_del (struct canvas *canvas, int x, int y)
{
	int i, j;

	for (i = 0; i < canvas->font->height; i++)
		for (j = canvas->font->width - 1; j >= 0; j--)
			pixel_set(canvas, x + canvas->font->width - j - 1,
				  y + i, 1);
}

static int col2x (struct junkterm *term, int col)
{
	return col * term->canvas.font->width;
}

static int row2y (struct junkterm *term, int row)
{
	return row * (term->canvas.font->height + term->canvas.line_sp);
}

static void term_erase_line (struct junkterm *term, int row, int col, int end)
{
	end = MIN(term->max_col, end);
	if (col > end)
		return;
	pixel_set_area(&term->canvas, col2x(term, col), row2y(term, row),
		       col2x(term, end + 1) - 1, row2y(term, row + 1) - 1, 1);
}

static void term_scroll_up (struct junkterm *term, int rows)
{
	int h, i, ln;

	h = term->canvas.font->height + term->canvas.line_sp;
	ln = term->canvas.xres / 8;
	memmove(&term->canvas.image[term->margin_top * h * ln],
		&term->canvas.image[(term->margin_top + rows) * h * ln],
		(term->margin_bottom - term->margin_top - rows + 1) * h * ln);
	for (i = term->margin_bottom - rows + 1; i <= term->margin_bottom; i++)
		term_erase_line(term, i, 0, term->max_col);
}

static void term_scroll_down (struct junkterm *term, int rows)
{
	int h, i, ln;

	h = term->canvas.font->height + term->canvas.line_sp;
	ln = term->canvas.xres / 8;
	memmove(&term->canvas.image[(term->margin_top + rows) * h * ln],
		&term->canvas.image[term->margin_top * h * ln],
		(term->margin_bottom - term->margin_top - rows + 1) * h * ln);
	for (i = term->margin_top; i < term->margin_top + rows; i++)
		term_erase_line(term, i, 0, term->max_col);
}

static void vt_index (struct junkterm *term)
{
	if (term->row < term->margin_top || term->row > term->margin_bottom)
		return;
	if (term->row == term->margin_bottom)
		term_scroll_up(term, 1);
	else
		term->row++;
}

static void vt_next_line (struct junkterm *term)
{
	if (term->row < term->margin_top || term->row > term->margin_bottom)
		return;
	vt_index(term);
	term->col = 0;
}

static void vt_reverse_index (struct junkterm *term)
{
	if (term->row < term->margin_top || term->row > term->margin_bottom)
		return;
	if (term->row == term->margin_top)
		term_scroll_down(term, 1);
	else
		term->row--;
}

static int vt_cursor_count (struct junkterm *term)
{
	int c = atoi(term->esc_intmed);

	return c + (c == 0);
}

static void vt_cursor_up (struct junkterm *term)
{
	if (term->row <= term->margin_top)
		return;
	term->row = MAX(term->margin_top, term->row - vt_cursor_count(term));
}

static void vt_cursor_down (struct junkterm *term)
{
	if (term->row >= term->margin_bottom)
		return;
	term->row = MIN(term->margin_bottom, term->row + vt_cursor_count(term));
}

static void vt_cursor_forward (struct junkterm *term)
{
	term->col = MAX(MIN(term->max_col, term->col + vt_cursor_count(term)),
			term->col);
}

static void vt_cursor_backward (struct junkterm *term)
{
	term->col = MAX(0, term->col - vt_cursor_count(term));
}

static void vt_cursor_home (struct junkterm *term)
{
	term->col = 0;
	term->row = term->origin;
}

static void vt_cursor_position (struct junkterm *term)
{
	char *c = strchr(term->esc_intmed, ';');
	int n;

	if (!c) {
		n = 1;
	} else {
		*c++ = 0;
		n = atoi(c);
		n += (n == 0);
	}
	term->col = MIN(n - 1, term->max_col);
	term->row = MAX(term->origin + vt_cursor_count(term) - 1,
			term->margin_top);
	if (term->attributes & ATTR_ORIG)
		term->row = MIN(term->row, term->margin_bottom);
	else
		term->row = MIN(term->row, term->max_row);
}

static void vt_erase_all (struct junkterm *term)
{
	int i;

	for (i = 0; i <= term->max_row; i++)
		term_erase_line(term, i, 0, term->max_col);
}

static void vt_erase_display (struct junkterm *term)
{
	int i;

	switch (atoi(term->esc_intmed)) {
	case 0:
		term_erase_line(term, term->row, term->col, term->max_col);
		for (i = term->row + 1; i <= term->max_row; i++)
			term_erase_line(term, i, 0, term->max_col);
		break;
	case 1:
		term_erase_line(term, term->row, 0, term->col);
		for (i = 0; i < term->row; i++)
			term_erase_line(term, i, 0, term->max_col);
		break;
	default:
		vt_erase_all(term);
	}
}

static void vt_erase_line (struct junkterm *term)
{
	switch (atoi(term->esc_intmed)) {
	case 0: term_erase_line(term, term->row, term->col, term->max_col);
		break;
	case 1: term_erase_line(term, term->row, 0, term->col);
		break;
	case 2: term_erase_line(term, term->row, 0, term->max_col);
		break;
	}
}

static void vt_device_attributes (struct junkterm *term)
{
	static char const *da = "\x1b[?1c";
	int w = atoi(term->esc_intmed);

	if (!w)
		strcpy(term->response, da);
}

static void vt_column_mode (struct junkterm *term, int mode)
{
	int max_col = mode - 1;

	if (term->max_col == max_col)
		return;
	term->max_col = max_col;
	term->canvas.xres = term->canvas.font->width * mode;
	memset(term->canvas.image, 0xff, term->canvas.xres * term->canvas.yres);
	term->col = 0;
	term->row = 0;
	term->origin = 0;
	term->attributes &= ~ATTR_CURS;
	term->margin_top = 0;
	term->margin_bottom = term->max_row;
}

static void vt_origin (struct junkterm *term, int enabled)
{
	if (enabled) {
		term->origin = term->margin_top;
		term->attributes |= ATTR_ORIG;
	} else {
		term->origin = 0;
		term->attributes &= ~ATTR_ORIG;
	}
	vt_cursor_home(term);
}

static void vt_set_mode (struct junkterm *term)
{
	char *p = term->esc_intmed;

	if (p[0] != '?') {
		while (p) {
			char *n = strchr(p, ';');

			if (n)
				*n++ = 0;
			switch (atoi(p)) {
			case 20: term->attributes |= ATTR_NEWL; /* New line */
				 break;
			default:
				infof("Set Mode: unsupported parameter "
				      "list: %s\n", p);
			}
			p = n;
		}
	} else {
		p++;
		while (p) {
			char *n = strchr(p, ';');

			if (n)
				*n++ = 0;
			switch (atoi(p)) {
			case 1: break; /* Cursor key mode */
			case 3: vt_column_mode(term, VT_WIDE); break;
			case 6: vt_origin(term, 1); break;
			case 7: break; /* Auto wrap */
			case 8: break; /* Auto repeat */
			default:
				infof("Set Mode: "
				      "unsupported private mode: %s\n", p);
			}
			p = n;
		}
	}
}

static void vt_reset_mode (struct junkterm *term)
{
	char *p = term->esc_intmed;

	if (p[0] != '?') {
		while (p) {
			char *n = strchr(p, ';');

			if (n)
				*n++ = 0;
			switch (atoi(p)) {
			case 0: break; /* Error */
			case 2: break; /* Keyboard Action Mode */
			case 4: break; /* Insertion Replacement Mode */
			case 6: vt_origin(term, 0); break;
			case 20: term->attributes &= ~ATTR_NEWL; /* Linefeed */
				 break;
			default:
				infof("Reset Mode: unsupported mode: %s\n", p);
			}
			p = n;
		}
	} else {
		p++;
		while (p) {
			char *n = strchr(p, ';');

			if (n)
				*n++ = 0;
			switch (atoi(p)) {
			case 1: break; /* Cursor key mode */
			case 3: vt_column_mode(term, VT_NORMAL); break;
			case 4: break; /* Jump scroll */
			case 5: break; /* Normal screen */
			case 6: vt_origin(term, 0); break;
			case 8: break; /* Auto repeat */
			default:
				infof("Reset Mode: "
				      "unsupported private mode: %s\n", p);
			}
			p = n;
		}
	}
}

static void vt_select_graphic (struct junkterm *term)
{
	char *a = term->esc_intmed;

	while (a) {
		char *n = strchr(a, ';');

		if (n)
			*n++ = 0;
		switch (atoi(a)) {
		case 0: term->attributes &= ~(ATTR_BOLD | ATTR_UNDR |
					      ATTR_REVR); break; /* Normal */
		case 1: term->attributes |= ATTR_BOLD; break; /* Bold */
		case 4: term->attributes |= ATTR_UNDR; break; /* Underline */
		case 5: term->attributes |= ATTR_BOLD; break; /* Blink */
		case 7: term->attributes |= ATTR_REVR; break; /* Reverse */
		}
		a = n;
	}
}

static void vt_set_margins (struct junkterm *term)
{
	char *t = term->esc_intmed;
	char *b = strchr(t, ';');

	if (!b) {
		term->margin_top = 0;
		term->margin_bottom = term->max_row;
	} else {
		*b++ = 0;
		term->margin_top = MAX(atoi(t) - 1, 0);
		term->margin_bottom = MAX(atoi(b) - 1, 0);
		term->margin_bottom = MIN(term->margin_bottom, term->max_row);
		term->margin_top = MIN(term->margin_top, term->margin_bottom);
	}
}

static void vt_intmed (struct junkterm *term, int ch)
{
	size_t newlen;

	newlen = strlen(term->esc_intmed) + 1;
	if (newlen == sizeof(term->esc_intmed))
		return;
	term->esc_intmed[newlen - 1] = ch;
	term->esc_intmed[newlen] = 0;
}

static void term_char (struct junkterm *term, int row, int col, int ch,
		       int attr)
{
	int x, y;

	x = col2x(term, col);
	y = row2y(term, row);
	pixel_char_del(&term->canvas, x, y);
	pixel_char(&term->canvas, x, y, ch);
	if (attr & ATTR_BOLD)
		pixel_char(&term->canvas, x + 1, y, ch);
	if (attr & ATTR_UNDR)
		pixel_char(&term->canvas, x, y, '_');
	if (attr & ATTR_REVR)
		pixel_char_rev(&term->canvas, x, y);
}

static void vt_screen_align (struct junkterm *term)
{
	int r;

	for (r = 0; r < term->max_row; r++) {
		int c;

		for (c = 0; c < term->max_col; c++)
			term_char(term, r, c, 'E', 0);
	}
}

static void term_vt (struct junkterm *term, int ch)
{
	if (ch == ESC)
		term->esc = 0;
	term->esc++;
	if (term->esc == 1) {
		/* Initial ESC. */
                term->esc_seq = 0;
		term->esc_intmed[0] = 0;
	} else if (term->esc == 2 && strchr("[()#", ch)) {
		term->esc_seq = ch;
	} else if (!term->esc_seq) {
		/* Escape sequences, [VT102] page 208:
		 *	ESC	[...]		Final character
		 *		040-057		060-0176 */
		if (ch >= 040 && ch <= 057) {
			vt_intmed(term, ch);
		} else if (ch >= 060 && ch <= 0176) {
			switch (ch) {
			case '<': break; /* ANSI Mode */
			case '=': break; /* Application Keypad Mode */
			case '>': break; /* Numeric Keypad Mode */
			case 'D': vt_index(term); break;
			case 'E': vt_next_line(term); break;
			case 'H': vt_cursor_home(term); break;
			case 'M': vt_reverse_index(term); break;
			default:
				printf("UNPROCESSED: ESC %s%c\n",
				       term->esc_intmed, ch);
			}
			term->esc = 0;
		}
        } else if (term->esc_seq == '[') {
		/* Control sequences, [VT102] page 209:
		 *	ESC [	P..P	[...]		Final character
		 *		060-077	040-057		0100-0176 */
		if ((ch >= 060 && ch <= 077) || (ch >= 040 && ch <= 057)) {
			vt_intmed(term, ch);
		} else if (ch >= 0100 && ch <= 0176) {
			switch (ch) {
			case 'A': vt_cursor_up(term); break;
			case 'B': vt_cursor_down(term); break;
			case 'C': vt_cursor_forward(term); break;
			case 'D': vt_cursor_backward(term); break;
			case 'H': vt_cursor_position(term); break;
			case 'J': vt_erase_display(term); break;
			case 'K': vt_erase_line(term); break;
			case 'f': vt_cursor_position(term); break;
			case 'c': vt_device_attributes(term); break;
			case 'h': vt_set_mode(term); break;
			case 'l': vt_reset_mode(term); break;
			case 'm': vt_select_graphic(term); break;
			case 'r': vt_set_margins(term); break;
			default:
				printf("UNPROCESSED: ESC [%s%c\n",
				       term->esc_intmed, ch);
			}
			term->esc = 0;
		}
	} else if (term->esc_seq == '#') {
		switch (ch) {
		case '8': vt_screen_align(term); break;
		default:
			printf("UNPROCESSED: ESC %c%c\n", term->esc_seq, ch);
		}
		term->esc = 0;
	} else {
		printf("UNPROCESSED: ESC %c%c\n", term->esc_seq, ch);
		term->esc = 0;
	}
}

static void term_scroll (struct junkterm *term)
{
	if (term->row == term->margin_bottom)
		term_scroll_up(term, 1);
	else
		term->row++;
}

static void term_char_rev (struct junkterm *term, int col, int row)
{
	int x, y;

	x = col2x(term, col);
	y = row2y(term, row);
	pixel_char_rev(&term->canvas, x, y);
}

static void term_cursor_show (struct junkterm *term)
{
	term->cur_col = MIN(term->max_col, term->col);
	term->cur_row = term->row;
	term_char_rev(term, term->cur_col, term->cur_row);
	term->attributes |= ATTR_CURS;
}

static void term_cursor_hide (struct junkterm *term)
{
	if ((term->attributes & ATTR_CURS) == 0)
		return;
	term_char_rev(term, term->cur_col, term->cur_row);
	term->attributes &= ~ATTR_CURS;
}

static void term_receive (struct junkterm *term, int ch)
{
	if (!ch)
		return;
	term_cursor_hide(term);
	if (ch == ESC || (term->esc && ch >= SP)) {
		term_vt(term, ch);
		term_cursor_show(term);
		return;
	} else if (ch == 8 && term->col) {
		if (term->col > term->max_col)
			term->col = term->max_col - 1;
		else
			term->col--;
	} else if (ch == 9) {
		while (term->col < term->max_col && !term->tabs[++term->col]);
	} else if (ch >= 10 && ch <= 12) {
		if (term->attributes & ATTR_NEWL)
			term->col = 0;
		term_scroll(term);
	} else if (ch == 13) {
		term->col = 0;
	}
	if (ch < SP) {
		term_cursor_show(term);
		return;
	}
	if (term->col > term->max_col) {
		term->col = 0;
		term_scroll(term);
	}
	term_char(term, term->row, term->col, ch, term->attributes);
	term->col++;
	term_cursor_show(term);
}

void term_puts (struct junkterm *term, char const *s)
{
	while (*s) {
		term_receive(term, *s);
		s++;
	}
}

static int term_setup (struct junkterm *term)
{
	size_t sz;
	int i;

	/* The font is currently hardcoded as we don't have any other ones. */
	term->canvas.font = &font_vga;
	term->canvas.line_sp = 2;
	term->canvas.xres = term->canvas.font->width * VT_WIDE;
	term->canvas.xres = (term->canvas.xres + 7) & ~7;
	term->canvas.yres = (term->canvas.font->height +
			     term->canvas.line_sp) * VT_LINES;
	sz = term->canvas.xres * term->canvas.yres;
	term->canvas.image = malloc(sz);
	if (term->canvas.image == NULL)
		return -1;
	memset(term->canvas.image, 0xff, sz);

	if (paper_setup(&term->paper))
		return -1;

	/* Terminal setup */
	term->pid = getpid();
	term->max_row = VT_LINES - 1;
	term->margin_top = 0;
	term->margin_bottom = term->max_row;
	vt_column_mode(term, VT_NORMAL);

	if (sizeof(term->tabs) <= term->max_col)
		term->max_col = sizeof(term->tabs) - 1;
	for (i = 8; i < sizeof(term->tabs); i += 8)
		term->tabs[i]++;
	term->tabs[term->max_col]++;

	infof("VT102 terminal using %dx%d pixels.\n",
	      term->paper.xres, term->paper.yres);

	return 0;
}

static void do_shutdown (int signo)
{
	if (getpid() != term.pid || exiting++)
		return;
	if (raw_set)
		tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw_copy);
	if (term.paper.shutdown) {
		infof("Shutting down...");
		term.paper.shutdown(&term.paper);
		infof(NULL);
	}
	_exit(0);
}

static int session (struct junkterm *term, int master)
{
	struct pollfd p[2] = {
		[0] = {
			.fd = STDIN_FILENO,
			.events = POLLIN,
		},
		[1] = {
			.fd = master,
			.events = POLLIN,
		},
	};
	unsigned long long try_refresh;
	unsigned char buf[2048];
	int nb;

	try_refresh = time_ms();
	while (1) {
		int ret;

		/* Allow e-paper to refresh as soon as possible, but still keep
		 * 250 ms timeout so that there is chance for more input or
		 * output to appear. */
		ret = poll(p, 2, 250);
		if (ret < 0)
			do_shutdown(0);
		if (ret == 0 ||
		    (time_ms() - try_refresh > REFRESH_FAST_MSECS)) {
			refresh_image(term);
			try_refresh = time_ms();
			continue;
		}
		if ((p[0].revents | p[1].revents) & (POLLERR|POLLHUP))
			do_shutdown(0);
		if (p[0].revents & POLLIN) {
			nb = read(STDIN_FILENO, buf, sizeof(buf));
			if (nb < 0)
				do_shutdown(0);
			if (write(master, buf, nb) < 0)
				do_shutdown(0);
			/* When ever the user types something, switch
			 * to fast update. */
			term->paper.msecs_refresh = REFRESH_FAST_MSECS;
			/* Force full slow refresh with '^L'. */
			if (memchr(buf, 0xc, nb) && term->paper.msecs_full) {
				unsigned long long now = time_ms();

				/* Sanity check against DoS. */
				if (now - term->paper.msecs_full >
				    REFRESH_SLOW_MSECS)
					term->paper.msecs_full = 0;
			}
		}
		if (p[1].revents & POLLIN) {
			int i;

			nb = read(master, buf, sizeof(buf));
			if (nb < 0)
				do_shutdown(0);
			for (i = 0; i < nb; i++) {
				term_receive(term, buf[i]);
				if (term->response[0]) {
					if (write(master,
						  term->response,
						  strlen(term->response)) < 0)
						do_shutdown(0);
					term->response[0] = 0;
				}
			}
		}
	}
	/* Not reached. */
	return 0;
}

void sigchld (int signo)
{
	while (waitpid(-1, NULL, WNOHANG) > 0);
	do_shutdown(0);
}

static int junktty (struct junkterm *term)
{
	pid_t pid;
	int master;
	struct termios raw;
	char ptsname[32] = {0};

	signal(SIGCHLD, sigchld);

	pid = forkpty(&master, ptsname, NULL, NULL);
	if (pid < 0) {
		perror("forkpty");
		return -1;
	} else if (pid == 0) {
		if (setenv("TERM", "vt102", 1))
			perror("setenv");
		else if (execl("/bin/sh", "-i", NULL))
			perror("execl");
		return -1;
	}

	tcgetattr(STDIN_FILENO, &raw);
	raw_copy = raw;
	raw_set++;
	raw.c_iflag &= ~(ICRNL | IXON);
	raw.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);
	tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);

	session(term, master);

	return 0;
}

static void usage (char const *p)
{
	printf("usage: %s [-d]\n", p);
	exit(EXIT_SUCCESS);
}

int main (int argc, char **argv)
{
	int i;

	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-d") && !debug)
			debug++;
		else
			usage(argv[0]);
	}

	signal(SIGHUP, do_shutdown);
	signal(SIGINT, do_shutdown);
	signal(SIGTERM, do_shutdown);
	signal(SIGQUIT, do_shutdown);

	printf("%s", banner);
	infof("Initializing...");
	if (term_setup(&term))
		return -1;

	term_puts(&term, banner);
	refresh_image(&term);

	/* The main loop. */
	infof("Passing all the input to the tty.\n");
	junktty(&term);

	do_shutdown(0);

	return 0;
}
