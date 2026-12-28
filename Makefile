CFLAGS ?= -O3 -Wall -Wextra
PREFIX ?= /usr/local
PKGS = sdl2 SDL2_image SDL2_ttf libexif libheif librsvg-2.0 zlib

basma: $(wildcard src/*.c) src/app.h
	$(CC) $(CFLAGS) $(CPPFLAGS) -D_DEFAULT_SOURCE $(filter %.c,$^) -o $@ $(LDFLAGS) $$(pkg-config --cflags --libs $(PKGS)) -lm

install: basma
	install -Dm755 basma $(DESTDIR)$(PREFIX)/bin/basma
	install -Dm644 data/basma.desktop $(DESTDIR)$(PREFIX)/share/applications/basma.desktop
	install -Dm644 data/basma.svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/basma.svg

clean:
	rm -f basma
