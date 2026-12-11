#include "cpu.h"
#include "decls.h"

/* region 0x10000..0x10080 main */
uint32_t F_10000(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x10000u: goto L_10000;
  case 0x1000cu: goto L_1000c;
  case 0x10014u: goto L_10014;
  case 0x10018u: goto L_10018;
  case 0x10020u: goto L_10020;
  case 0x10028u: goto L_10028;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x10000u));
  }
 L_10000:
  C->pc = P(0x10000u);
  POLL(P(0x10000u));
  { uint32_t v_ = w[6] + 0xffffffa0u; w = rt_save(C, w); w[6] = v_; }  /* 10000 save */
  { w[7] = P(0x10004u);   /* 10008 nop */ C->w = w; r_ = CALL_DIRECT(C, F_10400, P(0x10400u)); w = C->w; if (r_ == P(0x1000cu)) goto L_1000c; return r_; }  /* 10004 call callee */
 L_1000c:
  C->pc = P(0x1000cu);
  { w[7] = P(0x1000cu);   /* 10010 nop */ C->w = w; r_ = CALL_DIRECT(C, F_10400, P(0x10400u)); w = C->w; if (r_ == P(0x10014u)) goto L_10014; if (r_ == P(0x10018u)) goto L_10018; return r_; }  /* 1000c call callee */
 L_10014:
  C->pc = P(0x10014u);
  C->w = w; return rt_illegal(C, P(0x10014u), 0x10u);
 L_10018:
  C->pc = P(0x10018u);
  { uint32_t t_ = (w[8] + 0x0u); w[7] = P(0x10018u);   /* 1001c nop */ C->w = w; r_ = rt_call(C, t_); w = C->w; if (r_ == P(0x10020u)) goto L_10020; return r_; }  /* 10018 call indirect */
 L_10020:
  C->pc = P(0x10020u);
  { uint32_t t_ = (w[8] + 0x4u); w[9] = P(0x10020u);   /* 10024 nop */ C->w = w; return t_; }  /* 10020 jmpl link r17 */
 L_10028:
  C->pc = P(0x10028u);
  w[1] = 0x10400u;  /* 10028 sethi */
  w[1] = w[1] | 0x100u;  /* 1002c or */
  if (icc_test(C, 1)) { w[2] = 0x10400u;  /* 10034 sethi */ goto L_10040; }  /* 10030 be,a */
 L_10038:
  C->pc = P(0x10038u);
    /* 10038 nop */
    /* 1003c nop */
 L_10040:
  C->pc = P(0x10040u);
  w[2] = w[2] | 0x300u;  /* 10040 or */
  { uint32_t t_ = (w[23] + 0x8u); { uint32_t v_ = 0u + 0u; w = rt_restore(C, w); (void)(v_); }  /* 10048 restore */ C->w = w; return t_; }  /* 10044 ret */
}

