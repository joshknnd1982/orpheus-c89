/*
 * Orpheus TTS - sound effects and inserted silences
 * (a3s.dll object at 0x2322bd04, class 0x232074d0 .. 0x23208100).
 *
 * Entry 0 is 100 ms of silence (used for "short pause" commands), entry 1
 * a synthesised chime, entries 2.. are SFX\<n>KHZ\beepNN.wav.
 */
#include <string.h>
#include "orp_eng.h"

#define K(hi, lo) fx_from_dbits(hi, lo)

static int sfx_add(OrpSfx *s, orp_s16 *data, orp_u32 n, int owned)
{
  if (s->n >= ORP_MAX_SFX) return 0;
  s->data[s->n] = data;
  s->len[s->n] = n;
  s->owned[s->n] = owned;
  s->n++;
  return 1;
}

/* 0x23207dc0: synthesise the chime */
static void sfx_chime(OrpSfx *s, orp_s32 rate)
{
  static const orp_u32 F1[5] = { 0x40859000UL, 0x4085e000UL, 0x409ba800UL, 0x40a06800UL, 0x40b32400UL };
  static const orp_u32 B1[5] = { 0xbff00000UL, 0xbff00000UL, 0xc0000000UL, 0xc0000000UL, 0xc0080000UL };
  static const orp_u32 G[5]  = { 0x40690000UL, 0x40790000UL, 0x40668000UL, 0x40628000UL, 0x40550000UL };
  orp_u32 n = (orp_u32)orp_div(rate * 200, 1000), i;
  orp_f80 *in, *out, fs;
  orp_s16 *pcm;
  int k;
  if (n > 0x7d00) n = 0x7d00;
  pcm = (orp_s16 *)orp_alloc((n + 1) * sizeof(orp_s16));
  in = (orp_f80 *)orp_alloc((n + 11) * sizeof(orp_f80));
  out = (orp_f80 *)orp_alloc((n + 1) * sizeof(orp_f80));
  if (!pcm || !in || !out) { orp_free(pcm); orp_free(in); orp_free(out); return; }
  for (i = 0; i < n; i++) { in[i] = fx_zero(); out[i] = fx_zero(); }
  in[10] = K(0x40dd4c00UL, 0);      /* 30000.0 (written even if n <= 10) */
  fs = fx_dbl(fx_from_int(rate));
  for (k = 0; k < 5; k++)
    orp_filt_design(&s->filt[k], 2, K(F1[k], 0), K(B1[k], 0), 1, fx_zero(), fx_zero(), fs);
  for (k = 0; k < 5; k++) { s->filt[k].s1 = fx_zero(); s->filt[k].s2 = fx_zero(); }
  for (k = 0; k < 5; k++) orp_filt_norm(&s->filt[k], K(G[k], 0), K(F1[k], 0), fs);
  for (k = 0; k < 5; k++) {
    OrpFilt *f = &s->filt[k];
    orp_f80 s1 = f->s1, s2 = f->s2;
    orp_u16 cnt = (orp_u16)(n & 0xffff);
    for (i = 0; i < cnt; i++) {
      orp_f80 v, y;
      v = fx_mul(in[i], f->gain);
      v = fx_add(v, fx_mul(f->p1, s1));
      v = fx_add(v, fx_mul(f->p2, s2));
      y = fx_mul(f->z1, s1);
      y = fx_add(y, v);
      out[i] = fx_dbl(fx_add(y, out[i]));
      s2 = s1; s1 = v;
    }
    f->s1 = fx_dbl(s1);
    f->s2 = fx_dbl(s2);
    orp_fpu_finit();
  }
  {
    orp_f80 lo = K(0xc0e00000UL, 0), hi = K(0x40e00000UL, 0);
    for (i = 0; i < n; i++) {
      orp_f80 v = out[i];
      int c = fx_cmp(v, lo);
      orp_f80 t = (c != -1 && c != 0 && c != 2) ? v : lo;
      if (fx_cmp(t, hi) == -1) t = (c != -1 && c != 0 && c != 2) ? v : lo;
      else t = hi;
      pcm[i] = (orp_s16)S16(fx_ftol(t));
    }
  }
  orp_free(in); orp_free(out);
  sfx_add(s, pcm, n, 1);
}

