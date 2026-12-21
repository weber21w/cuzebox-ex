MCU     ?= attiny85
F_CPU   ?= 16000000UL
AVR_CC  ?= avr-gcc
OBJCOPY ?= avr-objcopy
SIZE    ?= avr-size

CFLAGS  = -mmcu=$(MCU) -DF_CPU=$(F_CPU) -Os -Wall -Wextra -std=gnu11 -ffunction-sections -fdata-sections
LDFLAGS = -mmcu=$(MCU) -Wl,--gc-sections

all: uzemic_attiny85.hex size

uzemic_attiny85.elf: uzemic_attiny85.c ../../uzemic_protocol.h
	$(AVR_CC) $(CFLAGS) $< -o $@ $(LDFLAGS)

uzemic_attiny85.hex: uzemic_attiny85.elf
	$(OBJCOPY) -O ihex -R .eeprom $< $@

size: uzemic_attiny85.elf
	$(SIZE) --mcu=$(MCU) -C $<

clean:
	rm -f uzemic_attiny85.elf uzemic_attiny85.hex

.PHONY: all size clean
