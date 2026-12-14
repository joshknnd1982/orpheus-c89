/*
 * Orpheus TTS - text processing stages (a3s.dll 0x232081a0 .. 0x2320b150)
 */
#ifndef ORP_TEXT_H
#define ORP_TEXT_H

/* 20 byte processing unit */
typedef struct {
  orp_u16 ch;     /* +0x00 source character / code                  */
  orp_u16 ph;     /* +0x02 mapped code (0xff = end sentinel)        */
  orp_u16 flags;  /* +0x04 class flags from the character table    */
  orp_u16 f6;     /* +0x06 never written                            */
  orp_u32 lang;   /* +0x08 language id                              */
  orp_u16 c;      /* +0x0c context code (word class etc.)           */
  orp_u16 e;      /* +0x0e OR of command flag bits                  */
  orp_u16 f10;    /* +0x10 number of queued commands                */
  orp_u16 f12;    /* +0x12                                          */
} OrpRec;

typedef struct { orp_u32 start, len; } OrpSeg;

enum { ORP_ST_TEXT, ORP_ST_A, ORP_ST_B, ORP_ST_C };

typedef struct OrpStage {
  int kind;
  OrpRec *rec; orp_u32 reccap;    /* +0x04 / +0x10 */
  orp_u16 *idx; orp_u32 idxcap;   /* +0x08 / +0x14 */
  OrpSeg *seg; orp_u32 segcap;    /* +0x0c / +0x18 */
  const OrpRuleTab *rules;        /* +0x1c */
  const OrpCharTab *tab;          /* +0x20 */
  long rd, wr;                    /* +0x24 / +0x28 (record index) */
  long ird, iwr;                  /* +0x2c / +0x30 (u16 index) */
  orp_u32 written;                /* +0x34 */
  orp_u32 count;                  /* +0x38 */
  orp_u8 final;                   /* +0x3c */
  orp_u16 cur_c;                  /* +0x3e */
  orp_u16 orflags, sum;           /* +0x40 / +0x42 */
  orp_u32 lang;                   /* +0x44 */
  orp_u32 pend_n, pend_e;         /* +0x48 / +0x4c (text stage) */
  long x50, x54, x58;             /* saved positions (meaning per kind) */
} OrpStage;

/* Sentence translator: chain of 10 stages and 3 output streams
 * (a3s.dll class at 0x2320e8d0). */
typedef struct {
  orp_u32 pending;                /* +0x00 characters not yet processed */
  OrpRec *out[3]; orp_u32 outcap[3], outn[3]; /* +0x04.. +0x1c.. */
  orp_u32 have_out;               /* +0x28 */
  orp_u8 busy;                    /* +0x2c */
  orp_u32 term;                   /* +0x30 */
  OrpStage *s34, *s38, *s3c, *s40, *s54, *s44, *s48, *s50, *s4c, *s58;
} OrpTranslator;

#endif
