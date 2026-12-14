/*
 * Orpheus TTS - bit exact software model of the x87 FPU (see orp_fp.h).
 * Only 32 bit integer arithmetic is used.
 */
#include "orp_fp.h"

OrpFpu orp_fpu = { 53 };

void orp_fpu_finit(void) { orp_fpu.pc = 64; }
void orp_fpu_set_pc(int bits) { orp_fpu.pc = bits; }

/* ------------------------------------------------------------------ */
/* 128 bit unsigned helpers, word 0 is the most significant            */
/* ------------------------------------------------------------------ */
typedef struct { orp_u32 w[4]; } u128;

static int u_iszero(const u128 *a) { return !(a->w[0] | a->w[1] | a->w[2] | a->w[3]); }

static void u_shr(u128 *a, orp_s32 n) /* sticky shift right */
{
  orp_u32 sticky = 0;
  if (n <= 0) return;
  if (n >= 128) {
    sticky = (a->w[0] | a->w[1] | a->w[2] | a->w[3]) != 0;
    a->w[0] = a->w[1] = a->w[2] = 0; a->w[3] = sticky;
    return;
  }
  while (n >= 32) {
    sticky |= a->w[3];
    a->w[3] = a->w[2]; a->w[2] = a->w[1]; a->w[1] = a->w[0]; a->w[0] = 0;
    n -= 32;
  }
  if (n) {
    sticky |= a->w[3] & ((1UL << n) - 1);
    a->w[3] = (a->w[3] >> n) | (a->w[2] << (32 - n));
    a->w[2] = (a->w[2] >> n) | (a->w[1] << (32 - n));
    a->w[1] = (a->w[1] >> n) | (a->w[0] << (32 - n));
    a->w[0] = a->w[0] >> n;
  }
  if (sticky) a->w[3] |= 1;
  a->w[0] &= 0xffffffffUL; a->w[1] &= 0xffffffffUL; a->w[2] &= 0xffffffffUL; a->w[3] &= 0xffffffffUL;
}

static void u_shl(u128 *a, orp_s32 n)
{
  if (n <= 0) return;
  while (n >= 32) {
    a->w[0] = a->w[1]; a->w[1] = a->w[2]; a->w[2] = a->w[3]; a->w[3] = 0;
    n -= 32;
  }
  if (n) {
    a->w[0] = ((a->w[0] << n) | (a->w[1] >> (32 - n))) & 0xffffffffUL;
    a->w[1] = ((a->w[1] << n) | (a->w[2] >> (32 - n))) & 0xffffffffUL;
    a->w[2] = ((a->w[2] << n) | (a->w[3] >> (32 - n))) & 0xffffffffUL;
    a->w[3] = (a->w[3] << n) & 0xffffffffUL;
  }
}

static int u_cmp(const u128 *a, const u128 *b)
{
  int i;
  for (i = 0; i < 4; i++) if (a->w[i] != b->w[i]) return a->w[i] < b->w[i] ? -1 : 1;
  return 0;
}

static orp_u32 u_add(u128 *r, const u128 *a, const u128 *b) /* returns carry */
{
  orp_u32 c = 0; int i;
  for (i = 3; i >= 0; i--) {
    orp_u32 s = (a->w[i] + b->w[i]) & 0xffffffffUL;
    orp_u32 c1 = s < a->w[i];
    orp_u32 s2 = (s + c) & 0xffffffffUL;
    orp_u32 c2 = s2 < s;
    r->w[i] = s2; c = c1 | c2;
  }
  return c;
}

static void u_sub(u128 *r, const u128 *a, const u128 *b) /* a >= b */
{
  orp_u32 br = 0; int i;
  for (i = 3; i >= 0; i--) {
    orp_u32 d = (a->w[i] - b->w[i]) & 0xffffffffUL;
    orp_u32 b1 = a->w[i] < b->w[i];
    orp_u32 d2 = (d - br) & 0xffffffffUL;
    orp_u32 b2 = d < br;
    r->w[i] = d2; br = b1 | b2;
  }
}

static int u_clz(const u128 *a)
{
  int i, n = 0;
  for (i = 0; i < 4; i++) {
    orp_u32 w = a->w[i];
    if (w) { while (!(w & 0x80000000UL)) { w <<= 1; n++; } return n; }
    n += 32;
  }
  return 128;
}

/* 32x32 -> 64 multiply */
static void mul32(orp_u32 a, orp_u32 b, orp_u32 *hi, orp_u32 *lo)
{
  orp_u32 al = a & 0xffff, ah = a >> 16, bl = b & 0xffff, bh = b >> 16;
  orp_u32 ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
  orp_u32 mid = (lh & 0xffff) + (hl & 0xffff) + (ll >> 16);
  *lo = ((ll & 0xffff) | (mid << 16)) & 0xffffffffUL;
  *hi = (hh + (lh >> 16) + (hl >> 16) + (mid >> 16)) & 0xffffffffUL;
}

