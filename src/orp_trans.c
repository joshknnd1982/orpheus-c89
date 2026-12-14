/*
 * Orpheus TTS - x87 transcendental instructions.
 *
 * The x87 f2xm1 / fyl2x / fcos instructions are not correctly rounded on
 * real hardware.  The soft FPU computes the exact (correctly rounded)
 * result; the few inputs reached by the engine for which the hardware
 * result differs are listed in a table.
 */
#include "orp_eng.h"
#include "orp_trans_tab.h"

/* the table is sorted by (k0, k1, k2, b0, b1, b2); pc is unused (0) */

static int find(const OrpTransFix *t, unsigned n, int op, orp_f80 a, orp_f80 b, orp_f80 *r)
{
  unsigned lo = 0, hi = n;
  orp_u32 k0 = ((orp_u32)op << 16) | a.se, k1 = a.hi, k2 = a.lo;
  while (lo < hi) {
    unsigned m = (lo + hi) / 2;
    const OrpTransFix *f = &t[m];
    int c;
    if (f->k0 != k0) c = f->k0 < k0 ? -1 : 1;
    else if (f->k1 != k1) c = f->k1 < k1 ? -1 : 1;
    else if (f->k2 != k2) c = f->k2 < k2 ? -1 : 1;
    else if (f->b0 != b.se) c = f->b0 < b.se ? -1 : 1;
    else if (f->b1 != b.hi) c = f->b1 < b.hi ? -1 : 1;
    else if (f->b2 != b.lo) c = f->b2 < b.lo ? -1 : 1;
    else c = 0;
    if (c == 0) { r->se = (orp_u16)f->r0; r->hi = f->r1; r->lo = f->r2; return 1; }
    if (c < 0) lo = m + 1; else hi = m;
  }
  return 0;
}

orp_f80 orp_f2xm1(orp_f80 x)
{
  orp_f80 r, z = fx_zero();
  r = z;
  if (find(orp_trans_tab, ORP_TRANS_N, 1, x, z, &r)) return r;
  return fx_f2xm1(x);
}

orp_f80 orp_fyl2x(orp_f80 y, orp_f80 x)
{
  orp_f80 r = fx_zero();
  if (find(orp_trans_tab, ORP_TRANS_N, 2, x, y, &r)) return r;
  return fx_yl2x(y, x);
}

orp_f80 orp_fcos(orp_f80 x)
{
  orp_f80 r, z = fx_zero();
  r = z;
  if (find(orp_trans_tab, ORP_TRANS_N, 3, x, z, &r)) return r;
  return fx_cos(x);
}
