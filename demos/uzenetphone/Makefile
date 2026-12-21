MCU     ?= atmega644
F_CPU   ?= 28636363UL
AVR_CC  ?= avr-gcc
OBJCOPY ?= avr-objcopy
SIZE    ?= avr-size
PYTHON  ?= python3

CFLAGS  = -mmcu=$(MCU) -DF_CPU=$(F_CPU) -Os -Wall -Wextra -std=gnu11 \
          -I../.. -I../../third_party/uzenet/include \
          -ffunction-sections -fdata-sections
LDFLAGS = -mmcu=$(MCU) -Wl,--gc-sections

all: uzenetphone.uze size

uzenetphone.elf: uzenetphone.c uzep_font.h ../../uzemic_protocol.h \
                 ../../third_party/uzenet/include/uzenet_coproc.h \
                 ../../third_party/uzenet/include/un_voice_core.h
	$(AVR_CC) $(CFLAGS) uzenetphone.c -o $@ $(LDFLAGS)

uzenetphone.bin: uzenetphone.elf
	$(OBJCOPY) -O binary -R .eeprom $< $@

uzenetphone.uze: uzenetphone.bin
	$(PYTHON) -c "import pathlib, struct, zlib; \
data = pathlib.Path('uzenetphone.bin').read_bytes(); \
hdr = bytearray(512); \
hdr[:6] = b'UZEBOX'; hdr[6] = 1; \
struct.pack_into('<I', hdr, 8, len(data)); \
hdr[14:46] = b'UzeNetPhone Voice Demo'.ljust(32, b'\x00'); \
hdr[46:78] = b'Uzebox / CUzeboxEX'.ljust(32, b'\x00'); \
struct.pack_into('<I', hdr, 334, zlib.crc32(data)); \
pathlib.Path('uzenetphone.uze').write_bytes(hdr + data)"

size: uzenetphone.elf
	$(SIZE) --mcu=$(MCU) -C $<

clean:
	rm -f uzenetphone.elf uzenetphone.bin uzenetphone.uze

.PHONY: all size clean
