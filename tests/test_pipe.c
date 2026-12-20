/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_fd.h"
#include "cpm3x_host.h"
#include "cpm3x_task.h"
#include "cpm3x_vfs.h"
#include "check.h"
#include <string.h>
static cpm_scheduler *scheduler;
static cpm_context *reader_context, *writer_context;
static cpm_thread *blocked;
static int read_end, write_end, finished;
static unsigned fail_at;
static void *(*allocator)(void *, size_t);
static void *fault_allocate(void *opaque, size_t size) {
  if (fail_at && !--fail_at) return NULL;
  return allocator(opaque, size);
}
static void snapshot(cpm_context *c) {
  int fd[2], alias;
  size_t n, ready;
  unsigned flags;
  cpm_offset zero = {0, 0}, at;
  cpm_fd_info info, other;
  char data[CPM_PIPE_BUF + 4], bytes[CPM_PIPE_BUF + 4];
  cpm_pollfd items[4];
  memset(data, 'a', sizeof(data));
  CHECK(cpm_fd_pipe(c, CPM_PIPE_BUF, CPM_FD_NONBLOCK | CPM_FD_CLOEXEC, fd) == CPM_OK);
  CHECK(fd[0] == 3 && fd[1] == 4);
  CHECK(cpm_fd_flags(c, fd[0], &flags, 0) == CPM_OK && flags == CPM_FD_CLOEXEC);
  CHECK(cpm_fd_read(c, fd[0], bytes, 1, &n) == CPM_AGAIN && !n);
  CHECK(cpm_fd_read(c, fd[0], bytes, 0, &n) == CPM_OK && !n);
  CHECK(cpm_fd_read(c, fd[1], bytes, 0, &n) == CPM_BAD_DESCRIPTOR);
  CHECK(cpm_fd_stat(c, fd[0], &info) == CPM_OK && info.type == CPM_FD_PIPE &&
        (info.status.mode & 0170000) == 0010000);
  CHECK(cpm_fd_stat(c, fd[1], &other) == CPM_OK &&
        !cpm_offset_compare(info.status.inode, other.status.inode));
  CHECK(cpm_fd_seek(c, fd[0], zero, 0, CPM_FD_SEEK_SET, &at) == CPM_NOT_SEEKABLE);
  CHECK(cpm_fd_flush(c, fd[1]) == CPM_INVALID);
  items[0] = (cpm_pollfd){fd[0], CPM_POLL_IN, 0};
  items[1] = (cpm_pollfd){fd[1], CPM_POLL_OUT, 0};
  items[2] = (cpm_pollfd){99, 0, 0};
  items[3] = (cpm_pollfd){-1, CPM_POLL_IN, 99};
  CHECK(cpm_fd_poll(c, items, 4, &ready) == CPM_OK && ready == 2);
  CHECK(!items[0].returned && items[1].returned == CPM_POLL_OUT &&
        items[2].returned == CPM_POLL_INVALID && !items[3].returned);
  CHECK(cpm_fd_write(c, fd[1], data, CPM_PIPE_BUF - 1, &n) == CPM_OK && n == CPM_PIPE_BUF - 1);
  /* A small nonblocking write is all-or-nothing even if one byte fits. */
  CHECK(cpm_fd_write(c, fd[1], "bc", 2, &n) == CPM_AGAIN && !n);
  CHECK(cpm_fd_write(c, fd[1], data, sizeof(data), &n) == CPM_OK && n == 1);
  CHECK(cpm_fd_write(c, fd[1], "!", 1, &n) == CPM_AGAIN && !n);
  CHECK(cpm_fd_poll(c, items, 2, &ready) == CPM_OK && ready == 1 &&
        items[0].returned == CPM_POLL_IN && !items[1].returned);
  CHECK(cpm_fd_read(c, fd[0], bytes, 3, &n) == CPM_OK && n == 3);
  CHECK(cpm_fd_write(c, fd[1], "xyz", 3, &n) == CPM_OK && n == 3); /* ring wrap */
  CHECK(cpm_fd_read(c, fd[0], bytes, sizeof(bytes), &n) == CPM_OK && n == CPM_PIPE_BUF);
  CHECK(!memcmp(bytes, data, CPM_PIPE_BUF - 3) && !memcmp(bytes + CPM_PIPE_BUF - 3, "xyz", 3));
  CHECK(cpm_fd_dup(c, fd[1], 0, 0, &alias) == CPM_OK);
  flags = 0;
  CHECK(cpm_fd_status_flags(c, alias, &flags, 1) == CPM_OK);
  CHECK(cpm_fd_status_flags(c, fd[1], &flags, 0) == CPM_OK && flags == CPM_FD_WRITE);
  flags = CPM_FD_NONBLOCK;
  CHECK(cpm_fd_status_flags(c, alias, &flags, 1) == CPM_OK);
  CHECK(cpm_fd_status_flags(c, fd[1], &flags, 0) == CPM_OK && flags == (CPM_FD_WRITE | CPM_FD_NONBLOCK));
  flags = 0;
  CHECK(cpm_fd_flags(c, alias, &flags, 0) == CPM_OK && !flags);
  CHECK(cpm_fd_close(c, fd[1]) == CPM_OK);
  CHECK(cpm_fd_read(c, fd[0], bytes, 1, &n) == CPM_AGAIN);
  CHECK(cpm_fd_write(c, alias, "tail", 4, &n) == CPM_OK && n == 4);
  CHECK(cpm_fd_close(c, alias) == CPM_OK);
  CHECK(cpm_fd_poll(c, items, 1, &ready) == CPM_OK && ready == 1 &&
        items[0].returned == (CPM_POLL_IN | CPM_POLL_HUP));
  CHECK(cpm_fd_read(c, fd[0], bytes, sizeof(bytes), &n) == CPM_OK && n == 4 && !memcmp(bytes, "tail", 4));
  CHECK(cpm_fd_read(c, fd[0], bytes, 1, &n) == CPM_OK && !n);
  CHECK(cpm_fd_close(c, fd[0]) == CPM_OK);
  CHECK(cpm_fd_pipe(c, CPM_PIPE_BUF, CPM_FD_NONBLOCK, fd) == CPM_OK);
  CHECK(cpm_fd_close(c, fd[0]) == CPM_OK);
  items[0] = (cpm_pollfd){fd[1], 0, 0};
  CHECK(cpm_fd_poll(c, items, 1, &ready) == CPM_OK && ready == 1 && items[0].returned == CPM_POLL_ERROR);
  CHECK(cpm_fd_write(c, fd[1], "x", 1, &n) == CPM_BROKEN_PIPE && !n);
  CHECK(cpm_fd_close(c, fd[1]) == CPM_OK);
}
static void *produce(void *unused) {
  char bytes[2000]; size_t n;
  (void)unused;
  for (size_t i = 0; i < sizeof(bytes); ++i) bytes[i] = (char)('a' + i % 23);
  CHECK(cpm_fd_write(writer_context, write_end, bytes, sizeof(bytes), &n) == CPM_OK && n == sizeof(bytes));
  CHECK(cpm_fd_close(writer_context, write_end) == CPM_OK);
  return NULL;
}
static void *consume(void *unused) {
  char bytes[71]; size_t total = 0, n, ready;
  cpm_pollfd item = {read_end, CPM_POLL_IN, 0};
  (void)unused;
  CHECK(cpm_fd_poll_wait(reader_context, &item, 1, &ready) == CPM_OK && ready == 1);
  for (;;) {
    CHECK(cpm_fd_read(reader_context, read_end, bytes, sizeof(bytes), &n) == CPM_OK);
    if (!n) break;
    for (size_t i = 0; i < n; ++i) CHECK(bytes[i] == (char)('a' + (total + i) % 23));
    total += n;
  }
  CHECK(total == 2000);
  CHECK(cpm_fd_close(reader_context, read_end) == CPM_OK);
  finished = 1;
  return NULL;
}
typedef struct { int fd; char byte; } record_writer;
static void *produce_records(void *argument) {
  record_writer *w = argument;
  char bytes[64]; size_t n;
  memset(bytes, w->byte, sizeof(bytes));
  for (unsigned i = 0; i < 16; ++i) {
    CHECK(cpm_fd_write(writer_context, w->fd, bytes, sizeof(bytes), &n) == CPM_OK && n == sizeof(bytes));
    CHECK(cpm_thread_yield(scheduler) == CPM_OK);
  }
  CHECK(cpm_fd_close(writer_context, w->fd) == CPM_OK);
  return NULL;
}
static void *consume_records(void *unused) {
  char bytes[37], record_byte = 0;
  size_t total = 0, n, counts[2] = {0, 0};
  (void)unused;
  for (;;) {
    CHECK(cpm_fd_read(reader_context, read_end, bytes, sizeof(bytes), &n) == CPM_OK);
    if (!n) break;
    for (size_t i = 0; i < n; ++i, ++total) {
      if (!(total % 64)) {
        record_byte = bytes[i];
        CHECK(record_byte == 'a' || record_byte == 'b');
        ++counts[record_byte == 'a' ? 0 : 1];
      }
      CHECK(bytes[i] == record_byte);
    }
  }
  CHECK(total == 2048 && counts[0] == 16 && counts[1] == 16);
  CHECK(cpm_fd_close(reader_context, read_end) == CPM_OK);
  return NULL;
}
static void *interrupted(void *unused) {
  size_t n; char ch;
  (void)unused;
  CHECK(cpm_fd_read(reader_context, read_end, &ch, 1, &n) == CPM_INTERRUPTED && !n);
  return NULL;
}
static void *interruptor(void *unused) {
  (void)unused;
  CHECK(cpm_thread_state(blocked) == CPM_THREAD_WAIT_IO);
  CHECK(cpm_thread_interrupt_io(scheduler, blocked) == CPM_OK);
  return NULL;
}
int main(int argc, char **argv) {
  cpm_context root;
  cpm_process *reader, *writer;
  cpm_thread *a, *b;
  int ends[2], output[2];
  const cpm_task_arch *arch = cpm_task_arch_hosted();
#ifdef CPM_HAVE_NATIVE_CONTEXT
  if (argc > 1 && !strcmp(argv[1], "native")) arch = cpm_task_arch_native();
#else
  (void)argc; (void)argv;
#endif
  CHECK(cpm_host_init(&root, ".") == CPM_OK);
  CHECK(cpm_vfs_enable(&root) == CPM_OK);
  CHECK(cpm_fd_initialize(&root) == CPM_OK);
  snapshot(&root);
  allocator = root.platform.allocate;
  root.platform.allocate = fault_allocate;
  for (unsigned i = 1; i <= 6; ++i) {
    fail_at = i; output[0] = output[1] = -9;
    CHECK(cpm_fd_pipe(&root, CPM_PIPE_BUF, 0, output) == CPM_NOMEM);
    CHECK(output[0] == -9 && output[1] == -9);
  }
  fail_at = 0; root.platform.allocate = allocator;
  CHECK(cpm_fd_pipe(&root, CPM_PIPE_BUF, 0, ends) == CPM_OK && ends[0] == 3 && ends[1] == 4);
  CHECK(cpm_fd_close(&root, ends[0]) == CPM_OK && cpm_fd_close(&root, ends[1]) == CPM_OK);
  {
    cpm_context source; int retained; size_t n; char bytes[8];
    CHECK(cpm_host_init(&source, ".") == CPM_OK);
    CHECK(cpm_vfs_enable(&source) == CPM_OK);
    CHECK(cpm_fd_initialize(&source) == CPM_OK);
    CHECK(cpm_fd_pipe(&source, CPM_PIPE_BUF, 0, ends) == CPM_OK);
    CHECK(cpm_fd_write(&source, ends[1], "alive", 5, &n) == CPM_OK && n == 5);
    CHECK(cpm_fd_send_pipe(&source, ends[0], &root, 0, 0, &retained) == CPM_OK);
    cpm_destroy(&source);
    CHECK(cpm_fd_read(&root, retained, bytes, sizeof(bytes), &n) == CPM_OK && n == 5 && !memcmp(bytes, "alive", 5));
    CHECK(cpm_fd_read(&root, retained, bytes, sizeof(bytes), &n) == CPM_OK && !n);
    CHECK(cpm_fd_close(&root, retained) == CPM_OK);
  }
  CHECK(cpm_scheduler_create(&root, arch, &scheduler) == CPM_OK);
  CHECK(cpm_process_create(scheduler, &root, 1000, 100, &reader) == CPM_OK);
  CHECK(cpm_process_create(scheduler, &root, 1000, 100, &writer) == CPM_OK);
  reader_context = cpm_process_context(reader); writer_context = cpm_process_context(writer);
  CHECK(cpm_scheduler_bind_io(scheduler, reader_context) == CPM_OK);
  CHECK(cpm_scheduler_bind_io(scheduler, writer_context) == CPM_OK);
  CHECK(cpm_fd_pipe(reader_context, CPM_PIPE_BUF, 0, ends) == CPM_OK);
  read_end = ends[0];
  CHECK(cpm_fd_send_pipe(reader_context, ends[1], writer_context, 0, 0, &write_end) == CPM_OK);
  CHECK(cpm_fd_close(reader_context, ends[1]) == CPM_OK);
  CHECK(cpm_thread_create(reader, consume, NULL, 65536, 1, &a) == CPM_OK);
  CHECK(cpm_thread_create(writer, produce, NULL, 65536, 2, &b) == CPM_OK);
  CHECK(cpm_scheduler_run(scheduler) == CPM_OK && finished);
  CHECK(cpm_thread_join(scheduler, a, NULL) == CPM_OK);
  CHECK(cpm_thread_join(scheduler, b, NULL) == CPM_OK);
  {
    record_writer wa, wb; cpm_thread *third;
    CHECK(cpm_fd_pipe(reader_context, CPM_PIPE_BUF, 0, ends) == CPM_OK);
    read_end = ends[0];
    CHECK(cpm_fd_send_pipe(reader_context, ends[1], writer_context, 0, 0, &wa.fd) == CPM_OK);
    CHECK(cpm_fd_dup(writer_context, wa.fd, 0, 0, &wb.fd) == CPM_OK);
    CHECK(cpm_fd_close(reader_context, ends[1]) == CPM_OK);
    wa.byte = 'a'; wb.byte = 'b';
    CHECK(cpm_thread_create(reader, consume_records, NULL, 65536, 5, &a) == CPM_OK);
    CHECK(cpm_thread_create(writer, produce_records, &wa, 65536, 5, &b) == CPM_OK);
    CHECK(cpm_thread_create(writer, produce_records, &wb, 65536, 5, &third) == CPM_OK);
    CHECK(cpm_scheduler_run(scheduler) == CPM_OK);
    CHECK(cpm_thread_join(scheduler, a, NULL) == CPM_OK);
    CHECK(cpm_thread_join(scheduler, b, NULL) == CPM_OK);
    CHECK(cpm_thread_join(scheduler, third, NULL) == CPM_OK);
  }
  CHECK(cpm_fd_pipe(reader_context, CPM_PIPE_BUF, 0, ends) == CPM_OK);
  read_end = ends[0];
  CHECK(cpm_thread_create(reader, interrupted, NULL, 65536, 1, &blocked) == CPM_OK);
  CHECK(cpm_thread_create(reader, interruptor, NULL, 65536, 2, &b) == CPM_OK);
  CHECK(cpm_scheduler_run(scheduler) == CPM_OK);
  CHECK(cpm_thread_join(scheduler, blocked, NULL) == CPM_OK);
  CHECK(cpm_thread_join(scheduler, b, NULL) == CPM_OK);
  CHECK(cpm_fd_close(reader_context, ends[0]) == CPM_OK);
  CHECK(cpm_fd_close(reader_context, ends[1]) == CPM_OK);
  CHECK(cpm_scheduler_destroy(scheduler) == CPM_OK);
  cpm_destroy(&root);
  return 0;
}
