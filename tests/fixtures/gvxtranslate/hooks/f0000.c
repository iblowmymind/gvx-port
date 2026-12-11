#include "cpu.h"
#include "decls.h"

/* region 0x10000..0x1001c do_checkout */
uint32_t F_10000(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x10000u: goto L_10000;
  case 0x1000cu: goto L_1000c;
  case 0x10014u: goto L_10014;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x10000u));
  }
 L_10000:
  C->pc = P(0x10000u);
  POLL(P(0x10000u));
  { uint32_t v_ = w[6] + 0xffffffa0u; w = rt_save(C, w); w[6] = v_; }  /* 10000 save */
  { w[7] = P(0x10004u);   /* 10008 nop */ C->w = w; r_ = CALL_DIRECT(C, F_10100, P(0x10100u)); w = C->w; if (r_ == P(0x1000cu)) goto L_1000c; return r_; }  /* 10004 call lm_checkout */
 L_1000c:
  C->pc = P(0x1000cu);
  { extern void rt_hook_lm_checkout_demo(CPU *, uint32_t); C->w = w; rt_hook_lm_checkout_demo(C, P(0x1000cu)); w = C->w; }
  { w[7] = P(0x1000cu);   /* 10010 nop */ C->w = w; r_ = CALL_DIRECT(C, F_10100, P(0x10100u)); w = C->w; if (r_ == P(0x10014u)) goto L_10014; return r_; }  /* 1000c call lm_checkout */
 L_10014:
  C->pc = P(0x10014u);
  { extern void rt_hook_lm_checkout(CPU *, uint32_t); C->w = w; rt_hook_lm_checkout(C, P(0x10014u)); w = C->w; }
  { uint32_t t_ = (w[23] + 0x8u); { uint32_t v_ = 0u + 0u; w = rt_restore(C, w); (void)(v_); }  /* 10018 restore */ C->w = w; return t_; }  /* 10014 ret */
}

/* region 0x1001c..0x10100 XR_IncrementalLoadELF */
uint32_t F_1001c(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x1001cu: goto L_1001c;
  case 0x10028u: goto L_10028;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x1001cu));
  }
 L_1001c:
  C->pc = P(0x1001cu);
  POLL(P(0x1001cu));
  { uint32_t v_ = w[6] + 0xffffffa0u; w = rt_save(C, w); w[6] = v_; }  /* 1001c save */
  { w[7] = P(0x10020u);   /* 10024 nop */ C->w = w; r_ = CALL_DIRECT(C, F_10140, P(0x10140u)); w = C->w; if (r_ == P(0x10028u)) goto L_10028; return r_; }  /* 10020 call XR_ILElfRelocate */
 L_10028:
  C->pc = P(0x10028u);
  { extern void rt_hook_il_loaded(CPU *, uint32_t); C->w = w; rt_hook_il_loaded(C, P(0x10028u)); w = C->w; }
  { uint32_t t_ = (w[23] + 0x8u); { uint32_t v_ = 0u + 0u; w = rt_restore(C, w); (void)(v_); }  /* 1002c restore */ C->w = w; return t_; }  /* 10028 ret */
}

/* region 0x10100..0x10140 lm_checkout */
uint32_t F_10100(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x10100u: goto L_10100;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x10100u));
  }
 L_10100:
  C->pc = P(0x10100u);
  POLL(P(0x10100u));
  { uint32_t t_ = (w[7] + 0x8u);   /* 10104 nop */ C->w = w; return t_; }  /* 10100 retl */
}

/* region 0x10140..0x10180 XR_ILElfRelocate */
uint32_t F_10140(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x10140u: goto L_10140;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x10140u));
  }
 L_10140:
  C->pc = P(0x10140u);
  POLL(P(0x10140u));
  { uint32_t t_ = (w[7] + 0x8u);   /* 10144 nop */ C->w = w; return t_; }  /* 10140 retl */
}

/* region 0x10180 l_date timeStamp: replaced by native flexlm_l_date */
uint32_t F_10180(CPU *C, uint32_t ep) { (void)ep; return CALL_IMPORT(C, "flexlm_l_date"); }
