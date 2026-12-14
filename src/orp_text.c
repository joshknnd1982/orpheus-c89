/*
 * Orpheus TTS - text processing stages.
 *
 * The original is a small C++ class hierarchy (a3s.dll 0x232081a0 ..
 * 0x2320b150).  A stage owns an array of 20 byte units and applies one of
 * the language's rule tables to it, writing the result into the next stage.
 * Record "pointers" of the original are kept as indexes into the array.
 */
#include <string.h>
#include "orp_eng.h"

#define REC_MARGIN 16

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */

/* binary search used throughout the original (0x23210c10 and inlined
 * copies).  Returns the index of key, or n if it is not found. */
orp_s16 orp_bsearch16(const orp_u8 *base, int stride, orp_u16 nn, orp_u16 key)
{
  orp_s16 n = S16(nn), lo, hi, cnt;
  orp_s32 mid;
  if (n <= 0) return n;
  lo = 0;
  hi = S16(n - 1);
  cnt = S16(orp_div(S16(2 * (orp_s32)n + 2), 2));
  while (cnt != 0) {
    orp_u16 k;
    mid = orp_div((orp_s32)lo + (orp_s32)hi, 2);
    k = RD16(base + (orp_s32)stride * (orp_s32)S16(mid));
    if (key > k) lo = S16(mid + 1);
    else if (key == k) return S16(mid);
    else hi = S16(mid - 1);
    cnt = S16(orp_div(cnt, 2));
  }
  return n;
}

static int ensure_rec(OrpStage *s, orp_u32 need)
{
  need += REC_MARGIN;
  if (need > s->reccap) {
    orp_u32 nc = s->reccap ? s->reccap : 1024;
    void *p;
    while (nc < need) nc *= 2;
    p = orp_grow(s->rec, s->reccap * sizeof(OrpRec), nc * sizeof(OrpRec));
    if (!p) return 0;
    s->rec = (OrpRec *)p; s->reccap = nc;
  }
  if (need > s->idxcap) {
    orp_u32 nc = s->idxcap ? s->idxcap : 1024;
    void *p;
    while (nc < need) nc *= 2;
    p = orp_grow(s->idx, s->idxcap * sizeof(orp_u16), nc * sizeof(orp_u16));
    if (!p) return 0;
    s->idx = (orp_u16 *)p; s->idxcap = nc;
  }
  return 1;
}

static int ensure_seg(OrpStage *s, orp_u32 need)
{
  if (need > s->segcap) {
    orp_u32 nc = s->segcap ? s->segcap : 1024;
    void *p;
    while (nc < need) nc *= 2;
    p = orp_grow(s->seg, s->segcap * sizeof(OrpSeg), nc * sizeof(OrpSeg));
    if (!p) return 0;
    s->seg = (OrpSeg *)p; s->segcap = nc;
  }
  return 1;
}

static void set_end(OrpRec *r)
{
  r->ch = 0xff; r->ph = 0xff; r->c = 0; r->e = 0; r->f10 = 0; r->flags = 0;
}

static orp_u16 tab_kind(const OrpCharTab *t) { return t ? t->a : 4; }

/* ------------------------------------------------------------------ */
/* virtual methods                                                     */
/* ------------------------------------------------------------------ */

/* v3: reset read/write positions (0x232083b0, 0x23208d20, 0x23209a20, 0x23209ed0) */
static void st_resetptrs(OrpStage *s)
{
  s->rd = s->wr = 2;
  s->ird = s->iwr = 2;
  s->x50 = s->x54 = s->x58 = 2;
  s->written = 0;
  s->count = 0;
}

/* v2: make room for n more units (0x232083e0 ...).  Only bookkeeping
 * of +0x34 matters for the output. */
static int st_grow(OrpStage *s, orp_u32 n)
{
  s->written += n;
  return ensure_rec(s, s->written + 4);
}

/* v5: emit characters (0x23208930) */
static void st_emit_chars(OrpStage *s, const orp_u8 *chars, orp_u32 lang, orp_u16 c,
                          orp_u16 e, orp_u16 f10, orp_u16 n)
{
  orp_u32 k;
  if (!st_grow(s, n)) return;
  for (k = 0; k < n; k++) {
    OrpRec *w = &s->rec[s->wr];
    orp_u16 ch = chars[k];
    orp_s16 i;
    w->ch = ch;
    i = orp_bsearch16(s->tab->data, 6, s->tab->n, ch);
    s->idx[s->iwr] = (orp_u16)i;
    if ((orp_u16)i == s->tab->n) { w->ph = 0x20; w->flags = 0; }
    else {
      w->ph = RD16(s->tab->data + 6 * (orp_s32)i + 2);
      w->flags = RD16(s->tab->data + 6 * (orp_s32)i + 4);
    }
    s->iwr++;
    s->count++;
    w->c = c; w->e = e; w->lang = lang; w->f10 = f10;
    s->wr++;
  }
}

/* v4: finish - keep a soft trailing space and an end sentinel (0x23208360) */
static void st_finish(OrpStage *s)
{
  static const orp_u8 sp[1] = { 0x20 };
  st_emit_chars(s, sp, 0, 0, 0, 0, 1);
  set_end(&s->rec[s->wr]);
  s->wr--;
  s->count--;
}

