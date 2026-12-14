/*
 * Orpheus TTS - formant synthesiser (a3s.dll class 0x2320bb10 .. 0x2320e8d0,
 * global object 0x2322bd18).
 *
 * The synthesiser turns one 10 ms parameter frame (16 values) into
 * rate/100 samples.  It is a bank of second order sections fed by a
 * glottal pulse source and a noise source.  All arithmetic is x87
 * floating point in the original; it is reproduced here operation by
 * operation with the soft FPU (orp_fp.c).
 *
 * To keep the translation mechanical the object is kept as raw memory
 * with the original layout: S16/S32/double fields are addressed by their
 * offsets in the original object, and the heap buffers referenced by
 * pointer fields are kept in a side table indexed by the field offset.
 */
#include <string.h>
#include "orp_synth.h"

#include "orp_synth_tab.h"

#define OBJ_SIZE 0xb168
#define NPTR (0x2d0 / 4 + 16)

struct OrpSynth {
  OrpEngine *e;
  orp_u8 *img;              /* heap image, see below                 */
  orp_u32 imglen, imgpos;
  orp_u8 *m;                /* object memory                         */
  orp_u8 *cfg;              /* configuration block (object at +0x28) */
  orp_u8 *ptr[NPTR];        /* buffers referenced by pointer fields  */
  orp_u32 plen[NPTR];
  int own[NPTR];
};

/* Heap image.  With some settings (a vocal tract whose formant data is
 * already on the Bark scale mixed with Hz data) the original indexes its
 * cosine table out of range and reads the memory that follows the
 * table.  To reproduce that, the object, its configuration block and
 * all its large buffers are laid out in one block the way the reference
 * heap places them: consecutive blocks, each preceded by a 16 byte
 * header holding the block size, block sizes being the capacity the C
 * runtime vector asks for (a multiple of its growth step) rounded up to
 * 16 bytes.  Small buffers (under 480 bytes) live elsewhere in the
 * original and are allocated separately here.  Reads outside the image
 * return zero. */
typedef struct OrpSynth Syn;

/* ------------------------------------------------------------------ */
/* memory accessors                                                    */
/* ------------------------------------------------------------------ */
static orp_s32 rw(const orp_u8 *p) { return (orp_s16)S16(RD16(p)); }
static void ww(orp_u8 *p, orp_s32 v) { p[0] = (orp_u8)(v & 0xff); p[1] = (orp_u8)((v >> 8) & 0xff); }
static orp_s32 rl(const orp_u8 *p) { return (orp_s32)RD32(p); }
static void wl(orp_u8 *p, orp_u32 v)
{
  p[0] = (orp_u8)(v & 0xff); p[1] = (orp_u8)((v >> 8) & 0xff);
  p[2] = (orp_u8)((v >> 16) & 0xff); p[3] = (orp_u8)((v >> 24) & 0xff);
}
static orp_f80 rq(const orp_u8 *p) { return fx_from_dbits(RD32(p + 4), RD32(p)); }
static void wq(orp_u8 *p, orp_f80 v)       /* fstp qword: round to double */
{
  orp_u32 hi, lo;
  fx_to_dbits(v, &hi, &lo);
  wl(p, lo); wl(p + 4, hi);
}

#define W(o)        rw(s->m + (o))
#define SW(o, v)    ww(s->m + (o), (orp_s32)(v))
#define L(o)        rl(s->m + (o))
#define SL(o, v)    wl(s->m + (o), (orp_u32)(v))
#define Q(o)        rq(s->m + (o))
#define SQ(o, v)    wq(s->m + (o), (v))
#define CW(o)       rw(s->cfg + (o))
#define CL(o)       rl(s->cfg + (o))
#define CQ(o)       rq(s->cfg + (o))
#define SCQ(o, v)   wq(s->cfg + (o), (v))
#define P(o)        (s->ptr[(o) / 4])
#define BQ(p, i)    rq((p) + 8 * (orp_s32)(i))
#define SBQ(p, i, v) wq((p) + 8 * (orp_s32)(i), (v))
#define BW(p, i)    rw((p) + 2 * (orp_s32)(i))
#define SBW(p, i, v) ww((p) + 2 * (orp_s32)(i), (orp_s32)(v))

