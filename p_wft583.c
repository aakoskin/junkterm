/*
 * This file is part of JunkTerm; WFT0583CZ61 panel code. See the main
 * junkterm.c file for additional information.
 *
 * Support code for WFT0583CZ61 648x480 black and white 5.83" e-paper panel.
 *
 * This is currently known to work on Raspberry Pi with Waveshare e-paper
 * driver hat with 4-line SPI and 0.47R dip switch settings.
 *
 * Refresh times are roughly 4 s (full) and 1 s (partial/fast).
 *
 * Partial update works (pixel perfect) already with stock LUTs but it's as
 * slow as the full refresh. It is still kind of usable as the flickering is
 * limited only to the updated area, and the untouched part remains static, but
 * still too slow for interactive use.
 *
 * The modified LUT tables here are based on the data extracted from the
 * maximum temperature range area of the OTP data. They are only used for the
 * partial refresh. The table was "found" by fixing the temperature using TSFIX
 * and observing that refresh got over 500 ms faster. Then all repeat and frame
 * counts were just reduced; voltages and the frame rate was left as is. Once
 * the 1 s update time was reached, no further optimization attempts were made.
 *
 * For the full refresh, stock OTP data is used. This is a kind of safety
 * measure.
 *
 * Tested hardware version:
 *
 * 	Product revision: 0x553033 (OTP data 0xbdd .. 0xbdf or 0x70 command)
 *	    LUT revision: 0x38000b (OTP data 0xbe0 .. 0xbe2 or 0x70 command)
 *	   Chip revision: 0xc	   (fixed as returned by 0x70 command)
 *
 * References:
 *
 *	- GooDisplay 5.83 inch E-paper Display Series GDEY0583T81 datasheet.
 *	  One WFT0583CZ61 was shipped with GooDisplay advertisement being
 *	  displayed on the screen, maybe the hardware is the same but e.g.
 *	  OTP LUT programming differs.
 *	- OTP data extracted from the panel. Reading it needs some GPIO
 *	  bit-bang as the device is lacking the MISO pin.
 *	- UC8179 IC datasheet. This documents e.g. the OTP addresses and LUT
 *	  data format.
 *	- Internet gossip. The LUT stuff is arcane magic.
 */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "panel.h"

enum {
	CMD_PSR		= 0x0,	/* Panel setting */
	CMD_PWR		= 0x1,	/* Power setting */
	CMD_POF		= 0x2,	/* Power OFF */
	CMD_PON		= 0x4,	/* Power ON */
	CMD_DSLP	= 0x7,	/* Deep sleep */
	CMD_DTM1	= 0x10,	/* Display start transmission 1 */
	CMD_DRF		= 0x12,	/* Display refresh */
	CMD_DTM2	= 0x13,	/* Display start transmission 2 */
	CMD_LUTC	= 0x20, /* VCOM LUT */
	CMD_LUTWW	= 0x21, /* W2W LUT */
	CMD_LUTKW	= 0x22, /* K2W LUT */
	CMD_LUTWK	= 0x23, /* W2K LUT */
	CMD_LUTKK	= 0x24, /* K2K LUT */
	CMD_PLL		= 0x30, /* PLL control */
	CMD_CDI		= 0x50, /* VCOM and data interval setting */
	CMD_VDCS	= 0x82,	/* VCOM_DC setting */
	CMD_PTL		= 0x90, /* Partial window */
	CMD_PTIN	= 0x91, /* Partial mode enter */
	CMD_PTOUT	= 0x92, /* Partial mode exit */
};

enum {
	PSR_REG		= 0x20,	/* LUT data from registers */
};

enum {
	PWR_INT		= 0x7,	/* All power sources internal */
	PWR_VC_SLEW	= 0x10,	/* VCOM slew */
};

enum {
	PWR_VG20V	= 0x7,	/* VGH/VGL voltage 20 V/-20 V */
	PWR_VD15V	= 0x3f,	/* VDH/VDL voltage 15 V/-15 V */
};

enum {
	PLL_60HZ	= 0x7,	/* 60 Hz frame rate setting */
};

