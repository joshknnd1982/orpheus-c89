/*
 * Orpheus TTS - engine state
 */
#ifndef ORP_ENG_H
#define ORP_ENG_H

#include <stdio.h>
#include "orp_int.h"
#include "orp_fp.h"
#include "orp_text.h"

#define ORP_MAX_LANGS 64
#define ORP_MAX_INSTALLED 64



/* second order section (0x68 bytes in the original) */
typedef struct {
  orp_u16 type1, type2;              /* +0x00, +0x18 */
  orp_f80 f1, b1, f2, b2;            /* +0x08 +0x10 +0x20 +0x28 */
  orp_f80 gain;                      /* +0x30 */
  orp_f80 p1, p2;                    /* +0x38 +0x40 pole coefficients */
  orp_f80 z2, z1;                    /* +0x48 +0x50 zero coefficients */
  orp_f80 s1, s2;                    /* +0x58 +0x60 state */
} OrpFilt;

#define ORP_MAX_SFX 128
typedef struct {
  int n;                             /* +0x00 number of effects */
  orp_u32 qn;                        /* +0x02 queued effects */
  orp_u32 pos;                       /* +0x04 position in the current one */
  orp_s16 *data[ORP_MAX_SFX];
  orp_u32 len[ORP_MAX_SFX];
  int owned[ORP_MAX_SFX];
  orp_u16 *q; orp_u32 qcap;
  OrpFilt filt[5];                   /* +0x38 chime resonators */
} OrpSfx;

/* phrase target list (0x40 bytes, globals 0x2322b9f8 / 0x2322ba38) */
typedef struct {
  orp_u16 seg;      /* segment index, 0xffff = pause */
  orp_u16 dur;      /* duration (ms) */
  orp_u16 x4;
  orp_u32 type;     /* +8 */
} OrpTarget;
typedef struct {
  orp_s16 n;                 /* +0x00 */
  orp_s16 total;             /* +0x02 */
  orp_s16 nacc;              /* +0x04 */
  orp_s16 acc;               /* +0x06 */
  orp_s16 x8;                /* +0x08 */
  orp_f80 accv[4];           /* +0x0c floats */
  orp_s16 acct[6];           /* +0x20 */
  orp_s32 x2c, x30, x34;     /* +0x2c +0x30 +0x34 */
  OrpTarget *t; orp_u32 tcap;/* +0x38/+0x3c */
} OrpPhrase;

/* frame generator (global object 0x2322bb30) */
typedef struct {
  orp_s16 seg[3];            /* +0x00 +0x02 +0x04 */
  orp_s16 ti;                /* +0x06 target index */
  orp_s16 dur[2];            /* +0x08 +0x0a */
  const orp_u8 *sp[3];       /* +0x0c +0x10 +0x14 segment data */
  orp_s16 x1c, x1e, x20, x22;/* +0x1c .. */
  const orp_u8 *x24;         /* +0x24 */
  orp_s16 t;                 /* +0x28 time in segment (ms) */
  orp_s16 x2a;
  orp_s32 mode[13];          /* +0x2c */
  orp_s32 st[13];            /* +0x60 */
  orp_s16 frame[16];         /* +0x94 */
  orp_s16 tb4[16], td4[16], tf4[16], t114[16], t134[16], t154[16];
  orp_s32 state;             /* +0x174 */
} OrpFrameGen;

