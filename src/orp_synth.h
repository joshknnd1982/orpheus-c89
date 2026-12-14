/*
 * Orpheus TTS - formant synthesiser (a3s.dll object 0x2322bd18)
 */
#ifndef ORP_SYNTH_H
#define ORP_SYNTH_H
#include "orp_eng.h"

struct OrpSynth;
struct OrpSynth *orp_synth_new(OrpEngine *e, orp_s32 rate);     /* 0x2320bb10 */
void orp_synth_free(struct OrpSynth *s);
void orp_synth_rate(struct OrpSynth *s, orp_s32 rate);           /* 0x2320c620 */
void orp_synth_reset(struct OrpSynth *s);                        /* 0x2320c510 */
void orp_synth_frame(struct OrpSynth *s, const orp_s16 *frame, orp_s32 vol, int flag); /* 0x2320ce70 */
orp_s32 orp_synth_generate(struct OrpSynth *s, int first, orp_s16 *out);              /* 0x2320e170 */

/* output manager / frame generator */
int orp_out_init(OrpEngine *e);
void orp_out_reset(OrpEngine *e);
void orp_out_free(OrpEngine *e);
int orp_out_receive(OrpEngine *e, OrpTranslator *t);
void orp_out_produce(OrpEngine *e);
int orp_out_audio(OrpEngine *e, const orp_s16 *buf, orp_s16 vol, orp_s32 n);
void orp_fg_reset(OrpEngine *e);
const orp_s16 *orp_fg_next(OrpEngine *e);
#endif