/* F8ab0: copy n units from src into s */
static void st_copy(OrpStage *s, OrpStage *src, orp_u32 n)
{
  orp_u32 k;
  if (!st_grow(s, n)) return;
  for (k = 0; k < n; k++) {
    const OrpRec *r = &src->rec[src->rd];
    OrpRec *w = &s->rec[s->wr];
    w->ch = r->ph;
    w->ph = r->ph;
    w->flags = r->flags;
    w->c = r->c;
    w->f12 = r->f12;
    w->e = r->e;
    w->lang = r->lang;
    w->f10 = r->f10;
    s->wr++; src->rd++;
    s->idx[s->iwr] = src->idx[src->ird];
    s->iwr++; src->ird++;
    s->count++;
  }
}

/* v6: mask of e bits that prevent a literal match */
static orp_u16 st_v6(OrpStage *s, OrpStage *out)
{
  if (s->kind == ORP_ST_TEXT) return tab_kind(out->tab) == 1 ? 4 : 0;
  return 0;
}

/* v7: consume queued parameter commands as text units are used */
static void st_v7(OrpEngine *e, OrpStage *s, OrpStage *out)
{
  if (s->kind == ORP_ST_TEXT && tab_kind(out->tab) == 1) {
    orp_u16 k = s->rec[s->rd].f10;
    while (k-- > 0) orp_params_pop_text(&e->params, 0);
  }
}

/* v8 (called on the output stage): no rule matched the source unit */
static void st_v8(OrpStage *s, OrpStage *src)
{
  if (s->kind == ORP_ST_A) {          /* 0x23209cd0 */
    if (tab_kind(src->tab) != 0) st_copy(s, src, 1);
    else { src->rd++; src->ird++; }
    return;
  }
  if (s->kind == ORP_ST_B) {          /* 0x2320a250 */
    const OrpRec *r;
    if (tab_kind(src->tab) != 0) { st_copy(s, src, 1); return; }
    r = &src->rec[src->rd];
    s->orflags |= r->e;
    s->sum = U16(s->sum + r->f10);
    s->lang = r->lang;
    if (s->sum != 0 && r->ph == 0) {
      if (st_grow(s, 1)) {
        OrpRec *w = &s->rec[s->wr];
        w->ch = 0; w->ph = 0; w->flags = 0x8000;
        w->c = r->c; w->f12 = r->f12;
        w->e = s->orflags; w->lang = s->lang; w->f10 = s->sum;
        s->wr++;
        s->idx[s->iwr] = src->idx[src->ird];
        s->iwr++;
        s->count++;
      }
      s->sum = 0; s->orflags = 0;
    }
    src->rd++; src->ird++;
    return;
  }
  st_copy(s, src, 1);                 /* 0x23208920 */
}

/* string classes (0x2320b070): list of u16 strings for a class symbol */
static const orp_u8 *strclass(const OrpRuleTab *rt, orp_u16 sym)
{
  orp_s16 i;
  orp_s16 n = S16(rt->n1);
  for (i = 0; i < n; i++)
    if ((orp_u16)RD16(rt->keys1 + 2 * i) == sym) break;
  if (i >= n) return NULL;
  return rt->data1 + RD32(rt->offs1 + 4 * i);
}

static const orp_u8 *wstr_next(const orp_u8 *s) /* 0x23210da0 */
{
  orp_u16 c = RD16(s); s += 2;
  if (c) { do { c = RD16(s); s += 2; } while (c); }
  return s;
}
static const orp_u8 *wstr_last(const orp_u8 *s) /* 0x23210d80 */
{
  return wstr_next(s) - 4;
}

/* 0x23210dc0: compare a class string against units, walking both in the
 * direction dir.  A space in the string matches any non-letter unit. */
static orp_s16 wstr_match(const OrpRec *R, long r, const orp_u8 *s, orp_s16 dir)
{
  orp_s16 res = 1;
  orp_u16 c = RD16(s);
  while (c != 0 && res == 1) {
    if (c == 0x20) {
      if (R[r].flags & 0x80) res = 0;
      else { r += dir; s += 2 * dir; }
    } else if (R[r].ph == c) { r += dir; s += 2 * dir; }
    else res = 0;
    c = RD16(s);
  }
  return res;
}

static orp_s16 class_strings(OrpStage *s, long *pp, orp_u16 sym, orp_s16 dir)
{
  const orp_u8 *list, *str;
  orp_s16 r;
  list = strclass(s->rules, sym);
  if (!list) return 0;
  str = list + 2;
  for (;;) {
    r = wstr_match(s->rec, *pp, (dir == 1) ? str : wstr_last(str), dir);
    if (r != 0) break;
    str = wstr_next(str);
    if (RD16(str) == 0) break;
  }
  if (r == 1) {
    orp_u32 len = 0;
    const orp_u8 *q = str;
    while (RD16(q)) { len++; q += 2; }
    *pp += (long)len * dir;
  }
  return r;
}

