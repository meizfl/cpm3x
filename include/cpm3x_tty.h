/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_TTY_H
#define CPM3X_TTY_H
#include "cpm3x.h"
typedef struct cpm_tty cpm_tty;
enum { CPM_TTY_ICRNL = 1, CPM_TTY_IGNCR = 2, CPM_TTY_INLCR = 4 };
enum { CPM_TTY_OPOST = 1, CPM_TTY_ONLCR = 2 };
enum {
  CPM_TTY_ECHO = 1,
  CPM_TTY_ICANON = 2,
  CPM_TTY_ISIG = 4,
  CPM_TTY_ECHOE = 8,
  CPM_TTY_ECHOK = 16,
  CPM_TTY_IEXTEN = 32,
  CPM_TTY_ECHONL = 64
};
enum {
  CPM_TTY_INTR,
  CPM_TTY_QUIT,
  CPM_TTY_ERASE,
  CPM_TTY_KILL,
  CPM_TTY_EOF,
  CPM_TTY_MIN,
  CPM_TTY_TIME,
  CPM_TTY_SUSP,
  CPM_TTY_NCCS = 20
};
typedef struct {
  cpm_u32 input, output, control, local, ispeed, ospeed;
  cpm_u8 cc[CPM_TTY_NCCS];
} cpm_tty_attributes;
typedef struct {
  void *opaque;
  /* Nonblocking input returns CPM_AGAIN when no byte is available. */
  int (*read)(void *, cpm_u8 *, int blocking);
  int (*write)(void *, const void *, size_t);
  /* Queue a signal; return nonzero when it should interrupt input.
   * Delivery must occur after descriptor calls unwind. */
  int (*signal)(void *, int);
} cpm_tty_ops;
int cpm_tty_create(cpm_context *, const cpm_tty_ops *, cpm_tty **);
void cpm_tty_destroy(cpm_tty *);
int cpm_tty_get(cpm_tty *, cpm_tty_attributes *);
int cpm_tty_set(cpm_tty *, const cpm_tty_attributes *);
int cpm_tty_flush(cpm_tty *);
int cpm_tty_read(cpm_tty *, void *, size_t, size_t *, int nonblocking);
int cpm_tty_write(cpm_tty *, const void *, size_t, size_t *);
int cpm_tty_ready(cpm_tty *, int *);
int cpm_tty_window(cpm_tty *, unsigned *rows, unsigned *columns, int set);
/* Borrowed physical terminal: it must outlive all attached fd tables. */
int cpm_fd_set_tty(cpm_context *, cpm_tty *);
int cpm_fd_get_tty(cpm_context *, int, cpm_tty **);
#endif