#define K(hi, lo) fx_from_dbits((orp_u32)(hi), (orp_u32)(lo))
#define G1a8 K(0x3fb0624dUL, 0xd2f1a9fcUL)   /* 0.064 */
#define G1b8 K(0x3fc08312UL, 0x6e978d50UL)   /* 0.129 */
#define G1c0 K(0x403acf5cUL, 0x28f5c28fUL)   /* 26.81 */
#define G1c8 K(0xc09ea000UL, 0)              /* -1960 */
#define G1d0 K(0x3fe0f5c2UL, 0x8f5c28f6UL)   /* 0.53 */
#define G1d8 K(0x40000000UL, 0)              /* 2 */
#define G1e0 K(0xbfeb3333UL, 0x33333333UL)   /* -0.85 */
#define G1e8 K(0x3fd33333UL, 0x33333333UL)   /* 0.3 */
#define G1f0 K(0x40341999UL, 0x9999999aUL)   /* 20.1 */
#define G1f8 K(0xbfcc28f5UL, 0xc28f5c29UL)   /* -0.22 */
#define G200 K(0x40590000UL, 0)              /* 100 */
#define G210 K(0x401921fcUL, 0x8f32378bUL)   /* 6.28319 */
#define G218 K(0x3f847ae1UL, 0x47ae147bUL)   /* 0.01 */
#define G220 K(0x3ff2d2d2UL, 0xd2d2d2d3UL)   /* 1/0.85 */
#define G228 K(0xc011b020UL, 0xc49ba5e3UL)   /* -4.422 */
#define G230 K(0x3fea3ac1UL, 0x0c9714fcUL)   /* 1/1.22 */
#define G238 K(0xbfe0f5c2UL, 0x8f5c28f6UL)   /* -0.53 */
#define G240 K(0x409ea000UL, 0)              /* 1960 */
#define G248 K(0x403a47aeUL, 0x147ae148UL)   /* 26.28 */
#define G250 K(0, 0)                         /* 0 */
#define G258 K(0x400921f9UL, 0xf01b866eUL)   /* 3.14159 */
#define G270 K(0x3fb00000UL, 0)              /* 0.0625 */
#define G278 K(0xbff00000UL, 0)              /* -1 */
#define G280 K(0x3ff80000UL, 0)              /* 1.5 */
#define G288 K(0x40100000UL, 0)              /* 4 */
#define G290 K(0x3f50624dUL, 0xd2f1a9fcUL)   /* 0.001 */
#define G298 K(0x3ff00000UL, 0)              /* 1 */
#define G2a0 K(0xbfe00000UL, 0)              /* -0.5 */
#define G2a8 K(0x40530000UL, 0)              /* 76 */
#define G2b0 K(0x40dfffc0UL, 0)              /* 32767 */
#define G2b8 K(0xc0e00000UL, 0)              /* -32768 */
#define G2c0 K(0xc03c6666UL, 0x66666666UL)   /* -28.4 */
#define G2c8 K(0x403c6666UL, 0x66666666UL)   /* 28.4 */
#define G2d0 K(0xbf999999UL, 0x9999999aUL)   /* -0.025 */
#define G2d8 K(0xbfb374bcUL, 0x6a7ef9dbUL)   /* -0.076 */
#define DBL(x) fx_from_int(x)

static orp_f80 fild64(orp_u32 lo) { return fx_from_i64(0, lo); }

static orp_u32 r16(orp_u32 n) { return (n + 15) & ~15UL; }

static orp_u8 *img_block(Syn *s, orp_u32 cap)
{
  orp_u8 *p = s->img + s->imgpos;
  wl(p, r16(cap));
  s->imgpos += 16 + r16(cap);
  return p + 16;
}

/* buffer of n elements of size el, growth step chunk elements */
static orp_u8 *buf_new(Syn *s, int off, orp_u32 n, orp_u32 el, orp_u32 chunk)
{
  orp_u32 bytes = n * el, cap = ((bytes + chunk * el - 1) / (chunk * el)) * chunk * el;
  orp_u8 *p;
  if (cap >= 480 && s->imgpos + 16 + r16(cap) <= s->imglen) { p = img_block(s, cap); s->own[off / 4] = 0; }
  else { p = (orp_u8 *)orp_alloc(cap + 16); s->own[off / 4] = 1; }
  s->ptr[off / 4] = p;
  s->plen[off / 4] = cap;
  return p;
}

/* double table read that may fall outside the table */
static orp_f80 tab_q(Syn *s, const orp_u8 *base, orp_s32 i)
{
  const orp_u8 *a = base + 8 * (long)i;
  if (a < s->img || a + 8 > s->img + s->imglen) {
    if (base >= s->img && base < s->img + s->imglen) return G250;
    return BQ(base, i);
  }
  return rq(a);
}

/* ------------------------------------------------------------------ */
/* filter sections kept in raw object memory (layout of 0x23202600)    */
/* ------------------------------------------------------------------ */
static void f_load(Syn *s, int o, OrpFilt *f)
{
  f->type1 = (orp_u16)RD16(s->m + o);
  f->f1 = Q(o + 0x08); f->b1 = Q(o + 0x10);
  f->type2 = (orp_u16)RD16(s->m + o + 0x18);
  f->f2 = Q(o + 0x20); f->b2 = Q(o + 0x28);
  f->gain = Q(o + 0x30); f->p1 = Q(o + 0x38); f->p2 = Q(o + 0x40);
  f->z2 = Q(o + 0x48); f->z1 = Q(o + 0x50); f->s1 = Q(o + 0x58); f->s2 = Q(o + 0x60);
}
static void f_store(Syn *s, int o, const OrpFilt *f)
{
  SW(o, f->type1); SQ(o + 0x08, f->f1); SQ(o + 0x10, f->b1);
  SW(o + 0x18, f->type2); SQ(o + 0x20, f->f2); SQ(o + 0x28, f->b2);
  SQ(o + 0x30, f->gain); SQ(o + 0x38, f->p1); SQ(o + 0x40, f->p2);
  SQ(o + 0x48, f->z2); SQ(o + 0x50, f->z1); SQ(o + 0x58, f->s1); SQ(o + 0x60, f->s2);
}
static void f_design(Syn *s, int o, int t1, orp_f80 f1, orp_f80 b1, int t2, orp_f80 f2, orp_f80 b2, orp_f80 fs)
{
  OrpFilt f;
  f_load(s, o, &f);
  orp_filt_design(&f, t1, f1, b1, t2, f2, b2, fs);
  f_store(s, o, &f);
}
static void f_norm(Syn *s, int o, orp_f80 g, orp_f80 fr, orp_f80 fs)
{
  OrpFilt f;
  f_load(s, o, &f);
  orp_filt_norm(&f, g, fr, fs);
  f_store(s, o, &f);
}
static void f_zero_state(Syn *s, int o)
{
  SL(o + 0x58, 0); SL(o + 0x5c, 0); SL(o + 0x60, 0); SL(o + 0x64, 0);
}

/* The inline filter loops.  The state stays in x87 registers during a
 * block and is stored to double memory at its end. */