/* v1 for the text stage (0x232092a0) */
static orp_s16 classmatch_text(OrpEngine *e, OrpStage *s, long *pp, orp_u16 sym, orp_s16 dir)
{
  OrpRec *R = s->rec;
  orp_s16 r = 0;
  OrpRec *p = &R[*pp];
  switch (sym) {
  case 0x20: if (p->flags & 0x201) { *pp += dir; r = 1; } break;
  case '!': if (p->flags & 0x4) { *pp += dir; r = 1; } break;
  case '#':
    if (p->flags & 0x40) { do { *pp += dir; } while (R[*pp].flags & 0x40); r = 1; }
    break;
  case '+': if (p->flags & 0x20) { *pp += dir; r = 1; } break;
  case '.': if (p->flags & 0x8) { *pp += dir; r = 1; } break;
  case '/': {
    orp_s32 sp = orp_param_cur(&e->params, 3);
    orp_u16 nf = R[*pp + 1].flags;
    r = 0;
    if (nf & 0x80) r = (sp & 1) ? 1 : 0;
    if (nf & 0x100) r = ((sp >> 1) & 1) ? 1 : 0;
    if (nf & 0x1) r = ((sp >> 3) & 1) ? 1 : 0;
    if (nf == 0 || (nf & 0x200)) r = ((sp >> 2) & 1) ? 1 : 0;
    break;
  }
  case ':':
    if (p->flags & 0x4) { do { *pp += dir; } while (R[*pp].flags & 0x4); }
    r = 1;
    break;
  case '?': if (p->flags & 0x100) { *pp += dir; r = 1; } break;
  case '*':
    while (R[*pp].flags & 0x100) *pp += dir;
    r = 1;
    break;
  case '$': {
    orp_u16 ph = p->ph;
    if (p->flags & 0x100) { *pp += dir; r = (ph == 0x30) ? 0 : 1; }
    break;
  }
  case '<': {
    long q;
    r = 0;
    if (p->flags & 0x100) {
      *pp += dir;
      q = *pp;
      if (R[q].ph == 0xff) r = -1;
      else if (R[q].flags & 0x100) {
        *pp += dir;
        q = *pp;
        if (R[q].ph == 0xff) r = -1;
        else if (R[q].flags & 0x100) { *pp += dir; r = 1; }
        else r = 0;
      }
    }
    if (s->final) {
      if (*pp >= s->wr) r = -1;
    } else if (r == -1) r = 0;
    break;
  }
  case 0xfe: if (p->ph == 0xfe) { *pp += dir; r = 1; } break;
  default:
    if (s->final && p->c == 0xff) { r = -1; break; }
    r = (((orp_s32)S16(s->cur_c) | 0x20) == ((orp_s32)sym | 0x20)) ? 1 : 0;
    break;
  }
  if (r == 0) r = class_strings(s, pp, sym, dir);
  return r;
}

/* v1 for stage A (0x23209d10) */
static orp_s16 classmatch_a(OrpStage *s, long *pp, orp_u16 sym, orp_s16 dir)
{
  OrpRec *R = s->rec;
  orp_s16 r = 0;
  if (sym == 0x20) {
    orp_u16 ph = R[*pp].ph;
    if (ph == 0x20 || ph == 0xff) { *pp += dir; r = 1; }
  } else if (sym == ':') {
    if (R[*pp].flags & 2) { do { *pp += dir; } while (R[*pp].flags & 2); }
    r = 1;
  }
  if (r == 0) r = class_strings(s, pp, sym, dir);
  return r;
}

/* v1 for stage B (0x2320a360) */
static orp_s16 classmatch_b(OrpStage *s, long *pp, orp_u16 sym, orp_s16 dir)
{
  OrpRec *R = s->rec;
  switch (sym) {
  case ' ':
    if (R[*pp].flags & 0xc000) { do { *pp += dir; } while (R[*pp].flags & 0xc000); return 1; }
    return 0;
  case '!': if (R[*pp].flags & 0x40) { *pp += dir; return 1; } return 0;
  case '.': if (R[*pp].flags & 0x20) { *pp += dir; return 1; } return 0;
  case '<': if ((R[*pp].flags & 0x41) == 0x41) { *pp += dir; return 1; } return 0;
  case ':':
    if (R[*pp].flags & 0x2000) *pp += dir;
    if (R[*pp].flags & 0x40) { do { *pp += dir; } while (R[*pp].flags & 0x40); }
    return 1;
  case '^': if (R[*pp].flags & 0x102) { *pp += dir; return 1; } return 0;
  case '#':
    if (R[*pp].flags & 0x2000) *pp += dir;
    if (R[*pp].flags & 0x80) { do { *pp += dir; } while (R[*pp].flags & 0x80); return 1; }
    return 0;
  case '$':
    if (R[*pp].flags & 0x2000) *pp += dir;
    if (R[*pp].flags & 0x82) { do { *pp += dir; } while (R[*pp].flags & 0x82); return 1; }
    return 0;
  default:
    return 0;
  }
}

/* v1 for stage C (0x2320a6a0) */
static orp_s16 classmatch_c(OrpStage *s, long *pp, orp_u16 sym, orp_s16 dir)
{
  OrpRec *R = s->rec;
  if (s->final) {
    if (R[*pp].ph == 0xff) return -1;
    if (*pp >= s->wr) return -1;
  }
  if (sym == 0x20) {
    if (R[*pp].flags == 0) { *pp += dir; return 1; }
    return 0;
  }
  if (sym == 0x23) {
    if (R[*pp].flags == 2) { *pp += dir; return 1; }
    return 0;
  }
  return ((orp_s32)S16(s->cur_c) == (orp_s32)sym) ? 1 : 0;
}

static orp_s16 st_classmatch(OrpEngine *e, OrpStage *s, long *pp, orp_u16 sym, orp_s16 dir)
{
  switch (s->kind) {
  case ORP_ST_TEXT: return classmatch_text(e, s, pp, sym, dir);
  case ORP_ST_A: return classmatch_a(s, pp, sym, dir);
  case ORP_ST_B: return classmatch_b(s, pp, sym, dir);
  default: return classmatch_c(s, pp, sym, dir);
  }
}

/* ------------------------------------------------------------------ */
/* rules                                                               */
/* ------------------------------------------------------------------ */
typedef struct {
  const orp_u8 *left;     /* +0x00 */
  orp_u16 mlen;           /* +0x04 */
  const orp_u8 *match;    /* +0x08 */
  const orp_u8 *right;    /* +0x0c */
  orp_u16 olen;           /* +0x10 */
  const orp_u8 *out;      /* +0x14 */
  orp_u32 next;           /* +0x18 offset of the following rule */
} OrpRule;

