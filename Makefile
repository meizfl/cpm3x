# For toolchains without CMake: make CC=... AR=... HOSTED=0
CC = cc
AR = ar
CPPFLAGS = -Iinclude
CFLAGS = -O2 -std=c99 -Wall -Wextra -Wpedantic
LDFLAGS =
HOSTED = 1
HEADERS = $(wildcard include/*.h) src/session.h src/text.h
CORE = src/tty.o src/identity.o src/posix.o src/fd.o src/vfs.o kernel/console_fb.o src/namespace.o src/rsx.o src/runtime.o src/time.o src/clock.o src/bdos.o src/search.o src/commands.o src/session.o src/sha256.o src/fs.o src/console.o src/bdos_ext.o src/text.o src/submit.o src/transaction.o src/pip.o src/editor.o src/redirect.o src/shell.o src/utilities.o src/hex.o
ifeq ($(HOSTED),1)
all: libcpm3x.a cpm3x HELLO.COM SORTFL.COM KILLDU.COM TOHEX.COM FROMHEX.COM
else
all: libcpm3x.a
endif
libcpm3x.a: $(CORE)
	$(AR) rcs $@ $^
cpm3x: src/main.o src/host.o src/host_state.o libcpm3x.a
	$(CC) $(LDFLAGS) -o $@ src/main.o src/host.o src/host_state.o libcpm3x.a
HELLO.COM: examples/hello.o src/host.o src/host_state.o libcpm3x.a
	$(CC) $(LDFLAGS) -o $@ examples/hello.o src/host.o src/host_state.o libcpm3x.a
SORTFL.COM: programs/sortfl.o src/host.o src/host_state.o libcpm3x.a
	$(CC) $(LDFLAGS) -o $@ $^
KILLDU.COM: programs/killdu.o src/host.o src/host_state.o libcpm3x.a
	$(CC) $(LDFLAGS) -o $@ $^
TOHEX.COM: programs/tohex.o src/host.o src/host_state.o libcpm3x.a
	$(CC) $(LDFLAGS) -o $@ $^
FROMHEX.COM: programs/fromhex.o src/host.o src/host_state.o libcpm3x.a
	$(CC) $(LDFLAGS) -o $@ $^
programs/%.o: programs/%.c programs/hexio.h include/cpm3x.h include/cpm3x_host.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
kernel/%.o: kernel/%.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
src/%.o: src/%.c $(HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
src/main.o src/host.o src/host_state.o: include/cpm3x_host.h
examples/%.o: examples/%.c include/cpm3x.h include/cpm3x_host.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
clean:
	rm -f $(CORE) src/main.o src/host.o src/host_state.o examples/hello.o programs/*.o libcpm3x.a cpm3x HELLO.COM SORTFL.COM KILLDU.COM TOHEX.COM FROMHEX.COM
.PHONY: all clean