/* full 128x128 -> top 128 bits (+ sticky) */
static void u_mul(u128 *r, const u128 *a, const u128 *b)
{
  orp_u32 acc[8];
  int i, j, k;
  for (i = 0; i < 8; i++) acc[i] = 0;
  for (i = 3; i >= 0; i--) {
    if (!a->w[i]) continue;
    for (j = 3; j >= 0; j--) {
      orp_u32 hi, lo, c;
      if (!b->w[j]) continue;
      mul32(a->w[i], b->w[j], &hi, &lo);
      k = i + j + 1;
      acc[k] = (acc[k] + lo) & 0xffffffffUL; c = acc[k] < lo;
      k--;
      { orp_u32 t = (acc[k] + hi) & 0xffffffffUL; orp_u32 c2 = t < hi; t = (t + c) & 0xffffffffUL; c2 |= (t < c); acc[k] = t; c = c2; }
      while (c && k > 0) { k--; acc[k] = (acc[k] + 1) & 0xffffffffUL; c = acc[k] == 0; }
    }
  }
  r->w[0] = acc[0]; r->w[1] = acc[1]; r->w[2] = acc[2]; r->w[3] = acc[3];
  if (acc[4] | acc[5] | acc[6] | acc[7]) r->w[3] |= 1;
}

/* ------------------------------------------------------------------ */
/* unpacked numbers: value = m * 2^(e - 127), m normalised (bit 127)   */
/* ------------------------------------------------------------------ */
enum { K_ZERO, K_NORM, K_INF, K_NAN };
typedef struct { int kind, sign; orp_s32 e; u128 m; } ufp;

static ufp unpack(orp_f80 a)
{
  ufp u;
  orp_s32 ex = a.se & 0x7fff;
  u.sign = (a.se >> 15) & 1;
  u.m.w[0] = a.hi; u.m.w[1] = a.lo; u.m.w[2] = 0; u.m.w[3] = 0;
  if (ex == 0x7fff) {
    u.kind = ((a.hi & 0x7fffffffUL) | a.lo) ? K_NAN : K_INF;
    u.e = 0;
    return u;
  }
  if (!(a.hi | a.lo)) { u.kind = K_ZERO; u.e = 0; return u; }
  u.kind = K_NORM;
  u.e = (ex ? ex : 1) - 16383;
  { int z = u_clz(&u.m); u_shl(&u.m, z); u.e -= z; }
  return u;
}

static orp_f80 mk(int sign, orp_u32 ex, orp_u32 hi, orp_u32 lo)
{
  orp_f80 r;
  r.hi = hi; r.lo = lo; r.se = (orp_u16)((sign ? 0x8000 : 0) | (ex & 0x7fff));
  return r;
}
static orp_f80 x_nan(void) { return mk(1, 0x7fff, 0xc0000000UL, 0); }  /* real indefinite */
static orp_f80 x_inf(int s) { return mk(s, 0x7fff, 0x80000000UL, 0); }
orp_f80 fx_zero(void) { return mk(0, 0, 0, 0); }
orp_f80 fx_one(void) { return mk(0, 16383, 0x80000000UL, 0); }

/* round a 128 bit significand to `bits` bits, nearest-even.  Returns 1 if
 * the significand overflowed to 2^128 (caller adjusts exponent). */
static int u_round(u128 *m, int bits)
{
  u128 half, mask, r;
  int i, wi, bi, carry = 0;
  int drop = 128 - bits;
  for (i = 0; i < 4; i++) { half.w[i] = 0; mask.w[i] = 0; }
  /* mask of dropped bits */
  for (i = 0; i < drop; i++) {
    int pos = 127 - (bits + i);         /* bit index from msb */
    (void)pos;
  }
  /* build masks */
  wi = bits / 32; bi = bits % 32;   /* first dropped bit is bit (bits) from msb */
  for (i = 0; i < 4; i++) {
    if (i < wi) mask.w[i] = 0;
    else if (i == wi) mask.w[i] = bi ? (0xffffffffUL >> bi) : 0xffffffffUL;
    else mask.w[i] = 0xffffffffUL;
  }
  if (wi < 4) half.w[wi] = 0x80000000UL >> bi;
  for (i = 0; i < 4; i++) r.w[i] = m->w[i] & mask.w[i];
  for (i = 0; i < 4; i++) m->w[i] &= ~mask.w[i] & 0xffffffffUL;
  {
    int c = u_cmp(&r, &half);
    int up = 0;
    if (c > 0) up = 1;
    else if (c == 0) {
      /* tie: round to even (lsb of kept part) */
      int lw = (bits - 1) / 32, lb = 31 - ((bits - 1) % 32);
      up = (m->w[lw] >> lb) & 1;
    }
    if (up) {
      u128 one;
      int lw = (bits - 1) / 32, lb = 31 - ((bits - 1) % 32);
      for (i = 0; i < 4; i++) one.w[i] = 0;
      one.w[lw] = 1UL << lb;
      carry = (int)u_add(m, m, &one);
    }
  }
  return carry;
}