enum {
	CDI_N2OCP	= 0x8,	/* Copy data from new to old */
	CDI_BDZ		= 0x80,	/* Border Hi-Z control */
};

enum {
	VDCS_2_30V	= 0x2c,	/* VCOM_DC -2.30 V */
};

struct panel_lut {
	unsigned char level_select;
	unsigned char level_frames[4];
	unsigned char repeat;
};

#define LVL_SEL(SEL0,SEL1,SEL2,SEL3) \
	((SEL0 & 3) << 6 | (SEL1 & 3) << 4 | (SEL2 & 3) << 2 | (SEL3 & 3))

/* NOTE: Below LUT tables are only used for partial refresh for time being. */

/* LVL_SEL selection: 0 = VCOM_DC
 *	 	      1 = VCOM_DC+VDH
 * 	 	      2 = VCOM_DC+VDL
 *	 	      3 = Floating */
static const struct panel_lut lut_vcom[10] = {
	{ LVL_SEL(0,0,0,0), { 4, 9, 0, 0 }, 1 },
	{ LVL_SEL(0,0,0,0), { 6, 1, 6, 1 }, 1 },
	{ LVL_SEL(0,0,0,0), { 6, 1, 5, 1 }, 2 },
	{ LVL_SEL(0,0,0,0), { 0, 0, 0, 0 }, 0 },
	{ LVL_SEL(0,0,0,0), { 0, 0, 0, 0 }, 0 },
	{ LVL_SEL(0,0,0,0), { 0, 0, 0, 0 }, 0 },
	{ LVL_SEL(0,0,0,0), { 0, 0, 0, 0 }, 0 },
};

/* LVL_SEL selection: 0 = GND
 * 		      1 = VDH
 * 		      2 = VDL
 * 		      3 = VDHR (unused in B/W mode) */
#define H 1
#define L 2
static const struct panel_lut lut_w2w[7] = {
	{ LVL_SEL(0,0,H,0), { 4, 1, 8, 1 }, 1 },
	{ LVL_SEL(L,0,H,0), { 6, 1, 6, 1 }, 1 },
	{ LVL_SEL(L,0,0,0), { 6, 1, 5, 1 }, 2 },
	{ LVL_SEL(0,0,0,0), { 0, 0, 0, 0 }, 0 },
	{ LVL_SEL(0,0,0,0), { 0, 0, 0, 0 }, 0 },
	{ LVL_SEL(0,0,0,0), { 0, 0, 0, 0 }, 0 },
	{ LVL_SEL(0,0,0,0), { 0, 0, 0, 0 }, 0 },
};

#define lut_b2w lut_w2w

static const struct panel_lut lut_w2b[10] = {
	{ LVL_SEL(L,0,0,0), { 4, 1, 8, 1 }, 1 },
	{ LVL_SEL(L,0,H,0), { 6, 1, 6, 1 }, 1 },
	{ LVL_SEL(0,0,H,0), { 6, 1, 5, 1 }, 2 },
	{ LVL_SEL(0,0,0,0), { 0, 0, 0, 0 }, 0 },
	{ LVL_SEL(0,0,0,0), { 0, 0, 0, 0 }, 0 },
	{ LVL_SEL(0,0,0,0), { 0, 0, 0, 0 }, 0 },
	{ LVL_SEL(0,0,0,0), { 0, 0, 0, 0 }, 0 },
};

#define lut_b2b lut_w2b

/* There is also the border LUT. AFAWK, this is not currently unused as the
 * border LUT is not selected in CDI command BDV. Also the OTP LUT has just
 * FFs in there.
 *
 * LVL_SEL selection: 0 = VCOM
 *		      1 = VDH (BD_EN=0) or VCOM-VDL (BD_EN=1)
 *		      2 = VDL (BD_EN=0) or VCOM-VDH (BD_EN=1)
 *		      3 = VDHR (unused in B/W mode) */

