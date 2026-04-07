/*
 * This file is part of JunkTerm; HAT helpers. See the main junkterm.c file for
 * additional information.
 *
 * Support code for Waveshare E-Paper Driver Hat. This assumes Rev2.3 with the
 * power pin, and Raspberry Pi.
 */
#include <errno.h>
#include <unistd.h>

#include "hat.h"
#include "spi.h"
#include "gpio.h"
#include "util.h"

static int spidev;

enum {
	PANEL_RST_GPIO	= 17,
	PANEL_PWR_GPIO	= 18,
	PANEL_BUSY_GPIO	= 24,
	PANEL_DC_GPIO	= 25,
};

enum {
	PANEL_RST_PIN,
	PANEL_PWR_PIN,
	PANEL_BUSY_PIN,
	PANEL_DC_PIN,
};

static struct gpio_v2_line_request hat_gpio_req = {
	.offsets = {
		[PANEL_RST_PIN]  = PANEL_RST_GPIO,
		[PANEL_PWR_PIN]  = PANEL_PWR_GPIO,
		[PANEL_BUSY_PIN] = PANEL_BUSY_GPIO,
		[PANEL_DC_PIN]	 = PANEL_DC_GPIO,
	},
	.consumer = "junkterm",
	.config = {
		/* All GPIO lines are output, except the BUSY one. */
		.flags	   = GPIO_V2_LINE_FLAG_OUTPUT,
		.num_attrs = 1,
		.attrs	   = {
			{
				.attr = {
					.id	= GPIO_V2_LINE_ATTR_ID_FLAGS,
					.flags	= GPIO_V2_LINE_FLAG_INPUT,
				},
				.mask = 1 << PANEL_BUSY_PIN,
			},
		},
	},
	.num_lines = 4,
};

static int hat_busy (struct panel_hat *hat)
{
	unsigned long long ms = time_ms();

	while (!gpio_value_get(hat_gpio_req.fd, PANEL_BUSY_PIN)) {
		if (time_ms() - ms > 10000) {
			debugf("[TIMEOUT]");
			return -EBUSY;
		}
		usleep(1000);
	}
	debugf("[%llu ms]", time_ms() - ms);
	return 0;
}

static void hat_cmd (struct panel_hat *hat, unsigned char cmd)
{
	hat->dc(hat, 0);
	spi_send_byte(spidev, cmd);
}

static void hat_data_send (struct panel_hat *hat, unsigned char data)
{
	hat->dc(hat, 1);
	spi_send_byte(spidev, data);
}

static void hat_dc (struct panel_hat *hat, int dc)
{
	gpio_value_set(hat_gpio_req.fd, PANEL_DC_PIN, dc);
}

static void hat_power (struct panel_hat *hat, int power)
{
	gpio_value_set(hat_gpio_req.fd, PANEL_PWR_PIN, power);
	usleep(100000);
}

static void hat_reset (struct panel_hat *hat)
{
	gpio_value_set(hat_gpio_req.fd, PANEL_RST_PIN, 0);
	usleep(10000);
	gpio_value_set(hat_gpio_req.fd, PANEL_RST_PIN, 1);
	usleep(10000);
}

static void hat_shutdown (struct panel_hat *hat)
{
	close(spidev);
	/* Power off the panel. */
	hat->power(hat, 0);
	gpio_value_set(hat_gpio_req.fd, PANEL_RST_PIN, 0);
	/* Release the GPIOs. */
	close(hat_gpio_req.fd);
}

int rpi_hat_setup (struct panel_hat *hat)
{
	int ret;

	ret = gpio_lines_get("/dev/gpiochip0", &hat_gpio_req);
	if (ret < 0)
		return ret;
	hat->busy	= hat_busy;
	hat->cmd	= hat_cmd;
	hat->data_send	= hat_data_send;
	hat->dc		= hat_dc;
	hat->power	= hat_power;
	hat->reset	= hat_reset;
	hat->shutdown	= hat_shutdown;
	spidev = spi_open("/dev/spidev0.0", 10000000);
	if (spidev == -1)
		return -1;
	/* Power on the panel. */
	hat_power(hat, 1);
	return 0;
}
