CFLAGS = -g -Oz -Wall

junkterm: font_vga.o gpio.o hat_rpi.o junkterm.o p_wft583.o spi.o util.o

font_vga.o: font.h Makefile
gpio.o: gpio.h Makefile
hat_rpi.o: gpio.h hat.h spi.h util.h Makefile
junkterm.o: font.h hat.h panel.h util.h Makefile
p_wft583.o: hat.h panel.h Makefile
spi.o: spi.h Makefile
util.o: util.h Makefile
