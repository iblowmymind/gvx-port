#include "cpu.h"
#include "decls.h"

/* region 0x10000..0x1023c fpu_main */
uint32_t F_10000(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x10000u: goto L_10000;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x10000u));
  }
 L_10000:
  C->pc = P(0x10000u);
  POLL(P(0x10000u));
  C->f[5] = C->f[14];  /* 10000 fmovs */
  C->f[8] = C->f[2];  /* 10004 fmovs */
  C->f[4] = C->f[14]; C->f[5] = C->f[15];  /* 10008 fmovd */
  C->f[8] = C->f[2]; C->f[9] = C->f[3];  /* 1000c fmovd */
  C->f[5] = C->f[14] ^ 0x80000000u;  /* 10010 fnegs */
  C->f[8] = C->f[2] ^ 0x80000000u;  /* 10014 fnegs */
  C->f[4] = C->f[14] ^ 0x80000000u; C->f[5] = C->f[15];  /* 10018 fnegd */
  C->f[8] = C->f[2] ^ 0x80000000u; C->f[9] = C->f[3];  /* 1001c fnegd */
  C->f[5] = C->f[14] & 0x7fffffffu;  /* 10020 fabss */
  C->f[8] = C->f[2] & 0x7fffffffu;  /* 10024 fabss */
  C->f[4] = C->f[14] & 0x7fffffffu; C->f[5] = C->f[15];  /* 10028 fabsd */
  C->f[8] = C->f[2] & 0x7fffffffu; C->f[9] = C->f[3];  /* 1002c fabsd */
  FSS(C,5, sqrtf(FGS(C,14)));  /* 10030 fsqrts */
  FSS(C,8, sqrtf(FGS(C,2)));  /* 10034 fsqrts */
  FSD(C,4, sqrt(FGD(C,14)));  /* 10038 fsqrtd */
  FSD(C,8, sqrt(FGD(C,2)));  /* 1003c fsqrtd */
  FSQ(C,4, sqrtq_(FGQ(C,12)));  /* 10040 fsqrtq */
  FSQ(C,8, sqrtq_(FGQ(C,0)));  /* 10044 fsqrtq */
  FSS(C,5, FGS(C,9) + FGS(C,14));  /* 10048 fadds */
  FSS(C,8, FGS(C,4) + FGS(C,2));  /* 1004c fadds */
  FSD(C,4, FGD(C,8) + FGD(C,14));  /* 10050 faddd */
  FSD(C,8, FGD(C,4) + FGD(C,2));  /* 10054 faddd */
  FSQ(C,4, FGQ(C,8) + FGQ(C,12));  /* 10058 faddq */
  FSQ(C,8, FGQ(C,4) + FGQ(C,0));  /* 1005c faddq */
  FSS(C,5, FGS(C,9) - FGS(C,14));  /* 10060 fsubs */
  FSS(C,8, FGS(C,4) - FGS(C,2));  /* 10064 fsubs */
  FSD(C,4, FGD(C,8) - FGD(C,14));  /* 10068 fsubd */
  FSD(C,8, FGD(C,4) - FGD(C,2));  /* 1006c fsubd */
  FSQ(C,4, FGQ(C,8) - FGQ(C,12));  /* 10070 fsubq */
  FSQ(C,8, FGQ(C,4) - FGQ(C,0));  /* 10074 fsubq */
  FSS(C,5, FGS(C,9) * FGS(C,14));  /* 10078 fmuls */
  FSS(C,8, FGS(C,4) * FGS(C,2));  /* 1007c fmuls */
  FSD(C,4, FGD(C,8) * FGD(C,14));  /* 10080 fmuld */
  FSD(C,8, FGD(C,4) * FGD(C,2));  /* 10084 fmuld */
  FSQ(C,4, FGQ(C,8) * FGQ(C,12));  /* 10088 fmulq */
  FSQ(C,8, FGQ(C,4) * FGQ(C,0));  /* 1008c fmulq */
  FSS(C,5, FGS(C,9) / FGS(C,14));  /* 10090 fdivs */
  FSS(C,8, FGS(C,4) / FGS(C,2));  /* 10094 fdivs */
  FSD(C,4, FGD(C,8) / FGD(C,14));  /* 10098 fdivd */
  FSD(C,8, FGD(C,4) / FGD(C,2));  /* 1009c fdivd */
  FSQ(C,4, FGQ(C,8) / FGQ(C,12));  /* 100a0 fdivq */
  FSQ(C,8, FGQ(C,4) / FGQ(C,0));  /* 100a4 fdivq */
  FSD(C,4, (double)FGS(C,9) * (double)FGS(C,14));  /* 100a8 fsmuld */
  FSD(C,8, (double)FGS(C,4) * (double)FGS(C,2));  /* 100ac fsmuld */
  FSQ(C,4, (QUAD)FGD(C,8) * (QUAD)FGD(C,14));  /* 100b0 fdmulq */
  FSQ(C,8, (QUAD)FGD(C,4) * (QUAD)FGD(C,2));  /* 100b4 fdmulq */
  FSS(C,5, (float)(int32_t)C->f[14]);  /* 100b8 fitos */
  FSS(C,8, (float)(int32_t)C->f[2]);  /* 100bc fitos */
  FSS(C,5, (float)FGD(C,14));  /* 100c0 fdtos */
  FSS(C,8, (float)FGD(C,2));  /* 100c4 fdtos */
  FSS(C,5, (float)FGQ(C,12));  /* 100c8 fqtos */
  FSS(C,8, (float)FGQ(C,0));  /* 100cc fqtos */
  FSD(C,4, (double)(int32_t)C->f[14]);  /* 100d0 fitod */
  FSD(C,8, (double)(int32_t)C->f[2]);  /* 100d4 fitod */
  FSD(C,4, (double)FGS(C,14));  /* 100d8 fstod */
  FSD(C,8, (double)FGS(C,2));  /* 100dc fstod */
  FSD(C,4, (double)FGQ(C,12));  /* 100e0 fqtod */
  FSD(C,8, (double)FGQ(C,0));  /* 100e4 fqtod */
  FSQ(C,4, (QUAD)(int32_t)C->f[14]);  /* 100e8 fitoq */
  FSQ(C,8, (QUAD)(int32_t)C->f[2]);  /* 100ec fitoq */
  FSQ(C,4, (QUAD)FGS(C,14));  /* 100f0 fstoq */
  FSQ(C,8, (QUAD)FGS(C,2));  /* 100f4 fstoq */
  FSQ(C,4, (QUAD)FGD(C,14));  /* 100f8 fdtoq */
  FSQ(C,8, (QUAD)FGD(C,2));  /* 100fc fdtoq */
  C->f[5] = f2i_((double)FGS(C,14));  /* 10100 fstoi */
  C->f[8] = f2i_((double)FGS(C,2));  /* 10104 fstoi */
  C->f[5] = f2i_(FGD(C,14));  /* 10108 fdtoi */
  C->f[8] = f2i_(FGD(C,2));  /* 1010c fdtoi */
  C->f[5] = f2i_((double)FGQ(C,12));  /* 10110 fqtoi */
  C->f[8] = f2i_((double)FGQ(C,0));  /* 10114 fqtoi */
  rt_fcmp(C, (double)FGS(C,3), (double)FGS(C,7), 0);  /* 10118 fcmps */
  rt_fcmp(C, FGD(C,2), FGD(C,6), 0);  /* 1011c fcmpd */
  rt_fcmp(C, (double)FGQ(C,0), (double)FGQ(C,4), 0);  /* 10120 fcmpq */
  rt_fcmp(C, (double)FGS(C,3), (double)FGS(C,7), 1);  /* 10124 fcmpes */
  rt_fcmp(C, FGD(C,2), FGD(C,6), 1);  /* 10128 fcmped */
  rt_fcmp(C, (double)FGQ(C,0), (double)FGQ(C,4), 1);  /* 1012c fcmpeq */
  C->w = w; return rt_illegal(C, P(0x10130u), 0x83a08fe3u);
}
