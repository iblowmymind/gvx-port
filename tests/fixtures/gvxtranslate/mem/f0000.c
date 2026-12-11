#include "cpu.h"
#include "decls.h"

/* region 0x10000..0x101b8 mem_main */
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
  w[2] = LD32((w[0] + w[1]));  /* 10000 ld */
  w[9] = LD32((w[0] + 0xfffffff8u));  /* 10004 ld */
  C->g[1] = LD32(0x40u);  /* 10008 ld */
  w[3] = LD32(w[16]);  /* 1000c ld */
  w[3] = LD32(w[16]);  /* 10010 ld */
  (void)(LD32((0u + w[8])));  /* 10014 ld */
  w[2] = LDU8((w[0] + w[1]));  /* 10018 ldub */
  w[9] = LDU8((w[0] + 0xfffffff8u));  /* 1001c ldub */
  C->g[1] = LDU8(0x40u);  /* 10020 ldub */
  w[3] = LDU8(w[16]);  /* 10024 ldub */
  w[3] = LDU8(w[16]);  /* 10028 ldub */
  (void)(LDU8((0u + w[8])));  /* 1002c ldub */
  w[2] = LDU16((w[0] + w[1]));  /* 10030 lduh */
  w[9] = LDU16((w[0] + 0xfffffff8u));  /* 10034 lduh */
  C->g[1] = LDU16(0x40u);  /* 10038 lduh */
  w[3] = LDU16(w[16]);  /* 1003c lduh */
  w[3] = LDU16(w[16]);  /* 10040 lduh */
  (void)(LDU16((0u + w[8])));  /* 10044 lduh */
  { uint32_t a_ = (w[0] + w[1]); uint32_t h_ = LD32(a_), l_ = LD32(a_ + 4); w[2] = h_; w[3] = l_; }  /* 10048 ldd */
  { uint32_t a_ = (w[0] + 0xfffffff8u); uint32_t h_ = LD32(a_), l_ = LD32(a_ + 4); w[8] = h_; w[9] = l_; }  /* 1004c ldd */
  { uint32_t a_ = 0x40u; uint32_t h_ = LD32(a_), l_ = LD32(a_ + 4); (void)(h_); C->g[1] = l_; }  /* 10050 ldd */
  { uint32_t a_ = w[16]; uint32_t h_ = LD32(a_), l_ = LD32(a_ + 4); w[2] = h_; w[3] = l_; }  /* 10054 ldd */
  { uint32_t a_ = w[16]; uint32_t h_ = LD32(a_), l_ = LD32(a_ + 4); w[2] = h_; w[3] = l_; }  /* 10058 ldd */
  { uint32_t a_ = (0u + w[8]); uint32_t h_ = LD32(a_), l_ = LD32(a_ + 4); (void)(h_); C->g[1] = l_; }  /* 1005c ldd */
  ST32((w[0] + w[1]), w[2]);  /* 10060 st */
  ST32((w[0] + 0xfffffff8u), w[9]);  /* 10064 st */
  ST32(0x40u, C->g[1]);  /* 10068 st */
  ST32(w[16], w[3]);  /* 1006c st */
  ST32(w[16], w[3]);  /* 10070 st */
  ST32((0u + w[8]), 0u);  /* 10074 st */
  ST8((w[0] + w[1]), w[2]);  /* 10078 stb */
  ST8((w[0] + 0xfffffff8u), w[9]);  /* 1007c stb */
  ST8(0x40u, C->g[1]);  /* 10080 stb */
  ST8(w[16], w[3]);  /* 10084 stb */
  ST8(w[16], w[3]);  /* 10088 stb */
  ST8((0u + w[8]), 0u);  /* 1008c stb */
  ST16((w[0] + w[1]), w[2]);  /* 10090 sth */
  ST16((w[0] + 0xfffffff8u), w[9]);  /* 10094 sth */
  ST16(0x40u, C->g[1]);  /* 10098 sth */
  ST16(w[16], w[3]);  /* 1009c sth */
  ST16(w[16], w[3]);  /* 100a0 sth */
  ST16((0u + w[8]), 0u);  /* 100a4 sth */
  { uint32_t a_ = (w[0] + w[1]); ST32(a_, w[2]); ST32(a_ + 4, w[3]); }  /* 100a8 std */
  { uint32_t a_ = (w[0] + 0xfffffff8u); ST32(a_, w[8]); ST32(a_ + 4, w[9]); }  /* 100ac std */
  { uint32_t a_ = 0x40u; ST32(a_, 0u); ST32(a_ + 4, C->g[1]); }  /* 100b0 std */
  { uint32_t a_ = w[16]; ST32(a_, w[2]); ST32(a_ + 4, w[3]); }  /* 100b4 std */
  { uint32_t a_ = w[16]; ST32(a_, w[2]); ST32(a_ + 4, w[3]); }  /* 100b8 std */
  { uint32_t a_ = (0u + w[8]); ST32(a_, 0u); ST32(a_ + 4, C->g[1]); }  /* 100bc std */
  w[2] = LDS8((w[0] + w[1]));  /* 100c0 ldsb */
  w[9] = LDS8((w[0] + 0xfffffff8u));  /* 100c4 ldsb */
  C->g[1] = LDS8(0x40u);  /* 100c8 ldsb */
  w[3] = LDS8(w[16]);  /* 100cc ldsb */
  w[3] = LDS8(w[16]);  /* 100d0 ldsb */
  (void)(LDS8((0u + w[8])));  /* 100d4 ldsb */
  w[2] = LDS16((w[0] + w[1]));  /* 100d8 ldsh */
  w[9] = LDS16((w[0] + 0xfffffff8u));  /* 100dc ldsh */
  C->g[1] = LDS16(0x40u);  /* 100e0 ldsh */
  w[3] = LDS16(w[16]);  /* 100e4 ldsh */
  w[3] = LDS16(w[16]);  /* 100e8 ldsh */
  (void)(LDS16((0u + w[8])));  /* 100ec ldsh */
  w[2] = LDSTUB((w[0] + w[1]));  /* 100f0 ldstub */
  w[9] = LDSTUB((w[0] + 0xfffffff8u));  /* 100f4 ldstub */
  C->g[1] = LDSTUB(0x40u);  /* 100f8 ldstub */
  w[3] = LDSTUB(w[16]);  /* 100fc ldstub */
  w[3] = LDSTUB(w[16]);  /* 10100 ldstub */
  (void)(LDSTUB((0u + w[8])));  /* 10104 ldstub */
  { uint32_t a_ = (w[0] + w[1]); w[2] = SWAP32(a_, w[2]); }  /* 10108 swap */
  { uint32_t a_ = (w[0] + 0xfffffff8u); w[9] = SWAP32(a_, w[9]); }  /* 1010c swap */
  { uint32_t a_ = 0x40u; C->g[1] = SWAP32(a_, C->g[1]); }  /* 10110 swap */
  { uint32_t a_ = w[16]; w[3] = SWAP32(a_, w[3]); }  /* 10114 swap */
  { uint32_t a_ = w[16]; w[3] = SWAP32(a_, w[3]); }  /* 10118 swap */
  { uint32_t a_ = (0u + w[8]); (void)(SWAP32(a_, 0u)); }  /* 1011c swap */
  C->f[10] = LD32((w[0] + w[1]));  /* 10120 ldf */
  C->f[17] = LD32((w[0] + 0xfffffff8u));  /* 10124 ldf */
  C->f[1] = LD32(0x40u);  /* 10128 ldf */
  C->f[11] = LD32(w[16]);  /* 1012c ldf */
  C->f[11] = LD32(w[16]);  /* 10130 ldf */
  C->f[0] = LD32((0u + w[8]));  /* 10134 ldf */
  rt_set_fsr(C, LD32((w[0] + w[1])));  /* 10138 ldfsr */
  rt_set_fsr(C, LD32((w[0] + 0xfffffff8u)));  /* 1013c ldfsr */
  rt_set_fsr(C, LD32(0x40u));  /* 10140 ldfsr */
  rt_set_fsr(C, LD32(w[16]));  /* 10144 ldfsr */
  rt_set_fsr(C, LD32(w[16]));  /* 10148 ldfsr */
  rt_set_fsr(C, LD32((0u + w[8])));  /* 1014c ldfsr */
  { uint32_t a_ = (w[0] + w[1]); C->f[10] = LD32(a_); C->f[11] = LD32(a_ + 4); }  /* 10150 lddf */
  { uint32_t a_ = (w[0] + 0xfffffff8u); C->f[16] = LD32(a_); C->f[17] = LD32(a_ + 4); }  /* 10154 lddf */
  { uint32_t a_ = 0x40u; C->f[0] = LD32(a_); C->f[1] = LD32(a_ + 4); }  /* 10158 lddf */
  { uint32_t a_ = w[16]; C->f[10] = LD32(a_); C->f[11] = LD32(a_ + 4); }  /* 1015c lddf */
  { uint32_t a_ = w[16]; C->f[10] = LD32(a_); C->f[11] = LD32(a_ + 4); }  /* 10160 lddf */
  { uint32_t a_ = (0u + w[8]); C->f[0] = LD32(a_); C->f[1] = LD32(a_ + 4); }  /* 10164 lddf */
  ST32((w[0] + w[1]), C->f[10]);  /* 10168 stf */
  ST32((w[0] + 0xfffffff8u), C->f[17]);  /* 1016c stf */
  ST32(0x40u, C->f[1]);  /* 10170 stf */
  ST32(w[16], C->f[11]);  /* 10174 stf */
  ST32(w[16], C->f[11]);  /* 10178 stf */
  ST32((0u + w[8]), C->f[0]);  /* 1017c stf */
  ST32((w[0] + w[1]), C->fsr);  /* 10180 stfsr */
  ST32((w[0] + 0xfffffff8u), C->fsr);  /* 10184 stfsr */
  ST32(0x40u, C->fsr);  /* 10188 stfsr */
  ST32(w[16], C->fsr);  /* 1018c stfsr */
  ST32(w[16], C->fsr);  /* 10190 stfsr */
  ST32((0u + w[8]), C->fsr);  /* 10194 stfsr */
  { uint32_t a_ = (w[0] + w[1]); ST32(a_, C->f[10]); ST32(a_ + 4, C->f[11]); }  /* 10198 stdf */
  { uint32_t a_ = (w[0] + 0xfffffff8u); ST32(a_, C->f[16]); ST32(a_ + 4, C->f[17]); }  /* 1019c stdf */
  { uint32_t a_ = 0x40u; ST32(a_, C->f[0]); ST32(a_ + 4, C->f[1]); }  /* 101a0 stdf */
  { uint32_t a_ = w[16]; ST32(a_, C->f[10]); ST32(a_ + 4, C->f[11]); }  /* 101a4 stdf */
  { uint32_t a_ = w[16]; ST32(a_, C->f[10]); ST32(a_ + 4, C->f[11]); }  /* 101a8 stdf */
  { uint32_t a_ = (0u + w[8]); ST32(a_, C->f[0]); ST32(a_ + 4, C->f[1]); }  /* 101ac stdf */
  { uint32_t t_ = (w[7] + 0x8u);   /* 101b4 nop */ C->w = w; return t_; }  /* 101b0 retl */
}
