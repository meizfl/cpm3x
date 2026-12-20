#!/bin/sh
# Dependency fingerprint for the installed target libc ABI (not authentication).
set -eu
project=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$project"
cksum vendor/newlib/newlib/libc/include/machine/_types.h \
      vendor/newlib/newlib/libc/include/sys/_types.h \
      vendor/newlib/newlib/libc/include/sys/stat.h \
      vendor/newlib/newlib/libc/include/sys/dirent.h \
      vendor/newlib/newlib/libc/include/sys/config.h \
      vendor/newlib/newlib/libc/include/poll.h \
      vendor/newlib/newlib/libc/include/sys/poll.h \
      vendor/newlib/newlib/libc/include/sys/unistd.h \
      vendor/newlib/newlib/libc/include/sys/utsname.h \
      vendor/newlib/newlib/libc/include/sys/resource.h \
      vendor/newlib/newlib/libc/include/sys/signal.h \
      vendor/newlib/newlib/libc/include/sys/termios.h \
      vendor/newlib/newlib/libc/include/sys/ioctl.h \
      tools/build-newlib.sh | cksum
