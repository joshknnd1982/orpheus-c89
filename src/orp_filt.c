/*
 * Orpheus TTS - second order resonator / anti-resonator section
 * (a3s.dll 0x23202600 .. 0x23202970).
 *
 * Every x87 operation of the original is reproduced in order with the
 * soft FPU so that the results are bit identical.
 */
#include "orp_eng.h"

#define K(hi, lo) fx_from_dbits(hi, lo)
#define C_1_2P1  K(0x3fde79e7UL, 0x9e79e79eUL)   /* 0.476190... */
#define C_2PI    K(0x401921f9UL, 0xf01b866eUL)   /* 6.28318     */
#define C_M2     K(0xc0000000UL, 0)              /* -2.0        */
#define C_M1     K(0xbff00000UL, 0)              /* -1.0        */
#define C_0      K(0, 0)
#define C_1      K(0x3ff00000UL, 0)

static orp_f80 x_exp_of(orp_f80 x)   /* inline 2^(x*log2e) sequence */
{
  orp_f80 t, r;
  t = fx_mul(x, fx_ldl2e());
  r = fx_rndint(t);
  t = fx_sub(t, r);
  t = orp_f2xm1(t);
  t = fx_add(t, fx_one());
  return fx_scale(t, r);
}

/* 0x23202670 */
void orp_filt_design(OrpFilt *f, int type1, orp_f80 f1, orp_f80 b1, int type2,
                     orp_f80 f2, orp_f80 b2, orp_f80 fs)
{
  orp_f80 lim, r, w, c;
  lim = fx_mul(fs, C_1_2P1);
  f->f1 = f1; f->b1 = b1; f->f2 = f2; f->b2 = b2;
  f->p1 = C_0; f->p2 = C_0; f->z2 = C_0; f->z1 = C_0;
  f->type1 = 0; f->type2 = 0;
  if (!(fx_cmp(f1, lim) < 0)) return;
  if (!(fx_cmp(f2, lim) < 0)) return;
  /* poles */
  r = x_exp_of(fx_div(fx_mul(b1, C_2PI), fs));
  w = fx_div(fx_mul(f1, C_2PI), fs);
  if (type1 == 2) {
    orp_f80 rc, rr;
    c = orp_fcos(w);
    f->type1 = 2;
    rc = fx_mul(c, r);
    rr = fx_mul(r, r);
    rc = fx_add(rc, rc);
    rr = fx_neg(rr);
    f->p1 = fx_dbl(rc);
    f->p2 = fx_dbl(rr);
  } else if (type1 == 1) {
    f->p1 = fx_dbl(r);
    f->p2 = C_0;
    f->type1 = 1;
  }
  /* zeros */
  r = x_exp_of(fx_div(fx_mul(b2, C_2PI), fs));
  w = fx_div(fx_mul(f2, C_2PI), fs);
  if (type2 == 2) {
    orp_f80 rc, rr;
    c = orp_fcos(w);
    f->type2 = 2;
    rc = fx_mul(c, r);
    rr = fx_mul(r, r);
    rc = fx_mul(rc, C_M2);
    f->z2 = fx_dbl(rr);
    f->z1 = fx_dbl(rc);
  } else if (type2 == 1) {
    f->z1 = fx_dbl(fx_neg(r));
    f->z2 = C_0;
    f->type2 = 1;
  }
}

/* 0x23202600 */
void orp_filt_init(OrpFilt *f, int type1, orp_f80 f1, orp_f80 b1, int type2,
                   orp_f80 f2, orp_f80 b2, orp_f80 fs)
{
  f->s1 = C_0; f->s2 = C_0;
  orp_filt_design(f, type1, f1, b1, type2, f2, b2, fs);
  f->gain = C_1;
}

/* 0x23202800: magnitude of the response at frequency fr */
orp_f80 orp_filt_mag(const OrpFilt *f, orp_f80 fr, orp_f80 fs)
{
  orp_f80 w, cw, w2, c2w, a1a2, C, P, a1sq, b2p1, F, a2F, Dc2, Q, S, T, U, num, t;
  w = fx_div(fx_mul(fr, C_2PI), fs);
  cw = orp_fcos(w);
  w2 = fx_add(w, w);
  a1a2 = fx_mul(f->p2, f->p1);
  c2w = orp_fcos(w2);
  a1a2 = fx_sub(a1a2, f->p1);
  C = fx_dbl(cw);
  P = fx_mul(a1a2, C);
  a1sq = fx_mul(f->p1, f->p1);
  P = fx_mul(P, C_M2);
  b2p1 = fx_sub(f->z2, C_M1);
  F = fx_dbl(f->p2);
  a2F = fx_mul(f->p2, F);
  F = fx_dbl(c2w);
  Dc2 = F;
  Q = fx_mul(b2p1, f->z1);
  S = fx_sub(a1sq, P);                 /* fsubp st(2),st */
  c2w = fx_mul(c2w, C_M2);
  Dc2 = fx_mul(Dc2, f->p2);
  c2w = fx_sub(f->z2, c2w);            /* fsubr b2 */
  S = fx_add(S, a2F);                  /* faddp st(2),st */
  Dc2 = fx_add(Dc2, Dc2);
  Q = fx_mul(Q, C);
  T = fx_sub(S, C_M1);
  U = fx_mul(c2w, f->z2);
  F = fx_dbl(f->z1);
  Q = fx_mul(Q, C_M2);
  t = fx_mul(F, F);
  T = fx_sub(T, Dc2);                  /* fsubp st(3),st */
  U = fx_sub(U, Q);                    /* fsubp st(3),st */
  F = fx_dbl(T);
  num = fx_add(U, t);
  num = fx_sub(num, C_M1);
  C = fx_dbl(num);
  if (fx_cmp(T, C_0) == 0) return C_1;
  return fx_sqrt(fx_div(C, F));
}

/* 0x232028f0: normalise the gain so that |H(fr)| == g */
void orp_filt_norm(OrpFilt *f, orp_f80 g, orp_f80 fr, orp_f80 fs)
{
  orp_f80 m = orp_filt_mag(f, fr, fs);
  if (fx_cmp(m, C_0) == 0) f->gain = C_1;
  else f->gain = fx_dbl(fx_div(g, m));
}

/* 0x23202940: state for a given DC level */
void orp_filt_dc(OrpFilt *f, orp_f80 x)
{
  orp_f80 t = fx_sub(fx_add(f->z1, f->z2), C_M1);
  if (fx_cmp(t, C_0) == 0) { f->s2 = C_0; f->s1 = C_0; }
  else { t = fx_dbl(fx_div(x, t)); f->s2 = t; f->s1 = t; }
}

/* one sample of the inline filter loop used by 0x2320e170 / 0x23207dc0:
 * returns y, updates the state */
orp_f80 orp_filt_step(OrpFilt *f, orp_f80 x)
{
  orp_f80 v, s2b, y;
  v = fx_mul(x, f->gain);
  v = fx_add(v, fx_mul(f->p1, f->s1));
  v = fx_add(v, fx_mul(f->p2, f->s2));
  s2b = fx_mul(f->s2, f->z2);
  s2b = fx_add(s2b, v);
  y = fx_mul(f->z1, f->s1);
  y = fx_add(y, s2b);
  f->s2 = f->s1;
  f->s1 = v;
  return y;
}