/* pack to extended with precision bits, extended exponent range */
static orp_f80 pack(int sign, orp_s32 e, u128 m, int bits)
{
  int z;
  if (u_iszero(&m)) return mk(sign, 0, 0, 0);
  z = u_clz(&m); u_shl(&m, z); e -= z;
  if (e < -16382) {
    /* denormal: shift so that exponent is -16382 */
    orp_s32 sh = -16382 - e;
    u_shr(&m, sh);
    e = -16382;
    if (u_round(&m, bits)) { m.w[0] = 0x80000000UL; }
    if (!(m.w[0] & 0x80000000UL)) return mk(sign, 0, m.w[0], m.w[1]);
    return mk(sign, 1, m.w[0], m.w[1]);
  }
  if (u_round(&m, bits)) { m.w[0] = 0x80000000UL; m.w[1] = 0; e++; }
  if (e > 16383) return x_inf(sign);
  return mk(sign, (orp_u32)(e + 16383), m.w[0], m.w[1]);
}

/* ------------------------------------------------------------------ */
/* arithmetic                                                          */
/* ------------------------------------------------------------------ */
static orp_f80 add_core(orp_f80 a, orp_f80 b, int negb, int bits)
{
  ufp x = unpack(a), y = unpack(b);
  if (negb) y.sign ^= 1;
  if (x.kind == K_NAN || y.kind == K_NAN) return x_nan();
  if (x.kind == K_INF || y.kind == K_INF) {
    if (x.kind == K_INF && y.kind == K_INF && x.sign != y.sign) return x_nan();
    return x_inf(x.kind == K_INF ? x.sign : y.sign);
  }
  if (x.kind == K_ZERO && y.kind == K_ZERO) return mk(x.sign & y.sign, 0, 0, 0);
  if (x.kind == K_ZERO) return pack(y.sign, y.e, y.m, bits);
  if (y.kind == K_ZERO) return pack(x.sign, x.e, x.m, bits);
  /* make x the larger magnitude */
  if (y.e > x.e || (y.e == x.e && u_cmp(&y.m, &x.m) > 0)) { ufp t = x; x = y; y = t; }
  /* one guard bit of headroom */
  u_shr(&x.m, 1); u_shr(&y.m, 1);
  u_shr(&y.m, x.e - y.e);
  if (x.sign == y.sign) {
    u128 r; u_add(&r, &x.m, &y.m);
    return pack(x.sign, x.e + 1, r, bits);
  } else {
    u128 r; u_sub(&r, &x.m, &y.m);
    if (u_iszero(&r)) return mk(0, 0, 0, 0);
    return pack(x.sign, x.e + 1, r, bits);
  }
}

orp_f80 fx_add(orp_f80 a, orp_f80 b) { return add_core(a, b, 0, orp_fpu.pc); }
orp_f80 fx_sub(orp_f80 a, orp_f80 b) { return add_core(a, b, 1, orp_fpu.pc); }

static orp_f80 mul_core(orp_f80 a, orp_f80 b, int bits)
{
  ufp x = unpack(a), y = unpack(b);
  int s = x.sign ^ y.sign;
  u128 r;
  if (x.kind == K_NAN || y.kind == K_NAN) return x_nan();
  if (x.kind == K_INF || y.kind == K_INF) {
    if (x.kind == K_ZERO || y.kind == K_ZERO) return x_nan();
    return x_inf(s);
  }
  if (x.kind == K_ZERO || y.kind == K_ZERO) return mk(s, 0, 0, 0);
  u_mul(&r, &x.m, &y.m);
  return pack(s, x.e + y.e + 1, r, bits);
}
orp_f80 fx_mul(orp_f80 a, orp_f80 b) { return mul_core(a, b, orp_fpu.pc); }

/* a / b with 128 bit quotient (+sticky) */
static void u_div(u128 *q, const u128 *a, const u128 *b)
{
  /* a, b normalised.  Computes floor(a * 2^127 / b) roughly by restoring
   * division over 128 quotient bits; remainder folded into sticky. */
  u128 rem = *a, d = *b;
  int i;
  orp_u32 top = 0; /* extra bit above rem */
  for (i = 0; i < 4; i++) q->w[i] = 0;
  for (i = 0; i < 128; i++) {
    int ge = top || u_cmp(&rem, &d) >= 0;
    if (ge) {
      u_sub(&rem, &rem, &d);
      q->w[i / 32] |= 0x80000000UL >> (i % 32);
    }
    top = rem.w[0] >> 31;
    u_shl(&rem, 1);
  }
  if (!u_iszero(&rem) || top) q->w[3] |= 1;
}

static orp_f80 div_core(orp_f80 a, orp_f80 b, int bits)
{
  ufp x = unpack(a), y = unpack(b);
  int s = x.sign ^ y.sign;
  u128 q;
  if (x.kind == K_NAN || y.kind == K_NAN) return x_nan();
  if (x.kind == K_INF) return (y.kind == K_INF) ? x_nan() : x_inf(s);
  if (y.kind == K_INF) return mk(s, 0, 0, 0);
  if (y.kind == K_ZERO) return (x.kind == K_ZERO) ? x_nan() : x_inf(s);
  if (x.kind == K_ZERO) return mk(s, 0, 0, 0);
  u_div(&q, &x.m, &y.m);
  return pack(s, x.e - y.e, q, bits);
}
orp_f80 fx_div(orp_f80 a, orp_f80 b) { return div_core(a, b, orp_fpu.pc); }

