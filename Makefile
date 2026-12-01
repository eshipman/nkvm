CFLAGS ?= -Os -Wall -Wextra
PREFIX ?= /usr/local
SRC = main.c event.c input.c net.c

nkvm: $(SRC) nkvm.h
	$(CC) $(CFLAGS) -o $@ $(SRC) $(LDFLAGS)

install: nkvm
	install -Dm755 nkvm $(DESTDIR)$(PREFIX)/bin/nkvm
	install -Dm644 nkvm.1 $(DESTDIR)$(PREFIX)/share/man/man1/nkvm.1

check: nkvm
	$(CC) -shared -fPIC -o test/shim.so test/shim.c -ldl
	python3 test/test.py

clean:
	rm -f nkvm test/shim.so

.PHONY: install check clean