/* 0x23207b20: validate a RIFF/WAVE mono PCM file at the engine rate */
static orp_s16 *wav_samples(const orp_u8 *d, long len, orp_s32 rate, orp_u32 *count)
{
  orp_u32 riff, p, end, csize;
  if (len < 36) return NULL;
  if (RD32(d) != 0x46464952UL) return NULL;           /* RIFF */
  riff = RD32(d + 4);
  end = riff * 2 - 2;
  if (RD32(d + 8) != 0x45564157UL) return NULL;       /* WAVE */
  if (RD32(d + 12) != 0x20746d66UL) return NULL;      /* fmt  */
  if (RD16(d + 20) != 1) return NULL;
  if (RD16(d + 22) != 1) return NULL;
  if ((orp_s32)RD32(d + 24) != rate) return NULL;
  p = 12;
  if (!(p < end)) return NULL;
  for (;;) {
    orp_u32 np;
    if ((long)p + 8 > len) return NULL;
    np = p + RD32(d + p + 4) + 8;
    if ((long)np + 8 > len) { if (!(np < end)) return NULL; return NULL; }
    if (RD32(d + np) == 0x61746164UL) { p = np; break; }   /* data */
    p = np;
    if (!(np < end)) return NULL;
  }
  if (!(p < end)) return NULL;
  csize = RD32(d + p + 4) >> 1;
  if ((long)(p + 8) + (long)csize * 2 > len) csize = (orp_u32)((len - (long)(p + 8)) / 2);
  {
    orp_s16 *s = (orp_s16 *)orp_alloc((csize + 1) * sizeof(orp_s16));
    orp_u32 i;
    if (!s) return NULL;
    for (i = 0; i < csize; i++) s[i] = (orp_s16)S16(RD16(d + p + 8 + 2 * i));
    *count = csize;
    return s;
  }
}

/* 0x232078b0: load silence, chime and beepNN.wav files */
int orp_sfx_load(OrpEngine *e, OrpSfx *s, orp_s32 rate)
{
  orp_u32 n = (orp_u32)orp_div(rate * 100, 1000);
  orp_s16 *sil;
  int i;
  s->n = 0;
  if (n > 0x7d00) n = 0x7d00;
  sil = (orp_s16 *)orp_alloc((n + 1) * sizeof(orp_s16));
  if (!sil) return 0;
  sfx_add(s, sil, n, 1);
  sfx_chime(s, rate);
  for (i = 1; i < 100; i++) {
    char name[64];
    unsigned char *buf = NULL;
    long len = 0;
    orp_u32 cnt = 0;
    orp_s16 *smp;
    sprintf(name, "sfx/%ldkhz/beep%02d.wav", (long)orp_div(rate, 1000), i);
    if (!e->io.read_file || !e->io.read_file(e->io.ctx, name, &buf, &len)) break;
    smp = wav_samples(buf, len, rate, &cnt);
    e->io.free_file(e->io.ctx, buf);
    if (smp) sfx_add(s, smp, cnt, 1);
  }
  s->qn = 0;
  s->pos = 0;
  return s->n;
}

void orp_sfx_free(OrpSfx *s)
{
  int i;
  for (i = 0; i < s->n; i++) if (s->owned[i]) orp_free(s->data[i]);
  s->n = 0;
  orp_free(s->q);
  s->q = NULL; s->qcap = 0;
}

/* 0x23207c90 */
int orp_sfx_enqueue(OrpSfx *s, orp_s32 idx)
{
  if (idx < 0 || idx > s->n - 1) return 0;
  if (s->qn + 1 > s->qcap) {
    orp_u32 nc = s->qcap ? s->qcap * 2 : 16;
    orp_u16 *q = (orp_u16 *)orp_grow(s->q, s->qcap * sizeof(orp_u16), nc * sizeof(orp_u16));
    if (!q) return 0;
    s->q = q; s->qcap = nc;
  }
  s->q[s->qn++] = (orp_u16)idx;
  return 1;
}

/* 0x23207ce0 */
void orp_sfx_reset(OrpSfx *s) { s->qn = 0; s->pos = 0; }

/* 0x23207d00: next chunk of the playing effect (at most max samples) */
const orp_s16 *orp_sfx_chunk(OrpSfx *s, orp_s16 max, orp_s16 *count)
{
  int cur;
  const orp_s16 *p;
  orp_u32 len;
  *count = 0;
  if (s->qn == 0) return NULL;
  cur = s->q[0];
  p = s->data[cur] + s->pos;
  len = s->len[cur];
  if (s->pos + (orp_u32)(orp_s32)max < len) {
    *count = max;
    s->pos += (orp_u32)(orp_s32)max;
    return p;
  }
  *count = S16(len - s->pos);
  if (s->qn > 0) {
    orp_u32 i;
    for (i = 0; i + 1 < s->qn; i++) s->q[i] = s->q[i + 1];
    s->qn--;
  }
  s->pos = 0;
  return p;
}