static orp_f80 sqrt_core(orp_f80 a, int bits)
{
  ufp x = unpack(a);
  orp_u32 rad[8], res[4], cur[5];
  orp_s32 k, E;
  int i, j, odd;
  u128 t;
  if (x.kind == K_NAN) return x_nan();
  if (x.kind == K_ZERO) return a;
  if (x.sign) return x_nan();
  if (x.kind == K_INF) return a;
  /* value = M * 2^k, M = 128 bit significand, k = e - 127 */
  k = x.e - 127;
  odd = (int)(k & 1);
  for (j = 0; j < 8; j++) rad[j] = 0;
  rad[0] = x.m.w[0]; rad[1] = x.m.w[1]; rad[2] = x.m.w[2]; rad[3] = x.m.w[3];  /* M << 128 */
  if (odd) {           /* M << 127 */
    for (j = 7; j > 0; j--) rad[j] = ((rad[j] >> 1) | (rad[j - 1] << 31)) & 0xffffffffUL;
    rad[0] >>= 1;
    E = (k + 1) / 2 + 63;
  } else E = k / 2 + 63;
  /* bitwise integer square root: 256 bit radicand -> 128 bit root */
  for (j = 0; j < 4; j++) res[j] = 0;
  for (j = 0; j < 5; j++) cur[j] = 0;
  for (i = 0; i < 128; i++) {
    orp_u32 b2 = (rad[(2 * i) / 32] >> (30 - (2 * i) % 32)) & 3;
    orp_u32 trial[5];
    int ge;
    /* cur = (cur << 2) | b2 ; cur kept in 5 words (160 bits) */
    for (j = 0; j < 4; j++) cur[j] = ((cur[j] << 2) | (cur[j + 1] >> 30)) & 0xffffffffUL;
    cur[4] = ((cur[4] << 2) | b2) & 0xffffffffUL;
    /* trial = (res << 2) | 1 in 5 words */
    trial[0] = res[0] >> 30;
    for (j = 0; j < 3; j++) trial[j + 1] = ((res[j] << 2) | (res[j + 1] >> 30)) & 0xffffffffUL;
    trial[4] = ((res[3] << 2) | 1) & 0xffffffffUL;
    ge = 1;
    for (j = 0; j < 5; j++) if (cur[j] != trial[j]) { ge = cur[j] > trial[j]; break; }
    for (j = 0; j < 3; j++) res[j] = ((res[j] << 1) | (res[j + 1] >> 31)) & 0xffffffffUL;
    res[3] = (res[3] << 1) & 0xffffffffUL;
    if (ge) {
      orp_u32 br = 0;
      for (j = 4; j >= 0; j--) {
        orp_u32 d = (cur[j] - trial[j]) & 0xffffffffUL, b1 = cur[j] < trial[j];
        orp_u32 d2 = (d - br) & 0xffffffffUL, b3 = d < br;
        cur[j] = d2; br = b1 | b3;
      }
      res[3] |= 1;
    }
  }
  t.w[0] = res[0]; t.w[1] = res[1]; t.w[2] = res[2]; t.w[3] = res[3];
  if (cur[0] | cur[1] | cur[2] | cur[3] | cur[4]) t.w[3] |= 1;
  return pack(0, E, t, bits);
}
orp_f80 fx_sqrt(orp_f80 a) { return sqrt_core(a, orp_fpu.pc); }

orp_f80 fx_neg(orp_f80 a) { a.se ^= 0x8000; return a; }
orp_f80 fx_abs(orp_f80 a) { a.se &= 0x7fff; return a; }

int fx_is_zero(orp_f80 a) { return (a.se & 0x7fff) == 0 && !(a.hi | a.lo); }

int fx_cmp(orp_f80 a, orp_f80 b)
{
  ufp x = unpack(a), y = unpack(b);
  int c;
  if (x.kind == K_NAN || y.kind == K_NAN) return 2;
  if (x.kind == K_ZERO && y.kind == K_ZERO) return 0;
  if (x.kind == K_ZERO) return y.sign ? 1 : -1;
  if (y.kind == K_ZERO) return x.sign ? -1 : 1;
  if (x.sign != y.sign) return x.sign ? -1 : 1;
  if (x.kind == K_INF || y.kind == K_INF) {
    if (x.kind == y.kind) return 0;
    c = (x.kind == K_INF) ? 1 : -1;
  } else if (x.e != y.e) c = x.e > y.e ? 1 : -1;
  else c = u_cmp(&x.m, &y.m);
  return x.sign ? -c : c;
}

orp_u16 fx_fcom_sw(orp_f80 a, orp_f80 b)
{
  switch (fx_cmp(a, b)) {
  case -1: return 0x0100;
  case 0: return 0x4000;
  case 1: return 0x0000;
  default: return 0x4500;
  }
}

/* ------------------------------------------------------------------ */
/* conversions                                                         */
/* ------------------------------------------------------------------ */
orp_f80 fx_from_int(orp_s32 v)
{
  u128 m;
  int s = v < 0;
  orp_u32 a = s ? (orp_u32)0 - (orp_u32)v : (orp_u32)v;
  m.w[0] = a & 0xffffffffUL; m.w[1] = m.w[2] = m.w[3] = 0;
  return pack(s, 31, m, 64);
}