/* y = z1*s1 + v (two poles, s2 <- s1); acc: add to the output */
static void f_run2(Syn *s, int o, const orp_u8 *in, orp_u8 *out, orp_s32 n, int acc)
{
  orp_f80 z1 = Q(o + 0x50), p2 = Q(o + 0x40), p1 = Q(o + 0x38), g = Q(o + 0x30);
  orp_f80 s2 = Q(o + 0x60), s1 = Q(o + 0x58), v, y;
  orp_s32 i;
  for (i = 0; i < n; i++) {
    v = fx_mul(BQ(in, i), g);
    v = fx_add(v, fx_mul(p1, s1));
    v = fx_add(v, fx_mul(p2, s2));
    y = fx_mul(z1, s1);
    y = fx_add(y, v);
    if (acc) y = fx_add(y, BQ(out, i));
    SBQ(out, i, y);
    s2 = s1;
    s1 = v;
  }
  SQ(o + 0x58, s1);
  SQ(o + 0x60, s2);
  orp_fpu_finit();
}

/* ------------------------------------------------------------------ */
/* configuration (0x2320b150)                                          */
/* ------------------------------------------------------------------ */
/* Hz -> Bark * 100 (0x2320b150, 0x2320ce70) */
static orp_f80 bark_of(orp_f80 x)
{
  orp_f80 t;
  t = fx_div(fx_mul(x, G1c0), fx_sub(x, G1c8));
  t = fx_sub(t, G1d0);
  if (fx_cmp(t, G1d8) < 0) {
    t = fx_mul(t, G1e0);
    t = fx_sub(G1e8, t);
  }
  if (fx_cmp(t, G1f0) > 0) {
    orp_f80 u = fx_sub(t, G1f0);
    u = fx_mul(u, G1f8);
    t = fx_sub(t, u);
  }
  return fx_mul(t, G200);
}

static void cfg_build(Syn *s, orp_s32 rate)
{
  orp_u32 r = (orp_u32)(orp_s16)S16(rate);
  memcpy(s->cfg, orp_syn_cfg, 0x7f8);
  wl(s->cfg + 0, r);
  wl(s->cfg + 4, r / 10);
  ww(s->cfg + 0x20, fx_ftol(bark_of(fild64(r >> 1))));
}

/* ------------------------------------------------------------------ */
/* 0x2320e350: filter bank set up                                      */
/* ------------------------------------------------------------------ */
static void filters_init(Syn *s)
{
  orp_f80 fs = fild64((orp_u32)CL(0)), fs10;
  orp_f80 z = G250, magA0, magA5k, magB5k, T, X;
  OrpFilt fa, fb;
  int i, o;
  fs = fx_dbl(fs);
  fs10 = fx_dbl(fild64((orp_u32)CL(4)));
#define D2(hi) K(hi, 0)
  f_design(s, 0xa4d0, 2, D2(0x406f4000UL), D2(0xc04e0000UL), 0, z, z, fs);
  f_design(s, 0xa538, 2, D2(0x407f4000UL), D2(0xc0518000UL), 1, z, D2(0xc0840000UL), fs);
  f_design(s, 0xa5a0, 2, D2(0x40977000UL), D2(0xc0568000UL), 1, z, z, fs);
  f_design(s, 0xa608, 2, D2(0x40a38800UL), D2(0xc0690000UL), 1, z, z, fs);
  for (i = 0; i < 4; i++) f_zero_state(s, 0xa4d0 + 0x68 * i);
  {
    static const orp_u32 tab[12][3] = {
      { 0x40a91400UL, 0xc04e0000UL, 1 }, { 0x40ab6c00UL, 0xc0590000UL, 0 },
      { 0x40adc400UL, 0xc04e0000UL, 1 }, { 0x40af0400UL, 0xc0590000UL, 1 },
      { 0x40b0f900UL, 0xc05e0000UL, 0 }, { 0x40b20c00UL, 0xc0590000UL, 1 },
      { 0x40b35a00UL, 0xc05e0000UL, 1 }, { 0x40b52c00UL, 0xc05e0000UL, 0 },
      { 0x40b70c00UL, 0xc05e0000UL, 1 }, { 0x40b81a00UL, 0xc062c000UL, 1 },
      { 0x40bb4400UL, 0xc0690000UL, 0 }, { 0x40be6e00UL, 0xc062c000UL, 1 } };
    for (i = 0; i < 12; i++)
      f_design(s, 0xa670 + 0x68 * i, 2, D2(tab[i][0]), D2(tab[i][1]), (int)tab[i][2], z, z, fs);
  }
  for (i = 0; i < 12; i++) {
    o = 0xa670 + 0x68 * i;
    SL(o + 0x30, 0); SL(o + 0x34, 0x3ff00000UL);
    f_zero_state(s, o);
  }
  f_design(s, 0xa398, 1, z, D2(0xc0840000UL), 1, z, D2(0xc0200000UL), fs);
  f_norm(s, 0xa398, D2(0x3ff00000UL), D2(0x409f4000UL), fs);
  f_zero_state(s, 0xa398);
  f_design(s, 0xa400, 1, z, D2(0xc0200000UL), 0, z, z, fs);
  f_norm(s, 0xa400, D2(0x40530000UL), z, fs);
  f_zero_state(s, 0xa400);
  f_design(s, 0xa468, 1, z, D2(0xc070e000UL), 1, z, D2(0x4070e000UL), fs);
  f_norm(s, 0xa468, D2(0x3ff00000UL), z, fs);
  f_zero_state(s, 0xa468);
  for (i = 0; i < 12; i++) {
    o = 0xab50 + 0x68 * i;
    f_design(s, o, 2, z, D2(0xc0478000UL), 0, z, z, fs10);
    f_norm(s, o, D2(0x3ff00000UL), z, fs10);
    f_zero_state(s, o);
  }
  for (i = 0; i < 2; i++) {
    o = 0xb098 + 0x68 * i;
    f_design(s, o, 2, z, D2(0xc02c0000UL), 0, z, z, fs10);
    f_norm(s, o, D2(0x3ff00000UL), z, fs10);
    f_zero_state(s, o);
  }
  orp_filt_init(&fa, 0, z, z, 1, z, D2(0xc0840000UL), fs);
  orp_filt_init(&fb, 0, z, z, 1, z, z, fs);
  magA0 = fx_dbl(orp_filt_mag(&fa, z, fs));
  magA5k = fx_dbl(orp_filt_mag(&fa, D2(0x40b38800UL), fs));
  magB5k = orp_filt_mag(&fb, D2(0x40b38800UL), fs);
  T = CQ(0x7e8);
  SCQ(0x48, fx_div(fx_mul(fx_mul(T, magA0), G2c0), magA5k));
  SCQ(0x50, fx_div(fx_mul(T, G2c8), magA5k));
  X = fx_div(T, magB5k);
  SCQ(0x58, fx_neg(X));
  SCQ(0x60, X);
  SCQ(0x68, fx_mul(T, G2d0));
  SCQ(0x70, fx_mul(T, G1a8));
  SCQ(0x78, fx_mul(T, G2d8));
  SCQ(0x80, fx_mul(T, G1b8));
#undef D2
}

