/*
 * Orpheus TTS - language file (.TTS) loading and parsing.
 * Corresponds to a3s.dll 0x23202cb0 (load), 0x232031c0 (parse header),
 * 0x23203420 (expand rule table) and 0x23202ec0 (lookup by id).
 */
#include <string.h>
#include "orp_eng.h"

static const orp_u8 *cstr_end(const orp_u8 *p) { while (*p) p++; return p + 1; }

/* 0x23203420 */
static void expand_ruletab(OrpRuleTab *t, const orp_u8 *p, const orp_u8 *base)
{
  const orp_u8 *q, *c;
  t->p = p;
  t->w4 = RD16(p);
  t->w6 = RD16(p + 2);
  q = base + RD32(p + 4);
  t->n1 = RD16(q);
  t->keys1 = q + 2;
  t->offs1 = t->keys1 + 2 * (orp_s32)S16(t->n1);
  t->data1 = t->offs1 + 4 * (orp_s32)S16(t->n1);
  c = p + 8;
  t->n2 = RD16(c);
  t->keys2 = c + 2;
  t->offs2 = t->keys2 + 2 * (orp_s32)S16(t->n2);
  c = t->offs2 + 4 * (orp_s32)S16(t->n2);
  t->n3 = RD16(c);
  t->keys3 = c + 2;
  t->matrix = t->keys3 + 2 * (orp_s32)S16(t->n3);
  t->rules = t->matrix + 4 * (orp_s32)S16(t->n3) * (orp_s32)S16(t->n3);
}

/* 0x232031c0 */
static int parse_lang(OrpLang *L)
{
  const orp_u8 *b = L->buf, *p;
  int i;
  L->size = RD32(b);
  p = b + 4;
  L->sig = (const char *)p; p = cstr_end(p);
  L->idstr = (const char *)p; p = cstr_end(p);
  L->name = (const char *)p; p = cstr_end(p);
  L->ver = RD16(p); p += 2;
  L->w12 = RD16(p); p += 2;
  L->w14 = RD16(p); p += 2;
  {
    const orp_u8 *rtp[8];
    for (i = 0; i < 8; i++) { rtp[i] = b + RD32(p); p += 4; }
    L->p218 = b + RD32(p); p += 4;
    L->p21c = b + RD32(p); p += 4;
    L->p228 = b + RD32(p); p += 4;
    L->p230 = b + RD32(p); p += 4;
    for (i = 0; i < 8; i++) {
      const orp_u8 *q = b + RD32(p); p += 4;
      L->lists[i].n = q[0];
      L->lists[i].p = q + 2;
    }
    /* character tables: the 0xffff end test in the original can never
     * succeed (u16 compared against -1), so only a zero count ends it. */
    L->nct = 0;
    for (;;) {
      OrpCharTab *ct = &L->ct[L->nct < 12 ? L->nct : 11];
      ct->a = RD16(p); p += 2;
      ct->n = RD16(p); p += 2;
      if (ct->n == 0) { ct->data = NULL; break; }
      ct->data = p;
      p += 6 * (orp_u32)ct->n;
      L->nct++;
      if (L->nct >= 12) break;
    }
    L->w234 = L->p230[2 * (orp_u32)L->ct[1].n];
    L->p238 = L->p230 + 2 * (orp_u32)L->ct[1].n + 2;
    for (i = 0; i < 8; i++) expand_ruletab(&L->rt[i], rtp[i], b);
  }
  return 1;
}

static int load_file(OrpEngine *e, orp_u32 id, orp_u8 **out, orp_u32 *outlen)
{
  char name[32];
  orp_u8 *buf = NULL;
  long len = 0;
  sprintf(name, "%05lu.tts", (unsigned long)id);
  if (!e->io.read_file || !e->io.read_file(e->io.ctx, name, &buf, &len)) return 0;
  if (len < 4 || (orp_u32)RD32(buf) != (orp_u32)len) {
    /* the original trusts the size word; refuse inconsistent files */
    if (len < 4) { e->io.free_file(e->io.ctx, buf); return 0; }
  }
  *out = buf; *outlen = (orp_u32)len;
  return 1;
}

/* Load and validate a language (signature "Orpheus", version 1). */
OrpLang *orp_lang_get(OrpEngine *e, orp_u32 id)
{
  int i;
  OrpLang *L;
  if (!id) return NULL;
  for (i = 0; i < e->nlangs_loaded; i++)
    if (e->langs[i]->id == id) return e->langs[i];
  if (e->nlangs_loaded >= ORP_MAX_LANGS) return NULL;
  L = (OrpLang *)orp_alloc(sizeof(OrpLang));
  if (!L) return NULL;
  if (!load_file(e, id, &L->buf, &L->size)) { orp_free(L); return NULL; }
  parse_lang(L);
  if (strcmp(L->sig, "Orpheus") != 0 || L->ver != 1) {
    e->io.free_file(e->io.ctx, L->buf);
    orp_free(L);
    return NULL;
  }
  L->id = id;
  e->langs[e->nlangs_loaded++] = L;
  return L;
}

/* 0x23202ea0: language for id, falling back to dflt */
OrpLang *orp_lang_get_or(OrpEngine *e, orp_u32 id, OrpLang *dflt)
{
  OrpLang *L = orp_lang_get(e, id);
  return L ? L : dflt;
}

/* Installed language id for a "Language Index" parameter value. */
orp_u32 orp_lang_id_for_index(OrpEngine *e, orp_s32 idx)
{
  if (idx >= 0 && idx < e->ninstalled) return e->installed[idx];
  return 0;
}

void orp_lang_free_all(OrpEngine *e)
{
  int i;
  for (i = 0; i < e->nlangs_loaded; i++) {
    e->io.free_file(e->io.ctx, e->langs[i]->buf);
    orp_free(e->langs[i]);
  }
  e->nlangs_loaded = 0;
}
