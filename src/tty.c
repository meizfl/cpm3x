/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_tty.h"
struct cpm_tty {
  cpm_context *owner;
  cpm_tty_ops ops;
  cpm_tty_attributes attr;
  cpm_u8 *input;
  size_t used, position, capacity, complete;
  unsigned rows, columns;
  int eof;
};
int cpm_tty_create(cpm_context *c, const cpm_tty_ops *ops, cpm_tty **out) {
  cpm_tty *t;
  if (!c || !ops || !ops->read || !ops->write || !out)
    return CPM_INVALID;
  *out = NULL;
  t = c->platform.allocate(c->platform.opaque, sizeof(*t));
  if (!t)
    return CPM_NOMEM;
  *t = (cpm_tty){0};
  t->owner = c;
  t->ops = *ops;
  t->rows = 25;
  t->columns = 80;
  t->attr.input = CPM_TTY_ICRNL;
  t->attr.output = CPM_TTY_OPOST | CPM_TTY_ONLCR;
  t->attr.local = CPM_TTY_ICANON | CPM_TTY_ECHO | CPM_TTY_ISIG | CPM_TTY_ECHOE |
                  CPM_TTY_ECHOK;
  t->attr.control = 3;
  t->attr.ispeed = t->attr.ospeed = 38400;
  t->attr.cc[CPM_TTY_INTR] = 3;
  t->attr.cc[CPM_TTY_QUIT] = 28;
  t->attr.cc[CPM_TTY_ERASE] = 127;
  t->attr.cc[CPM_TTY_KILL] = 21;
  t->attr.cc[CPM_TTY_EOF] = 4;
  t->attr.cc[CPM_TTY_MIN] = 1;
  t->attr.cc[CPM_TTY_SUSP] = 26;
  *out = t;
  return CPM_OK;
}
void cpm_tty_destroy(cpm_tty *t) {
  if (t) {
    cpm_context *c = t->owner;
    cpm_free(c, t->input);
    cpm_free(c, t);
  }
}
int cpm_tty_get(cpm_tty *t, cpm_tty_attributes *out) {
  if (!t || !out)
    return CPM_INVALID;
  *out = t->attr;
  return CPM_OK;
}
int cpm_tty_set(cpm_tty *t, const cpm_tty_attributes *a) {
  if (!t || !a)
    return CPM_INVALID;
  if ((a->input & ~(cpm_u32)7) || (a->output & ~(cpm_u32)3) ||
      (a->local & ~(cpm_u32)95) || a->control != 3 || a->ispeed != 38400 ||
      a->ospeed != 38400 || a->cc[CPM_TTY_TIME] || a->cc[CPM_TTY_MIN] > 1)
    return CPM_UNSUPPORTED;
  if ((t->attr.local & CPM_TTY_ICANON) && !(a->local & CPM_TTY_ICANON))
    t->complete = t->used;
  t->attr = *a;
  return CPM_OK;
}
int cpm_tty_flush(cpm_tty *t) {
  if (!t)
    return CPM_INVALID;
  t->used = t->complete = t->position = 0;
  t->eof = 0;
  return CPM_OK;
}
int cpm_tty_write(cpm_tty *t, const void *data, size_t size, size_t *done) {
  const cpm_u8 *p = data;
  int r = CPM_OK;
  if (!t || !done || (size && !data))
    return CPM_INVALID;
  *done = 0;
  if ((t->attr.output & (CPM_TTY_OPOST | CPM_TTY_ONLCR)) !=
      (CPM_TTY_OPOST | CPM_TTY_ONLCR)) {
    r = t->ops.write(t->ops.opaque, data, size);
    if (!r)
      *done = size;
    return r;
  }
  while (*done < size) {
    if (p[*done] == '\n') {
      r = t->ops.write(t->ops.opaque, "\r", 1);
      if (r)
        return r;
    }
    r = t->ops.write(t->ops.opaque, p + *done, 1);
    if (r)
      return r;
    ++*done;
  }
  return r;
}
static int echo(cpm_tty *t, const void *data, size_t n) {
  size_t done;
  return cpm_tty_write(t, data, n, &done);
}
static int append(cpm_tty *t, cpm_u8 ch) {
  if (t->used == t->capacity) {
    size_t n = t->capacity ? t->capacity * 2 : 64;
    cpm_u8 *p;
    if (n < t->capacity)
      return CPM_RANGE;
    p = t->owner->platform.resize(t->owner->platform.opaque, t->input, n);
    if (!p)
      return CPM_NOMEM;
    t->input = p;
    t->capacity = n;
  }
  t->input[t->used++] = ch;
  return CPM_OK;
}
static int pump(cpm_tty *t, int blocking) {
  cpm_u8 ch;
  int r, canonical = (t->attr.local & CPM_TTY_ICANON) != 0;
  r = t->ops.read(t->ops.opaque, &ch, blocking);
  if (r)
    return r;
  if (ch == '\r') {
    if (t->attr.input & CPM_TTY_IGNCR)
      return CPM_OK;
    if (t->attr.input & CPM_TTY_ICRNL)
      ch = '\n';
  } else if (ch == '\n' && (t->attr.input & CPM_TTY_INLCR))
    ch = '\r';
  if (t->attr.local & CPM_TTY_ISIG) {
    int sig = 0;
    if (ch && ch == t->attr.cc[CPM_TTY_INTR])
      sig = 2;
    else if (ch && ch == t->attr.cc[CPM_TTY_QUIT])
      sig = 3;
    if (sig) {
      (void)cpm_tty_flush(t);
      if (t->attr.local & CPM_TTY_ECHO)
        (void)echo(t, sig == 2 ? "^C\n" : "^\\\n", 3);
      if (t->ops.signal && !t->ops.signal(t->ops.opaque, sig))
        return CPM_OK;
      return CPM_INTERRUPTED;
    }
  }
  if (canonical) {
    if (ch && (ch == t->attr.cc[CPM_TTY_ERASE] ||
               (ch == 8 && t->attr.cc[CPM_TTY_ERASE] == 127))) {
      if (t->used) {
        --t->used;
        if (t->attr.local & CPM_TTY_ECHO) {
          r = echo(
              t, (t->attr.local & CPM_TTY_ECHOE) ? "\b \b" : (const char *)&ch,
              (t->attr.local & CPM_TTY_ECHOE) ? 3 : 1);
          if (r)
            return r;
        }
      }
      return CPM_OK;
    }
    if (ch && ch == t->attr.cc[CPM_TTY_KILL]) {
      t->used = 0;
      if ((t->attr.local & (CPM_TTY_ECHO | CPM_TTY_ECHOK)) ==
          (CPM_TTY_ECHO | CPM_TTY_ECHOK))
        return echo(t, "\n", 1);
      return CPM_OK;
    }
    if (ch && ch == t->attr.cc[CPM_TTY_EOF]) {
      if (t->used)
        t->complete = t->used;
      else
        t->eof = 1;
      return CPM_OK;
    }
  }
  r = append(t, ch);
  if (r)
    return r;
  if (!canonical || ch == '\n')
    t->complete = t->used;
  if ((t->attr.local & CPM_TTY_ECHO) ||
      (ch == '\n' && (t->attr.local & CPM_TTY_ECHONL)))
    return echo(t, &ch, 1);
  return CPM_OK;
}
int cpm_tty_read(cpm_tty *t, void *data, size_t size, size_t *done,
                 int nonblocking) {
  int r;
  size_t n;
  if (!t || !done || (size && !data))
    return CPM_INVALID;
  *done = 0;
  if (!size)
    return CPM_OK;
  while (!t->complete && !t->eof) {
    int block = !nonblocking &&
                ((t->attr.local & CPM_TTY_ICANON) || t->attr.cc[CPM_TTY_MIN]);
    r = pump(t, block);
    if (r == CPM_AGAIN && !block && !nonblocking &&
        !(t->attr.local & CPM_TTY_ICANON))
      return CPM_OK;
    if (r)
      return r;
  }
  if (t->eof) {
    t->eof = 0;
    return CPM_OK;
  }
  n = t->complete - t->position;
  if (n > size)
    n = size;
  for (size_t i = 0; i < n; ++i)
    ((cpm_u8 *)data)[i] = t->input[t->position + i];
  t->position += n;
  *done = n;
  if (t->position == t->complete)
    t->position = t->used = t->complete = 0;
  return CPM_OK;
}
int cpm_tty_ready(cpm_tty *t, int *ready) {
  int r;
  if (!t || !ready)
    return CPM_INVALID;
  while (!t->complete && !t->eof) {
    r = pump(t, 0);
    if (r == CPM_AGAIN)
      break;
    if (r)
      return r;
  }
  *ready = t->complete != 0 || t->eof;
  return CPM_OK;
}
int cpm_tty_window(cpm_tty *t, unsigned *rows, unsigned *columns, int set) {
  if (!t || !rows || !columns)
    return CPM_INVALID;
  if (set) {
    if (!*rows || !*columns)
      return CPM_INVALID;
    t->rows = *rows;
    t->columns = *columns;
  } else {
    *rows = t->rows;
    *columns = t->columns;
  }
  return CPM_OK;
}
