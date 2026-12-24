CC ?= cc
CFLAGS ?= -O2 -Wall
PKGS = x11 xrender xext vterm
FONT ?= /usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf

all: termtix

font.inc: fontgen.c $(FONT) Makefile
	$(CC) $(CPPFLAGS) $(CFLAGS) $(shell pkg-config --cflags freetype2) $< -o .fontgen $(shell pkg-config --libs freetype2)
	./.fontgen "$(FONT)" > $@.tmp && mv $@.tmp $@
	rm -f .fontgen

termtix: main.c font.inc
	$(CC) $(CPPFLAGS) $(CFLAGS) $(shell pkg-config --cflags $(PKGS)) $< $(LDFLAGS) -o $@ $(shell pkg-config --libs $(PKGS)) -lutil $(LDLIBS)

clean:
	rm -f termtix .fontgen font.inc font.inc.tmp

.PHONY: all clean
