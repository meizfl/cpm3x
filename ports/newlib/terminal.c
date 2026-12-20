/* SPDX-License-Identifier: GPL-3.0-only */
#define _DEFAULT_SOURCE 1
#include "cpm3x_newlib.h"
#include "cpm3x_tty.h"
#include <errno.h>
#include <stdarg.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
static cpm_tty *terminal(int fd) {
  cpm_tty *t = NULL;
  int r = cpm_fd_get_tty(cpm_newlib_context(), fd, &t);
  if (r)
    errno = r == CPM_BAD_DESCRIPTOR ? EBADF : ENOTTY;
  return t;
}
int tcgetattr(int fd, struct termios *out) {
  cpm_tty_attributes a;
  cpm_tty *t = terminal(fd);
  if (!t)
    return -1;
  if (!out) {
    errno = EFAULT;
    return -1;
  }
  (void)cpm_tty_get(t, &a);
  memset(out, 0, sizeof(*out));
  out->c_iflag = a.input;
  out->c_oflag = a.output;
  out->c_cflag = a.control;
  out->c_lflag = a.local;
  out->c_ispeed = a.ispeed;
  out->c_ospeed = a.ospeed;
  memcpy(out->c_cc, a.cc, NCCS);
  return 0;
}
int tcsetattr(int fd, int action, const struct termios *in) {
  cpm_tty_attributes a;
  cpm_tty *t = terminal(fd);
  int r;
  if (!t)
    return -1;
  if (!in) {
    errno = EFAULT;
    return -1;
  }
  if (action != TCSANOW && action != TCSADRAIN && action != TCSAFLUSH) {
    errno = EINVAL;
    return -1;
  }
  memset(&a, 0, sizeof(a));
  a.input = in->c_iflag;
  a.output = in->c_oflag;
  a.control = in->c_cflag;
  a.local = in->c_lflag;
  a.ispeed = in->c_ispeed;
  a.ospeed = in->c_ospeed;
  memcpy(a.cc, in->c_cc, NCCS);
  r = cpm_tty_set(t, &a);
  if (r) {
    errno = r == CPM_UNSUPPORTED ? ENOTSUP : EINVAL;
    return -1;
  }
  if (action == TCSAFLUSH)
    (void)cpm_tty_flush(t);
  return 0;
}
int tcflush(int fd, int queue) {
  cpm_tty *t = terminal(fd);
  if (!t)
    return -1;
  if (queue != TCIFLUSH && queue != TCOFLUSH && queue != TCIOFLUSH) {
    errno = EINVAL;
    return -1;
  }
  if (queue != TCOFLUSH)
    (void)cpm_tty_flush(t);
  return 0;
}
int tcdrain(int fd) {
  return terminal(fd) ? 0 : -1;
} /* Writes are synchronous. */
int ioctl(int fd, unsigned long request, ...) {
  cpm_tty *t = terminal(fd);
  struct winsize *w;
  va_list args;
  unsigned rows, columns;
  if (!t)
    return -1;
  if (request != TIOCGWINSZ && request != TIOCSWINSZ) {
    errno = ENOTTY;
    return -1;
  }
  va_start(args, request);
  w = va_arg(args, struct winsize *);
  va_end(args);
  if (!w) {
    errno = EFAULT;
    return -1;
  }
  rows = w->ws_row;
  columns = w->ws_col;
  if (cpm_tty_window(t, &rows, &columns, request == TIOCSWINSZ)) {
    errno = EINVAL;
    return -1;
  }
  if (request == TIOCGWINSZ) {
    w->ws_row = (unsigned short)rows;
    w->ws_col = (unsigned short)columns;
    w->ws_xpixel = w->ws_ypixel = 0;
  }
  return 0;
}