/* region 0x10080..0x10100 f_switch */
uint32_t F_10080(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x10080u: goto L_10080;
  case 0x10094u: goto L_10094;
  case 0x100b8u: goto L_100b8;
  case 0x100c4u: goto L_100c4;
  case 0x100d0u: goto L_100d0;
  case 0x100dcu: goto L_100dc;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x10080u));
  }
 L_10080:
  C->pc = P(0x10080u);
  POLL(P(0x10080u));
  { uint32_t a_ = w[0], b_ = 0x3u; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 10080 subcc */
  { int c_ = cc_a > cc_b; w[0] = w[0] << (0x2u & 31);  /* 10088 sll */ if (c_) goto L_100e8; }  /* 10084 bgu */
 L_1008c:
  C->pc = P(0x1008cu);
  { w[7] = P(0x1008cu); C->g[1] = 0x0u;  /* 10090 sethi */ C->w = w; r_ = CALL_DIRECT(C, F_10080, P(0x10094u)); w = C->w; if (r_ == P(0x10094u)) goto L_10094; return r_; }  /* 1008c call 0x10094 */
 L_10094:
  C->pc = P(0x10094u);
  POLL(P(0x10094u));
  C->g[1] = C->g[1] | 0x1cu;  /* 10094 or */
  w[0] = w[0] + C->g[1];  /* 10098 add */
  w[0] = LD32((w[7] + w[0]));  /* 1009c ld */
  { uint32_t t_ = (w[7] + w[0]);   /* 100a4 nop */ ep = t_; goto dispatch; }  /* 100a0 jmp */
 L_100b8:
  C->pc = P(0x100b8u);
  w[0] = 0u | 0x0u;  /* 100b8 or */
  { uint32_t t_ = (w[7] + 0x8u);   /* 100c0 nop */ C->w = w; return t_; }  /* 100bc retl */
 L_100c4:
  C->pc = P(0x100c4u);
  w[0] = 0u | 0x1u;  /* 100c4 or */
  { uint32_t t_ = (w[7] + 0x8u);   /* 100cc nop */ C->w = w; return t_; }  /* 100c8 retl */
 L_100d0:
  C->pc = P(0x100d0u);
  w[0] = 0u | 0x2u;  /* 100d0 or */
  { uint32_t t_ = (w[7] + 0x8u);   /* 100d8 nop */ C->w = w; return t_; }  /* 100d4 retl */
 L_100dc:
  C->pc = P(0x100dcu);
  w[0] = 0u | 0x3u;  /* 100dc or */
  { uint32_t t_ = (w[7] + 0x8u);   /* 100e4 nop */ C->w = w; return t_; }  /* 100e0 retl */
 L_100e8:
  C->pc = P(0x100e8u);
  { uint32_t t_ = (w[7] + 0x8u);   /* 100ec nop */ C->w = w; return t_; }  /* 100e8 retl */
}

/* region 0x10100..0x10180 f_hash */
uint32_t F_10100(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x10100u: goto L_10100;
  case 0x1010cu: goto L_1010c;
  case 0x10148u: goto L_10148;
  case 0x10150u: goto L_10150;
  case 0x10158u: goto L_10158;
  case 0x10160u: goto L_10160;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x10100u));
  }
 L_10100:
  C->pc = P(0x10100u);
  POLL(P(0x10100u));
  w[1] = w[0] & 0x18u;  /* 10100 and */
  { w[7] = P(0x10104u); C->g[1] = 0x0u;  /* 10108 sethi */ C->w = w; r_ = CALL_DIRECT(C, F_10100, P(0x1010cu)); w = C->w; if (r_ == P(0x1010cu)) goto L_1010c; return r_; }  /* 10104 call 0x1010c */
 L_1010c:
  C->pc = P(0x1010cu);
  POLL(P(0x1010cu));
  C->g[1] = C->g[1] | 0x20u;  /* 1010c or */
  w[1] = w[1] + C->g[1];  /* 10110 add */
  w[1] = w[1] + w[7];  /* 10114 add */
  w[2] = LD32((w[1] + 0x4u));  /* 10118 ld */
  { uint32_t t_ = (w[7] + w[2]);   /* 10120 nop */ ep = t_; goto dispatch; }  /* 1011c jmp */
 L_10148:
  C->pc = P(0x10148u);
  w[0] = 0u | 0x0u;  /* 10148 or */
  { uint32_t t_ = (w[7] + 0x8u); w[0] = 0u | 0x1u;  /* 10150 or */ C->w = w; return t_; }  /* 1014c retl */
 L_10150:
  C->pc = P(0x10150u);
  w[0] = 0u | 0x1u;  /* 10150 or */
  { uint32_t t_ = (w[7] + 0x8u); w[0] = 0u | 0x2u;  /* 10158 or */ C->w = w; return t_; }  /* 10154 retl */
 L_10158:
  C->pc = P(0x10158u);
  w[0] = 0u | 0x2u;  /* 10158 or */
  { uint32_t t_ = (w[7] + 0x8u); w[0] = 0u | 0x3u;  /* 10160 or */ C->w = w; return t_; }  /* 1015c retl */
 L_10160:
  C->pc = P(0x10160u);
  w[0] = 0u | 0x3u;  /* 10160 or */
    /* 10164 nop */
    /* 10168 nop */
    /* 1016c nop */
    /* 10170 nop */
    /* 10174 nop */
    /* 10178 nop */
    /* 1017c nop */
  { C->w = w; return TAIL(P(0x10180u)); }
}