/* 0x2320afc0 */
static int rule_parse(const OrpRuleTab *rt, orp_u32 off, OrpRule *r)
{
  const orp_u8 *b = rt->rules;
  r->left = b + off;
  if (b[off] == 0xff) return 0;
  while (b[off] >= 0x20) off++;
  r->mlen = b[off]; off++;
  r->match = b + off;
  off += r->mlen;
  r->right = b + off;
  while (b[off] >= 0x20) off++;
  r->olen = b[off]; off++;
  r->out = b + off;
  r->next = off + r->olen;
  return 1;
}

/* 0x2320a9c0: test one rule at the current read position */
static orp_s16 rule_match(OrpEngine *e, OrpStage *s, OrpStage *out, OrpRule *ru, orp_s16 mode)
{
  OrpRec *R = s->rec;
  orp_s16 res = 1;
  orp_u16 mask;
  long L, M, Rp;
  orp_s16 cnt;
  if (!out || !ru) return 0;
  mask = st_v6(s, out);
  if (orp_param_cur(&e->params, 15) != 0) {
    orp_u16 c = R[s->rd].c;
    if (c == 0x66 || c == 0x74) return 0;
  }
  if (s->final) {
    if (tab_kind(out->tab) == 1) {
      if (R[s->rd].c == 0xff || R[s->rd].ph == 0xff) return -1;
    } else if (R[s->rd].ph == 0xff) return -1;
  }
  L = s->rd - 1;
  Rp = s->rd + mode + ru->mlen;
  M = s->rd + mode;
  cnt = S16(ru->mlen);
  while (cnt-- > 0) {
    orp_u16 ph = R[M].ph;
    if (ph == 0xff) { res = s->final ? -1 : 0; break; }
    if (ru->match[0] == 0xfe) {
      res = st_classmatch(e, s, &M, ru->match[1], 1);
      ru->match += 2;
    } else {
      res = (ph == ru->match[0]) ? 1 : 0;
      if (R[M].e & mask) res = 0;
      M++;
      ru->match++;
    }
    if (res != 1) break;
  }
  if (res != 1) return res;
  while (ru->left[0] >= 0x20) {
    orp_u16 ph = R[L].ph;
    if (ph == 0xff) return 0;
    if (ru->left[0] == 0xfe) {
      res = st_classmatch(e, s, &L, ru->left[1], -1);
      ru->left += 2;
    } else {
      res = (ph == ru->left[0]) ? 1 : 0;
      L--;
      ru->left++;
    }
    if (res != 1) return res;
  }
  while (ru->right[0] >= 0x20) {
    orp_u16 ph = R[Rp].ph;
    if (ph == 0xff) return s->final ? -1 : 0;
    if (ru->right[0] == 0xfe) {
      res = st_classmatch(e, s, &Rp, ru->right[1], 1);
      ru->right += 2;
    } else {
      res = (ph == ru->right[0]) ? 1 : 0;
      Rp++;
      ru->right++;
    }
    if (res != 1) return res;
  }
  return res;
}

/* 0x23208660: write the output of a matched rule into s */
static void st_emit_rule(OrpEngine *e, OrpStage *s, OrpStage *src, const OrpRule *ru, orp_s16 mode)
{
  orp_s16 olen = S16(ru->olen);
  orp_s16 consumed = S16(ru->mlen + mode);
  const orp_u8 *p = ru->out;
  long sr = src->rd;
  orp_s16 last = -1;
  orp_s32 k;
  if (!st_grow(s, (orp_u32)(orp_s32)olen)) return;
  if (olen == 0 && consumed > 0) {
    orp_s16 m;
    for (m = 0; m < consumed; m++) {
      const OrpRec *r = &src->rec[sr + m];
      s->orflags |= r->e;
      s->sum = U16(s->sum + r->f10);
      s->lang = r->lang;
    }
  }
  for (k = 0; k < olen; k++) {
    OrpRec *w = &s->rec[s->wr];
    orp_u16 ch = *p++;
    orp_s16 i, j;
    w->ch = ch;
    i = orp_bsearch16(s->tab->data, 6, s->tab->n, ch);
    s->idx[s->iwr] = (orp_u16)i;
    if ((orp_u16)i == s->tab->n) { w->ph = w->ch; w->flags = 0; }
    else {
      w->ph = RD16(s->tab->data + 6 * (orp_s32)i + 2);
      w->flags = RD16(s->tab->data + 6 * (orp_s32)i + 4);
    }
    if (olen == 1) j = S16(consumed - 1);
    else j = S16(orp_div(((orp_s32)consumed - 1) * k, (orp_s32)olen - 1));
    if ((orp_s32)j > (orp_s32)consumed - 1) j = S16(consumed - 1);
    if (j < 0) j = 0;
    w->c = src->rec[sr + j].c;
    if (last < j) {
      orp_s16 m;
      for (m = S16(last + 1); m <= j; m++) {
        const OrpRec *r = &src->rec[sr + m];
        s->orflags |= r->e;
        s->sum = U16(s->sum + r->f10);
        s->lang = r->lang;
      }
      last = j;
    }
    w->e = s->orflags;
    w->f10 = s->sum;
    w->lang = s->lang;
    s->wr++;
    s->iwr++;
    s->sum = 0;
    s->orflags = 0;
  }
  src->rd++;
  if (consumed > 1) {
    orp_s16 m;
    for (m = 1; m < consumed; m++) {
      st_v7(e, src, s);
      src->rd++;
    }
  }
  s->count += (orp_u32)(orp_s32)olen;
}