/* output manager (0x2322c568) */
typedef struct {
  OrpRec *qu; orp_u32 qn, qcap, qhead;     /* +0x00 unit FIFO */
  OrpRec *u; orp_u32 ucap;                  /* +0x04/+0x08 phrase units */
  OrpRec *ubase; orp_u32 uheap;             /* allocation incl. guard records; emulated heap block size */
  orp_u32 pending;                          /* +0x0c */
  orp_u32 nunits, nvoiced, dur18;           /* +0x10 +0x14 +0x18 */
  orp_u32 t1c, x20, x24, frames;            /* +0x1c +0x20 +0x24 +0x28 */
  orp_u8 active;                            /* +0x2c */
  orp_s16 synbuf[0x400];                    /* +0x34 synth output */
  orp_s16 *obuf; orp_u32 ocap, ofill;       /* +0x834 +0x838 +0x898 */
  orp_s32 synn;                             /* +0x83c */
  const orp_s16 *last;                      /* G2bcb8 */
  orp_u8 first;                             /* +0x840 */
  orp_u32 *mk[3]; orp_u32 mkn[3], mkcap[3]; /* +0x844.. pending/current/out marks (4 words each) */
  orp_s32 index;                            /* +0x868 */
  long cur, nxt, prv, a878, a87c, a880;     /* +0x86c.. unit indexes */
  orp_u8 sent, retry, busy, listkind;       /* +0x89c.. */
  orp_f80 ptab[1200];                       /* +0x8a0 */
  orp_f80 p2e20, p2e28, p2e30, p2e38, p2e40, p2e48, p2e50, p2e58, p2e60;
  orp_u8 p2e68; orp_s16 p2e6a;
  orp_s32 ptype, pprev;                     /* +0x2e6c +0x2e70 */
  orp_s16 acc;                              /* +0x2e74 */
  orp_u8 started;                           /* +0x2e76 */
} OrpOut;

struct OrpEngine {
  OrpIO io;
  /* languages */
  OrpLang *langs[ORP_MAX_LANGS]; int nlangs_loaded;
  orp_u32 installed[ORP_MAX_INSTALLED]; int ninstalled;
  /* parameters */
  OrpParams params;
  int g_index_flag;               /* G26ae0 */
  /* text processing */
  OrpTranslator tr_main;          /* G2c570 */
  OrpTranslator tr_aux;           /* G2c560 */
  OrpStage *input;                /* G2c564: text accumulated by TTS_Append */
  /* audio side */
  orp_s32 rate;
  OrpSfx sfx;
  OrpOut out;
  OrpFrameGen fg;
  OrpPhrase ph[2]; int phcur, phb00;        /* G20b04 = &ph[phcur], G20b00 = &ph[phb00] */
  orp_s32 snap[2][ORP_NPARAMS]; int snapcur;/* G20b28 = snap[snapcur], G20b2c = other */
  OrpLang *olang;                           /* G2b908 */
  orp_f80 dfac[28];                         /* G2b910 */
  orp_f80 spd[69][25];                      /* G28258 */
  orp_u8 g2bcbc;
  orp_s16 sfx_pending;                      /* G2bb4c */
  orp_s16 vol;                              /* G2b9f0 */
  orp_s16 sfx_volume;                       /* G2321f0b0 (settings) */
  orp_s16 mixvol;                           /* G25ac6 */
  orp_u8 g2bb28;
  struct OrpSynth *syn;
  orp_u16 *ttp[3]; orp_u32 ttpcap[3];      /* TTS_TTP results */
  OrpRec *pts[2]; orp_u32 ptscap[2];        /* TTS_PTS records (G2bb18, G2bca8) */
  unsigned short *ttpw[3]; orp_u32 ttpwn[3];
  /* audio sink */
  void (*sink)(void *ctx, const orp_s16 *pcm, orp_u32 n, const orp_u32 *marks, orp_u32 nmarks);
  void (*dbg_frame)(void *ctx, const orp_s16 *frame, orp_s32 vol, int flag);
  void (*dbg_fg)(void *ctx, const OrpFrameGen *g);
  void *sink_ctx;
  /* debug hooks */
  void (*dbg_units)(void *ctx, const OrpRec *r, orp_u32 n);
  void (*dbg_stage)(void *ctx, int step, const OrpStage *s);
  void *dbg_ctx;
};

/* engine */
typedef void (*OrpSink)(void *ctx, const orp_s16 *pcm, orp_u32 n, const orp_u32 *marks, orp_u32 nmarks);
OrpEngine *orp_engine_open(const OrpIO *io, const orp_u32 *langs, int nlangs, orp_s32 rate, OrpSink sink, void *sink_ctx);
void orp_engine_close(OrpEngine *e);
int orp_engine_append(OrpEngine *e, const OrpCommand *cmds, orp_u32 ncmds, const orp_u16 *text, orp_u32 n);
int orp_engine_speak_append(OrpEngine *e);
int orp_engine_speak(OrpEngine *e, const OrpCommand *cmds, orp_u32 ncmds, const orp_u16 *text, orp_u32 n);
int orp_engine_tick(OrpEngine *e);
void orp_engine_mute(OrpEngine *e);
int orp_engine_status(OrpEngine *e);
int orp_engine_idle(OrpEngine *e);
int orp_engine_ttp(OrpEngine *e, OrpCommand *cmds, orp_u32 ncmds, const orp_u16 *text, orp_u32 n,
                   orp_u16 **out, orp_u32 *outn);
