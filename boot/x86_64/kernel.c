/* SPDX-License-Identifier: GPL-3.0-only */
#define _GNU_SOURCE 1
#define _DEFAULT_SOURCE 1
#define _POSIX_C_SOURCE 200809L
/* Native PC board adapter. Kernel/BDOS/VFS policy is shared C99. */
#include "kernel.h"
#include "cpm3x_ext4.h"
#include "cpm3x_fb.h"
#include "cpm3x_task.h"
#include "cpm3x_vfs.h"
#include "cpm3x_newlib.h"
#include "cpm3x_posix.h"
#include "cpm3x_identity.h"
#include "cpm3x_program.h"
#include "cpm3x_tty.h"
#include <signal.h>
#include <fcntl.h>
#include <poll.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
extern uint8_t cpm_arch_in8(uint16_t);
extern void cpm_arch_out8(uint16_t, uint8_t);
extern void cpm_arch_halt(void);
static unsigned char *heap_start, *heap_end, *heap_break, *image;
static size_t image_size;
static int uefi;
static unsigned century_register;
static cpm_framebuffer screen;
static uint32_t u32(const void *p) {
  uint32_t n;
  memcpy(&n, p, 4);
  return n;
}
static uint64_t u64(const void *p) {
  uint64_t n;
  memcpy(&n, p, 8);
  return n;
}
static void serial_put(unsigned char ch) {
  unsigned n = 100000;
  while (!(cpm_arch_in8(0x3fd) & 0x20) && n--) {
  }
  cpm_arch_out8(0x3f8, ch);
}
void cpm_pc_putc(unsigned char ch) {
  if (ch == '\n')
    serial_put('\r');
  serial_put(ch);
  if (screen.pixels)
    (void)cpm_fb_write(&screen, &ch, 1);
}
int cpm_pc_getc(int blocking) {
  static int shift,control;
  static const char keys[] =
      "\0\x1b"
      "1234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
  do {
    if (cpm_arch_in8(0x3fd) & 1)
      return cpm_arch_in8(0x3f8);
    if (cpm_arch_in8(0x64) & 1) {
      unsigned scan = cpm_arch_in8(0x60);
      if(scan==29)control=1;
      else if(scan==157)control=0;
      else if (scan == 42 || scan == 54)
        shift = 1;
      else if (scan == 170 || scan == 182)
        shift = 0;
      else if (scan < sizeof(keys) && keys[scan]) {
        unsigned char ch = (unsigned char)keys[scan];
        if (shift && ch >= 'a' && ch <= 'z')
          ch = (unsigned char)(ch - 'a' + 'A');
        else if (shift && ch == ';')
          ch = ':';
        if(control && ch>=97 && ch<=122)ch=(unsigned char)(ch-96);
        else if(control && ch>=64 && ch<=95)ch=(unsigned char)(ch-64);
        return ch;
      }
    }
  } while (blocking);
  return -1;
}
static unsigned rtc(unsigned reg) {
  cpm_arch_out8(0x70, (uint8_t)(reg | 0x80));
  return cpm_arch_in8(0x71);
}
static unsigned decode(unsigned n, int binary) {
  return binary ? n : (n >> 4) * 10 + (n & 15);
}
int cpm_pc_clock(cpm_time *out) {
  cpm_date d;
  unsigned s, m, h, day, month, year, century, flags, tries = 100000;
  do {
    while ((rtc(10) & 128) && tries)
      --tries;
    if (!tries)
      return CPM_IO;
    s = rtc(0);
    m = rtc(2);
    h = rtc(4);
    day = rtc(7);
    month = rtc(8);
    year = rtc(9);
    century = century_register ? rtc(century_register) : 0;
    flags = rtc(11);
  } while (s != rtc(0) && --tries);
  if (!tries)
    return CPM_IO;
  int binary = (flags & 4) != 0, pm = (h & 128) != 0;
  d.second = decode(s, binary);
  d.minute = decode(m, binary);
  d.hour = decode(h & 127, binary);
  if (!(flags & 2)) {
    d.hour %= 12;
    if (pm)
      d.hour += 12;
  }
  d.day = decode(day, binary);
  d.month = decode(month, binary);
  century = decode(century, binary);
  year = decode(year, binary);
  if (century < 19 || century > 99)
    century = year >= 70 ? 19 : 20;
  d.year = (int)(century * 100 + year);
  return cpm_time_from_date(&d, out) ? CPM_RANGE : CPM_OK;
}
static unsigned encode(unsigned n, int binary) {
  return binary ? n : ((n / 10) << 4) | (n % 10);
}
static void rtc_write(unsigned reg, unsigned value) {
  cpm_arch_out8(0x70, (uint8_t)(reg | 0x80));
  cpm_arch_out8(0x71, (uint8_t)value);
}
static int clock_set(void *opaque, const cpm_time *time) {
  cpm_date d;
  unsigned tries = 100000, flags, hour, pm = 0;
  int binary;
  (void)opaque;
  if (!century_register)
    return CPM_UNSUPPORTED;
  if (cpm_time_to_date(time, &d))
    return CPM_RANGE;
  while ((rtc(10) & 128) && tries)
    --tries;
  if (!tries)
    return CPM_IO;
  flags = rtc(11);
  if (flags & 128)
    return CPM_BUSY;
  binary = (flags & 4) != 0;
  hour = d.hour;
  if (!(flags & 2)) {
    pm = hour >= 12 ? 128 : 0;
    hour %= 12;
    if (!hour)
      hour = 12;
  }
  rtc_write(11, flags | 128);
  rtc_write(0, encode(d.second, binary));
  rtc_write(2, encode(d.minute, binary));
  rtc_write(4, encode(hour, binary) | pm);
  rtc_write(7, encode(d.day, binary));
  rtc_write(8, encode(d.month, binary));
  rtc_write(9, encode((unsigned)d.year % 100, binary));
  rtc_write(century_register, encode((unsigned)d.year / 100, binary));
  rtc_write(6, (unsigned)((time->days % 7 + 11) % 7 + 1));
  rtc_write(11, flags);
  return CPM_OK;
}
void *cpm_pc_sbrk(ptrdiff_t amount) {
  unsigned char *old = heap_break;
  if (amount >= 0) {
    if ((size_t)amount > (size_t)(heap_end - heap_break)) {
      errno = ENOMEM;
      return (void *)-1;
    }
    heap_break += (size_t)amount;
  } else {
    size_t n = (size_t)(-(amount + 1)) + 1;
    if (n > (size_t)(heap_break - heap_start)) {
      errno = ENOMEM;
      return (void *)-1;
    }
    heap_break -= n;
  }
  return old;
}
void cpm_pc_halt(void) {
  cpm_arch_halt();
  for (;;) {
  }
}
static void *allocate(void *o, size_t n) {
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
static int output(void *o, const void *data, size_t n) {
  const unsigned char *p = data;
  (void)o;
  while (n--)
    cpm_pc_putc(*p++);
  return CPM_OK;
}
static int tty_input(void *opaque,cpm_u8 *byte,int blocking) {
  int n;(void)opaque;n=cpm_pc_getc(blocking);if(n<0)return CPM_AGAIN;*byte=(cpm_u8)n;return CPM_OK;
}
static int tty_output(void *opaque,const void *data,size_t size) {
  const unsigned char *p=data;(void)opaque;
  for(size_t i=0;i<size;++i){serial_put(p[i]);if(screen.pixels)(void)cpm_fb_write(&screen,p+i,1);}
  return CPM_OK;
}
static int tty_signal(void *opaque,int sig) { (void)opaque;return cpm_program_terminal_signal(sig); }
static int input(void *o, cpm_u8 *ch) {
  (void)o;
  *ch = (cpm_u8)cpm_pc_getc(1);
  return CPM_OK;
}
static int raw(void *o, cpm_u8 *ch, int blocking) {
  int n;
  (void)o;
  n = cpm_pc_getc(blocking);
  if (n < 0)
    return CPM_END;
  *ch = (cpm_u8)n;
  return CPM_OK;
}
static int ready(void *o, int *value) {
  (void)o;
  *value = (cpm_arch_in8(0x3fd) & 1) != 0 || (cpm_arch_in8(0x64) & 1) != 0;
  return CPM_OK;
}
static int clock_get(void *o, cpm_time *t) {
  (void)o;
  return cpm_pc_clock(t);
}
static int block_read(void *o, cpm_offset sector, cpm_u32 count, void *data) {
  uint64_t offset = (((uint64_t)sector.hi << 32) | sector.lo) * 512,
           n = (uint64_t)count * 512;
  (void)o;
  if (sector.hi > 0x7fffff || offset > image_size || n > image_size - offset)
    return CPM_RANGE;
  memcpy(data, image + (size_t)offset, (size_t)n);
  return CPM_OK;
}
static int block_write(void *o, cpm_offset sector, cpm_u32 count,
                       const void *data) {
  uint64_t offset = (((uint64_t)sector.hi << 32) | sector.lo) * 512,
           n = (uint64_t)count * 512;
  (void)o;
  if (sector.hi > 0x7fffff || offset > image_size || n > image_size - offset)
    return CPM_RANGE;
  memcpy(image + (size_t)offset, data, (size_t)n);
  return CPM_OK;
}
static int block_sync(void *o) {
  (void)o;
  return CPM_OK;
}
static int checksum(const unsigned char *p, size_t n) {
  unsigned sum = 0;
  while (n--)
    sum = (sum + *p++) & 255;
  return sum == 0;
}
static const unsigned char *acpi_table(uint64_t address) {
  const unsigned char *p;
  uint32_t length;
  if (!address || address > UINT64_C(0x100000000) - 36)
    return NULL;
  p = (const unsigned char *)(uintptr_t)address;
  length = u32(p + 4);
  if (length < 36 || length > 1024 * 1024 ||
      length > UINT64_C(0x100000000) - address)
    return NULL;
  return checksum(p, length) ? p : NULL;
}
static void discover_century(const unsigned char *rsdp, size_t bytes) {
  const unsigned char *root, *table;
  size_t stride = 4, length, i;
  uint64_t address;
  if (!rsdp || bytes < 20 || memcmp(rsdp, "RSD PTR ", 8) || !checksum(rsdp, 20))
    return;
  address = u32(rsdp + 16);
  if (rsdp[15] >= 2 && bytes >= 36) {
    length = u32(rsdp + 20);
    if (length < 36 || length > bytes || !checksum(rsdp, length))
      return;
    if (u64(rsdp + 24)) {
      address = u64(rsdp + 24);
      stride = 8;
    }
  }
  root = acpi_table(address);
  if (!root || memcmp(root, stride == 8 ? "XSDT" : "RSDT", 4))
    return;
  length = u32(root + 4);
  if ((length - 36) % stride)
    return;
  for (i = 36; i + stride <= length; i += stride) {
    table = acpi_table(stride == 8 ? u64(root + i) : u32(root + i));
    if (table && !memcmp(table, "FACP", 4) && u32(table + 4) >= 109) {
      unsigned reg = table[108];
      if (reg > 0 && reg < 128)
        century_register = reg;
      return;
    }
  }
}
extern unsigned char kernel_physical_end[];
static int parse_boot(uint32_t address) {
  const unsigned char *base = (const unsigned char *)(uintptr_t)address, *tag,
                      *map = NULL;
  uint32_t total = u32(base), size, type;
  uintptr_t used = (uintptr_t)kernel_physical_end;
  uint64_t best = 0, best_len = 0;
  const unsigned char *rsdp = NULL;
  size_t rsdp_bytes = 0;
  if (total < 16 || total > 0x1000000 || address > UINT32_MAX - total)
    return CPM_INVALID;
  if (used < address + total)
    used = address + total;
  for (size_t offset = 8; offset + 8 <= total;) {
    tag = base + offset;
    type = u32(tag);
    size = u32(tag + 4);
    if (size < 8 || size > total - offset)
      return CPM_CORRUPT;
    if (!type)
      break;
    if (type == 3 && size >= 16 && !image) {
      uint32_t start = u32(tag + 8), end = u32(tag + 12);
      if (end <= start)
        return CPM_CORRUPT;
      image = (unsigned char *)(uintptr_t)start;
      image_size = end - start;
      if (used < end)
        used = end;
    }
    if ((type == 14 && !rsdp) || type == 15) {
      rsdp = tag + 8;
      rsdp_bytes = size - 8;
    }
    if (type == 6)
      map = tag;
    if (type == 11 || type == 12)
      uefi = 1;
    if (type == 8 && size >= 38 && tag[28] == 32 && tag[29] == 1) {
      uint64_t fb = u64(tag + 8), pitch = u32(tag + 16) / 4,
               height = u32(tag + 24);
      if (fb < UINT64_C(0x100000000) && height * pitch <= SIZE_MAX / 4 &&
          height * pitch * 4 <= UINT64_C(0x100000000) - fb)
        (void)cpm_fb_init(&screen, (volatile uint32_t *)(uintptr_t)fb,
                          u32(tag + 20), (size_t)height, (size_t)pitch);
    }
    offset += (size + 7U) & ~7U;
  }
  if (!map || !image)
    return CPM_NOT_FOUND;
  uint32_t stride = u32(map + 8), map_size = u32(map + 4);
  if (stride < 24)
    return CPM_CORRUPT;
  for (size_t offset = 16; offset + stride <= map_size; offset += stride) {
    tag = map + offset;
    if (u32(tag + 16) != 1)
      continue;
    uint64_t start = u64(tag), length = u64(tag + 8), end;
    if (length > UINT64_MAX - start)
      continue;
    end = start + length;
    if (end > UINT64_C(0x100000000))
      end = UINT64_C(0x100000000);
    if (start < used)
      start = used;
    start = (start + 15) & ~UINT64_C(15);
    if (end > start && end - start > best_len) {
      best = start;
      best_len = end - start;
    }
  }
  if (best_len < 1024 * 1024)
    return CPM_NOMEM;
  discover_century(rsdp, rsdp_bytes);
  heap_start = heap_break = (unsigned char *)(uintptr_t)best;
  heap_end = heap_start + (size_t)best_len;
  return CPM_OK;
}
static cpm_scheduler *scheduler;
static unsigned task_count;
static void *probe(void *arg) {
  for (unsigned i = 0; i < 4; ++i) {
    task_count += (unsigned)(uintptr_t)arg;
    (void)cpm_thread_yield(scheduler);
  }
  return arg;
}
static int task_test(cpm_context *context) {
  cpm_process *p;
  cpm_thread *a, *b;
  void *result;
  int r;
  r = cpm_scheduler_create(context, cpm_task_arch_native(), &scheduler);
  if (!r)
    r = cpm_process_create(scheduler, context, 0, 0, &p);
  if (!r)
    r = cpm_thread_create(p, probe, (void *)1, 65536, 5, &a);
  if (!r)
    r = cpm_thread_create(p, probe, (void *)2, 65536, 5, &b);
  if (!r)
    r = cpm_scheduler_run(scheduler);
  if (!r)
    r = cpm_thread_join(scheduler, a, &result);
  if (!r && result != (void *)1)
    r = CPM_CORRUPT;
  if (!r)
    r = cpm_thread_join(scheduler, b, &result);
  if (!r && (result != (void *)2 || task_count != 12))
    r = CPM_CORRUPT;
  if (!r)
    r = cpm_scheduler_destroy(scheduler);
  return r;
}
/* Exercise the actual target libc, not the hosted adapter. */
static int file_test(cpm_context *context) {
  const char *path = "/tmp/LibcProbe.tmp";
  int fd = -1, alias = -1, r = CPM_OK;
  char text[8] = {0};
  struct stat st;
  FILE *stream = NULL;
  fd = open(path, O_CREAT | O_EXCL | O_RDWR, 0600);
  if (fd < 0) return CPM_IO;
  errno = 0;
  if (read(-1, text, 1) != -1 || errno != EBADF) r = CPM_CORRUPT;
  errno = 0;
  if (!r) {
    int nonblocking = open(path, O_WRONLY | O_NONBLOCK);
    if (nonblocking < 0 || !(fcntl(nonblocking, F_GETFL) & O_NONBLOCK)) r = CPM_CORRUPT;
    if (nonblocking >= 0 && close(nonblocking)) r = CPM_IO;
  }
  if (write(fd, "abcdef", 6) != 6 || lseek(fd, 0, SEEK_SET) != 0)
    r = CPM_IO;
  if (!r) {
    alias = dup(fd);
    if (alias < 0 || read(fd, text, 2) != 2 || memcmp(text, "ab", 2) ||
        read(alias, text, 2) != 2 || memcmp(text, "cd", 2))
      r = CPM_CORRUPT;
  }
  if (!r && (fcntl(alias, F_SETFD, FD_CLOEXEC) ||
             fcntl(alias, F_GETFD) != FD_CLOEXEC)) r = CPM_CORRUPT;
  if (!r && (lseek(fd, INT64_C(4294967313), SEEK_SET) != INT64_C(4294967313) ||
             write(alias, "Z", 1) != 1 || fstat(fd, &st) ||
             st.st_size != INT64_C(4294967314) || (st.st_mode & 0777) != 0600 ||
             !st.st_ino || st.st_nlink != 1 || st.st_mtime <= INT64_C(2147483647))) r = CPM_CORRUPT;
  if (!r && (ftruncate(fd, 6) || fsync(fd))) r = CPM_IO;
  if (alias >= 0 && close(alias) && !r) r = CPM_IO;
  if (close(fd) && !r) r = CPM_IO;
  if (!r) {
    stream = fopen(path, "r+");
    if (!stream) r = CPM_IO;
  }
  if (!r && (fread(text, 1, 6, stream) != 6 || memcmp(text, "abcdef", 6) ||
             fseek(stream, 0, SEEK_SET) || fwrite("newlib", 1, 6, stream) != 6 ||
             fflush(stream) || fseek(stream, 0, SEEK_SET) ||
             fread(text, 1, 6, stream) != 6 || memcmp(text, "newlib", 6)))
    r = CPM_CORRUPT;
  if (stream && fclose(stream) && !r) r = CPM_IO;
  if (!r) {
    struct timeval before, shifted;
    cpm_time saved = context->clock_delta;
    if (gettimeofday(&before, NULL)) r = CPM_IO;
    ++context->clock_delta.days;
    if (gettimeofday(&shifted, NULL)) r = CPM_IO;
    context->clock_delta = saved;
    if (!r && (shifted.tv_sec - before.tv_sec < 86400 ||
               shifted.tv_sec - before.tv_sec > 86402)) r = CPM_CORRUPT;
  }
  if (!r) r = cpm_remove(context, "A:/Temp/LibcProbe.tmp");
  return r;
}
static int append_test(cpm_context *context) {
  const char *path="/tmp/AppendProbe.tmp";int a=-1,b=-1,alias=-1,r=CPM_OK;
  char text[4];
  a=open(path,O_CREAT|O_EXCL|O_RDWR|O_APPEND,0600);
  if(a<0) return CPM_IO;
  b=open(path,O_WRONLY|O_APPEND);
  if(b<0 || write(a,"a",1)!=1 || lseek(b,0,SEEK_SET)!=0 || write(b,"b",1)!=1) r=CPM_IO;
  if(!r) {
    alias=dup(a);
    if(alias<0 || !(fcntl(a,F_GETFL)&O_APPEND) || fcntl(alias,F_SETFL,0) ||
       (fcntl(a,F_GETFL)&O_APPEND) || lseek(a,0,SEEK_SET)!=0 || write(alias,"Z",1)!=1 ||
       !(fcntl(b,F_GETFL)&O_APPEND) || fcntl(a,F_SETFL,O_APPEND) ||
       write(a,"c",1)!=1 || write(b,"d",1)!=1 || lseek(a,0,SEEK_SET)!=0 ||
       read(a,text,sizeof(text))!=4 || memcmp(text,"Zbcd",4)) r=CPM_CORRUPT;
  }
  if(alias>=0 && close(alias)) r=CPM_IO;
  if(b>=0 && close(b)) r=CPM_IO;
  if(close(a)) r=CPM_IO;
  if(!r) r=cpm_remove(context,"A:/Temp/AppendProbe.tmp");
  return r;
}
static int inode_lifetime_test(cpm_context *context) {
  const char *old = "A:/Temp/InodeOld.tmp", *moved = "A:/Temp/InodeMoved.tmp";
  int fd = open("/tmp/InodeOld.tmp", O_CREAT | O_EXCL | O_RDWR, 0600);
  int replacement = -1, r = CPM_OK;
  char text[4];
  cpm_time times[3] = {{0, 0}}, loaded[3];
  cpm_date date = {2100, 3, 1, 1, 2, 3};
  void *opaque = cpm_filesystem(&context->platform);
  if (fd < 0) return CPM_IO;
  if (write(fd, "old", 3) != 3) r = CPM_IO;
  if (!r) r = cpm_rename(context, old, moved);
  if (!r) {
    replacement = open("/tmp/InodeOld.tmp", O_CREAT | O_EXCL | O_RDWR, 0600);
    if (replacement < 0) r = CPM_IO;
  }
  if (replacement >= 0 && close(replacement)) r = CPM_IO;
  if (!r) r = cpm_time_from_date(&date, &times[0]);
  times[1] = times[2] = times[0];
  if (!r) r = context->platform.timestamps(opaque, old, times, 1);
  if (!r && write(fd, "!", 1) != 1) r = CPM_IO;
  if (close(fd)) r = CPM_IO;
  if (!r) r = context->platform.timestamps(opaque, old, loaded, 0);
  if (!r && (loaded[1].days != times[1].days || loaded[1].seconds != times[1].seconds))
    r = CPM_CORRUPT;
  if (!r) {
    fd = open("/tmp/InodeMoved.tmp", O_RDONLY);
    if (fd < 0) r = CPM_IO;
    else {
      struct stat st;
      if (unlink("/tmp/InodeMoved.tmp") || stat("/tmp/InodeMoved.tmp", &st) != -1 || errno != ENOENT ||
          fstat(fd, &st) || st.st_nlink != 0 ||
          read(fd, text, sizeof(text)) != 4 || memcmp(text, "old!", 4)) r = CPM_CORRUPT;
      if (close(fd)) r = CPM_IO;
    }
  }
  if (!r) r = cpm_remove(context, old);
  return r;
}
static int pipe_read_fd, pipe_write_fd;
static void *pipe_writer(void *argument) {
  char text[2000], tokens[] = "writer:state", cwd[16];
  int result = 0;
  (void)argument;
  for (size_t i = 0; i < sizeof(text); ++i) text[i] = (char)('a' + i % 23);
  if (!getcwd(cwd, sizeof(cwd)) || strcmp(cwd, "/var") ||
      !strtok(tokens, ":")) result = CPM_CORRUPT;
  if (read(-1, text, 1) != -1 || errno != EBADF) result = CPM_CORRUPT;
  if (cpm_thread_yield(scheduler) || errno != EBADF) result = CPM_CORRUPT;
  { char *next = strtok(NULL, ":"); if (!next || strcmp(next, "state")) result = CPM_CORRUPT; }
  if (!result && write(pipe_write_fd, text, sizeof(text)) != (ssize_t)sizeof(text)) result = CPM_IO;
  if (close(pipe_write_fd)) result = CPM_IO;
  return (void *)(uintptr_t)result;
}
static void *pipe_reader(void *argument) {
  char text[71], tokens[] = "reader:cursor", cwd[16];
  struct pollfd item = {pipe_read_fd, POLLIN, 0};
  size_t total = 0;
  int result = 0;
  (void)argument;
  if (!getcwd(cwd, sizeof(cwd)) || strcmp(cwd, "/usr") || !strtok(tokens, ":")) result = CPM_CORRUPT;
  if (open("/absent-bb-probe", O_RDONLY) != -1 || errno != ENOENT) result = CPM_CORRUPT;
  if (cpm_thread_yield(scheduler) || errno != ENOENT) result = CPM_CORRUPT;
  { char *next = strtok(NULL, ":"); if (!next || strcmp(next, "cursor")) result = CPM_CORRUPT; }
  if (!result && (poll(&item, 1, -1) != 1 || !(item.revents & POLLIN))) result = CPM_IO;
  while (!result) {
    ssize_t count = read(pipe_read_fd, text, sizeof(text));
    if (count < 0) { result = CPM_IO; break; }
    if (!count) break;
    for (size_t i = 0; i < (size_t)count; ++i)
      if (text[i] != (char)('a' + (total + i) % 23)) result = CPM_CORRUPT;
    total += (size_t)count;
  }
  if (!result && total != 2000) result = CPM_CORRUPT;
  if (close(pipe_read_fd)) result = CPM_IO;
  return (void *)(uintptr_t)result;
}
static int pipe_test(cpm_context *context) {
  cpm_process *reader, *writer;
  cpm_context *rc, *wc;
  cpm_thread *a, *b;
  void *result;
  int ends[2], nonblocking[2], r;
  struct pollfd item;
  char byte;
  struct stat st;
  if (pipe2(nonblocking, O_NONBLOCK | O_CLOEXEC)) return CPM_IO;
  item = (struct pollfd){nonblocking[0], POLLIN, 0};
  r = CPM_OK;
  if (poll(&item, 1, 0) != 0 || read(nonblocking[0], &byte, 1) != -1 || errno != EAGAIN ||
      fstat(nonblocking[0], &st) || !S_ISFIFO(st.st_mode) ||
      !(fcntl(nonblocking[1], F_GETFD) & FD_CLOEXEC)) r = CPM_CORRUPT;
  if (close(nonblocking[1])) r = CPM_IO;
  if (!r && (poll(&item, 1, 0) != 1 || !(item.revents & POLLHUP) ||
             read(nonblocking[0], &byte, 1) != 0)) r = CPM_CORRUPT;
  if (close(nonblocking[0])) r = CPM_IO;
  if (r) return r;
  r = cpm_scheduler_create(context, cpm_task_arch_native(), &scheduler);
  if (!r) r = cpm_newlib_attach_scheduler(scheduler);
  if (!r) r = cpm_process_create(scheduler, context, 0, 0, &reader);
  if (!r) r = cpm_process_create(scheduler, context, 0, 0, &writer);
  if (r) return r;
  rc = cpm_process_context(reader); wc = cpm_process_context(writer);
  r = cpm_posix_chdir(rc, "/usr");
  if (!r) r = cpm_posix_chdir(wc, "/var");
  if (!r) r = cpm_scheduler_bind_io(scheduler, rc);
  if (!r) r = cpm_scheduler_bind_io(scheduler, wc);
  if (!r) r = cpm_fd_pipe(rc, CPM_PIPE_BUF, 0, ends);
  if (r) return r;
  pipe_read_fd = ends[0];
  r = cpm_fd_send_pipe(rc, ends[1], wc, 0, 0, &pipe_write_fd);
  if (!r) r = cpm_fd_close(rc, ends[1]);
  if (!r) r = cpm_thread_create(reader, pipe_reader, NULL, 65536, 5, &a);
  if (!r) r = cpm_thread_create(writer, pipe_writer, NULL, 65536, 5, &b);
  if (!r) r = cpm_scheduler_run(scheduler);
  if (!r) r = cpm_thread_join(scheduler, a, &result);
  if (!r && result) r = (int)(uintptr_t)result;
  if (!r) r = cpm_thread_join(scheduler, b, &result);
  if (!r && result) r = (int)(uintptr_t)result;
  if (!r) r = cpm_scheduler_destroy(scheduler);
  return r;
}
static int namespace_error(const char *operation) {
  printf("POSIX probe %s failed: errno %d\n",operation,errno);return CPM_IO;
}
static int long_directory_test(cpm_context *parent) {
  cpm_context child;char label[401];DIR *directory=NULL;struct dirent *entry;
  int r,initialized=0,bound=0,found=0,restored;
  memset(label,'v',sizeof(label)-1);label[sizeof(label)-1]=0;
  r=cpm_init(&child,&parent->platform);initialized=!r;
  if(!r) r=cpm_mount(&child,"A","/");
  if(!r) r=cpm_mount(&child,label,"/");
  if(!r) r=cpm_vfs_enable(&child);
  if(!r) { r=cpm_newlib_bind(&child);bound=!r; }
  if(!r) {
    directory=opendir("/volumes");if(!directory) r=CPM_IO;
  }
  if(!r) {
    while((entry=readdir(directory))!=NULL)
      if(!strcmp(entry->d_name,label)) {
        if(entry->d_reclen<sizeof(struct dirent)+sizeof(label)) r=CPM_CORRUPT;
        ++found;
      }
    if(found!=1) r=CPM_CORRUPT;
  }
  if(directory && closedir(directory)) r=CPM_IO;
  if(bound) { restored=cpm_newlib_bind(parent);if(!r) r=restored; }
  if(initialized) cpm_destroy(&child);
  return r;
}
static int identity_test(cpm_context *parent) {
  cpm_context child;
  struct stat st;
  uid_t real, effective, saved;
  int fd = -1, created = -1, r = CPM_OK, initialized = 0, bound = 0;
  char text[8];
  if (mkdir("/tmp/UIDProbe", 0700)) return namespace_error("UID mkdir");
  fd = open("/tmp/UIDProbe/file", O_CREAT | O_EXCL | O_RDWR, 0600);
  if (fd < 0 || write(fd, "secret", 6) != 6) r = CPM_IO;
  if (fd >= 0 && close(fd)) r = CPM_IO;
  if (!r && (chown("/tmp/UIDProbe/file", 2000, 200) || chown("/tmp/UIDProbe", 2000, 200))) r = CPM_IO;
  if (!r) { r = cpm_init(&child, &parent->platform); initialized = !r; }
  if (!r) r = cpm_mount(&child, "A", "/");
  if (!r) r = cpm_vfs_enable(&child);
  if (!r) r = cpm_posix_initialize(&child);
  if (!r) r = cpm_identity_setresgid(&child, 200, 200, 200);
  if (!r) r = cpm_identity_setresuid(&child, 0, 2000, 0);
  if (!r) { r = cpm_newlib_bind(&child); bound = !r; }
  fd = -1;
  if (!r && (getresuid(&real, &effective, &saved) || real != 0 || effective != 2000 || saved != 0 ||
             getuid() != 0 || geteuid() != 2000 || getgid() != 200)) r = CPM_CORRUPT;
  if (!r) {
    fd = open("/tmp/UIDProbe/file", O_RDONLY);
    created = open("/tmp/UIDProbe/created", O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd < 0 || created < 0 || fstat(created, &st) || st.st_uid != 2000 || st.st_gid != 200) r = CPM_CORRUPT;
  }
  if (created >= 0 && close(created)) r = CPM_IO;
  if (!r && (chmod("/tmp/UIDProbe/file", 0400) || seteuid(0) || setuid(3000))) r = CPM_IO;
  if (!r) {
    int denied = open("/tmp/UIDProbe/file", O_RDONLY);
    if (denied >= 0 || errno != EACCES) r = CPM_CORRUPT;
    if (denied >= 0) close(denied);
    if (setuid(0) != -1 || errno != EPERM || geteuid() != 3000 ||
        read(fd, text, sizeof(text)) != 6 || memcmp(text, "secret", 6)) r = CPM_CORRUPT;
  }
  if (fd >= 0 && close(fd)) r = CPM_IO;
  if (bound) { int restore = cpm_newlib_bind(parent); if (!r) r = restore; }
  if (initialized) cpm_destroy(&child);
  if (!r && (unlink("/tmp/UIDProbe/file") || unlink("/tmp/UIDProbe/created") || rmdir("/tmp/UIDProbe"))) r = CPM_IO;
  return r;
}
static int replace_test(void) {
  const char *from = "/tmp/ReplaceFrom.tmp", *to = "/tmp/ReplaceTo.tmp";
  int a = -1, b = -1, r = CPM_OK;
  struct stat before, after, old;
  char text[8];
  a = open(from, O_CREAT | O_EXCL | O_RDWR, 0600);
  b = open(to, O_CREAT | O_EXCL | O_RDWR, 0600);
  if (a < 0 || b < 0) r = CPM_IO;
  if (!r && (write(a, "new", 3) != 3 || write(b, "old", 3) != 3 || fstat(a, &before))) r = CPM_IO;
  if (!r && (rename(from, to) || stat(to, &after) || after.st_ino != before.st_ino ||
             fstat(b, &old) || old.st_nlink != 0 || lseek(b, 0, SEEK_SET) != 0 ||
             read(b, text, sizeof(text)) != 3 || memcmp(text, "old", 3))) r = CPM_CORRUPT;
  if (a >= 0 && close(a)) r = CPM_IO;
  if (b >= 0 && close(b)) r = CPM_IO;
  if (!r && (stat(from, &after) != -1 || errno != ENOENT || unlink(to))) r = CPM_CORRUPT;
  return r;
}
static int namespace_test(cpm_context *context) {
  struct stat a,b;char cwd[80],target[80];int fd,r=CPM_OK,found=0;
  DIR *directory;struct dirent *entry;FILE *stream;
  if(stat("/bin",&a) || stat("/usr/bin",&b) || a.st_ino!=b.st_ino || a.st_dev!=b.st_dev)
    return CPM_CORRUPT;
  if(mkdir("/tmp/PosixProbe",0700)) return namespace_error("mkdir");
  if(chdir("/tmp/PosixProbe")) return namespace_error("chdir");
  if(!getcwd(cwd,sizeof(cwd)) || strcmp(cwd,"/tmp/PosixProbe")) return namespace_error("getcwd");
  stream=fopen("probe","w");if(!stream) return namespace_error("fopen");
  if(fwrite("posix ext4",1,10,stream)!=10) r=CPM_IO;
  if(fclose(stream)) r=CPM_IO;
  if(!r && rename("probe", "renamed")) r=namespace_error("rename missing target");
  if(!r && (stat("probe",&a)!=-1 || errno!=ENOENT)) r=CPM_CORRUPT;
  if(!r && rename("renamed", "probe")) r=CPM_IO;
  if(!r && symlink("/tmp/PosixProbe","/tmp/PosixLink")) r=namespace_error("symlink");
  if(!r && link("probe","alias")) r=namespace_error("link");
  if(!r && (stat("/tmp/PosixLink",&a) || !S_ISDIR(a.st_mode) ||
            lstat("/tmp/PosixLink",&b) || !S_ISLNK(b.st_mode) ||
            readlink("/tmp/PosixLink",target,sizeof(target))!=(ssize_t)(sizeof("/tmp/PosixProbe")-1) ||
            memcmp(target,"/tmp/PosixProbe",sizeof("/tmp/PosixProbe")-1))) r=CPM_CORRUPT;
  if(!r) {
    fd=open("/tmp/PosixLink/probe",O_RDONLY|O_NOFOLLOW);
    if(fd<0) r=namespace_error("open through link");
    else { if(fstat(fd,&a) || a.st_nlink!=2 || a.st_size!=10) r=CPM_CORRUPT;close(fd); }
  }
  if(!r) {
    directory=opendir("/tmp/PosixProbe");
    if(!directory) r=namespace_error("opendir");
    else {
      if(fstat(dirfd(directory),&a) || !S_ISDIR(a.st_mode)) r=CPM_CORRUPT;
      while((entry=readdir(directory))!=NULL)
        if(!strcmp(entry->d_name,"probe") || !strcmp(entry->d_name,"alias")) ++found;
      if(found!=2) r=CPM_CORRUPT;
      rewinddir(directory);
      if(telldir(directory)!=0 || !readdir(directory) || telldir(directory)!=1) r=CPM_CORRUPT;
      if(closedir(directory)) r=CPM_IO;
    }
  }
  if(chdir("/")) r=CPM_IO;
  if(!r && (rmdir("/tmp/PosixProbe")!=-1 || errno!=ENOTEMPTY)) r=CPM_CORRUPT;
  if(!r) r=cpm_remove(context,"A:/Temp/PosixProbe/probe");
  if(!r) r=cpm_remove(context,"A:/Temp/PosixProbe/alias");
  if(!r) r=cpm_remove(context,"A:/Temp/PosixLink");
  if(!r && rmdir("/tmp/PosixProbe")) r=CPM_IO;
  if(!r) r=long_directory_test(context);
  return r;
}
static int program_test(cpm_context *context) {
  static const struct { int argc,status;const char *args[5]; } cases[]={
    {3,0,{"busybox","echo","CPM3X BUSYBOX ELF PASS"}},
    {2,0,{"busybox","--list"}},
    {2,0,{"busybox","pwd"}},
    {3,0,{"busybox","cat","/volumes/A/System/Resources/Welcome.txt"}},
    {3,0,{"busybox","ls","/etc"}},
    {4,0,{"busybox","printf","%s\n","CPM3X BUSYBOX PRINTF PASS"}},
    {2,0,{"busybox","true"}},
    {2,1,{"busybox","false"}},
    {3,0,{"busybox","uname","-a"}},
    {4,0,{"busybox","sh","-c","uname -a; echo CPM3X-SH-PASS"}},
    {4,0,{"busybox","sh","-c","exec /bin/busybox.COM uname -a"}}
  };
  int r,status,pid;
  for(size_t i=0;i<sizeof(cases)/sizeof(cases[0]);++i) {
    status=-1;r=cpm_program_execute(NULL,context,"A:/System/Bin/busybox.COM",cases[i].argc,cases[i].args,&status);
    if(r || status!=cases[i].status){printf("BusyBox case %u: error %d status %d\n",(unsigned)i,r,status);return r?r:CPM_INVALID;}
  }
  puts("CPM3X BUSYBOX APPS PASS: echo cat pwd ls printf true false");
  const char *args[]={"native-app",NULL};
  r=cpm_program_execute(NULL,context,"A:/System/Bin/native-app.COM",1,args,&status);
  if(r || status)return r?r:CPM_INVALID;
  const char *exec_args[]={"native-app","exec"};
  r=cpm_program_execute(NULL,context,"A:/System/Bin/native-app.COM",2,exec_args,&status);
  if(r || status)return r?r:CPM_INVALID;
  const char *mutate_args[]={"native-app","mutate-argv","replacement"};
  r=cpm_program_execute(NULL,context,"A:/System/Bin/native-app.COM",3,mutate_args,&status);
  if(r || status)return r?r:CPM_INVALID;
  const char *term_args[]={"native-app","terminate"};
  r=cpm_program_execute(NULL,context,"A:/System/Bin/native-app.COM",2,term_args,&status);
  if(r || status!=128+SIGTERM)return r?r:CPM_INVALID;
  const char *suspend_args[]={"native-app","suspend"};
  r=cpm_program_spawn(context,"A:/System/Bin/native-app.COM",2,suspend_args,&pid);
  if(!r && cpm_program_wait(pid,&status)!=CPM_AGAIN)r=CPM_INVALID;
  if(!r)r=cpm_program_kill(pid,SIGUSR1);
  if(!r)r=cpm_program_wait(pid,&status);
  if(r || status)return r?r:CPM_INVALID;
  r=cpm_program_spawn(context,"A:/System/Bin/native-app.COM",1,args,&pid);
  if(!r)r=cpm_program_kill(pid,SIGSTOP);
  if(!r && cpm_program_wait(pid,&status)!=CPM_AGAIN)r=CPM_INVALID;
  if(!r)r=cpm_program_kill(pid,SIGCONT);
  if(!r)r=cpm_program_wait(pid,&status);
  if(r || status)return r?r:CPM_INVALID;
  if(cpm_program_kill(pid,0)!=CPM_NOT_FOUND)return CPM_INVALID;
  r=cpm_program_spawn(context,"A:/System/Bin/native-app.COM",1,args,&pid);
  if(!r)r=cpm_program_kill(pid,SIGSTOP);
  if(!r && cpm_program_wait(pid,&status)!=CPM_AGAIN)r=CPM_INVALID;
  if(!r)r=cpm_program_kill(pid,SIGKILL);
  if(!r)r=cpm_program_wait(pid,&status);
  if(r || status!=SIGKILL)return r?r:CPM_INVALID;
  puts("CPM3X PROCESS SIGNAL PASS: terminate, stop, continue, kill and reap");
  return CPM_OK;
}
void cpm_kernel_start(uint32_t magic, uint32_t information) {
  cpm_platform board = {0};
  cpm_block_device disk = {0};
  cpm_ext4 *filesystem = NULL;
  cpm_tty *terminal = NULL;
  cpm_context context;
  int r, initialized = 0;
  char *allocation;
  cpm_arch_out8(0x3f9, 0);
  cpm_arch_out8(0x3fb, 0x80);
  cpm_arch_out8(0x3f8, 1);
  cpm_arch_out8(0x3f9, 0);
  cpm_arch_out8(0x3fb, 3);
  cpm_arch_out8(0x3fa, 0xc7);
  cpm_arch_out8(0x3fc, 0x0b);
  if (magic != 0x36d76289) {
    output(NULL, "Bad Multiboot2 magic\n", 21);
    cpm_pc_halt();
  }
  r = parse_boot(information);
  if (r) {
    output(NULL, "Invalid boot data\n", 18);
    cpm_pc_halt();
  }
  printf("\nCPM3X own kernel x86_64 / GRUB Multiboot2 / %s\n",
         uefi ? "UEFI" : "BIOS");
  allocation = malloc(32);
  if (!allocation)
    cpm_pc_halt();
  memcpy(allocation, "newlib", 7);
  allocation = realloc(allocation, 128);
  if (!allocation || strcmp(allocation, "newlib") || strtod("3.5", NULL) != 3.5)
    cpm_pc_halt();
  free(allocation);
  {
    struct timeval now;
    cpm_time native;
    int64_t seconds;
    if (gettimeofday(&now, NULL) || cpm_pc_clock(&native))
      cpm_pc_halt();
    seconds = (int64_t)native.days * 86400 + native.seconds;
    if (llabs((long long)now.tv_sec - seconds) > 1)
      cpm_pc_halt();
  }
  puts("CPM3X LIBC PASS: target newlib "
       "malloc/realloc/strtod/stdio/gettimeofday64");
  board.allocate = allocate;
  board.resize = resize;
  board.release = release;
  board.console_read = input;
  board.console_write = output;
  board.console_ready = ready;
  board.console_raw_read = raw;
  board.execute = cpm_program_execute;
  board.execute_with_namespace = 1;
  board.clock_get = clock_get;
  board.clock_set = century_register ? clock_set : NULL;
  disk.sector_size = 512;
  disk.sector_count.lo = (cpm_u32)(image_size / 512);
  disk.read = block_read;
  disk.write = block_write;
  disk.sync = block_sync;
  r = cpm_ext4_mount(&board, &disk, 0, &filesystem);
  if (!r) {
    r = cpm_init(&context, &board);
    initialized = !r;
  }
  if (!r)
    r = cpm_mount(&context, "A", "/");
  if (!r)
    r = cpm_vfs_enable(&context);
  if (!r)
    r = task_test(&context);
  if (!r)
    puts("CPM3X TASKS PASS: native kernel stack switches");
  if (!r)
    r = cpm_newlib_bind(&context);
  if (!r)
    r = file_test(&context);
  if (!r)
    puts("CPM3X VFS LIBC PASS: descriptors, dup, 64-bit seek and stdio on ext4");
  if (!r)
    r = append_test(&context);
  if (!r)
    puts("CPM3X POSIX APPEND PASS: independent opens, dup and fcntl status flags");
  if (!r)
    r = inode_lifetime_test(&context);
  if (!r)
    puts("CPM3X OPEN INODE PASS: rename, replacement timestamps and unlink lifetime");
  if (!r)
    r = pipe_test(&context);
  if (!r)
    puts("CPM3X POSIX PIPES PASS: process endpoints, blocking poll and thread libc state");
  if (!r)
    r = replace_test();
  if (!r)
    puts("CPM3X POSIX RENAME PASS: atomic replacement and retained target inode");
  if (!r)
    r = identity_test(&context);
  if (!r)
    puts("CPM3X POSIX UID PASS: ownership, saved IDs, access checks and retained descriptors");
  if (!r)
    r = namespace_test(&context);
  if (!r)
    puts("CPM3X POSIX NAMESPACE PASS: aliases, cwd, links, stat and directory streams");
  if(!r) {
    cpm_tty_ops ops={NULL,tty_input,tty_output,tty_signal};
    r=cpm_tty_create(&context,&ops,&terminal);
    if(!r)r=cpm_fd_set_tty(&context,terminal);
  }
  if(!r)r=program_test(&context);
  if (!r) {
    const char *args[] = {"SUBMIT", "A:/System/Config/Startup.SUB"};
    r = cpm_command(&context, 2, args);
    if (r == CPM_NOT_FOUND)
      r = CPM_OK;
  }
  if (!r)
    r = cpm_shell(&context);
  printf("CPM3X stopped: %s\n", cpm_error_string(r));
  (void)fflush(NULL);
  (void)cpm_newlib_bind(NULL);
  if (initialized)
    cpm_destroy(&context);
  if(terminal)cpm_tty_destroy(terminal);
  if (filesystem)
    (void)cpm_ext4_unmount(filesystem);
  puts("CPM3X HALTED");
  cpm_pc_halt();
}
