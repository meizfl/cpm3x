/* SPDX-License-Identifier: GPL-3.0-only */
/* Page-table construction is C, compiled for the 32-bit bootstrap ABI. */
#include <stdint.h>
#define BOOT_DATA __attribute__((section(".boot.bss"), aligned(4096)))
static uint64_t pml4[512] BOOT_DATA;
static uint64_t pdpt[512] BOOT_DATA;
static uint64_t directories[2048] BOOT_DATA;
static const uint64_t descriptors[3]
    __attribute__((section(".boot.rodata"))) = {0, UINT64_C(0x00af9a000000ffff),
                                                UINT64_C(0x00cf92000000ffff)};
struct __attribute__((packed)) gdt_pointer {
  uint16_t limit;
  uint32_t address;
};
struct gdt_pointer cpm_boot_gdt __attribute__((section(".boot.data")));
unsigned char cpm_boot_stack[65536]
    __attribute__((section(".boot.bss"), aligned(16)));
uint32_t __attribute__((section(".boot.text"))) cpm_bootstrap_paging(void) {
  unsigned i;
  pml4[0] = pml4[511] = (uint32_t)(uintptr_t)pdpt | 3U;
  pdpt[510] = (uint32_t)(uintptr_t)directories | 3U;
  for (i = 0; i < 4; ++i)
    pdpt[i] = (uint32_t)(uintptr_t)(directories + i * 512) | 3U;
  for (i = 0; i < 2048; ++i)
    directories[i] = ((uint64_t)i << 21) | 0x83;
  cpm_boot_gdt.limit = sizeof(descriptors) - 1;
  cpm_boot_gdt.address = (uint32_t)(uintptr_t)descriptors;
  return (uint32_t)(uintptr_t)pml4;
}