orp_f80 fx_from_i64(orp_u32 hi, orp_u32 lo)
{
  u128 m;
  int s = (hi & 0x80000000UL) != 0;
  if (s) { lo = ((~lo) + 1) & 0xffffffffUL; hi = (~hi + (lo == 0)) & 0xffffffffUL; }
  m.w[0] = hi; m.w[1] = lo; m.w[2] = m.w[3] = 0;
  return pack(s, 63, m, 64);
}

orp_f80 fx_from_dbits(orp_u32 hi, orp_u32 lo)
{
  int s = (hi >> 31) & 1;
  orp_s32 ex = (orp_s32)((hi >> 20) & 0x7ff);
  orp_u32 fh = hi & 0xfffff;
  u128 m;
  if (ex == 0x7ff) {
    if (fh | lo) return mk(s, 0x7fff, 0xc0000000UL | (fh << 11) | (lo >> 21), (lo << 11) & 0xffffffffUL);
    return x_inf(s);
  }
  if (ex == 0 && !(fh | lo)) return mk(s, 0, 0, 0);
  m.w[0] = ((ex ? 0x80000000UL : 0) | (fh << 11) | (lo >> 21)) & 0xffffffffUL;
  m.w[1] = (lo << 11) & 0xffffffffUL; m.w[2] = m.w[3] = 0;
  return pack(s, (ex ? ex : 1) - 1023, m, 64);
}

orp_f80 fx_from_fbits(orp_u32 bits)
{
  int s = (bits >> 31) & 1;
  orp_s32 ex = (orp_s32)((bits >> 23) & 0xff);
  orp_u32 f = bits & 0x7fffff;
  u128 m;
  if (ex == 0xff) return f ? mk(s, 0x7fff, 0xc0000000UL | (f << 8), 0) : x_inf(s);
  if (ex == 0 && !f) return mk(s, 0, 0, 0);
  m.w[0] = ((ex ? 0x80000000UL : 0) | (f << 8)) & 0xffffffffUL; m.w[1] = m.w[2] = m.w[3] = 0;
  return pack(s, (ex ? ex : 1) - 127, m, 64);
}

/* round to a binary format with `bits` precision and normal exponent range
 * [emin, emax]; returns sign, biased exponent and significand bits */
static void to_bin(orp_f80 a, int bits, orp_s32 emin, orp_s32 emax, int *sign, orp_s32 *bexp, u128 *mant, int *kind)
{
  ufp x = unpack(a);
  *sign = x.sign; *kind = x.kind;
  if (x.kind != K_NORM) { mant->w[0] = mant->w[1] = mant->w[2] = mant->w[3] = 0; *bexp = 0; return; }
  if (x.e < emin) {
    /* denormal in target format */
    orp_s32 sh = emin - x.e;
    u_shr(&x.m, sh);
    x.e = emin;
    if (u_round(&x.m, bits)) { x.m.w[0] = 0x80000000UL; }
    if (x.m.w[0] & 0x80000000UL) *bexp = 1; else *bexp = 0;
    *mant = x.m;
    if (u_iszero(&x.m)) *kind = K_ZERO;
    return;
  }
  if (u_round(&x.m, bits)) { x.m.w[0] = 0x80000000UL; x.m.w[1] = x.m.w[2] = x.m.w[3] = 0; x.e++; }
  if (x.e > emax) { *kind = K_INF; *bexp = 0; return; }
  *bexp = x.e - emin + 1;
  *mant = x.m;
}

void fx_to_dbits(orp_f80 a, orp_u32 *hi, orp_u32 *lo)
{
  int s, kind; orp_s32 be; u128 m;
  to_bin(a, 53, -1022, 1023, &s, &be, &m, &kind);
  if (kind == K_ZERO) { *hi = s ? 0x80000000UL : 0; *lo = 0; return; }
  if (kind == K_INF) { *hi = (s ? 0x80000000UL : 0) | 0x7ff00000UL; *lo = 0; return; }
  if (kind == K_NAN) { *hi = 0xfff80000UL; *lo = 0; return; }
  /* m: bit 127 = integer bit, next 52 bits fraction */
  *hi = ((s ? 0x80000000UL : 0) | ((orp_u32)be << 20) | ((m.w[0] >> 11) & 0xfffff)) & 0xffffffffUL;
  *lo = ((m.w[0] << 21) | (m.w[1] >> 11)) & 0xffffffffUL;
}

orp_u32 fx_to_fbits(orp_f80 a)
{
  int s, kind; orp_s32 be; u128 m;
  to_bin(a, 24, -126, 127, &s, &be, &m, &kind);
  if (kind == K_ZERO) return s ? 0x80000000UL : 0;
  if (kind == K_INF) return (s ? 0x80000000UL : 0) | 0x7f800000UL;
  if (kind == K_NAN) return 0xffc00000UL;
  return ((s ? 0x80000000UL : 0) | ((orp_u32)be << 23) | ((m.w[0] >> 8) & 0x7fffff)) & 0xffffffffUL;
}

