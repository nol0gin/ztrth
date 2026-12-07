CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -Werror -std=c11
PREFIX ?= /usr/local
BIN = ztrth
ZTWIRE = ztwire
LIB = libzt.a
FRAME_TEST = tests/frame_test
LATTICE = tests/lattice_test
BITS_OF = tests/bits_of

CORE_SRC = src/ztrth.c src/ztframe.c
LIB_OBJ = build/ztrth.o build/ztframe.o build/ztwire_lib.o

all: $(BIN) $(ZTWIRE)

$(BIN): src/main.c $(CORE_SRC) include/ztrth.h include/ztframe.h
	$(CC) $(CFLAGS) -Iinclude -o $(BIN) src/main.c $(CORE_SRC)

# 7.12 R2: кодек — библиотека (libzt.a) + тонкий CLI; статический бинарь как раньше
$(LIB): $(LIB_OBJ)
	ar rcs $@ $(LIB_OBJ)

build:
	mkdir -p build

build/%.o: src/%.c include/ztrth.h include/ztframe.h include/ztwire.h | build
	$(CC) $(CFLAGS) -Iinclude -c -o $@ $<

$(ZTWIRE): tools/ztwire_cli.c $(LIB) include/ztwire.h
	$(CC) $(CFLAGS) -static -Iinclude -o $(ZTWIRE) tools/ztwire_cli.c $(LIB)

$(FRAME_TEST): tests/frame_test.c $(CORE_SRC)
	$(CC) $(CFLAGS) -Iinclude -o $(FRAME_TEST) tests/frame_test.c $(CORE_SRC)

$(LATTICE): tests/lattice_test.c src/ztrth.c
	$(CC) $(CFLAGS) -Iinclude -o $(LATTICE) tests/lattice_test.c src/ztrth.c

$(BITS_OF): tests/bits_of.c
	$(CC) $(CFLAGS) -o $(BITS_OF) tests/bits_of.c

lib: $(LIB)

install: all
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/lib $(DESTDIR)$(PREFIX)/include
	install -m 755 $(BIN) $(ZTWIRE) $(DESTDIR)$(PREFIX)/bin/
	install -m 644 $(LIB) $(DESTDIR)$(PREFIX)/lib/
	install -m 644 include/ztrth.h include/ztframe.h include/ztwire.h $(DESTDIR)$(PREFIX)/include/

test: $(BIN) $(ZTWIRE) $(FRAME_TEST) $(LATTICE) $(BITS_OF)
	./$(BIN) selftest
	./$(LATTICE)
	./$(FRAME_TEST)
	./tests/ztwire_roundtrip.sh ./$(ZTWIRE)
	./tests/ztwire_conformance.sh ./$(ZTWIRE)
	$(MAKE) test-rust

# 7.12 R6: скелет rust-порта (vendored single file, без crate — закон #16)
test-rust:
	rustc --edition 2021 --test src/ztframe.rs -o build/ztframe_rs_test
	./build/ztframe_rs_test

clean:
	rm -f $(BIN) $(ZTWIRE) $(LIB) $(FRAME_TEST) $(LATTICE) $(BITS_OF) build/*.o

.PHONY: all lib test clean install
