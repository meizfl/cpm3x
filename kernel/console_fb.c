/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x_fb.h"
/* Original small 5x7 glyphs; C99 rendering has no architecture dependence. */
static const cpm_u8 glyphs[36][7] = {
    {14, 17, 17, 31, 17, 17, 17}, {30, 17, 17, 30, 17, 17, 30},
    {14, 17, 16, 16, 16, 17, 14}, {30, 17, 17, 17, 17, 17, 30},
    {31, 16, 16, 30, 16, 16, 31}, {31, 16, 16, 30, 16, 16, 16},
    {14, 17, 16, 23, 17, 17, 15}, {17, 17, 17, 31, 17, 17, 17},
    {14, 4, 4, 4, 4, 4, 14},      {7, 2, 2, 2, 18, 18, 12},
    {17, 18, 20, 24, 20, 18, 17}, {16, 16, 16, 16, 16, 16, 31},
    {17, 27, 21, 21, 17, 17, 17}, {17, 25, 21, 19, 17, 17, 17},
    {14, 17, 17, 17, 17, 17, 14}, {30, 17, 17, 30, 16, 16, 16},
    {14, 17, 17, 17, 21, 18, 13}, {30, 17, 17, 30, 20, 18, 17},
    {15, 16, 16, 14, 1, 1, 30},   {31, 4, 4, 4, 4, 4, 4},
    {17, 17, 17, 17, 17, 17, 14}, {17, 17, 17, 17, 17, 10, 4},
    {17, 17, 17, 21, 21, 27, 17}, {17, 17, 10, 4, 10, 17, 17},
    {17, 17, 10, 4, 4, 4, 4},     {31, 1, 2, 4, 8, 16, 31},
    {14, 17, 19, 21, 25, 17, 14}, {4, 12, 4, 4, 4, 4, 14},
    {14, 17, 1, 2, 4, 8, 31},     {30, 1, 1, 14, 1, 1, 30},
    {2, 6, 10, 18, 31, 2, 2},     {31, 16, 16, 30, 1, 1, 30},
    {14, 16, 16, 30, 17, 17, 14}, {31, 1, 2, 4, 8, 8, 8},
    {14, 17, 17, 14, 17, 17, 14}, {14, 17, 17, 15, 1, 1, 14}};
static unsigned row(unsigned char ch, unsigned y) {
  if (ch >= 'a' && ch <= 'z')
    ch = (unsigned char)(ch - 'a' + 'A');
  if (ch >= 'A' && ch <= 'Z')
    return glyphs[ch - 'A'][y];
  if (ch >= '0' && ch <= '9')
    return glyphs[26 + ch - '0'][y];
  switch (ch) {
  case '.':
    return y == 6 ? 4 : 0;
  case ':':
    return y == 2 || y == 5 ? 4 : 0;
  case '/':
    return 1U << (y < 5 ? y : 4);
  case '-':
    return y == 3 ? 14 : 0;
  case '_':
    return y == 6 ? 31 : 0;
  case '=':
    return y == 2 || y == 4 ? 31 : 0;
  case '>':
    return y < 4 ? 1U << (3 - y) : y < 7 ? 1U << (y - 3) : 0;
  case '[':
    return y == 0 || y == 6 ? 14 : 8;
  case ']':
    return y == 0 || y == 6 ? 14 : 2;
  case '?':
    return y == 0 ? 14 : y == 1 ? 17 : y == 2 ? 2 : y == 3 || y == 5 ? 4 : 0;
  case '!':
    return y < 4 || y == 6 ? 4 : 0;
  case '(':
    return y == 0 || y == 6 ? 2 : 4;
  case ')':
    return y == 0 || y == 6 ? 8 : 4;
  case ',':
    return y > 4 ? 4U << (y - 5) : 0;
  case '*':
    return y == 2 ? 21 : y == 3 ? 14 : y == 4 ? 21 : 0;
  default:
    return 0;
  }
}
int cpm_fb_init(cpm_framebuffer *fb, volatile uint32_t *pixels, size_t w,
                size_t h, size_t pitch) {
  size_t i;
  if (!fb || !pixels || w < 12 || h < 16 || pitch < w || h > SIZE_MAX / pitch ||
      h * pitch > SIZE_MAX / sizeof(*pixels))
    return CPM_INVALID;
  fb->pixels = pixels;
  fb->width = w;
  fb->height = h;
  fb->pitch = pitch;
  fb->x = fb->y = 0;
  for (i = 0; i < h * pitch; ++i)
    pixels[i] = 0;
  return CPM_OK;
}
static void put(cpm_framebuffer *fb, unsigned char ch) {
  size_t x, y, i;
  if (ch == '\r') {
    fb->x = 0;
    return;
  }
  if (ch == '\n') {
    fb->x = 0;
    ++fb->y;
  } else if (ch == 8) {
    if (fb->x)
      --fb->x;
    else
      return;
    ch = ' ';
  } else if (ch < 32)
    return;
  if (fb->x >= fb->width / 12) {
    fb->x = 0;
    ++fb->y;
  }
  if (fb->y >= fb->height / 16) {
    for (i = 0; i < (fb->height - 16) * fb->pitch; ++i)
      fb->pixels[i] = fb->pixels[i + 16 * fb->pitch];
    for (; i < fb->height * fb->pitch; ++i)
      fb->pixels[i] = 0;
    --fb->y;
  }
  if (ch == '\n')
    return;
  for (y = 0; y < 16; ++y)
    for (x = 0; x < 12; ++x)
      fb->pixels[(fb->y * 16 + y) * fb->pitch + fb->x * 12 + x] =
          (y < 14 && x < 10 &&
           (row(ch, (unsigned)(y / 2)) & (1U << (4 - x / 2))))
              ? UINT32_C(0xe0e0e0)
              : 0;
  ++fb->x;
}
int cpm_fb_write(cpm_framebuffer *fb, const void *data, size_t size) {
  const unsigned char *p = data;
  if (!fb || !fb->pixels || (size && !data))
    return CPM_INVALID;
  while (size--)
    put(fb, *p++);
  return CPM_OK;
}