/* 0x2320ac40: apply the stage's rule table to n units, writing to out */
static orp_s16 st_apply(OrpEngine *e, OrpStage *s, OrpStage *out, orp_u32 n)
{
  orp_s16 bx = 0;
  const OrpRuleTab *rt;
  OrpRule rule, *rp;
  for (;;) {
    OrpRec *r;
    if (n == 0) break;
    r = &s->rec[s->rd];
    if (r->ph == 0xff) break;
    s->cur_c = r->c;
    bx = 0;
    st_v7(e, s, out);
    rt = s->rules;
    rp = NULL;
    if (!((orp_param_cur(&e->params, 3) & 1) && tab_kind(out->tab) == 1)) {
      orp_s16 i, j;
      r = &s->rec[s->rd];
      i = orp_bsearch16(rt->keys3, 2, rt->n3, r->ph);
      if ((orp_s32)(orp_u16)i != (orp_s32)S16(rt->n3)) {
        j = orp_bsearch16(rt->keys3, 2, rt->n3, s->rec[s->rd + 1].ph);
        if ((orp_s32)(orp_u16)j != (orp_s32)S16(rt->n3)) {
          orp_u32 off = RD32(rt->matrix + 4 * ((orp_s32)i * (orp_s32)S16(rt->n3) + (orp_s32)j));
          if (rule_parse(rt, off, &rule)) rp = &rule;
        }
      }
    }
    while (rp) {
      bx = rule_match(e, s, out, rp, 2);
      if (bx != 0) break;
      if (!rule_parse(rt, rp->next, rp)) rp = NULL;
    }
    if (bx == -1) break;
    if (bx == 1) {
      orp_u32 c;
      st_emit_rule(e, out, s, rp, 2);
      c = (orp_u32)rp->mlen + 2;
      n = (c > n) ? 0 : n - c;
      continue;
    }
    if (bx != 0) continue;
    /* single key rules */
    {
      orp_s16 i = orp_bsearch16(rt->keys2, 2, rt->n2, s->rec[s->rd].ph);
      rp = NULL;
      if ((orp_s32)(orp_u16)i != (orp_s32)S16(rt->n2)) {
        orp_u32 off = RD32(rt->offs2 + 4 * (orp_s32)i);
        if (rule_parse(rt, off, &rule)) rp = &rule;
      }
    }
    while (rp) {
      bx = rule_match(e, s, out, rp, 1);
      if (bx != 0) break;
      if (!rule_parse(rt, rp->next, rp)) rp = NULL;
    }
    if (bx == -1) break;
    if (bx == 0) {
      st_v8(out, s);
      n--;
    } else if (bx == 1) {
      orp_u32 c;
      st_emit_rule(e, out, s, rp, 1);
      c = (orp_u32)rp->mlen + 1;
      n = (c > n) ? 0 : n - c;
    }
  }
  return bx;
}

/* 0x23208bb0 / 0x23208c10: run the stage into out */
static void st_run(OrpEngine *e, OrpStage *s, OrpStage *out, orp_u32 n, int flag)
{
  long rd0 = s->rd;
  s->final = (orp_u8)(flag == 1);
  st_apply(e, s, out, n);
  s->count -= (orp_u32)(s->rd - rd0);
  st_finish(out);
}

/* 0x23208500: split n units starting at index base into segments of the
 * form [units with mask bits][units without mask bits]. */
static void st_segment(OrpStage *s, long base, orp_u16 mask, orp_u32 n)
{
  OrpRec *R = s->rec;
  orp_u32 i = 0, nseg = 0;
  while (i < n) {
    if (R[base + i].ph == 0xff || (R[base + i].flags & mask)) break;
    i++;
  }
  if (i < n) {
    for (;;) {
      orp_u32 start;
      if (R[base + i].ph == 0xff) break;
      ensure_seg(s, nseg + 2);
      start = i;
      s->seg[nseg].start = i;
      while (R[base + i].ph != 0xff && (R[base + i].flags & mask)) i++;
      while (R[base + i].ph != 0xff && !(R[base + i].flags & mask)) i++;
      if (!(R[base + i - 1].flags & mask) || (!s->final && R[base + i].ph == 0xff)) {
        s->seg[nseg].len = (orp_u32)(orp_s32)S16((orp_s32)(i - start));
        nseg++;
      }
      if (i >= n) break;
    }
  }
  ensure_seg(s, nseg + 2);
  s->seg[nseg].start = 0;
  s->seg[nseg].len = 0;
}

/* ------------------------------------------------------------------ */
/* construction                                                        */
/* ------------------------------------------------------------------ */

static void st_reset_all(OrpStage *s)  /* 0x23208310 */
{
  s->pend_n = 0; s->pend_e = 0;
  st_resetptrs(s);
}

void orp_stage_reset_full(OrpStage *s) { st_reset_all(s); }

OrpStage *orp_stage_new(OrpEngine *e, int kind)
{
  static const orp_u8 sp[1] = { 0x20 };
  OrpStage *s = (OrpStage *)orp_alloc(sizeof(OrpStage));
  OrpLang *L;
  if (!s) return NULL;
  s->kind = kind;
  if (!ensure_rec(s, 1024)) { orp_stage_free(s); return NULL; }
  ensure_seg(s, 1024);
  st_resetptrs(s);
  s->cur_c = 0x2d;
  s->lang = orp_lang_id_for_index(e, orp_param_cur(&e->params, 13));
  L = orp_lang_get(e, s->lang);
  if (L) s->tab = &L->ct[kind == ORP_ST_TEXT ? 0 : kind == ORP_ST_A ? 3 : kind == ORP_ST_B ? 1 : 2];
  set_end(&s->rec[0]);
  s->wr = 1;
  if (s->tab) st_emit_chars(s, sp, 0, 0, 0, 0, 1);
  else s->wr = 2;
  s->count = 0;
  return s;
}