/* ------------------------------------------------------------------ */
/* 0x2320c510: reset                                                   */
/* ------------------------------------------------------------------ */
static const orp_s16 k_frame0[17] = { 250, 500, 800, 1500, 0, 0, 0, 0, 0, 0, 0, 0, 100, 120, 170, 0, 250 };

void orp_synth_reset(Syn *s)
{
  orp_s32 i, k, n = W(0x1dc);
  filters_init(s);
  for (i = 0; i < n; i++) {
    SBQ(P(0x1e4), i, G250); SBQ(P(0x1ec), i, G250); SBQ(P(0x1e8), i, G250);
    SBQ(P(0x234), i, G250); SBQ(P(0x238), i, G250);
  }
  for (k = 0; k < 8; k++)
    for (i = 0; i < n; i++) SBQ(P(0x214 + 4 * k), i, G250);
  for (i = 0; i < 17; i++) { SW(0x24c + 2 * i, k_frame0[i]); SW(0x26c + 2 * i, k_frame0[i]); }
  SL(0x320, 0); SL(0x368, 0); SL(0x32c, 0); SL(0x328, 0); SL(0x31c, 0);
  SL(0x318, 0); SL(0x324, 0); SL(0x36c, 0); SL(0x370, 0);
  s->m[0xa329] = 1; s->m[0xa328] = 1; s->m[0xa32a] = 0;
}

static void pulse_state_clear(Syn *s)
{
  SL(0x320, 0); SL(0x368, 0); SL(0x360, 0); SL(0x31c, 0); SL(0x318, 0);
  SL(0x324, 0); SL(0x328, 0); SL(0x32c, 0); SL(0x36c, 0); SL(0x364, 0);
}

/* ------------------------------------------------------------------ */
/* construction (0x2320bb10) and rate set up (0x2320c620)              */
/* ------------------------------------------------------------------ */
Syn *orp_synth_new(OrpEngine *e, orp_s32 rate)
{
  Syn *s = (Syn *)orp_alloc(sizeof(Syn));
  int k;
  orp_s32 n1dc, n1de;
  if (!s) return NULL;
  s->e = e;
  s->imglen = 0x80000;
  s->img = (orp_u8 *)orp_alloc(s->imglen);
  if (!s->img) { orp_free(s); return NULL; }
  s->m = img_block(s, OBJ_SIZE);
  s->cfg = img_block(s, 0x7f8);
  cfg_build(s, rate);
  buf_new(s, 0x14, (orp_u32)CW(0x20), 8, 0x400);
  buf_new(s, 0x18, (orp_u32)CW(0x22), 8, 0x64);
  buf_new(s, 0x1c, (orp_u32)CW(0x22), 8, 0x64);
  buf_new(s, 0x20, (orp_u32)CW(0x24), 8, 0x40);
  buf_new(s, 0x24, (orp_u32)CW(0x26), 8, 0x20);
  SW(0x1dc, (orp_u32)CL(0) / (orp_u32)CL(8));
  SW(0x1e0, (orp_u32)CL(0) / (orp_u32)CL(4));
  SW(0x1de, orp_div(W(0x1dc), W(0x1e0)));
  n1dc = W(0x1dc); n1de = W(0x1de);
  buf_new(s, 0x1e4, n1dc, 8, 0xdc); buf_new(s, 0x1e8, n1dc, 8, 0xdc); buf_new(s, 0x1ec, n1dc, 8, 0xdc);
  buf_new(s, 0x1f0, n1de, 8, n1de ? n1de : 1);
  for (k = 0; k < 8; k++) { buf_new(s, 0x214 + 4 * k, n1dc, 8, 0xdc); buf_new(s, 0x1f4 + 4 * k, n1de, 2, n1de ? n1de : 1); }
  buf_new(s, 0x234, n1dc, 8, 0xdc); buf_new(s, 0x238, n1dc, 8, 0xdc);
  buf_new(s, 0x2cc, n1de, 8, 0xdc);
  for (k = 0; k < 16; k++) buf_new(s, 0x2d0 + 4 * k, n1de, 8, 0xdc);
  for (k = 0; k < 4; k++) buf_new(s, 0x23c + 4 * k, 17, 2, 0xdc);
  for (k = 0; k < NPTR; k++) if (s->plen[k] && !s->ptr[k]) { orp_synth_free(s); return NULL; }
  return s;
}

void orp_synth_free(Syn *s)
{
  int k;
  if (!s) return;
  for (k = 0; k < NPTR; k++) if (s->own[k]) orp_free(s->ptr[k]);
  orp_free(s->img);
  orp_free(s);
}

