/*
 * Orpheus TTS - portable C89 reimplementation
 * Internal definitions shared by all modules.
 */
#ifndef ORP_INT_H
#define ORP_INT_H

#include <stddef.h>
#include <limits.h>
#include "orpheus.h"

/* ------------------------------------------------------------------ */
/* Fixed width integer types (C89 has no <stdint.h>)                   */
/* ------------------------------------------------------------------ */
typedef unsigned char orp_u8;
typedef signed char orp_s8;
typedef unsigned short orp_u16;
typedef short orp_s16;
#if UINT_MAX == 0xffffffffUL
typedef unsigned int orp_u32;
typedef int orp_s32;
#else
typedef unsigned long orp_u32;
typedef long orp_s32;
#endif

/* Wrap-around helpers.  The original code relies on 16 bit truncation in
 * many places; these make the intent explicit and avoid implementation
 * defined conversions. */
#define U16(x) ((orp_u16)((x) & 0xffffU))
/* wrap to signed 16 bits (a function, so the argument is evaluated once) */
orp_s16 orp_s16_wrap(orp_u32 x);
#define S16(x) orp_s16_wrap((orp_u32)(x))
#define U32(x) ((orp_u32)((x) & 0xffffffffUL))

/* little endian readers for the language data */
#define RD16(p) ((orp_u16)((orp_u16)(p)[0] | ((orp_u16)(p)[1] << 8)))
#define RD32(p) ((orp_u32)(p)[0] | ((orp_u32)(p)[1] << 8) | ((orp_u32)(p)[2] << 16) | ((orp_u32)(p)[3] << 24))

/* signed integer division that truncates toward zero (C89 leaves the
 * rounding of negative quotients implementation defined). */
orp_s32 orp_div(orp_s32 a, orp_s32 b);
orp_s32 orp_mod(orp_s32 a, orp_s32 b);

void *orp_alloc(size_t n);               /* zero filled */
void *orp_grow(void *p, size_t oldn, size_t newn); /* zero fills new part */
void orp_free(void *p);

/* ------------------------------------------------------------------ */
/* Language data                                                       */
/* ------------------------------------------------------------------ */

/* Character table: sorted entries {u16 key, u16 code, u16 flags} */
typedef struct {
  orp_u16 a;            /* table kind (1 = text level)             */
  orp_u16 n;            /* number of entries                       */
  const orp_u8 *data;   /* 6 bytes per entry                       */
} OrpCharTab;

/* Rule table, expanded from the language file (original layout 0x34). */
typedef struct {
  const orp_u8 *p;
  orp_u16 w4, w6;
  orp_u16 n1; const orp_u8 *keys1, *offs1, *data1;   /* string classes   */
  orp_u16 n2; const orp_u8 *keys2, *offs2;           /* single key index */
  orp_u16 n3; const orp_u8 *keys3, *matrix;          /* pair key index   */
  const orp_u8 *rules;                               /* rule bytes       */
} OrpRuleTab;

typedef struct {
  orp_u16 n;
  const orp_u8 *p;
} OrpCountedList;

typedef struct OrpLang {
  orp_u32 id;
  orp_u8 *buf;          /* whole file */
  orp_u32 size;
  const char *sig, *idstr, *name;
  orp_u16 ver, w12, w14;
  OrpRuleTab rt[8];     /* +0x18 .. */
  OrpCharTab ct[12];    /* +0x1b8 .. */
  int nct;
  const orp_u8 *p218, *p21c, *p228, *p230;
  orp_u16 w234; const orp_u8 *p238;
  OrpCountedList lists[8]; /* +0x23c */
} OrpLang;

/* ------------------------------------------------------------------ */
/* Parameters                                                          */
/* ------------------------------------------------------------------ */
#define ORP_NPARAMS 20
typedef struct { orp_u32 id; orp_s32 value; } OrpParamCmd;

typedef struct {
  OrpParamCmd *q; size_t n, cap, head;
} OrpFifo;

typedef struct {
  orp_s32 user[ORP_NPARAMS];  /* +0x00 values as requested            */
  orp_s32 cur[ORP_NPARAMS];   /* +0x50 values seen by text processing  */
  orp_s32 out[ORP_NPARAMS];   /* +0xa0 values seen by audio output     */
  orp_s32 type[ORP_NPARAMS], pmin[ORP_NPARAMS], pmax[ORP_NPARAMS];
  OrpFifo qtext, qout;
  int index_sent;             /* G26ae0 */
} OrpParams;

#endif