int orp_engine_pts(OrpEngine *e, const OrpCommand *cmds, orp_u32 ncmds,
                   const orp_u16 *s0, orp_u32 n0, const orp_u16 *s1, orp_u32 n1);
void orp_out_queue(OrpEngine *e, const OrpRec *r, orp_u32 n);

/* lang */
OrpLang *orp_lang_get(OrpEngine *e, orp_u32 id);
OrpLang *orp_lang_get_or(OrpEngine *e, orp_u32 id, OrpLang *dflt);
orp_u32 orp_lang_id_for_index(OrpEngine *e, orp_s32 idx);
void orp_lang_free_all(OrpEngine *e);

/* params */
void orp_params_init(OrpParams *p);
void orp_params_free(OrpParams *p);
void orp_params_reset(OrpParams *p);
orp_s32 orp_param_clamp(const OrpParams *p, orp_u32 id, orp_s32 v);
orp_s32 orp_param_cur(const OrpParams *p, orp_u32 id);
orp_s32 orp_param_out(const OrpParams *p, orp_u32 id);
orp_u16 orp_param_cmdflag(orp_u32 id);
void orp_params_append(OrpEngine *e, const OrpCommand *cmds, orp_u32 n);
void orp_params_pop_text(OrpParams *p, int all);
void orp_params_pop_out(OrpEngine *e, int all);

/* text */
OrpStage *orp_stage_new(OrpEngine *e, int kind);
void orp_stage_free(OrpStage *s);
void orp_stage_reset_full(OrpStage *s);
int orp_text_append(OrpEngine *e, OrpStage *s, const orp_u16 *text, orp_u32 n,
                    const OrpCommand *cmds, orp_u32 ncmds);
int orp_translator_init(OrpEngine *e, OrpTranslator *t);
void orp_translator_free(OrpTranslator *t);
void orp_translator_reset(OrpTranslator *t);
void orp_translator_clear_out(OrpTranslator *t);
void orp_translator_take(OrpEngine *e, OrpTranslator *t, OrpStage *input);
orp_u32 orp_translator_tick(OrpEngine *e, OrpTranslator *t, int flag);

orp_s16 orp_bsearch16(const orp_u8 *base, int stride, orp_u16 n, orp_u16 key);

/* filters */
void orp_filt_design(OrpFilt *f, int type1, orp_f80 f1, orp_f80 b1, int type2, orp_f80 f2, orp_f80 b2, orp_f80 fs);
void orp_filt_init(OrpFilt *f, int type1, orp_f80 f1, orp_f80 b1, int type2, orp_f80 f2, orp_f80 b2, orp_f80 fs);
orp_f80 orp_filt_mag(const OrpFilt *f, orp_f80 fr, orp_f80 fs);
void orp_filt_norm(OrpFilt *f, orp_f80 g, orp_f80 fr, orp_f80 fs);
void orp_filt_dc(OrpFilt *f, orp_f80 x);
orp_f80 orp_filt_step(OrpFilt *f, orp_f80 x);

/* transcendentals with the hardware's exact results */
orp_f80 orp_fcos(orp_f80 x);
orp_f80 orp_f2xm1(orp_f80 x);
orp_f80 orp_fyl2x(orp_f80 y, orp_f80 x);

/* sfx */
int orp_sfx_load(OrpEngine *e, OrpSfx *s, orp_s32 rate);
void orp_sfx_free(OrpSfx *s);
int orp_sfx_enqueue(OrpSfx *s, orp_s32 idx);
void orp_sfx_reset(OrpSfx *s);
const orp_s16 *orp_sfx_chunk(OrpSfx *s, orp_s16 max, orp_s16 *count);

/* audio side hooks used by earlier stages */
void orp_audio_mark(OrpEngine *e, orp_u32 type, orp_u32 value, orp_u32 extra);
void orp_sfx_queue(OrpEngine *e, orp_s32 n);

#endif
