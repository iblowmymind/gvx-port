#include "cpu.h"
#include "decls.h"

/* region 0x10180..0x101c0 f_block */
uint32_t F_10180(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x10180u: goto L_10180;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x10180u));
  }
 L_10180:
  C->pc = P(0x10180u);
  POLL(P(0x10180u));
  w[9] = 0x10000u;  /* 10180 sethi */
  w[9] = w[9] | 0x300u;  /* 10184 or */
  w[2] = w[0] & 0x3u;  /* 10188 and */
  w[2] = w[2] << (0x4u & 31);  /* 1018c sll */
  { uint32_t t_ = (w[9] + w[2]);   /* 10194 nop */ ep = t_; goto dispatch; }  /* 10190 jmp */
}

/* region 0x101c0..0x10200 f_reltab */
uint32_t F_101c0(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x101c0u: goto L_101c0;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x101c0u));
  }
 L_101c0:
  C->pc = P(0x101c0u);
  POLL(P(0x101c0u));
  w[9] = 0x20000u;  /* 101c0 sethi */
  w[9] = w[9] + 0x10u;  /* 101c4 add */
  { uint32_t a_ = w[0], b_ = 0x2u; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 101c8 subcc */
  { int c_ = cc_a > cc_b; w[0] = w[0] << (0x2u & 31);  /* 101d0 sll */ if (c_) goto L_101e0; }  /* 101cc bgu */
 L_101d4:
  C->pc = P(0x101d4u);
  w[3] = LD32((w[0] + w[9]));  /* 101d4 ld */
  { uint32_t t_ = (w[3] + w[9]);   /* 101dc nop */ ep = t_; goto dispatch; }  /* 101d8 jmp */
 L_101e0:
  C->pc = P(0x101e0u);
  { uint32_t t_ = (w[7] + 0x8u);   /* 101e4 nop */ C->w = w; return t_; }  /* 101e0 retl */
}

/* region 0x10200..0x10300 f_branch */
uint32_t F_10200(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x10200u: goto L_10200;
  case 0x1025cu: goto L_1025c;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x10200u));
  }
 L_10200:
  C->pc = P(0x10200u);
  POLL(P(0x10200u));
  { uint32_t a_ = w[0], b_ = 0x1u; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[0] = cc_r; }  /* 10200 subcc */
  { int c_ = cc_r != 0;   /* 10208 nop */ if (c_) goto L_10200; }  /* 10204 bne */
 L_1020c:
  C->pc = P(0x1020cu);
  /* 1020c bn,a */
 L_10214:
  C->pc = P(0x10214u);
  goto L_10220;  /* 10214 ba,a */
 L_10220:
  C->pc = P(0x10220u);
  { { C->w = w; r_ = rt_trap(C, ((0u + 0x3u) & 0x7f), P(0x10224u)); w = C->w; (void)r_; } goto L_1022c; }  /* 10220 ba */
 L_1022c:
  C->pc = P(0x1022cu);
  { int c_ = icc_test(C, 1); C->w = w; return rt_dcti(C, P(0x1022cu)); if (c_) goto L_10234; }  /* 1022c be */
 L_10234:
  C->pc = P(0x10234u);
    /* 10234 nop */
    /* 10238 nop */
  if (icc_test(C, 1)) { C->w = w; return rt_illegal(C, P(0x10240u), 0x81480000u); goto L_10248; }  /* 1023c be,a */
 L_10244:
  C->pc = P(0x10244u);
    /* 10244 nop */
 L_10248:
  C->pc = P(0x10248u);
  { int c_ = icc_test(C, 3); C->w = w; return rt_illegal(C, P(0x1024cu), 0x0u); if (c_) goto L_10254; }  /* 10248 bl */
 L_10250:
  C->pc = P(0x10250u);
    /* 10250 nop */
 L_10254:
  C->pc = P(0x10254u);
  { uint32_t t_ = (w[0] + 0x8u); C->g[2] = P(0x10254u);   /* 10258 nop */ C->w = w; return t_; }  /* 10254 jmpl link r2 */
 L_1025c:
  C->pc = P(0x1025cu);
    /* 1025c nop */
  { uint32_t t_ = (w[7] + 0x8u);   /* 10264 nop */ C->w = w; return t_; }  /* 10260 retl */
}

/* region 0x10300..0x10400 blocks */
uint32_t F_10300(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x10300u: goto L_10300;
  case 0x10310u: goto L_10310;
  case 0x10320u: goto L_10320;
  case 0x10330u: goto L_10330;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x10300u));
  }
 L_10300:
  C->pc = P(0x10300u);
  w[0] = 0u | 0x0u;  /* 10300 or */
  { uint32_t t_ = (w[7] + 0x8u);   /* 10308 nop */ C->w = w; return t_; }  /* 10304 retl */
 L_10310:
  C->pc = P(0x10310u);
  w[0] = 0u | 0x1u;  /* 10310 or */
  { uint32_t t_ = (w[7] + 0x8u);   /* 10318 nop */ C->w = w; return t_; }  /* 10314 retl */
 L_10320:
  C->pc = P(0x10320u);
  w[0] = 0u | 0x2u;  /* 10320 or */
  { uint32_t t_ = (w[7] + 0x8u);   /* 10328 nop */ C->w = w; return t_; }  /* 10324 retl */
 L_10330:
  C->pc = P(0x10330u);
  w[0] = 0u | 0x3u;  /* 10330 or */
  { uint32_t t_ = (w[7] + 0x8u);   /* 10338 nop */ C->w = w; return t_; }  /* 10334 retl */
}