/* the period averaging used by 0x2320c620 (two tables of 53 entries) */
static orp_f80 pulse_mean(Syn *s, orp_s32 v, int tab)
{
  orp_u32 rate = (orp_u32)CL(0), c, n, d72, m;
  pulse_state_clear(s);
  c = (orp_u32)v;
  if ((orp_s32)c < 0x28) c = 0x28;
  if ((orp_s32)c > 0x226) c = 0x226;
  n = rate / c + 1;
  d72 = rate / 72;
  for (m = 0; m < n; m++) {
    SL(0x31c, L(0x31c) + (orp_s32)c);
    SL(0x318, L(0x318) + 0x14);
    if (L(0x318) > (orp_s32)rate) {
      if (L(0x328) >= 0x48) pulse_state_clear(s);
      else SL(0x318, 0);
    }
    if (L(0x31c) > (orp_s32)d72) {
      while (L(0x328) < 0x48) {
        orp_s32 a = L(0x328) + 1;
        SL(0x31c, L(0x31c) - (orp_s32)d72);
        SL(0x328, a);
        SQ(0x320, DBL(CW(tab + 2 * a - 2)));
        if (!(L(0x31c) > (orp_s32)d72)) break;
      }
    }
    SL(0x32c, L(0x328) >> 2);
    SQ(0x368, fx_add(Q(0x368), Q(0x320)));
    SQ(0x360, fx_sub(Q(0x360), G278));
    if (L(0x328) >= 0x48) { SL(0x320, 0); SL(0x324, 0); }
  }
  return fx_div(Q(0x368), DBL((orp_s32)n));
}

void orp_synth_rate(Syn *s, orp_s32 rate)
{
  orp_f80 Kw, X, D;
  orp_s32 i, k, n;
  cfg_build(s, rate);
  orp_synth_reset(s);
  /* cosine table */
  Kw = fx_dbl(fx_div(G210, fild64((orp_u32)CL(0))));
  D = CQ(0x30);
  n = CW(0x20);
  for (i = 0; i < n; i++) {
    orp_f80 t = fx_mul(fx_mul(DBL(i), D), G218), f;
    if (fx_cmp(t, G1d8) < 0) t = fx_mul(fx_sub(t, G1e8), G220);
    if (fx_cmp(t, G1f0) > 0) t = fx_mul(fx_sub(t, G228), G230);
    f = fx_div(fx_mul(fx_sub(t, G238), G240), fx_sub(G248, t));
    f = orp_fcos(fx_mul(f, Kw));
    SBQ(P(0x14), i, fx_add(f, f));
  }
  /* exponential decay tables */
  X = G250;
  D = CQ(0x28);
  n = CW(0x22);
  for (i = 0; i < n; i++) {
    orp_f80 t, r, e1, e2;
    t = fx_div(fx_mul(X, G258), fild64((orp_u32)CL(0)));
    t = fx_mul(fx_neg(t), fx_ldl2e());
    r = fx_rndint(t);
    e1 = fx_scale(fx_add(orp_f2xm1(fx_sub(t, r)), fx_one()), r);
    SBQ(P(0x18), i, e1);
    t = fx_div(fx_mul(X, G210), fild64((orp_u32)CL(0)));
    t = fx_mul(fx_neg(t), fx_ldl2e());
    r = fx_rndint(t);
    e2 = fx_scale(fx_add(orp_f2xm1(fx_sub(t, r)), fx_one()), r);
    X = fx_add(X, D);
    SBQ(P(0x1c), i, fx_neg(e2));
  }
  /* level table 10^(x/20), x = -63 .. 0 (C runtime pow) */
  n = CW(0x24);
  for (i = 0; i < n && i < 64; i++)
    SBQ(P(0x20), i, K(orp_syn_pow[i][0], orp_syn_pow[i][1]));
  wl(P(0x20) + 8, 0); wl(P(0x20) + 12, 0);
  wl(P(0x20), 0); wl(P(0x20) + 4, 0);
  /* square root table */
  X = G250;
  D = CQ(0x40);
  n = CW(0x26);
  for (i = 0; i < n; i++) {
    orp_f80 r = fx_sqrt(X);
    X = fx_add(X, D);
    SBQ(P(0x24), i, r);
  }
  wl(P(0x24) + 8 * (n - 1), 0); wl(P(0x24) + 8 * (n - 1) + 4, 0x3ff00000UL);
  for (i = 0; i < 4; i++) SW(0x28c + 2 * i, CW(0x7c2));
  for (i = 0; i < 8; i++) SW(0x294 + 2 * i, CW(0x7c0));
  SW(0x2a6, CW(0x7c4));
  SW(0x2a8, CW(0x7c4));
  SW(0x2a4, 0x32);
  SW(0x2aa, 0x64);
  for (k = 0; k < 4; k++) {
    orp_f80 A = DBL(CW(0x98 + 2 * k)), B = fx_mul(DBL(CW(0xa0 + 2 * k)), G270);
    for (i = 0; i < 17; i++) SBW(P(0x23c + 4 * k), i, fx_ftol(fx_add(fx_mul(DBL(i), B), A)));
  }
  for (k = 0; k < 0x35; k++) {
    orp_s32 v = 0x28 + 10 * k;
    SQ(0x378 + 8 * k, pulse_mean(s, v, 0xb8));
    SQ(0x1370 + 8 * k, pulse_mean(s, v, 0x148));
  }
  for (k = 0; k < 8; k++) memset(s->m + 0x2368 + 0xff8 * k, 0, 0x6a * 4);
  SW(0x330, 0x3f9);
  SW(0x332, 0xfb5);
  SW(0x334, 0x4000);
  {
    orp_f80 Y, Z;
    Y = fx_div(fx_mul(CQ(0x7f0), G280), fild64((orp_u32)CL(0)));
    Y = fx_mul(fx_mul(fx_sqrt(Y), G270), G288);
    SQ(0x338, Y);
    Z = fx_mul(fild64((orp_u32)CL(0x10)), fild64((orp_u32)CL(0)));
    Z = fx_sqrt(fx_mul(Z, G290));
    SQ(0x348, fx_mul(Z, Y));
    SL(0x350, ((orp_u32)CL(0) * (orp_u32)CL(0x10)) / 1000);
    SL(0x354, ((orp_u32)CL(0x14) * (orp_u32)L(0x350)) / 100);
  }
}

