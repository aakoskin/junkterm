/*
 * This file is part of JunkTerm; SPI helper functions. See the main junkterm.c
 * file for additional information.
 */
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/spi/spidev.h>

#include "spi.h"

int spi_open (char *device, uint32_t speed)
{
	uint32_t new_speed;
	unsigned char b;
	int fd;

	fd = open(device, O_RDWR);
	if (fd == -1) {
		perror(device);
		return -1;
	}
	b = 8;
	if (ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &b) == -1 ||
	    ioctl(fd, SPI_IOC_RD_BITS_PER_WORD, &b) == -1 ||
	    b != 8) {
		perror("BITS_PER_WORD");
		close(fd);
		return -1;
	}
	b = SPI_MODE_0;
	if (ioctl(fd, SPI_IOC_WR_MODE, &b) == -1 ||
	    ioctl(fd, SPI_IOC_RD_MODE, &b) == -1 ||
	    b != SPI_MODE_0) {
		perror("SPI_MODE_0");
		close(fd);
		return -1;
	}
	if (ioctl(fd, SPI_IOC_WR_MAX_SPEED_HZ, &speed) == -1 ||
	    ioctl(fd, SPI_IOC_RD_MAX_SPEED_HZ, &new_speed) == -1 ||
	    new_speed != speed) {
		perror("MAX_SPEED_HZ");
		close(fd);
		return -1;
	}
	return fd;
}

int spi_send_byte (int fd, unsigned char buf)
{
	struct spi_ioc_transfer tr = {
		.len		= 1,
		.tx_buf		= (unsigned long)&buf,
		.delay_usecs	= 5,
		.bits_per_word	= 8,
	};

	return ioctl(fd, SPI_IOC_MESSAGE(1), &tr);
}