void orp_stage_free(OrpStage *s)
{
  if (!s) return;
  orp_free(s->rec); orp_free(s->idx); orp_free(s->seg);
  orp_free(s);
}

/* ------------------------------------------------------------------ */
/* text input stage                                                    */
/* ------------------------------------------------------------------ */

/* 0x23208ed0: append characters and commands */
int orp_text_append(OrpEngine *e, OrpStage *s, const orp_u16 *text, orp_u32 n,
                    const OrpCommand *cmds, orp_u32 ncmds)
{
  OrpLang *L;
  const OrpCharTab *tab;
  orp_u32 i, last;
  if (!st_grow(s, n)) return 0;
  L = orp_lang_get(e, s->lang);
  if (!L) return 0;
  tab = &L->ct[0];
  last = n - 1;
  for (i = 0; i < n; i++) {
    OrpRec *w = &s->rec[s->wr];
    orp_u16 ch;
    orp_s16 k;
    w->e = U16(s->pend_e);
    w->f10 = U16(s->pend_n);
    s->pend_e = 0; s->pend_n = 0;
    w->lang = s->lang;
    if (cmds && ncmds && ((orp_u32)cmds->pos == i || i == last)) {
      while (ncmds) {
        if (!((orp_u32)cmds->pos == i || i == last)) break;
        if (cmds->param == 13) {
          orp_u32 id = orp_lang_id_for_index(e, cmds->value);
          s->lang = id;
          if (id) {
            OrpLang *L2 = orp_lang_get(e, id);
            if (L2) { w->lang = s->lang; tab = &L2->ct[0]; }
          }
        }
        w->e |= orp_param_cmdflag(cmds->param);
        w->f10++;
        cmds++;
        ncmds--;
      }
    }
    ch = text[i];
    w->ch = ch;
    k = orp_bsearch16(tab->data, 6, tab->n, ch);
    s->idx[s->iwr] = (orp_u16)k;
    if ((orp_u16)k == tab->n) { w->ph = w->ch; w->flags = 0x200; }
    else {
      w->ph = RD16(tab->data + 6 * (orp_s32)k + 2);
      w->flags = RD16(tab->data + 6 * (orp_s32)k + 4);
    }
    w->c = 0;
    s->wr++;
    s->iwr++;
  }
  if (!s->final) st_finish(s);
  else set_end(&s->rec[s->wr]);
  s->count += n;
  if (ncmds) {
    s->pend_n = ncmds;
    while (ncmds--) { s->pend_e |= orp_param_cmdflag(cmds->param); cmds++; }
  }
  return 1;
}

/* 0x232091a0: number of units up to and including the next sentence end */
static orp_u32 text_sentence_len(OrpStage *s, orp_u32 *term)
{
  long r = s->rd;
  orp_u32 n = 0;
  OrpRec *R = s->rec;
  *term = 0;
  for (;;) {
    orp_u16 ph = R[r].ph;
    orp_u32 t;
    if (ph == 0xff) break;
    t = (ph == 0x0d || ph == '!' || ph == ',' || ph == '.' || ph == ':' || ph == ';' || ph == '?') ? 1 : 0;
    if (t && (R[r + 1].flags & 0x100)) t = 0;
    if ((R[r + 1].e & 0x1f) == 0x1f) t = 1;
    *term = t;
    r++; n++;
    if (t) break;
  }
  if (!s->final) *term = 1;
  if (R[r].ph == 0xff && n != 0 && !s->final) n--;
  return n;
}

/* 0x23209780: apply the word level rules to each word (segment) */
static void text_words(OrpEngine *e, OrpStage *s, OrpStage *out, int flag)
{
  long saved_rd = s->rd, saved_ird = s->ird;
  orp_u32 saved_count = s->count;
  orp_u32 k;
  long base;
  static const orp_u8 dash[1] = { 0x2d };
  s->count = (orp_u32)(s->rd - s->x50) + saved_count;
  base = s->x50;
  s->rd = s->x50;
  s->ird = s->x58;
  s->final = (orp_u8)(flag == 1);
  st_segment(s, base, 0x180, s->count);
  for (k = 0; s->seg[k].len != 0; k++) {
    long n0 = out->wr - 2;
    long i0 = out->iwr - 2;
    orp_u16 e0, f10;
    orp_u32 lang;
    orp_s16 r;
    s->rd = base + (long)s->seg[k].start;
    e0 = s->rec[s->rd].e;
    lang = s->rec[s->rd].lang;
    f10 = s->rec[s->rd].f10;
    r = st_apply(e, s, out, s->seg[k].len);
    if (r == -1) continue;
    if (r == 0) {
      if (out->x58 > out->wr) { out->wr++; out->count++; }
      else {
        st_emit_chars(out, dash, lang, 0, e0, f10, 1);
        out->x58 = out->wr;
      }
    } else out->x58 = out->wr;
    out->wr = n0 + 3;
    out->iwr = i0 + 3;
  }
  {
    long w = s->final ? out->x58 : out->wr;
    OrpRec *a = &out->rec[w], *b = &out->rec[w + 1];
    a->ch = 0x20; a->ph = 0x20; a->flags = 0; a->c = 0; a->e = 0; a->f10 = 0;
    b->ch = 0xff; b->ph = 0xff; b->c = 0; b->e = 0; b->f10 = 0; b->flags = 0;
  }
  s->x50 = s->rd;
  s->rd = saved_rd;
  s->x58 = s->ird;
  s->ird = saved_ird;
  s->count = saved_count;
}

