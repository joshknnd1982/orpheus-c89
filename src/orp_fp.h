/*
 * Orpheus TTS - software model of the x87 floating point unit.
 *
 * The original engine computes with the x87 FPU, mostly in 64 bit
 * extended precision.  To produce bit identical output on any platform the
 * arithmetic is emulated here with integer operations only.
 *
 * Values are 80 bit extended reals.  Results of arithmetic are rounded to
 * the current precision control (24, 53 or 64 bits of mantissa) with
 * round-to-nearest-even, keeping the extended exponent range, exactly like
 * the hardware.  Stores to double / float memory round again.
 */
#ifndef ORP_FP_H
#define ORP_FP_H

#include "orp_int.h"

typedef struct {
  orp_u32 hi, lo;   /* 64 bit significand, explicit integer bit in hi bit 31 */
  orp_u16 se;       /* sign (bit 15) and biased exponent (15 bits) */
} orp_f80;

typedef struct {
  int pc;           /* precision control: 24, 53 or 64 */
} OrpFpu;

extern OrpFpu orp_fpu;        /* FPU state (precision control) */

void orp_fpu_finit(void);     /* finit: precision 64 */
void orp_fpu_set_pc(int bits);

/* constants and conversions */
orp_f80 fx_zero(void);
orp_f80 fx_one(void);
orp_f80 fx_from_int(orp_s32 v);            /* fild (exact)      */
orp_f80 fx_from_i64(orp_u32 hi, orp_u32 lo); /* fild qword       */
orp_f80 fx_from_dbits(orp_u32 hi, orp_u32 lo); /* fld qword      */
orp_f80 fx_from_fbits(orp_u32 bits);        /* fld dword        */
void fx_to_dbits(orp_f80 a, orp_u32 *hi, orp_u32 *lo);
orp_u32 fx_to_fbits(orp_f80 a);
orp_f80 fx_dbl(orp_f80 a);    /* round to double (fst qword + fld)   */
orp_f80 fx_flt(orp_f80 a);    /* round to float (fst dword + fld)    */
orp_s32 fx_to_int_rn(orp_f80 a, int bits, int *ovf); /* fistp (nearest)  */
orp_s32 fx_ftol(orp_f80 a);   /* CRT _ftol: truncate, low 32 bits    */
orp_f80 fx_ldl2e(void);
orp_f80 fx_ldln2(void);
orp_f80 fx_ldl2t(void);
orp_f80 fx_ldlg2(void);
orp_f80 fx_ldpi(void);

/* arithmetic (rounded to the current precision control) */
orp_f80 fx_add(orp_f80 a, orp_f80 b);
orp_f80 fx_sub(orp_f80 a, orp_f80 b);
orp_f80 fx_mul(orp_f80 a, orp_f80 b);
orp_f80 fx_div(orp_f80 a, orp_f80 b);
orp_f80 fx_sqrt(orp_f80 a);
orp_f80 fx_neg(orp_f80 a);
orp_f80 fx_abs(orp_f80 a);
orp_f80 fx_rndint(orp_f80 a);       /* frndint (nearest) */
orp_f80 fx_scale(orp_f80 a, orp_f80 b);
orp_f80 fx_f2xm1(orp_f80 a);
orp_f80 fx_yl2x(orp_f80 y, orp_f80 x);
orp_f80 fx_cos(orp_f80 a);
orp_f80 fx_sin(orp_f80 a);

/* comparison: returns -1 (a<b), 0 (equal), 1 (a>b), 2 (unordered) */
int fx_cmp(orp_f80 a, orp_f80 b);
int fx_is_zero(orp_f80 a);
/* x87 status word condition bits after fcom: C0 (0x100), C2 (0x400), C3 (0x4000) */
orp_u16 fx_fcom_sw(orp_f80 a, orp_f80 b);

/* convenience: inline style x87 sequence "fld qword; fmul qword; ..." */
#define FXD(hi, lo) fx_from_dbits((orp_u32)(hi), (orp_u32)(lo))

#endif
