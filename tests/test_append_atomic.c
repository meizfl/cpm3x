/* SPDX-License-Identifier: GPL-3.0-only */
#define _XOPEN_SOURCE 700
#include "check.h"
#include "cpm3x_fd.h"
#include "cpm3x_host.h"
#include "cpm3x_vfs.h"
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
/* Host OS fork/pipe are only the independent concurrency oracle. This test
 * does not claim that CPM3X process creation or pipe syscalls exist. */
static void writer(const char *root, unsigned worker, int barrier) {
  cpm_context c;
  int fd;
  char record[64], token;
  size_t n;
  CHECK(cpm_host_init(&c, root) == CPM_OK);
  CHECK(cpm_vfs_enable(&c) == CPM_OK);
  CHECK(cpm_fd_initialize(&c) == CPM_OK);
  CHECK(cpm_fd_open(&c, "A:/records", CPM_FD_WRITE | CPM_FD_APPEND, 0, &fd) ==
        CPM_OK);
  CHECK(read(barrier, &token, 1) == 0);
  close(barrier);
  for (unsigned i = 0; i < 200; ++i) {
    memset(record, (int)('a' + worker), sizeof(record));
    record[0] = (char)('0' + worker);
    record[1] = ':';
    record[2] = (char)('0' + i / 100);
    record[3] = (char)('0' + i / 10 % 10);
    record[4] = (char)('0' + i % 10);
    record[5] = ':';
    record[63] = '\n';
    CHECK(cpm_fd_write(&c, fd, record, sizeof(record), &n) == CPM_OK &&
          n == sizeof(record));
  }
  CHECK(cpm_fd_close(&c, fd) == CPM_OK);
  cpm_destroy(&c);
  _exit(0);
}
int main(void) {
  char temporary[] = "/tmp/cpm3x-append-XXXXXX", *root = mkdtemp(temporary),
       path[160], record[64];
  unsigned seen[3][200] = {{0}}, count = 0;
  cpm_context c;
  int fd, barrier[2], status;
  pid_t children[3];
  FILE *stream;
  size_t bytes;
  CHECK(root);
  CHECK(cpm_host_init(&c, root) == CPM_OK);
  CHECK(cpm_vfs_enable(&c) == CPM_OK);
  CHECK(cpm_fd_initialize(&c) == CPM_OK);
  CHECK(cpm_fd_open(&c, "A:/records",
                    CPM_FD_WRITE | CPM_FD_CREATE | CPM_FD_EXCLUSIVE, 0600,
                    &fd) == CPM_OK);
  CHECK(cpm_fd_close(&c, fd) == CPM_OK);
  cpm_destroy(&c);
  CHECK(pipe(barrier) == 0);
  for (unsigned i = 0; i < 3; ++i) {
    children[i] = fork();
    CHECK(children[i] >= 0);
    if (!children[i]) {
      close(barrier[1]);
      writer(root, i, barrier[0]);
    }
  }
  close(barrier[0]);
  close(barrier[1]);
  for (unsigned i = 0; i < 3; ++i)
    CHECK(waitpid(children[i], &status, 0) == children[i] &&
          WIFEXITED(status) && WEXITSTATUS(status) == 0);
  CHECK(snprintf(path, sizeof(path), "%s/records", root) > 0);
  stream = fopen(path, "rb");
  CHECK(stream);
  while ((bytes = fread(record, 1, sizeof(record), stream)) == sizeof(record)) {
    unsigned w = (unsigned)(record[0] - '0'),
             i = (unsigned)(record[2] - '0') * 100 +
                 (unsigned)(record[3] - '0') * 10 + (unsigned)(record[4] - '0');
    CHECK(w < 3 && i < 200 && record[1] == ':' && record[5] == ':' &&
          record[63] == '\n');
    for (size_t j = 6; j < 63; ++j)
      CHECK(record[j] == (char)('a' + w));
    CHECK(++seen[w][i] == 1);
    ++count;
  }
  CHECK(bytes == 0 && feof(stream) && !ferror(stream) && count == 600);
  CHECK(fclose(stream) == 0);
  CHECK(remove(path) == 0);
  CHECK(rmdir(root) == 0);
  return 0;
}
