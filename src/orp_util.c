/*
 * Orpheus TTS - small portable helpers.
 */
#include <stdlib.h>
#include <string.h>
#include "orp_int.h"

orp_s32 orp_div(orp_s32 a, orp_s32 b)
{
  orp_s32 q;
  int neg = 0;
  orp_u32 ua, ub;
  if (a < 0) { ua = (orp_u32)0 - (orp_u32)a; neg = !neg; } else ua = (orp_u32)a;
  if (b < 0) { ub = (orp_u32)0 - (orp_u32)b; neg = !neg; } else ub = (orp_u32)b;
  q = (orp_s32)(ua / ub);
  return neg ? -q : q;
}

orp_s32 orp_mod(orp_s32 a, orp_s32 b)
{
  return a - orp_div(a, b) * b;
}

void *orp_alloc(size_t n)
{
  void *p = malloc(n ? n : 1);
  if (p) memset(p, 0, n ? n : 1);
  return p;
}

void *orp_grow(void *p, size_t oldn, size_t newn)
{
  unsigned char *q;
  if (newn <= oldn && p) return p;
  q = (unsigned char *)realloc(p, newn ? newn : 1);
  if (!q) return NULL;
  if (newn > oldn) memset(q + oldn, 0, newn - oldn);
  return q;
}

void orp_free(void *p) { free(p); }

orp_s16 orp_s16_wrap(orp_u32 x)
{
  x &= 0xffffU;
  return (orp_s16)(x & 0x8000U ? (orp_s32)x - 0x10000L : (orp_s32)x);
}
