#include "cpu.h"
#include "decls.h"

/* region 0x10400..0x10500 callee */
uint32_t F_10400(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x10400u: goto L_10400;
  case 0x10404u: goto L_10404;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x10400u));
  }
 L_10400:
  C->pc = P(0x10400u);
  POLL(P(0x10400u));
  { uint32_t t_ = (w[7] + 0x8u); w[0] = 0u | 0x1u;  /* 10404 or */ C->w = w; return t_; }  /* 10400 retl */
 L_10404:
  C->pc = P(0x10404u);
  w[0] = 0u | 0x1u;  /* 10404 or */
  C->w = w; return rt_illegal(C, P(0x10408u), 0x0u);
}

/* region 0x10500..0x10600 via_const */
uint32_t F_10500(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x10500u: goto L_10500;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x10500u));
  }
 L_10500:
  C->pc = P(0x10500u);
  { uint32_t t_ = (w[7] + 0x8u); w[0] = 0u | 0x2u;  /* 10504 or */ C->w = w; return t_; }  /* 10500 retl */
}

/* region 0x10600..0x10700 via_data */
uint32_t F_10600(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x10600u: goto L_10600;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x10600u));
  }
 L_10600:
  C->pc = P(0x10600u);
  { uint32_t t_ = (w[7] + 0x8u); w[0] = 0u | 0x3u;  /* 10604 or */ C->w = w; return t_; }  /* 10600 retl */
}

/* region 0x10700..0x10708 via_delay weird"name\ */
uint32_t F_10700(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x10700u: goto L_10700;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x10700u));
  }
 L_10700:
  C->pc = P(0x10700u);
  { uint32_t t_ = (w[7] + 0x8u); w[0] = 0u | 0x4u;  /* 10704 or */ C->w = w; return t_; }  /* 10700 retl */
}