static int panel_refresh (struct paper_panel *paper)
{
	int ec;

	paper->hat.cmd(&paper->hat, CMD_PON);
	usleep(100000);
	ec = paper->hat.busy(&paper->hat);
	if (ec)
		return ec;
	paper->hat.cmd(&paper->hat, CMD_DRF);
	ec = paper->hat.busy(&paper->hat);
	if (ec)
		return ec;
	paper->hat.cmd(&paper->hat, CMD_POF);
	return paper->hat.busy(&paper->hat);
}

static void panel_lut_send (struct paper_panel *paper, int cmd,
			    struct panel_lut const *table, size_t count)
{
	int i;

	paper->hat.cmd(&paper->hat, cmd);
	for (i = 0; i < count; i++) {
		int j;

		paper->hat.data_send(&paper->hat, table->level_select);
		for (j = 0; j < sizeof(table->level_frames); j++) {
			paper->hat.data_send(&paper->hat,
					     table->level_frames[j]);
		}
		paper->hat.data_send(&paper->hat, table->repeat);
		table++;
	}
}

static void panel_lut_send_tables (struct paper_panel *paper)
{
	panel_lut_send(paper, CMD_LUTC, lut_vcom,
		       sizeof(lut_vcom) / sizeof(lut_vcom[0]));
	panel_lut_send(paper, CMD_LUTWW, lut_w2w,
		       sizeof(lut_w2w) / sizeof(lut_w2w[0]));
	panel_lut_send(paper, CMD_LUTKW, lut_b2w,
		       sizeof(lut_b2w) / sizeof(lut_b2w[0]));
	panel_lut_send(paper, CMD_LUTWK, lut_w2b,
		       sizeof(lut_w2b) / sizeof(lut_w2b[0]));
	panel_lut_send(paper, CMD_LUTKK, lut_b2b,
		       sizeof(lut_b2b) / sizeof(lut_b2b[0]));
}

static void panel_partial_set (struct paper_panel *paper, int startx,
			       int starty, int endx, int endy)
{
	paper->hat.cmd(&paper->hat, CMD_PTL);
	paper->hat.data_send(&paper->hat, startx >> 8);
	paper->hat.data_send(&paper->hat, startx  & 0xf8);
	paper->hat.data_send(&paper->hat, endx	 >> 8);
	paper->hat.data_send(&paper->hat, endx	  & 0xf8);
	paper->hat.data_send(&paper->hat, starty >> 8);
	paper->hat.data_send(&paper->hat, starty  & 0xff);
	paper->hat.data_send(&paper->hat, endy	 >> 8);
	paper->hat.data_send(&paper->hat, endy	  & 0xff);
	paper->hat.data_send(&paper->hat, 1); /* PT_SCAN */
}

static void panel_set_cdi (struct paper_panel *paper, int partial_update)
{
	paper->hat.cmd(&paper->hat, CMD_CDI);
	if (partial_update) {
		/* Setting BDZ will reduce the amount of flickering when doing
		 * a partial update. */
		paper->hat.data_send(&paper->hat, 0x21 | CDI_BDZ | CDI_N2OCP);
	} else {
		paper->hat.data_send(&paper->hat, 0x21);
	}
	paper->hat.data_send(&paper->hat, 0x07);
}

static void panel_setting (struct paper_panel *paper, int register_lut)
{
	paper->hat.cmd(&paper->hat, CMD_PSR);
	if (register_lut)
		paper->hat.data_send(&paper->hat, 0x1f | PSR_REG);
	else
		paper->hat.data_send(&paper->hat, 0x1f);
}

static void panel_partial_enter (struct paper_panel *paper)
{
	panel_setting(paper, 1);
	panel_set_cdi(paper, 1);
	paper->hat.cmd(&paper->hat, CMD_PTIN);
}

static void panel_partial_exit (struct paper_panel *paper)
{
	paper->hat.cmd(&paper->hat, CMD_PTOUT);
	panel_set_cdi(paper, 0);
	panel_setting(paper, 0);
}

