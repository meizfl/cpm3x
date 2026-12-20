/* SPDX-License-Identifier: GPL-3.0-only */
#include "check.h"
#include "cpm3x_tty.h"
#include <stdlib.h>
#include <string.h>
typedef struct {
  const unsigned char *in;
  size_t length, pos, out;
  unsigned char output[30000];
  int signal;
} fixture;
static void *alloc(void *o, size_t n) {
  (void)o;
  return malloc(n);
}
static void *resize(void *o, void *p, size_t n) {
  (void)o;
  return realloc(p, n);
}
static void release(void *o, void *p) {
  (void)o;
  free(p);
}
static int input(void *o, cpm_u8 *byte, int block) {
  fixture *f = o;
  (void)block;
  if (f->pos == f->length)
    return CPM_AGAIN;
  *byte = f->in[f->pos++];
  return CPM_OK;
}
static int output(void *o, const void *data, size_t n) {
  fixture *f = o;
  CHECK(n <= sizeof(f->output) - f->out);
  memcpy(f->output + f->out, data, n);
  f->out += n;
  return CPM_OK;
}
static int signal_input(void *o, int sig) {
  ((fixture *)o)->signal = sig;
  return 1;
}
static void feed(fixture *f, const char *s, size_t n) {
  f->in = (const unsigned char *)s;
  f->pos = 0;
  f->length = n;
}
int main(void) {
  cpm_context c;
  fixture f = {0};
  cpm_tty *t = NULL;
  cpm_tty_attributes a;
  char buffer[13000];
  size_t n;
  int ready;
  memset(&c, 0, sizeof(c));
  c.platform.allocate = alloc;
  c.platform.resize = resize;
  c.platform.release = release;
  cpm_tty_ops ops = {&f, input, output, signal_input};
  CHECK(cpm_tty_create(&c, &ops, &t) == CPM_OK);
  feed(&f, "ab\177c\r", 5);
  CHECK(cpm_tty_read(t, buffer, 1, &n, 0) == CPM_OK && n == 1 &&
        buffer[0] == 'a');
  CHECK(cpm_tty_read(t, buffer, sizeof(buffer), &n, 0) == CPM_OK && n == 2 &&
        !memcmp(buffer, "c\n", 2));
  CHECK(f.out == 8 && !memcmp(f.output, "ab\b \bc\r\n", 8));
  feed(&f, "unfinished", 10);
  CHECK(cpm_tty_ready(t, &ready) == CPM_OK && !ready);
  CHECK(cpm_tty_read(t, buffer, sizeof(buffer), &n, 1) == CPM_AGAIN && !n);
  feed(&f, "\025ok\004", 4);
  CHECK(cpm_tty_read(t, buffer, sizeof(buffer), &n, 0) == CPM_OK && n == 2 &&
        !memcmp(buffer, "ok", 2));
  feed(&f, "\004", 1);
  CHECK(cpm_tty_read(t, buffer, sizeof(buffer), &n, 0) == CPM_OK && !n);
  memset(buffer, 'x', 12000);
  buffer[12000] = '\n';
  feed(&f, buffer, 12001);
  CHECK(cpm_tty_read(t, buffer, sizeof(buffer), &n, 0) == CPM_OK && n == 12001);
  feed(&f, "bad\003", 4);
  CHECK(cpm_tty_read(t, buffer, sizeof(buffer), &n, 0) == CPM_INTERRUPTED &&
        !n && f.signal == 2);
  CHECK(cpm_tty_get(t, &a) == CPM_OK);
  a.local = 0;
  a.output = 0;
  a.cc[CPM_TTY_MIN] = 0;
  CHECK(cpm_tty_set(t, &a) == CPM_OK);
  feed(&f, "", 0);
  CHECK(cpm_tty_read(t, buffer, 1, &n, 0) == CPM_OK && !n);
  feed(&f, "\004\003", 2);
  CHECK(cpm_tty_read(t, buffer, 2, &n, 0) == CPM_OK && n == 1 &&
        buffer[0] == 4);
  CHECK(cpm_tty_read(t, buffer, 2, &n, 0) == CPM_OK && n == 1 &&
        buffer[0] == 3);
  size_t before = f.out;
  CHECK(cpm_tty_write(t, "\n", 1, &n) == CPM_OK && n == 1 &&
        f.out == before + 1 && f.output[before] == '\n');
  a.cc[CPM_TTY_TIME] = 1;
  CHECK(cpm_tty_set(t, &a) == CPM_UNSUPPORTED);
  cpm_tty_destroy(t);
  return 0;
}