/* 0x23209bd0: copy word codes from the word stage back into the letters */
static void a_word_codes(OrpStage *s, OrpStage *letters)
{
  long saved = s->rd;
  long base = letters->x54, w = base;
  orp_u32 k, cnt;
  const OrpSeg *seg;
  s->rd = s->x50;
  cnt = (orp_u32)(letters->wr - letters->x54) + letters->count;
  st_segment(letters, base, 0x180, cnt);
  seg = letters->seg;
  for (k = 0; k < s->count; k++) {
    if (s->rec[s->rd].flags == 0) {
      while (s->rec[s->rd].ph != 0xff) {
        if (letters->rec[w - 1].flags == 0x200) letters->rec[w - 1].c = s->rec[s->rd].ph;
        s->rd++;
        if (s->rec[s->rd].flags != 0) break;
      }
    }
    if (s->rec[s->rd].flags != 0) {
      orp_u16 code = s->rec[s->rd].ph;
      orp_u32 m;
      w = base + (long)seg->start;
      for (m = 0; m < seg->len; m++) { letters->rec[w].c = code; w++; }
      s->rd++;
      seg++;
    }
  }
  letters->rec[w].c = 0xff;
  letters->x54 = w;
  s->x50 = s->rd;
  s->rd = saved;
}

/* 0x2320a070: stage B emits pause markers for the prosody stream */
static void b_markers(OrpStage *s, OrpStage *out)
{
  static const orp_u8 c_bar[1] = { 0x7c }, c_sp[1] = { 0x20 }, c_u[1] = { 0x75 }, c_s[1] = { 0x53 };
  orp_u32 left = s->count;
  while (left--) {
    OrpRec *r = &s->rec[s->rd];
    orp_u16 ph = r->ph;
    if (ph == 0xff) break;
    if (ph == 0x20) {
      if (r->c == 0x7c) st_emit_chars(out, c_bar, r->lang, 0x7c, r->e, r->f10, 1);
      else st_emit_chars(out, c_sp, r->lang, r->c, r->e, r->f10, 1);
    } else if (ph == 0x2a) st_emit_chars(out, c_u, r->lang, r->c, r->e, r->f10, 1);
    else if (ph == 0x2b) st_emit_chars(out, c_s, r->lang, r->c, r->e, r->f10, 1);
    else if (ph == 0x0d || ph == '!' || ph == ',' || ph == '.' || ph == ':' || ph == ';' || ph == '?') {
      orp_u8 b1[1];
      b1[0] = (orp_u8)ph;
      st_emit_chars(out, b1, r->lang, r->c, r->e, r->f10, 1);
    }
    s->rd++;
  }
  st_finish(out);
}

/* 0x2320a180 / 0x2320a1a0: propagate pause markers into the phonemes */
static void b_merge(OrpStage *s, OrpStage *marks)
{
  OrpRec *p = &s->rec[s->x50];
  orp_u32 n = s->count;
  OrpRec *m = &marks->rec[marks->rd];
  orp_u32 mn = marks->count;
  orp_u16 cur = 0x20;
  int fresh = 1;
  while (n--) {
    if (p->ph == 0xff) break;
    if (p->flags == 0x1000) {
      if (m->flags == 0) {
        while (mn--) { m++; if (m->flags != 0) break; }
      }
      cur = m->ph; m++;
      fresh = 0;
    } else if (p->flags == 0x8000) {
      if (!fresh) {
        if (m->flags == 0) { cur = m->ph; m++; mn--; }
        else cur = 0x20;
        fresh = 1;
      }
    } else fresh = 0;
    p->f12 = cur;
    p++;
  }
}

/* ------------------------------------------------------------------ */
/* translator                                                          */
/* ------------------------------------------------------------------ */
int orp_translator_init(OrpEngine *e, OrpTranslator *t)
{
  int i;
  memset(t, 0, sizeof(*t));
  t->s34 = orp_stage_new(e, ORP_ST_TEXT);
  t->s38 = orp_stage_new(e, ORP_ST_TEXT);
  t->s3c = orp_stage_new(e, ORP_ST_A);
  t->s40 = orp_stage_new(e, ORP_ST_A);
  t->s54 = orp_stage_new(e, ORP_ST_A);
  t->s44 = orp_stage_new(e, ORP_ST_B);
  t->s48 = orp_stage_new(e, ORP_ST_B);
  t->s50 = orp_stage_new(e, ORP_ST_B);
  t->s4c = orp_stage_new(e, ORP_ST_C);
  t->s58 = orp_stage_new(e, ORP_ST_C);
  if (!t->s34 || !t->s38 || !t->s3c || !t->s40 || !t->s54 || !t->s44 || !t->s48 ||
      !t->s50 || !t->s4c || !t->s58) return 0;
  for (i = 0; i < 3; i++) { t->outn[i] = 0; }
  t->have_out = 1;
  orp_translator_reset(t);
  return 1;
}

void orp_translator_free(OrpTranslator *t)
{
  int i;
  orp_stage_free(t->s34); orp_stage_free(t->s38); orp_stage_free(t->s3c);
  orp_stage_free(t->s40); orp_stage_free(t->s54); orp_stage_free(t->s44);
  orp_stage_free(t->s48); orp_stage_free(t->s50); orp_stage_free(t->s4c);
  orp_stage_free(t->s58);
  for (i = 0; i < 3; i++) orp_free(t->out[i]);
  memset(t, 0, sizeof(*t));
}