/* y = z1*s1 + v with one pole (0x2320d720) */
static void f_run1(Syn *s, int o, const orp_u8 *in, orp_u8 *out, orp_s32 n)
{
  orp_f80 z1 = Q(o + 0x50), p1 = Q(o + 0x38), g = Q(o + 0x30), s1 = Q(o + 0x58), v, y;
  orp_s32 i;
  for (i = 0; i < n; i++) {
    v = fx_mul(BQ(in, i), g);
    v = fx_add(v, fx_mul(p1, s1));
    y = fx_mul(z1, s1);
    y = fx_add(y, v);
    SBQ(out, i, y);
    s1 = v;
  }
  SQ(o + 0x58, s1);
  orp_fpu_finit();
}

/* ------------------------------------------------------------------ */
/* 0x2320ce70: take a new parameter frame                              */
/* ------------------------------------------------------------------ */
void orp_synth_frame(Syn *s, const orp_s16 *frame, orp_s32 vol, int flag)
{
  int i;
  if (s->e && s->e->dbg_frame) s->e->dbg_frame(s->e->dbg_ctx, frame, vol, flag);
  for (i = 0; i < 16; i++) {
    SW(0x26c + 2 * i, W(0x24c + 2 * i));
    SW(0x24c + 2 * i, frame[i]);
  }
  if (flag)
    for (i = 0; i < 4; i++) SW(0x24c + 2 * i, fx_ftol(bark_of(DBL(W(0x24c + 2 * i)))));
  SQ(0x358, fx_mul(DBL(vol), G218));
}

static int changed(Syn *s, int i, int first)
{
  orp_s32 d;
  if (first) return 1;
  d = W(0x24c + 2 * i) - W(0x26c + 2 * i);
  if (d < 0) d = -d;
  return d > W(0x28c + 2 * i);
}

/* 0x2320d080: smooth the frame parameters over the sub-blocks */
static void params_update(Syn *s, int first)
{
  orp_s32 i, j, n = W(0x1de), cnt;
  orp_f80 a, b, r;
  for (i = 0; i < 12; i++) SW(0x2ac + 2 * i, changed(s, i, first));
  SW(0x2c6, changed(s, 13, first));
  SW(0x2c8, changed(s, 14, first));
  s->m[0xa329] = s->m[0xa328];
  s->m[0xa328] = (orp_u8)(W(0x264) <= 1);
  s->m[0xa32a] = (orp_u8)(W(0x264) >= CW(0x24) - 1);
  s->m[0x340] = 0;
  if (s->m[0xa328]) {
    cnt = 0;
    for (i = 0; i < 8; i++)
      if (W(0x2b4 + 2 * i) != 0 && W(0x254 + 2 * i) > W(0x274 + 2 * i)) cnt++;
    s->m[0x340] = (orp_u8)(cnt >= 2);
  }
  for (j = 0; j < 4; j++) {
    orp_s32 ax, dx;
    int keep = 0;
    if (W(0x2b4 + 2 * j) == 0) continue;
    ax = W(0x254 + 2 * j);
    dx = W(0x274 + 2 * j);
    if (ax > 0) keep = dx >= ax + CW(0x7c6);
    else if (ax == 0) keep = dx >= CW(0x7c8);
    if (keep) {
      SW(0x24c + 2 * j, W(0x26c + 2 * j));
      SW(0x2ac + 2 * j, 0);
    }
  }
  a = fx_sub(DBL(W(0x254) - W(0x256)), CQ(0x7d0));
  if (fx_cmp(a, G250) < 0) a = G250;
  b = fx_sub(DBL(W(0x24e)), CQ(0x7d8));
  if (fx_cmp(b, G250) < 0) b = G250;
  r = fx_div(fx_mul(a, b), CQ(0x7e0));
  SQ(0x310, r);
  if (fx_cmp(r, G298) > 0) SQ(0x310, G298);
  for (i = 0; i < 15; i++) {
    orp_u8 *out;
    orp_f80 val;
    int fo = 0xab50 + 0x68 * i;
    if (i == 12) continue;
    out = P(0x2d0 + 4 * i);
    val = fx_dbl(DBL(W(0x24c + 2 * i)));
    if (W(0x2ac + 2 * i) != 0) {
      OrpFilt f;
      for (j = 0; j < n; j++) SBQ(out, j, val);
      f_load(s, fo, &f);
      orp_filt_dc(&f, val);
      f_store(s, fo, &f);
    } else {
      for (j = 0; j < n; j++) SBQ(P(0x2cc), j, val);
      f_run2(s, fo, P(0x2cc), out, n, 0);
    }
  }
  for (i = 0; i < 8; i++) {
    orp_u8 *bq = P(0x2e0 + 4 * i);
    for (j = 0; j < n; j++) {
      orp_s32 ax = S16(fx_ftol(fx_sub(BQ(bq, j), G2a0)));
      orp_s32 lim = S16(CW(0x24) - 1), edx = ax > 0 ? ax : 0;
      if (edx >= lim) ax = lim;
      else if (ax <= 0) ax = 0;
      memcpy(bq + 8 * j, P(0x20) + 8 * ax, 8);
    }
  }
}