orp_f80 fx_dbl(orp_f80 a) { orp_u32 h, l; fx_to_dbits(a, &h, &l); return fx_from_dbits(h, l); }
orp_f80 fx_flt(orp_f80 a) { return fx_from_fbits(fx_to_fbits(a)); }

/* integer part with rounding: mode 0 nearest-even, 3 truncate.  Result
 * as sign + 64 bit magnitude; returns 0 if the magnitude needs > 64 bits */
static int to_int64(orp_f80 a, int mode, int *sign, orp_u32 *hi, orp_u32 *lo)
{
  ufp x = unpack(a);
  *sign = x.sign; *hi = *lo = 0;
  if (x.kind == K_ZERO) return 1;
  if (x.kind != K_NORM) return 0;
  if (x.e >= 64) return 0;
  if (x.e < -1) { if (mode == 0) return 1; return 1; }
  /* shift so that the integer part occupies w[0..1] */
  {
    u128 m = x.m;
    u_shr(&m, 63 - x.e);            /* integer bits now in w[0],w[1]; fraction in w[2],w[3] */
    if (mode == 0) {
      /* round to nearest even on bit boundary between w[1] and w[2] */
      orp_u32 fh = m.w[2], fl = m.w[3];
      int up = 0;
      if (fh > 0x80000000UL || (fh == 0x80000000UL && fl)) up = 1;
      else if (fh == 0x80000000UL && !fl) up = (int)(m.w[1] & 1);
      if (up) { m.w[1] = (m.w[1] + 1) & 0xffffffffUL; if (!m.w[1]) m.w[0] = (m.w[0] + 1) & 0xffffffffUL; }
    }
    *hi = m.w[0]; *lo = m.w[1];
  }
  return 1;
}

orp_s32 fx_to_int_rn(orp_f80 a, int bits, int *ovf)
{
  int s; orp_u32 hi, lo;
  orp_u32 lim = bits == 16 ? 0x8000UL : 0x80000000UL;
  *ovf = 0;
  if (!to_int64(a, 0, &s, &hi, &lo) || hi || lo > lim || (lo == lim && !s)) {
    *ovf = 1;
    return bits == 16 ? -32768 : (orp_s32)(-2147483647L - 1);
  }
  if (s) return lo == 0x80000000UL ? (orp_s32)(-2147483647L - 1) : -(orp_s32)lo;
  return (orp_s32)lo;
}

orp_s32 fx_ftol(orp_f80 a)
{
  int s; orp_u32 hi, lo;
  if (!to_int64(a, 3, &s, &hi, &lo) || (hi & 0x80000000UL && !(s && hi == 0x80000000UL && lo == 0)))
    return 0; /* 64 bit integer indefinite: low word 0 */
  if (s) lo = ((~lo) + 1) & 0xffffffffUL;
  if (lo & 0x80000000UL) return (orp_s32)(lo - 0x80000000UL) - (orp_s32)0x7fffffffL - 1;
  return (orp_s32)lo;
}

orp_f80 fx_rndint(orp_f80 a)
{
  ufp x = unpack(a);
  u128 m;
  if (x.kind != K_NORM || x.e >= 63) return a;
  if (x.e < -1) return mk(x.sign, 0, 0, 0);
  m = x.m;
  u_shr(&m, 63 - x.e);
  {
    orp_u32 fh = m.w[2], fl = m.w[3];
    int up = 0;
    if (fh > 0x80000000UL || (fh == 0x80000000UL && fl)) up = 1;
    else if (fh == 0x80000000UL && !fl) up = (int)(m.w[1] & 1);
    m.w[2] = m.w[3] = 0;
    if (up) { m.w[1] = (m.w[1] + 1) & 0xffffffffUL; if (!m.w[1]) m.w[0] = (m.w[0] + 1) & 0xffffffffUL; }
  }
  if (!(m.w[0] | m.w[1])) return mk(x.sign, 0, 0, 0);
  return pack(x.sign, 63, m, 64);
}

orp_f80 fx_scale(orp_f80 a, orp_f80 b)
{
  ufp x = unpack(a);
  int s; orp_u32 hi, lo; orp_s32 n;
  if (x.kind != K_NORM) return a;
  if (!to_int64(b, 3, &s, &hi, &lo) || hi || lo > 70000UL) n = s ? -70000 : 70000;
  else n = s ? -(orp_s32)lo : (orp_s32)lo;
  return pack(x.sign, x.e + n, x.m, 64);
}

static orp_f80 cst(orp_u16 se, orp_u32 hi, orp_u32 lo) { return mk(se >> 15, se & 0x7fff, hi, lo); }
orp_f80 fx_ldl2e(void) { return cst(0x3fff, 0xb8aa3b29UL, 0x5c17f0bcUL); }
orp_f80 fx_ldln2(void) { return cst(0x3ffe, 0xb17217f7UL, 0xd1cf79acUL); }
orp_f80 fx_ldl2t(void) { return cst(0x4000, 0xd49a784bUL, 0xcd1b8afeUL); }
orp_f80 fx_ldlg2(void) { return cst(0x3ffd, 0x9a209a84UL, 0xfbcff799UL); }
orp_f80 fx_ldpi(void) { return cst(0x4000, 0xc90fdaa2UL, 0x2168c235UL); }