void orp_translator_clear_out(OrpTranslator *t)  /* 0x2320ed60 */
{
  t->outn[0] = t->outn[1] = t->outn[2] = 0;
  t->have_out = 1;
}

void orp_translator_reset(OrpTranslator *t)  /* 0x2320edb0 */
{
  orp_translator_clear_out(t);
  t->pending = 0;
  st_reset_all(t->s34); st_reset_all(t->s38); st_reset_all(t->s3c); st_reset_all(t->s40);
  st_reset_all(t->s54); st_reset_all(t->s44); st_reset_all(t->s48); st_reset_all(t->s50);
  st_reset_all(t->s4c); st_reset_all(t->s58);
}

/* 0x2320ee90: take over the text accumulated in the input object */
void orp_translator_take(OrpEngine *e, OrpTranslator *t, OrpStage *input)
{
  st_copy(t->s34, input, input->count);
  st_finish(t->s34);
  (void)e;
  t->pending = t->s34->count;
}

static int out_append(OrpTranslator *t, int k, OrpStage *s)
{
  orp_u32 n = s->written, need = t->outn[k] + n, i;
  if (need + 4 > t->outcap[k]) {
    orp_u32 nc = t->outcap[k] ? t->outcap[k] : 1024;
    void *p;
    while (nc < need + 4) nc *= 2;
    p = orp_grow(t->out[k], t->outcap[k] * sizeof(OrpRec), nc * sizeof(OrpRec));
    if (!p) return 0;
    t->out[k] = (OrpRec *)p; t->outcap[k] = nc;
  }
  for (i = 0; i < n; i++) {
    OrpRec *d = &t->out[k][t->outn[k] + i];
    const OrpRec *r = &s->rec[2 + i];
    d->ch = r->ch; d->ph = r->ph; d->c = r->c; d->e = r->e;
    d->lang = r->lang; d->f10 = r->f10; d->f12 = r->f12; d->flags = r->flags;
  }
  t->outn[k] = need;
  return 1;
}

/* 0x2320eec0: collect the stage outputs of one sentence */
static void translator_collect(OrpTranslator *t, orp_u32 term)
{
  if (!term) return;
  t->have_out = 1;
  out_append(t, 0, t->s50);
  out_append(t, 2, t->s58);
  out_append(t, 1, t->s54);
  if (t->pending == 0) st_reset_all(t->s34);
  st_reset_all(t->s38); st_reset_all(t->s3c); st_reset_all(t->s40); st_reset_all(t->s54);
  st_reset_all(t->s44); st_reset_all(t->s48); st_reset_all(t->s50); st_reset_all(t->s4c);
  st_reset_all(t->s58);
}

/* 0x2320f1b0: run one sentence through all stages */
static void translator_run(OrpEngine *e, OrpTranslator *t, orp_u32 n, int flag)
{
  OrpLang *L = orp_lang_get(e, orp_lang_id_for_index(e, orp_param_cur(&e->params, 13)));
  int fin;
  OrpRec *r0 = &t->s34->rec[t->s34->rd];
  if ((r0->e & 0x1f) == 0x1f) L = orp_lang_get_or(e, r0->lang, L);
  if (!L) return;
  t->s34->tab = &L->ct[0]; t->s34->rules = &L->rt[0];
  t->s38->tab = &L->ct[0]; t->s38->rules = &L->rt[1];
  t->s3c->tab = &L->ct[3]; t->s3c->rules = &L->rt[6];
  t->s40->tab = &L->ct[3]; t->s40->rules = &L->rt[7];
  t->s44->tab = &L->ct[1]; t->s44->rules = &L->rt[3];
  t->s48->tab = &L->ct[1]; t->s48->rules = &L->rt[4];
  t->s4c->tab = &L->ct[2]; t->s4c->rules = &L->rt[5];
  fin = (flag && t->term == 0) ? 1 : 0;
#define DBG(k, st) if (e->dbg_stage) e->dbg_stage(e->dbg_ctx, k, st)
  st_run(e, t->s34, t->s38, n, fin); DBG(0, t->s38);
  text_words(e, t->s38, t->s3c, fin); DBG(1, t->s3c);
  st_run(e, t->s3c, t->s40, t->s3c->count, fin); DBG(2, t->s40);
  st_run(e, t->s40, t->s54, t->s40->count, fin); DBG(3, t->s54);
  a_word_codes(t->s54, t->s38); DBG(4, t->s38);
  t->s38->tab = &L->ct[0]; t->s38->rules = &L->rt[2];
  st_run(e, t->s38, t->s44, t->s38->count, fin); DBG(5, t->s44);
  st_run(e, t->s44, t->s48, t->s44->count, fin); DBG(6, t->s48);
  st_run(e, t->s48, t->s50, t->s48->count, fin); DBG(7, t->s50);
  b_markers(t->s50, t->s4c); DBG(8, t->s4c);
  st_run(e, t->s4c, t->s58, t->s4c->count, fin); DBG(9, t->s58);
  b_merge(t->s50, t->s58); DBG(10, t->s50);
#undef DBG
}

/* 0x2320f130: process one sentence of pending text */
orp_u32 orp_translator_tick(OrpEngine *e, OrpTranslator *t, int flag)
{
  orp_u32 n;
  if (t->busy) return t->pending;
  if (t->pending == 0) return 0;
  t->s34->final = (orp_u8)(flag == 1);
  t->busy = 1;
  n = text_sentence_len(t->s34, &t->term);
  if (n) {
    translator_run(e, t, n, flag);
    t->pending = (n > t->pending) ? 0 : t->pending - n;
    translator_collect(t, t->term);
  }
  t->busy = 0;
  return t->pending;
}
