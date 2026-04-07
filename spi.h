/*
 * This file is part of JunkTerm; SPI definitions. See the main junkterm.c file
 * for additional information.
 */
#ifndef SPI_H
#define SPI_H

#include <stdint.h>

int spi_open (char *device, uint32_t speed);
int spi_send_byte (int fd, unsigned char buf);

#endif /* SPI_H */