/* ------------------------------------------------------------------ */
/* high precision helpers for the transcendental instructions          */
/* hp numbers: sign, exponent, 128 bit mantissa, truncated arithmetic  */
/* ------------------------------------------------------------------ */
typedef ufp hp;

static hp hp_norm(hp a)
{
  int z;
  if (a.kind != K_NORM) return a;
  if (u_iszero(&a.m)) { a.kind = K_ZERO; return a; }
  z = u_clz(&a.m); u_shl(&a.m, z); a.e -= z;
  return a;
}
static hp hp_from(orp_f80 a) { return unpack(a); }
static hp hp_const(int sign, orp_s32 e, orp_u32 w0, orp_u32 w1, orp_u32 w2, orp_u32 w3)
{
  hp r; r.kind = K_NORM; r.sign = sign; r.e = e;
  r.m.w[0] = w0; r.m.w[1] = w1; r.m.w[2] = w2; r.m.w[3] = w3;
  return r;
}
static hp hp_int(orp_s32 v)
{
  hp r;
  r.sign = v < 0; r.kind = v ? K_NORM : K_ZERO; r.e = 31;
  r.m.w[0] = (orp_u32)(v < 0 ? -v : v); r.m.w[1] = r.m.w[2] = r.m.w[3] = 0;
  return hp_norm(r);
}
static hp hp_mul(hp a, hp b)
{
  hp r;
  if (a.kind == K_ZERO || b.kind == K_ZERO) { r.kind = K_ZERO; r.sign = 0; r.e = 0; r.m.w[0] = r.m.w[1] = r.m.w[2] = r.m.w[3] = 0; return r; }
  r.kind = K_NORM; r.sign = a.sign ^ b.sign;
  u_mul(&r.m, &a.m, &b.m);
  r.e = a.e + b.e + 1;
  return hp_norm(r);
}
static hp hp_add(hp a, hp b)
{
  hp r;
  if (a.kind == K_ZERO) return b;
  if (b.kind == K_ZERO) return a;
  if (b.e > a.e || (b.e == a.e && u_cmp(&b.m, &a.m) > 0)) { hp t = a; a = b; b = t; }
  u_shr(&a.m, 1); u_shr(&b.m, 1);
  u_shr(&b.m, a.e - b.e);
  r.kind = K_NORM; r.sign = a.sign; r.e = a.e + 1;
  if (a.sign == b.sign) u_add(&r.m, &a.m, &b.m);
  else u_sub(&r.m, &a.m, &b.m);
  return hp_norm(r);
}
static hp hp_neg(hp a) { a.sign ^= 1; return a; }
static hp hp_div(hp a, hp b)
{
  hp r;
  if (a.kind == K_ZERO) return a;
  r.kind = K_NORM; r.sign = a.sign ^ b.sign;
  u_div(&r.m, &a.m, &b.m);
  r.e = a.e - b.e;
  return hp_norm(r);
}
static hp hp_divi(hp a, orp_s32 n) { return hp_div(a, hp_int(n)); }
static orp_f80 hp_round(hp a)
{
  if (a.kind == K_ZERO) return mk(a.sign, 0, 0, 0);
  return pack(a.sign, a.e, a.m, 64);
}

/* ln2 and pi/2 to 128 bits */
static hp hp_ln2(void) { return hp_const(0, -1, 0xb17217f7UL, 0xd1cf79abUL, 0xc9e3b398UL, 0x03f2f6afUL); }
static hp hp_pio2_66(void)
{ /* the x87 uses a 66 bit approximation of pi for argument reduction */
  return hp_const(0, 0, 0xc90fdaa2UL, 0x2168c234UL, 0xc0000000UL, 0);
}

/* exp(t) - 1 for |t| < 1 by Taylor series */
static hp hp_expm1(hp t)
{
  hp sum = t, term = t;
  orp_s32 k;
  for (k = 2; k < 60; k++) {
    term = hp_divi(hp_mul(term, t), k);
    if (term.kind == K_ZERO || term.e < sum.e - 136) break;
    sum = hp_add(sum, term);
  }
  return sum;
}

orp_f80 fx_f2xm1(orp_f80 a)
{
  hp x = hp_from(a);
  if (x.kind == K_ZERO) return a;
  if (x.kind != K_NORM) return x_nan();
  return hp_round(hp_expm1(hp_mul(x, hp_ln2())));
}

/* ln(m) for m in [1,2) using 2 atanh((m-1)/(m+1)) */
static hp hp_ln_mant(hp m)
{
  hp one = hp_int(1), z, z2, sum, term;
  orp_s32 k;
  z = hp_div(hp_add(m, hp_neg(one)), hp_add(m, one));
  if (z.kind == K_ZERO) return z;
  z2 = hp_mul(z, z);
  sum = z; term = z;
  for (k = 3; k < 400; k += 2) {
    hp t;
    term = hp_mul(term, z2);
    t = hp_divi(term, k);
    if (t.kind == K_ZERO || t.e < sum.e - 136) break;
    sum = hp_add(sum, t);
  }
  sum.e += 1;
  return sum;
}

