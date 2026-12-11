#include "cpu.h"
#include "decls.h"
#include "modhdr.h"

/* region 0x1000000..0x1000040 modmain */
uint32_t F_1000000(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0x1000000u)) {
  case 0x0u: goto L_1000000;
  case 0x8u: goto L_1000008;
  case 0xcu: goto L_100000c;
  case 0x14u: goto L_1000014;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x1000000u));
  }
 L_1000000:
  C->pc = P(0x1000000u);
  POLL(P(0x1000000u));
  { uint32_t v_ = w[6] + 0xffffffa0u; w = rt_save(C, w); w[6] = v_; }  /* 1000000 save */
  { w[7] = P(0x1000004u);   /* 1000008 nop */ C->w = w; r_ = rt_call(C, (P(0x1000004u) + (LD32(P(0x1000004u)) << 2))); w = C->w; if (r_ == P(0x100000cu)) goto L_100000c; return r_; }  /* 1000004 call ext */
 L_1000008:
  C->pc = P(0x1000008u);
    /* 1000008 nop */
 L_100000c:
  C->pc = P(0x100000cu);
  { w[7] = P(0x100000cu);   /* 1000010 nop */ C->w = w; r_ = rt_call(C, (P(0x100000cu) + (LD32(P(0x100000cu)) << 2))); w = C->w; if (r_ == P(0x1000014u)) goto L_1000014; return r_; }  /* 100000c call local */
 L_1000014:
  C->pc = P(0x1000014u);
  w[0] = (LD32(P(0x1000014u)) << 10);  /* 1000014 sethi */
  w[0] = w[0] | RIMM13(P(0x1000018u));  /* 1000018 or */
  w[1] = LD32((w[0] + RIMM13(P(0x100001cu))));  /* 100001c ld */
  w[2] = LD32(RIMM13(P(0x1000020u)));  /* 1000020 ld */
  { uint32_t a_ = w[1], b_ = 0x0u; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 1000024 subcc */
  { int c_ = cc_r == 0; uint32_t t_ = (P(0x1000028u) + ((uint32_t)((int32_t)(LD32(P(0x1000028u)) << 10) >> 10) << 2));   /* 100002c nop */ if (c_) { C->w = w; return TAIL(t_); } }  /* 1000028 reloc branch */
 L_1000030:
  C->pc = P(0x1000030u);
  { uint32_t t_ = (P(0x1000030u) + ((uint32_t)((int32_t)(LD32(P(0x1000030u)) << 10) >> 10) << 2));  { C->w = w; return TAIL(t_); } }  /* 1000030 reloc ba */
}

/* region 0x1000040..0x1000048 local */
uint32_t F_1000040(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0x1000040u)) {
  case 0x0u: goto L_1000040;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x1000040u));
  }
 L_1000040:
  C->pc = P(0x1000040u);
  POLL(P(0x1000040u));
  { uint32_t t_ = (w[7] + 0x8u);   /* 1000044 nop */ C->w = w; return t_; }  /* 1000040 retl */
}
