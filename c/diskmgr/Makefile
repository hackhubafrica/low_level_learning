CC      ?= gcc
CFLAGS  ?= -O2 -Wall -Wextra
PREFIX  ?= $(HOME)/.local
BINDIR  = $(PREFIX)/bin

all: diskmgr

diskmgr: diskmgr.c
	$(CC) $(CFLAGS) -o $@ $<

install: diskmgr
	install -d $(DESTDIR)$(BINDIR)
	install -m 755 diskmgr $(DESTDIR)$(BINDIR)/diskmgr
	@echo "Installed to $(DESTDIR)$(BINDIR)/diskmgr"

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/diskmgr

clean:
	rm -f diskmgr

.PHONY: all install uninstall clean