orp_f80 fx_yl2x(orp_f80 y, orp_f80 x)
{
  hp X = hp_from(x), Y = hp_from(y), m, l;
  orp_s32 e;
  if (X.kind != K_NORM || X.sign || Y.kind == K_NAN) return x_nan();
  if (Y.kind == K_ZERO) return mk(0, 0, 0, 0);
  e = X.e; m = X; m.e = 0;
  l = hp_div(hp_ln_mant(m), hp_ln2());
  l = hp_add(l, hp_int(e));
  return hp_round(hp_mul(Y, l));
}

/* sin/cos series for |r| <= pi/4 */
static hp hp_sin_s(hp r)
{
  hp sum = r, term = r, r2 = hp_mul(r, r);
  orp_s32 k;
  if (r.kind == K_ZERO) return r;
  for (k = 2; k < 80; k += 2) {
    term = hp_neg(hp_divi(hp_mul(term, r2), k * (k + 1)));
    if (term.kind == K_ZERO || term.e < sum.e - 136) break;
    sum = hp_add(sum, term);
  }
  return sum;
}
static hp hp_cos_s(hp r)
{
  hp one = hp_int(1), sum = one, term = one, r2 = hp_mul(r, r);
  orp_s32 k;
  if (r.kind == K_ZERO) return one;
  for (k = 1; k < 80; k += 2) {
    term = hp_neg(hp_divi(hp_mul(term, r2), k * (k + 1)));
    if (term.kind == K_ZERO || term.e < -136) break;
    sum = hp_add(sum, term);
  }
  return sum;
}

/* reduce |x| by the nearest multiple of the x87's 66 bit pi/2.
 * Returns the quadrant (n mod 4); *r receives x - n*pi/2. */
static int hp_reduce(hp x, hp *r)
{
  hp pio2 = hp_pio2_66(), q, half = hp_int(1);
  orp_u32 n = 0;
  half.e -= 1;
  x.sign = 0;
  if (x.kind == K_ZERO) { *r = x; return 0; }
  q = hp_add(hp_div(x, pio2), half);     /* n = floor(x/(pi/2) + 1/2) */
  if (q.kind == K_NORM && q.e >= 0 && q.e < 31) {
    u128 m = q.m;
    u_shr(&m, 127 - q.e);
    n = m.w[3] & 0x7fffffffUL;
    if (n) {
      /* sticky bit of the shift may have set bit 0: recompute exactly */
      m = q.m; u_shl(&m, 0);
      {
        orp_s32 sh = 127 - q.e;
        orp_u32 v = 0; int bit;
        for (bit = 0; bit <= q.e; bit++) {
          orp_s32 pos = bit;              /* bit index from msb */
          v = (v << 1) | ((q.m.w[pos / 32] >> (31 - pos % 32)) & 1);
        }
        (void)sh;
        n = v;
      }
    }
  }
  if (n) x = hp_add(x, hp_neg(hp_mul(hp_int((orp_s32)n), pio2)));
  *r = x;
  return (int)(n & 3);
}

orp_f80 fx_cos(orp_f80 a)
{
  hp x = hp_from(a), r, v;
  int q;
  if (x.kind == K_ZERO) return fx_one();
  if (x.kind != K_NORM) return x_nan();
  q = hp_reduce(x, &r);
  switch (q) {
  case 0: v = hp_cos_s(r); break;
  case 1: v = hp_neg(hp_sin_s(r)); break;
  case 2: v = hp_neg(hp_cos_s(r)); break;
  default: v = hp_sin_s(r); break;
  }
  return hp_round(v);
}

orp_f80 fx_sin(orp_f80 a)
{
  hp x = hp_from(a), r, v;
  int q, s = x.sign;
  if (x.kind == K_ZERO) return a;
  if (x.kind != K_NORM) return x_nan();
  q = hp_reduce(x, &r);
  switch (q) {
  case 0: v = hp_sin_s(r); break;
  case 1: v = hp_cos_s(r); break;
  case 2: v = hp_neg(hp_sin_s(r)); break;
  default: v = hp_neg(hp_cos_s(r)); break;
  }
  if (s) v = hp_neg(v);
  return hp_round(v);
}

/* test support: exact (128 bit) significand of a transcendental result */
void fx_debug_exact(int op, orp_f80 a, orp_f80 b, orp_u32 *w)
{
  hp r;
  if (op == 0) r = hp_expm1(hp_mul(hp_from(a), hp_ln2()));
  else if (op == 1) {
    hp X = hp_from(a), m; orp_s32 e = X.e; m = X; m.e = 0;
    r = hp_mul(hp_from(b), hp_add(hp_div(hp_ln_mant(m), hp_ln2()), hp_int(e)));
    (void)0;
  } else { hp rr; int q = hp_reduce(hp_from(a), &rr); r = (q == 0) ? hp_cos_s(rr) : (q == 1) ? hp_neg(hp_sin_s(rr)) : hp_neg(hp_cos_s(rr)); }
  w[0] = r.m.w[0]; w[1] = r.m.w[1]; w[2] = r.m.w[2]; w[3] = r.m.w[3];
}