/* 0x2320d480: glottal pulse source */
static void voice_source(Syn *s)
{
  orp_s32 idx = W(0x26a), j, m, nb = W(0x1de), blk = W(0x1e0);
  const orp_u8 *tab72 = s->cfg + 0xb8 + idx * 0x90;
  const orp_u8 *tab18 = s->cfg + 0x658 + idx * 36;
  int meano = 0x378 + idx * 0xff8;
  orp_u8 *out = P(0x1ec);
  orp_u32 rate = (orp_u32)CL(0), d72 = rate / 72;
  for (j = 0; j < nb; j++) {
    orp_s32 step = fx_ftol(BQ(P(0x304), j));
    orp_u32 per = (orp_u32)fx_ftol(BQ(P(0x308), j));
    orp_f80 mean;
    if (per > 0x226) per = 0x226;
    if (per < 0x28) per = 0x28;
    mean = Q(meano + 8 * (orp_s32)((per - 0x28) / 10));
    for (m = 0; m < blk; m++) {
      SL(0x31c, L(0x31c) + (orp_s32)per);
      SL(0x318, L(0x318) + step);
      if (L(0x318) > (orp_s32)rate) {
        if (L(0x328) >= 0x48) pulse_state_clear(s);
        else SL(0x318, 0);
      }
      if (L(0x31c) > (orp_s32)d72) {
        while (L(0x328) < 0x48) {
          orp_s32 a = L(0x328) + 1;
          SL(0x31c, L(0x31c) - (orp_s32)d72);
          SL(0x328, a);
          SQ(0x320, fx_sub(DBL(rw(tab72 + 2 * a - 2)), mean));
          if (!(L(0x31c) > (orp_s32)d72)) break;
        }
      }
      SQ(0x368, fx_add(Q(0x368), Q(0x320)));
      SL(0x32c, L(0x328) >> 2);
      SQ(0x360, fx_sub(Q(0x360), G278));
      memcpy(out, s->m + 0x320, 8);
      out += 8;
      if (L(0x328) >= 0x48) { SL(0x320, 0); SL(0x324, 0); }
    }
    if (L(0x32c) < 0x12) SBW(P(0x1f0), j, rw(tab18 + 2 * L(0x32c)));
    else SBW(P(0x1f0), j, 0);
  }
}

/* 0x2320d720: noise source */
static void noise_source(Syn *s)
{
  orp_s32 half = (orp_u16)S16(W(0x334) >> 1), i = 0, n = W(0x1dc);
  orp_u8 *out = P(0x1e8);
  if (s->m[0x340]) {
    orp_s32 k, c = L(0x350);
    for (k = 0; k < c; k++) { wl(out + 8 * k, 0); wl(out + 8 * k + 4, 0); }
    memcpy(P(0x1e8) + 8 * L(0x354), s->m + 0x348, 8);
    i = L(0x350);
    s->m[0x340] = 0;
  }
  for (; i < n; i++) {
    orp_s32 r = orp_mod(W(0x332) * W(0x330) + 1, W(0x334));
    SW(0x330, r);
    SBQ(out, i, fx_mul(DBL((orp_s32)S16(r) - half), Q(0x338)));
  }
  f_run1(s, 0xa398, P(0x1e8), P(0x1e4), n);
}

/* 0x2320d870: mix voice and noise for the 8 parallel branches */
static void mix_sources(Syn *s)
{
  orp_s32 k, j, i, nb = W(0x1de), blk = W(0x1e0), lim = S16(CW(0x26) - 1);
  for (k = 0; k < 8; k++) {
    const orp_u8 *amp = P(0x2e0 + 4 * k);
    orp_u8 *wout = P(0x1f4 + 4 * k), *out = P(0x214 + 4 * k);
    orp_s32 ax = S16(CW(0x88 + 2 * k) + W(0x264)), c, off = 0;
    orp_f80 A, B;
    if (ax < 0) ax = 0;
    if (ax > lim) ax = lim;
    A = BQ(P(0x24), ax);
    B = BQ(P(0x24), lim - ax);
    c = fx_ftol(fx_mul(CQ(0x18), B));
    for (j = 0; j < nb; j++) {
      orp_f80 a = BQ(amp, j), m1, m2;
      SBW(wout, j, fx_ftol(fx_mul(DBL(BW(P(0x1f0), j)), A)) + c);
      m1 = fx_dbl(fx_mul(a, B));
      m2 = fx_dbl(fx_mul(a, A));
      for (i = 0; i < blk; i++)
        SBQ(out, off + i, fx_add(fx_mul(BQ(P(0x1ec), off + i), m2), fx_mul(BQ(P(0x1e4), off + i), m1)));
      if (blk) orp_fpu_finit();
      off = S16(off + blk);
    }
  }
}

/* set the resonator of filter fo for one sub-block; returns nothing,
 * writes p1/p2 (and the gain when g is given) */
static void formant_coefs(Syn *s, int fo, orp_s32 fi, orp_s32 cx, const orp_f80 *g)
{
  orp_f80 c = fx_mul(tab_q(s, P(0x14), fi), tab_q(s, P(0x18), cx)), r2 = tab_q(s, P(0x1c), cx);
  if (!g) {
    SQ(fo + 0x38, c);
    SQ(fo + 0x40, r2);
  } else {
    orp_f80 t;
    SQ(fo + 0x38, c);
    SQ(fo + 0x40, r2);
    t = fx_sub(G298, c);
    t = fx_sub(t, r2);
    SQ(fo + 0x30, fx_mul(t, *g));
  }
}

