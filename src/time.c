/* SPDX-License-Identifier: GPL-3.0-only */
#include "cpm3x.h"

static int leap(int y) { return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0); }
static unsigned month_days(int y, unsigned m)
{
    static const cpm_u8 lengths[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    return (unsigned)lengths[m - 1] + (m == 2 && leap(y) ? 1U:0U);
}
/* Arithmetic uses explicit 32-bit operands: int may be only 16 bits. */
static int32_t before_year(int y)
{
    int32_t n = (int32_t)y - 1;
    return n * INT32_C(365) + n / 4 - n / 100 + n / 400;
}
int cpm_time_from_date(const cpm_date *d, cpm_time *t)
{
    unsigned m;
    int32_t days;
    if (!d || !t || d->year < 1 || d->year > 9999 || d->month < 1 ||
        d->month > 12 || d->day < 1 || d->day > month_days(d->year,d->month) ||
        d->hour > 23 || d->minute > 59 || d->second > 59) return -1;
    days = before_year(d->year) - before_year(1970) + (int32_t)d->day - 1;
    for (m = 1; m < d->month; ++m) days += (int32_t)month_days(d->year,m);
    t->days = days;
    t->seconds = (cpm_u32)d->hour * UINT32_C(3600) + (cpm_u32)d->minute * UINT32_C(60) + d->second;
    return 0;
}
int cpm_time_to_date(const cpm_time *t, cpm_date *d)
{
    int lo = 1, hi = 9999, y;
    int32_t absolute, rem;
    unsigned m;
    if (!t || !d || t->seconds >= 86400UL || t->days < -719162L ||
        t->days > 2932896L) return -1;
    absolute = t->days + before_year(1970);
    while (lo < hi) {
        y = lo + (hi - lo + 1) / 2;
        if (before_year(y) <= absolute) lo = y; else hi = y - 1;
    }
    rem = absolute - before_year(lo);
    for (m = 1; rem >= (int32_t)month_days(lo,m); ++m)
        rem -= (int32_t)month_days(lo,m);
    d->year = lo; d->month = m; d->day = (unsigned)rem + 1;
    d->hour = (unsigned)(t->seconds / 3600UL);
    d->minute = (unsigned)(t->seconds / 60UL % 60UL);
    d->second = (unsigned)(t->seconds % 60UL);
    return 0;
}
static cpm_u8 bcd(unsigned n) { return (cpm_u8)((n / 10) * 16 + n % 10); }
static int unbcd(cpm_u8 n)
{ return (n & 15) > 9 || (n >> 4) > 9 ? -1 : (n >> 4) * 10 + (n & 15); }
int cpm_time_to_legacy(const cpm_time *t, cpm_u8 out[5])
{
    cpm_date d;
    int32_t day;
    if (!out || cpm_time_to_date(t,&d)) return -1;
    /* CP/M day 1 = 1978-01-01; 16-bit field ends in 2157. Reject overflow. */
    day = t->days - INT32_C(2921);
    if (day < 1 || day > 65535L) return -1;
    out[0] = (cpm_u8)day; out[1] = (cpm_u8)((cpm_u32)day >> 8);
    out[2] = bcd(d.hour); out[3] = bcd(d.minute); out[4] = bcd(d.second);
    return 0;
}
int cpm_time_from_legacy(const cpm_u8 in[5], cpm_time *t)
{
    int h, m, s;
    cpm_u32 day;
    if (!in || !t) return -1;
    day = in[0] | ((cpm_u32)in[1] << 8);
    h = unbcd(in[2]); m = unbcd(in[3]); s = unbcd(in[4]);
    if (!day || h < 0 || h > 23 || m < 0 || m > 59 || s < 0 || s > 59) return -1;
    t->days = (int32_t)day + INT32_C(2921);
    t->seconds = (cpm_u32)h * UINT32_C(3600) + (cpm_u32)m * UINT32_C(60) + (unsigned)s;
    return 0;
}
void cpm_time_encode(const cpm_time *t, cpm_u8 out[8])
{
    cpm_u32 day = (cpm_u32)t->days;
    unsigned i;
    for (i = 0; i < 4; ++i) {
        out[i] = (cpm_u8)(day >> (i * 8));
        out[i + 4] = (cpm_u8)(t->seconds >> (i * 8));
    }
}
int cpm_time_decode(const cpm_u8 in[8], cpm_time *t)
{
    cpm_u32 day = 0, sec = 0;
    cpm_time value;
    cpm_date d;
    unsigned i;
    if (!in || !t) return -1;
    for (i = 0; i < 4; ++i) {
        day |= (cpm_u32)in[i] << (8 * i);
        sec |= (cpm_u32)in[i + 4] << (8 * i);
    }
    /* Avoid implementation-defined out-of-range unsigned-to-signed casts. */
    value.days = day <= INT32_MAX ? (int32_t)day : -1 - (int32_t)(UINT32_MAX - day);
    value.seconds = sec;
    if (cpm_time_to_date(&value,&d)) return -1;
    *t = value;
    return 0;
}
