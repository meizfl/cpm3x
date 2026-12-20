/* SPDX-License-Identifier: GPL-3.0-only */
#include "check.h"
#include "cpm3x_image.h"
#include <stdlib.h>
#include <string.h>
static unsigned long long le(const unsigned char *p, unsigned n) {
  unsigned long long v = 0;
  for (unsigned i = 0; i < n; ++i)
    v |= (unsigned long long)p[i] << (8 * i);
  return v;
}
static int resolve(void *opaque, const char *name, uintptr_t *out) {
  CHECK(!strcmp(name, "external"));
  if (!opaque)
    return CPM_NOT_FOUND;
  *out = 1234;
  return CPM_OK;
}
int main(int argc, char **argv) {
  FILE *f;
  long length;
  unsigned char *raw, *copy;
  cpm_image image;
  CHECK(argc == 2);
  f = fopen(argv[1], "rb");
  CHECK(f && !fseek(f, 0, SEEK_END));
  length = ftell(f);
  CHECK(length > 64 && !fseek(f, 0, SEEK_SET));
  raw = malloc((size_t)length);
  copy = malloc((size_t)length);
  CHECK(raw && copy);
  CHECK(fread(raw, 1, (size_t)length, f) == (size_t)length);
  CHECK(!fclose(f));
  CHECK(cpm_image_decode(raw, (size_t)length, resolve, raw, &image) == CPM_OK &&
        image.entry && image.bytes);
  cpm_image_destroy(&image);
  CHECK(cpm_image_decode(raw, (size_t)length, resolve, NULL, &image) ==
            CPM_NOT_FOUND &&
        !image.allocation);
  for (size_t n = 0; n < (size_t)length; ++n) {
    CHECK(cpm_image_decode(raw, n, resolve, raw, &image) != CPM_OK &&
          !image.allocation);
  }
  memcpy(copy, raw, (size_t)length);
  copy[18] = 3;
  CHECK(cpm_image_decode(copy, (size_t)length, resolve, raw, &image) ==
        CPM_UNSUPPORTED);
  memcpy(copy, raw, (size_t)length);
  memset(copy + 40, 255, 8);
  CHECK(cpm_image_decode(copy, (size_t)length, resolve, raw, &image) ==
        CPM_CORRUPT);
  size_t table = (size_t)le(raw + 40, 8), count = (size_t)le(raw + 60, 2);
  int changed = 0;
  for (size_t i = 0; i < count; ++i) {
    const unsigned char *s = raw + table + i * 64;
    if (le(s + 4, 4) == 4 && le(s + 32, 8) >= 24) {
      memcpy(copy, raw, (size_t)length);
      memset(copy + (size_t)le(s + 24, 8), 255, 8);
      CHECK(cpm_image_decode(copy, (size_t)length, resolve, raw, &image) ==
                CPM_CORRUPT &&
            !image.allocation);
      changed = 1;
      break;
    }
  }
  CHECK(changed);
  free(copy);
  free(raw);
  return 0;
}