static orp_s32 bw_index(const orp_u8 *wtab, const orp_u8 *tab17, orp_s32 j, orp_s32 add)
{
  orp_s32 cx = S16(BW(tab17, BW(wtab, j)) + add);
  return (orp_s16)S16(cx) >> 3;
}

/* 0x2320da30: formant filter bank */
static void formants(Syn *s)
{
  orp_s32 n = W(0x1dc), nb = W(0x1de), blk = W(0x1e0), j, k, add, cnt;
  orp_u8 *acc = P(0x238), *tmp = P(0x234);
  for (j = 0; j < n; j++) SBQ(acc, j, G250);
  /* cascade-free parallel branches for formants 3 and 4 */
  for (k = 0; k < 2; k++) {
    int fo = 0xa5a0 + 0x68 * k;
    const orp_u8 *freq = P(0x2d8 + 4 * k), *in = P(0x21c + 4 * k), *wt = P(0x1fc + 4 * k), *t17 = P(0x244 + 4 * k);
    add = fx_ftol(fx_mul(DBL(CW(0xac + 2 * k)), Q(0x310)));
    memcpy(s->m + fo + 0x30, s->cfg + 0x58 + 8 * k, 8);
    for (j = 0; j < nb; j++) {
      orp_s32 fi = S16(fx_ftol(BQ(freq, j)));
      formant_coefs(s, fo, fi, bw_index(wt, t17, j, add), NULL);
      f_run2(s, fo, in + 8 * j * blk, acc + 8 * j * blk, blk, 1);
    }
  }
  /* formant 2 with its zero */
  {
    orp_f80 g = CQ(0x50);
    const orp_u8 *freq = P(0x2d4), *in = P(0x218), *wt = P(0x1f8), *t17 = P(0x240);
    add = fx_ftol(fx_mul(DBL(CW(0xaa)), Q(0x310)));
    for (j = 0; j < nb; j++) {
      orp_s32 fi = S16(fx_ftol(BQ(freq, j)));
      formant_coefs(s, 0xa538, fi, bw_index(wt, t17, j, add), &g);
      f_run2(s, 0xa538, in + 8 * j * blk, tmp + 8 * j * blk, blk, 0);
      f_run2(s, 0xa468, tmp + 8 * j * blk, acc + 8 * j * blk, blk, 1);
    }
  }
  /* formant 1 */
  {
    orp_f80 g = CQ(0x48);
    const orp_u8 *freq = P(0x2d0), *wt = P(0x1f4), *t17 = P(0x23c);
    orp_u8 *in = P(0x214);
    add = fx_ftol(fx_mul(DBL(CW(0xa8)), Q(0x310)));
    for (j = 0; j < n; j++) SBQ(in, j, fx_sub(BQ(in, j), BQ(P(0x218), j)));
    for (j = 0; j < nb; j++) {
      orp_s32 fi = S16(fx_ftol(BQ(freq, j)));
      formant_coefs(s, 0xa4d0, fi, bw_index(wt, t17, j, add), &g);
      f_run2(s, 0xa4d0, in + 8 * j * blk, acc + 8 * j * blk, blk, 1);
    }
  }
  /* fixed high formants */
  cnt = ((orp_u32)0x4e20 < (orp_u32)CL(0)) ? 4 : 2;
  for (k = 0; k < cnt; k++) {
    int fa = 0xa670 + 0x138 * k, fb = fa + 0x68, fc = fa + 0xd0;
    memcpy(s->m + fa + 0x30, s->cfg + 0x68 + 8 * k, 8);
    f_run2(s, fa, P(0x224 + 4 * k), tmp, n, 0);
    f_run2(s, fb, tmp, tmp, n, 0);
    f_run2(s, fc, tmp, acc, n, 1);
  }
}

/* 0x2320e170: synthesise one frame; returns the number of samples */
orp_s32 orp_synth_generate(Syn *s, int first, orp_s16 *pcm)
{
  orp_s32 n, i;
  params_update(s, first);
  if (s->m[0xa328]) {
    n = W(0x1dc);
    for (i = 0; i < n; i++) SBQ(P(0x1ec), i, G250);
    n = W(0x1de);
    for (i = 0; i < n; i++) SBW(P(0x1f0), i, 0);
  } else {
    if (s->m[0xa329]) pulse_state_clear(s);
    voice_source(s);
  }
  noise_source(s);
  mix_sources(s);
  formants(s);
  f_norm(s, 0xa400, fx_dbl(fx_mul(Q(0x358), G2a8)), G250, fx_dbl(fild64((orp_u32)CL(0))));
  {
    int o = 0xa400;
    orp_f80 z1 = Q(o + 0x50), p2 = Q(o + 0x40), p1 = Q(o + 0x38), g = Q(o + 0x30), z2 = Q(o + 0x48);
    orp_f80 s2 = Q(o + 0x60), s1 = Q(o + 0x58), v, y, t;
    const orp_u8 *in = P(0x238);
    n = W(0x1dc);
    for (i = 0; i < n; i++) {
      v = fx_mul(BQ(in, i), g);
      v = fx_add(v, fx_mul(p1, s1));
      v = fx_add(v, fx_mul(p2, s2));
      t = fx_add(fx_mul(s2, z2), v);
      y = fx_add(fx_mul(z1, s1), t);
      if (!(fx_cmp(y, G2b0) < 0)) pcm[i] = 0x7fff;
      else if (fx_cmp(y, G2b8) < 0) pcm[i] = -0x7fff - 1;
      else {
        int ovf = 0;
        pcm[i] = (orp_s16)fx_to_int_rn(y, 16, &ovf);
      }
      s2 = s1;
      s1 = v;
    }
    SQ(o + 0x58, s1);
    SQ(o + 0x60, s2);
    orp_fpu_finit();
  }
  return W(0x1dc);
}
