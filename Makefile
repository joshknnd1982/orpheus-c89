# Orpheus TTS - portable C89 library
CC ?= cc
CFLAGS ?= -O2
override CFLAGS += -std=c89 -pedantic -Wall -Wextra -Iinclude

LIBSRC = src/orpheus.c src/orp_stdio.c src/orp_engine.c src/orp_util.c src/orp_lang.c \
         src/orp_params.c src/orp_text.c src/orp_out.c src/orp_synth.c src/orp_filt.c \
         src/orp_sfx.c src/orp_fp.c src/orp_trans.c
LIBOBJ = $(LIBSRC:.c=.o)

all: liborpheus.a orpheus

liborpheus.a: $(LIBOBJ)
	ar rcs $@ $(LIBOBJ)

orpheus: tools/orpheus_cli.c liborpheus.a
	$(CC) $(CFLAGS) -o $@ tools/orpheus_cli.c liborpheus.a

src/%.o: src/%.c src/*.h include/orpheus.h
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f $(LIBOBJ) liborpheus.a orpheus

.PHONY: all clean