static void panel_refresh_part (struct paper_panel *paper, int startx,
				int starty, int endx, int endy)
{
	int i, j, w, ln, off;

	panel_partial_enter(paper);
	panel_partial_set(paper, startx, starty, endx, endy);
	w = (endx - startx + 1) / 8;
	ln = paper->xres / 8;
	off = startx / 8;
	paper->hat.cmd(&paper->hat, CMD_DTM2);
	for (i = starty; i <= endy; i++)
		for (j = 0; j < w; j++)
			paper->hat.data_send
				(&paper->hat,
				 paper->image_new[i * ln + j + off]);
	panel_refresh(paper);
	panel_partial_exit(paper);
}

static void panel_refresh_full (struct paper_panel *paper)
{
	int i, j, x;

	x = paper->xres / 8;
	paper->hat.cmd(&paper->hat, CMD_DTM1);
	for (i = 0; i < paper->yres; i++)
		for (j = 0; j < x; j++)
			paper->hat.data_send(&paper->hat, 0xff);
	paper->hat.cmd(&paper->hat, CMD_DTM2);
	for (i = 0; i < paper->yres; i++)
		for (j = 0; j < x; j++)
			paper->hat.data_send
				(&paper->hat,
				 paper->image_new[i * x + j]);
	panel_refresh(paper);
	paper->hat.cmd(&paper->hat, CMD_DTM1);
	for (i = 0; i < paper->yres; i++)
		for (j = 0; j < x; j++)
			paper->hat.data_send
				(&paper->hat,
				 paper->image_new[i * x + j]);
}

static int panel_clear (struct paper_panel *paper)
{
	int i, x;

	x = paper->xres / 8;
	paper->hat.cmd(&paper->hat, CMD_DTM1);
	for (i = 0; i < x * paper->yres; i++)
		paper->hat.data_send(&paper->hat, 0xff);
	paper->hat.cmd(&paper->hat, CMD_DTM2);
	for (i = 0; i < x * paper->yres; i++)
		paper->hat.data_send(&paper->hat, 0xff);
	return panel_refresh(paper);
}

static void panel_deep_sleep (struct paper_panel *paper)
{
	paper->hat.cmd(&paper->hat, CMD_DSLP);
	paper->hat.data_send(&paper->hat, 0xa5);
	sleep(5);
}

static void panel_low_init (struct paper_panel *paper)
{
	paper->hat.reset(&paper->hat);
	panel_setting(paper, 0);
	panel_lut_send_tables(paper);
	paper->hat.cmd(&paper->hat, CMD_PWR);
	paper->hat.data_send(&paper->hat, PWR_INT);
	paper->hat.data_send(&paper->hat, PWR_VC_SLEW | PWR_VG20V);
	paper->hat.data_send(&paper->hat, PWR_VD15V);
	paper->hat.data_send(&paper->hat, PWR_VD15V);
	paper->hat.data_send(&paper->hat, PWR_VD15V);
	paper->hat.cmd(&paper->hat, CMD_VDCS);
	paper->hat.data_send(&paper->hat, VDCS_2_30V);
	paper->hat.cmd(&paper->hat, CMD_PLL);
	paper->hat.data_send(&paper->hat, PLL_60HZ);
}

static void panel_normal_init (struct paper_panel *paper)
{
	panel_set_cdi(paper, 0);
}

static int panel_init (struct paper_panel *paper)
{
	panel_low_init(paper);
	panel_normal_init(paper);
	return panel_clear(paper);
}

static void panel_shutdown (struct paper_panel *paper)
{
	panel_init(paper);
	panel_deep_sleep(paper);
	paper->hat.shutdown(&paper->hat);
}

int panel_setup (struct paper_panel *paper,
		 int (*hat_setup)(struct panel_hat *))
{
	int ret;

	paper->xres = 648;
	paper->yres = 480;
	paper->sz = (paper->xres / 8) * paper->yres;
	if ((paper->image_new = malloc(paper->sz)) == NULL ||
	    (paper->image_old = malloc(paper->sz)) == NULL)
		return -1;
	ret = hat_setup(&paper->hat);
	if (ret)
		return ret;
	paper->refresh_full = panel_refresh_full;
	paper->refresh_part = panel_refresh_part;
	paper->shutdown	    = panel_shutdown;
	return panel_init(paper);
}
