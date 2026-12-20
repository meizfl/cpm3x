/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CPM3X_IMAGE_H
#define CPM3X_IMAGE_H
#include "cpm3x.h"
typedef int (*cpm_image_resolver)(void *, const char *, uintptr_t *);
typedef struct {
  void *allocation;
  uintptr_t entry;
  size_t bytes;
} cpm_image;
/* Native x86_64 flat ABI, ELF64 ET_REL. No ISA emulation or Linux ABI.
 * These trusted executables share kernel memory; no protection is implied. */
int cpm_image_decode(const void *, size_t, cpm_image_resolver, void *,
                     cpm_image *);
int cpm_image_load(cpm_context *, const char *native_path, cpm_image_resolver,
                   void *, cpm_image *);
void cpm_image_destroy(cpm_image *);
#endif
