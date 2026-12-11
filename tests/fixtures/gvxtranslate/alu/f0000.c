#include "cpu.h"
#include "decls.h"

/* region 0x10000..0x106f0 alu_main */
uint32_t F_10000(CPU *C, uint32_t ep) {
  uint32_t *w = C->w; uint32_t cc_a = 0, cc_b = 0, cc_r = 0; uint32_t r_; (void)cc_a; (void)cc_b; (void)cc_r; (void)r_;
 dispatch:
  switch (ep - P(0u)) {
  case 0x10000u: goto L_10000;
  case 0x106d4u: goto L_106d4;
  case 0x106dcu: goto L_106dc;
  case 0x106e0u: goto L_106e0;
  default: C->w = w; return rt_tail_miss(C, ep, P(0x10000u));
  }
 L_10000:
  C->pc = P(0x10000u);
  POLL(P(0x10000u));
  { uint32_t v_ = w[6] + 0xffffffa0u; w = rt_save(C, w); w[6] = v_; }  /* 10000 save */
  w[8] = w[16] + w[1];  /* 10004 add */
  C->g[1] = C->g[2] + 0xfffffffbu;  /* 10008 add */
  (void)(w[9] + 0x7u);  /* 1000c add */
  w[8] = w[16] & w[1];  /* 10010 and */
  C->g[1] = C->g[2] & 0xfffffffbu;  /* 10014 and */
  (void)(w[9] & 0x7u);  /* 10018 and */
  w[8] = w[16] | w[1];  /* 1001c or */
  C->g[1] = C->g[2] | 0xfffffffbu;  /* 10020 or */
  (void)(w[9] | 0x7u);  /* 10024 or */
  w[8] = w[16] ^ w[1];  /* 10028 xor */
  C->g[1] = C->g[2] ^ 0xfffffffbu;  /* 1002c xor */
  (void)(w[9] ^ 0x7u);  /* 10030 xor */
  w[8] = w[16] - w[1];  /* 10034 sub */
  C->g[1] = C->g[2] - 0xfffffffbu;  /* 10038 sub */
  (void)(w[9] - 0x7u);  /* 1003c sub */
  w[8] = w[16] & ~w[1];  /* 10040 andn */
  C->g[1] = C->g[2] & ~0xfffffffbu;  /* 10044 andn */
  (void)(w[9] & ~0x7u);  /* 10048 andn */
  w[8] = w[16] | ~w[1];  /* 1004c orn */
  C->g[1] = C->g[2] | ~0xfffffffbu;  /* 10050 orn */
  (void)(w[9] | ~0x7u);  /* 10054 orn */
  w[8] = ~(w[16] ^ w[1]);  /* 10058 xnor */
  C->g[1] = ~(C->g[2] ^ 0xfffffffbu);  /* 1005c xnor */
  (void)(~(w[9] ^ 0x7u));  /* 10060 xnor */
  { uint32_t v_ = rt_addx(C, w[16], w[1], 0x10064u); w[8] = v_; }  /* 10064 addx */
  { uint32_t v_ = rt_addx(C, C->g[2], 0xfffffffbu, 0x10068u); C->g[1] = v_; }  /* 10068 addx */
  { uint32_t v_ = rt_addx(C, w[9], 0x7u, 0x1006cu); (void)(v_); }  /* 1006c addx */
  { uint32_t v_ = rt_umul(C, w[16], w[1], 0x10070u); w[8] = v_; }  /* 10070 umul */
  { uint32_t v_ = rt_umul(C, C->g[2], 0xfffffffbu, 0x10074u); C->g[1] = v_; }  /* 10074 umul */
  { uint32_t v_ = rt_umul(C, w[9], 0x7u, 0x10078u); (void)(v_); }  /* 10078 umul */
  { uint32_t v_ = rt_smul(C, w[16], w[1], 0x1007cu); w[8] = v_; }  /* 1007c smul */
  { uint32_t v_ = rt_smul(C, C->g[2], 0xfffffffbu, 0x10080u); C->g[1] = v_; }  /* 10080 smul */
  { uint32_t v_ = rt_smul(C, w[9], 0x7u, 0x10084u); (void)(v_); }  /* 10084 smul */
  { uint32_t v_ = rt_subx(C, w[16], w[1], 0x10088u); w[8] = v_; }  /* 10088 subx */
  { uint32_t v_ = rt_subx(C, C->g[2], 0xfffffffbu, 0x1008cu); C->g[1] = v_; }  /* 1008c subx */
  { uint32_t v_ = rt_subx(C, w[9], 0x7u, 0x10090u); (void)(v_); }  /* 10090 subx */
  { uint32_t v_ = rt_udiv(C, w[16], w[1], 0x10094u); w[8] = v_; }  /* 10094 udiv */
  { uint32_t v_ = rt_udiv(C, C->g[2], 0xfffffffbu, 0x10098u); C->g[1] = v_; }  /* 10098 udiv */
  { uint32_t v_ = rt_udiv(C, w[9], 0x7u, 0x1009cu); (void)(v_); }  /* 1009c udiv */
  { uint32_t v_ = rt_sdiv(C, w[16], w[1], 0x100a0u); w[8] = v_; }  /* 100a0 sdiv */
  { uint32_t v_ = rt_sdiv(C, C->g[2], 0xfffffffbu, 0x100a4u); C->g[1] = v_; }  /* 100a4 sdiv */
  { uint32_t v_ = rt_sdiv(C, w[9], 0x7u, 0x100a8u); (void)(v_); }  /* 100a8 sdiv */
  { uint32_t a_ = w[16], b_ = w[1]; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[8] = cc_r; }  /* 100ac addcc */
  { uint32_t a_ = C->g[2], b_ = 0xfffffffbu; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; C->g[1] = cc_r; }  /* 100b0 addcc */
  { uint32_t a_ = w[9], b_ = 0x7u; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 100b4 addcc */
  { cc_r = w[16] & w[1]; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[8] = cc_r; }  /* 100b8 andcc */
  { cc_r = C->g[2] & 0xfffffffbu; C->cc_op = CC_LOGIC; C->cc_r = cc_r; C->g[1] = cc_r; }  /* 100bc andcc */
  { cc_r = w[9] & 0x7u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 100c0 andcc */
  { cc_r = w[16] | w[1]; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[8] = cc_r; }  /* 100c4 orcc */
  { cc_r = C->g[2] | 0xfffffffbu; C->cc_op = CC_LOGIC; C->cc_r = cc_r; C->g[1] = cc_r; }  /* 100c8 orcc */
  { cc_r = w[9] | 0x7u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 100cc orcc */
  { cc_r = w[16] ^ w[1]; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[8] = cc_r; }  /* 100d0 xorcc */
  { cc_r = C->g[2] ^ 0xfffffffbu; C->cc_op = CC_LOGIC; C->cc_r = cc_r; C->g[1] = cc_r; }  /* 100d4 xorcc */
  { cc_r = w[9] ^ 0x7u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 100d8 xorcc */
  { uint32_t a_ = w[16], b_ = w[1]; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[8] = cc_r; }  /* 100dc subcc */
  { uint32_t a_ = C->g[2], b_ = 0xfffffffbu; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; C->g[1] = cc_r; }  /* 100e0 subcc */
  { uint32_t a_ = w[9], b_ = 0x7u; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 100e4 subcc */
  { cc_r = w[16] & ~w[1]; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[8] = cc_r; }  /* 100e8 andncc */
  { cc_r = C->g[2] & ~0xfffffffbu; C->cc_op = CC_LOGIC; C->cc_r = cc_r; C->g[1] = cc_r; }  /* 100ec andncc */
  { cc_r = w[9] & ~0x7u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 100f0 andncc */
  { cc_r = w[16] | ~w[1]; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[8] = cc_r; }  /* 100f4 orncc */
  { cc_r = C->g[2] | ~0xfffffffbu; C->cc_op = CC_LOGIC; C->cc_r = cc_r; C->g[1] = cc_r; }  /* 100f8 orncc */
  { cc_r = w[9] | ~0x7u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 100fc orncc */
  { cc_r = ~(w[16] ^ w[1]); C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[8] = cc_r; }  /* 10100 xnorcc */
  { cc_r = ~(C->g[2] ^ 0xfffffffbu); C->cc_op = CC_LOGIC; C->cc_r = cc_r; C->g[1] = cc_r; }  /* 10104 xnorcc */
  { cc_r = ~(w[9] ^ 0x7u); C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 10108 xnorcc */
  { uint32_t v_ = rt_addxcc(C, w[16], w[1], 0x1010cu); w[8] = v_; }  /* 1010c addxcc */
  { uint32_t v_ = rt_addxcc(C, C->g[2], 0xfffffffbu, 0x10110u); C->g[1] = v_; }  /* 10110 addxcc */
  { uint32_t v_ = rt_addxcc(C, w[9], 0x7u, 0x10114u); (void)(v_); }  /* 10114 addxcc */
  { uint32_t v_ = rt_umulcc(C, w[16], w[1], 0x10118u); w[8] = v_; }  /* 10118 umulcc */
  { uint32_t v_ = rt_umulcc(C, C->g[2], 0xfffffffbu, 0x1011cu); C->g[1] = v_; }  /* 1011c umulcc */
  { uint32_t v_ = rt_umulcc(C, w[9], 0x7u, 0x10120u); (void)(v_); }  /* 10120 umulcc */
  { uint32_t v_ = rt_smulcc(C, w[16], w[1], 0x10124u); w[8] = v_; }  /* 10124 smulcc */
  { uint32_t v_ = rt_smulcc(C, C->g[2], 0xfffffffbu, 0x10128u); C->g[1] = v_; }  /* 10128 smulcc */
  { uint32_t v_ = rt_smulcc(C, w[9], 0x7u, 0x1012cu); (void)(v_); }  /* 1012c smulcc */
  { uint32_t v_ = rt_subxcc(C, w[16], w[1], 0x10130u); w[8] = v_; }  /* 10130 subxcc */
  { uint32_t v_ = rt_subxcc(C, C->g[2], 0xfffffffbu, 0x10134u); C->g[1] = v_; }  /* 10134 subxcc */
  { uint32_t v_ = rt_subxcc(C, w[9], 0x7u, 0x10138u); (void)(v_); }  /* 10138 subxcc */
  { uint32_t v_ = rt_udivcc(C, w[16], w[1], 0x1013cu); w[8] = v_; }  /* 1013c udivcc */
  { uint32_t v_ = rt_udivcc(C, C->g[2], 0xfffffffbu, 0x10140u); C->g[1] = v_; }  /* 10140 udivcc */
  { uint32_t v_ = rt_udivcc(C, w[9], 0x7u, 0x10144u); (void)(v_); }  /* 10144 udivcc */
  { uint32_t v_ = rt_sdivcc(C, w[16], w[1], 0x10148u); w[8] = v_; }  /* 10148 sdivcc */
  { uint32_t v_ = rt_sdivcc(C, C->g[2], 0xfffffffbu, 0x1014cu); C->g[1] = v_; }  /* 1014c sdivcc */
  { uint32_t v_ = rt_sdivcc(C, w[9], 0x7u, 0x10150u); (void)(v_); }  /* 10150 sdivcc */
  { uint32_t v_ = rt_taddcc(C, w[16], w[1], 0x10154u); w[8] = v_; }  /* 10154 taddcc */
  { uint32_t v_ = rt_taddcc(C, C->g[2], 0xfffffffbu, 0x10158u); C->g[1] = v_; }  /* 10158 taddcc */
  { uint32_t v_ = rt_taddcc(C, w[9], 0x7u, 0x1015cu); (void)(v_); }  /* 1015c taddcc */
  { uint32_t v_ = rt_tsubcc(C, w[16], w[1], 0x10160u); w[8] = v_; }  /* 10160 tsubcc */
  { uint32_t v_ = rt_tsubcc(C, C->g[2], 0xfffffffbu, 0x10164u); C->g[1] = v_; }  /* 10164 tsubcc */
  { uint32_t v_ = rt_tsubcc(C, w[9], 0x7u, 0x10168u); (void)(v_); }  /* 10168 tsubcc */
  { uint32_t v_ = rt_taddcctv(C, w[16], w[1], 0x1016cu); w[8] = v_; }  /* 1016c taddcctv */
  { uint32_t v_ = rt_taddcctv(C, C->g[2], 0xfffffffbu, 0x10170u); C->g[1] = v_; }  /* 10170 taddcctv */
  { uint32_t v_ = rt_taddcctv(C, w[9], 0x7u, 0x10174u); (void)(v_); }  /* 10174 taddcctv */
  { uint32_t v_ = rt_tsubcctv(C, w[16], w[1], 0x10178u); w[8] = v_; }  /* 10178 tsubcctv */
  { uint32_t v_ = rt_tsubcctv(C, C->g[2], 0xfffffffbu, 0x1017cu); C->g[1] = v_; }  /* 1017c tsubcctv */
  { uint32_t v_ = rt_tsubcctv(C, w[9], 0x7u, 0x10180u); (void)(v_); }  /* 10180 tsubcctv */
  { uint32_t v_ = rt_mulscc(C, w[16], w[1], 0x10184u); w[8] = v_; }  /* 10184 mulscc */
  { uint32_t v_ = rt_mulscc(C, C->g[2], 0xfffffffbu, 0x10188u); C->g[1] = v_; }  /* 10188 mulscc */
  { uint32_t v_ = rt_mulscc(C, w[9], 0x7u, 0x1018cu); (void)(v_); }  /* 1018c mulscc */
  w[8] = w[16] << (w[1] & 31);  /* 10190 sll */
  C->g[1] = C->g[2] << (0xfffffffbu & 31);  /* 10194 sll */
  (void)(w[9] << (0x7u & 31));  /* 10198 sll */
  w[8] = w[16] >> (w[1] & 31);  /* 1019c srl */
  C->g[1] = C->g[2] >> (0xfffffffbu & 31);  /* 101a0 srl */
  (void)(w[9] >> (0x7u & 31));  /* 101a4 srl */
  w[8] = (uint32_t)((int32_t)w[16] >> (w[1] & 31));  /* 101a8 sra */
  C->g[1] = (uint32_t)((int32_t)C->g[2] >> (0xfffffffbu & 31));  /* 101ac sra */
  (void)((uint32_t)((int32_t)w[9] >> (0x7u & 31)));  /* 101b0 sra */
  { uint32_t a_ = w[0], b_ = 0x0u; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 101b4 subcc */
    /* 101b8 bn */
  w[3] = w[3] | 0x0u;  /* 101bc or */
    /* 101c0 nop */
  { uint32_t a_ = w[0], b_ = 0x1u; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 101c4 subcc */
  { int c_ = cc_r == 0; w[3] = w[3] | 0x1u;  /* 101cc or */ if (c_) goto L_101d4; }  /* 101c8 be */
 L_101d0:
  C->pc = P(0x101d0u);
    /* 101d0 nop */
 L_101d4:
  C->pc = P(0x101d4u);
  { uint32_t a_ = w[0], b_ = 0x2u; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 101d4 subcc */
  if ((int32_t)cc_a <= (int32_t)cc_b) { w[3] = w[3] | 0x2u;  /* 101dc or */ goto L_101e4; }  /* 101d8 ble,a */
 L_101e0:
  C->pc = P(0x101e0u);
    /* 101e0 nop */
 L_101e4:
  C->pc = P(0x101e4u);
  { uint32_t a_ = w[0], b_ = 0x3u; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 101e4 subcc */
  if ((int32_t)cc_a < (int32_t)cc_b) { w[3] = w[3] | 0x3u;  /* 101ec or */ goto L_101f4; }  /* 101e8 bl,a */
 L_101f0:
  C->pc = P(0x101f0u);
    /* 101f0 nop */
 L_101f4:
  C->pc = P(0x101f4u);
  { uint32_t a_ = w[0], b_ = 0x4u; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 101f4 subcc */
  { int c_ = cc_a <= cc_b; w[3] = w[3] | 0x4u;  /* 101fc or */ if (c_) goto L_10204; }  /* 101f8 bleu */
 L_10200:
  C->pc = P(0x10200u);
    /* 10200 nop */
 L_10204:
  C->pc = P(0x10204u);
  { uint32_t a_ = w[0], b_ = 0x5u; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 10204 subcc */
  { int c_ = cc_a < cc_b; w[3] = w[3] | 0x5u;  /* 1020c or */ if (c_) goto L_10214; }  /* 10208 bcs */
 L_10210:
  C->pc = P(0x10210u);
    /* 10210 nop */
 L_10214:
  C->pc = P(0x10214u);
  { uint32_t a_ = w[0], b_ = 0x6u; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 10214 subcc */
  if ((int32_t)cc_r < 0) { w[3] = w[3] | 0x6u;  /* 1021c or */ goto L_10224; }  /* 10218 bneg,a */
 L_10220:
  C->pc = P(0x10220u);
    /* 10220 nop */
 L_10224:
  C->pc = P(0x10224u);
  { uint32_t a_ = w[0], b_ = 0x7u; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 10224 subcc */
  if (icc_test(C, 7)) { w[3] = w[3] | 0x7u;  /* 1022c or */ goto L_10234; }  /* 10228 bvs,a */
 L_10230:
  C->pc = P(0x10230u);
    /* 10230 nop */
 L_10234:
  C->pc = P(0x10234u);
  { uint32_t a_ = w[0], b_ = 0x8u; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 10234 subcc */
  { w[3] = w[3] | 0x8u;  /* 1023c or */ goto L_10244; }  /* 10238 ba */
 L_10244:
  C->pc = P(0x10244u);
  { uint32_t a_ = w[0], b_ = 0x9u; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 10244 subcc */
  { int c_ = cc_r != 0; w[3] = w[3] | 0x9u;  /* 1024c or */ if (c_) goto L_10254; }  /* 10248 bne */
 L_10250:
  C->pc = P(0x10250u);
    /* 10250 nop */
 L_10254:
  C->pc = P(0x10254u);
  { uint32_t a_ = w[0], b_ = 0xau; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 10254 subcc */
  if ((int32_t)cc_a > (int32_t)cc_b) { w[3] = w[3] | 0xau;  /* 1025c or */ goto L_10264; }  /* 10258 bg,a */
 L_10260:
  C->pc = P(0x10260u);
    /* 10260 nop */
 L_10264:
  C->pc = P(0x10264u);
  { uint32_t a_ = w[0], b_ = 0xbu; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 10264 subcc */
  if ((int32_t)cc_a >= (int32_t)cc_b) { w[3] = w[3] | 0xbu;  /* 1026c or */ goto L_10274; }  /* 10268 bge,a */
 L_10270:
  C->pc = P(0x10270u);
    /* 10270 nop */
 L_10274:
  C->pc = P(0x10274u);
  { uint32_t a_ = w[0], b_ = 0xcu; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 10274 subcc */
  { int c_ = cc_a > cc_b; w[3] = w[3] | 0xcu;  /* 1027c or */ if (c_) goto L_10284; }  /* 10278 bgu */
 L_10280:
  C->pc = P(0x10280u);
    /* 10280 nop */
 L_10284:
  C->pc = P(0x10284u);
  { uint32_t a_ = w[0], b_ = 0xdu; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 10284 subcc */
  { int c_ = cc_a >= cc_b; w[3] = w[3] | 0xdu;  /* 1028c or */ if (c_) goto L_10294; }  /* 10288 bcc */
 L_10290:
  C->pc = P(0x10290u);
    /* 10290 nop */
 L_10294:
  C->pc = P(0x10294u);
  { uint32_t a_ = w[0], b_ = 0xeu; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 10294 subcc */
  if ((int32_t)cc_r >= 0) { w[3] = w[3] | 0xeu;  /* 1029c or */ goto L_102a4; }  /* 10298 bpos,a */
 L_102a0:
  C->pc = P(0x102a0u);
    /* 102a0 nop */
 L_102a4:
  C->pc = P(0x102a4u);
  { uint32_t a_ = w[0], b_ = 0xfu; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 102a4 subcc */
  if (icc_test(C, 15)) { w[3] = w[3] | 0xfu;  /* 102ac or */ goto L_102b4; }  /* 102a8 bvc,a */
 L_102b0:
  C->pc = P(0x102b0u);
    /* 102b0 nop */
 L_102b4:
  C->pc = P(0x102b4u);
  { uint32_t a_ = w[0], b_ = 0x0u; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 102b4 addcc */
    /* 102b8 bn */
  w[3] = w[3] | 0x0u;  /* 102bc or */
    /* 102c0 nop */
  { uint32_t a_ = w[0], b_ = 0x1u; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 102c4 addcc */
  { int c_ = cc_r == 0; w[3] = w[3] | 0x1u;  /* 102cc or */ if (c_) goto L_102d4; }  /* 102c8 be */
 L_102d0:
  C->pc = P(0x102d0u);
    /* 102d0 nop */
 L_102d4:
  C->pc = P(0x102d4u);
  { uint32_t a_ = w[0], b_ = 0x2u; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 102d4 addcc */
  if (icc_test(C, 2)) { w[3] = w[3] | 0x2u;  /* 102dc or */ goto L_102e4; }  /* 102d8 ble,a */
 L_102e0:
  C->pc = P(0x102e0u);
    /* 102e0 nop */
 L_102e4:
  C->pc = P(0x102e4u);
  { uint32_t a_ = w[0], b_ = 0x3u; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 102e4 addcc */
  if (icc_test(C, 3)) { w[3] = w[3] | 0x3u;  /* 102ec or */ goto L_102f4; }  /* 102e8 bl,a */
 L_102f0:
  C->pc = P(0x102f0u);
    /* 102f0 nop */
 L_102f4:
  C->pc = P(0x102f4u);
  { uint32_t a_ = w[0], b_ = 0x4u; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 102f4 addcc */
  { int c_ = icc_test(C, 4); w[3] = w[3] | 0x4u;  /* 102fc or */ if (c_) goto L_10304; }  /* 102f8 bleu */
 L_10300:
  C->pc = P(0x10300u);
    /* 10300 nop */
 L_10304:
  C->pc = P(0x10304u);
  { uint32_t a_ = w[0], b_ = 0x5u; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 10304 addcc */
  { int c_ = cc_r < cc_a; w[3] = w[3] | 0x5u;  /* 1030c or */ if (c_) goto L_10314; }  /* 10308 bcs */
 L_10310:
  C->pc = P(0x10310u);
    /* 10310 nop */
 L_10314:
  C->pc = P(0x10314u);
  { uint32_t a_ = w[0], b_ = 0x6u; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 10314 addcc */
  if ((int32_t)cc_r < 0) { w[3] = w[3] | 0x6u;  /* 1031c or */ goto L_10324; }  /* 10318 bneg,a */
 L_10320:
  C->pc = P(0x10320u);
    /* 10320 nop */
 L_10324:
  C->pc = P(0x10324u);
  { uint32_t a_ = w[0], b_ = 0x7u; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 10324 addcc */
  if (icc_test(C, 7)) { w[3] = w[3] | 0x7u;  /* 1032c or */ goto L_10334; }  /* 10328 bvs,a */
 L_10330:
  C->pc = P(0x10330u);
    /* 10330 nop */
 L_10334:
  C->pc = P(0x10334u);
  { uint32_t a_ = w[0], b_ = 0x8u; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 10334 addcc */
  { w[3] = w[3] | 0x8u;  /* 1033c or */ goto L_10344; }  /* 10338 ba */
 L_10344:
  C->pc = P(0x10344u);
  { uint32_t a_ = w[0], b_ = 0x9u; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 10344 addcc */
  { int c_ = cc_r != 0; w[3] = w[3] | 0x9u;  /* 1034c or */ if (c_) goto L_10354; }  /* 10348 bne */
 L_10350:
  C->pc = P(0x10350u);
    /* 10350 nop */
 L_10354:
  C->pc = P(0x10354u);
  { uint32_t a_ = w[0], b_ = 0xau; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 10354 addcc */
  if (icc_test(C, 10)) { w[3] = w[3] | 0xau;  /* 1035c or */ goto L_10364; }  /* 10358 bg,a */
 L_10360:
  C->pc = P(0x10360u);
    /* 10360 nop */
 L_10364:
  C->pc = P(0x10364u);
  { uint32_t a_ = w[0], b_ = 0xbu; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 10364 addcc */
  if (icc_test(C, 11)) { w[3] = w[3] | 0xbu;  /* 1036c or */ goto L_10374; }  /* 10368 bge,a */
 L_10370:
  C->pc = P(0x10370u);
    /* 10370 nop */
 L_10374:
  C->pc = P(0x10374u);
  { uint32_t a_ = w[0], b_ = 0xcu; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 10374 addcc */
  { int c_ = icc_test(C, 12); w[3] = w[3] | 0xcu;  /* 1037c or */ if (c_) goto L_10384; }  /* 10378 bgu */
 L_10380:
  C->pc = P(0x10380u);
    /* 10380 nop */
 L_10384:
  C->pc = P(0x10384u);
  { uint32_t a_ = w[0], b_ = 0xdu; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 10384 addcc */
  { int c_ = cc_r >= cc_a; w[3] = w[3] | 0xdu;  /* 1038c or */ if (c_) goto L_10394; }  /* 10388 bcc */
 L_10390:
  C->pc = P(0x10390u);
    /* 10390 nop */
 L_10394:
  C->pc = P(0x10394u);
  { uint32_t a_ = w[0], b_ = 0xeu; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; w[2] = cc_r; }  /* 10394 addcc */
  if ((int32_t)cc_r >= 0) { w[3] = w[3] | 0xeu;  /* 1039c or */ goto L_103a4; }  /* 10398 bpos,a */
 L_103a0:
  C->pc = P(0x103a0u);
    /* 103a0 nop */
 L_103a4:
  C->pc = P(0x103a4u);
  { uint32_t a_ = w[0], b_ = 0xfu; cc_a = a_; cc_b = b_; cc_r = a_ + b_; C->cc_op = CC_ADD; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 103a4 addcc */
  if (icc_test(C, 15)) { w[3] = w[3] | 0xfu;  /* 103ac or */ goto L_103b4; }  /* 103a8 bvc,a */
 L_103b0:
  C->pc = P(0x103b0u);
    /* 103b0 nop */
 L_103b4:
  C->pc = P(0x103b4u);
  { cc_r = w[0] & 0x0u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 103b4 andcc */
    /* 103b8 bn */
  w[3] = w[3] | 0x0u;  /* 103bc or */
    /* 103c0 nop */
  { cc_r = w[0] & 0x1u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 103c4 andcc */
  { int c_ = cc_r == 0; w[3] = w[3] | 0x1u;  /* 103cc or */ if (c_) goto L_103d4; }  /* 103c8 be */
 L_103d0:
  C->pc = P(0x103d0u);
    /* 103d0 nop */
 L_103d4:
  C->pc = P(0x103d4u);
  { cc_r = w[0] & 0x2u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 103d4 andcc */
  if ((int32_t)cc_r <= 0) { w[3] = w[3] | 0x2u;  /* 103dc or */ goto L_103e4; }  /* 103d8 ble,a */
 L_103e0:
  C->pc = P(0x103e0u);
    /* 103e0 nop */
 L_103e4:
  C->pc = P(0x103e4u);
  { cc_r = w[0] & 0x3u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 103e4 andcc */
  if ((int32_t)cc_r < 0) { w[3] = w[3] | 0x3u;  /* 103ec or */ goto L_103f4; }  /* 103e8 bl,a */
 L_103f0:
  C->pc = P(0x103f0u);
    /* 103f0 nop */
 L_103f4:
  C->pc = P(0x103f4u);
  { cc_r = w[0] & 0x4u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 103f4 andcc */
  { int c_ = cc_r == 0; w[3] = w[3] | 0x4u;  /* 103fc or */ if (c_) goto L_10404; }  /* 103f8 bleu */
 L_10400:
  C->pc = P(0x10400u);
    /* 10400 nop */
 L_10404:
  C->pc = P(0x10404u);
  { cc_r = w[0] & 0x5u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 10404 andcc */
  { int c_ = 0; w[3] = w[3] | 0x5u;  /* 1040c or */ if (c_) goto L_10414; }  /* 10408 bcs */
 L_10410:
  C->pc = P(0x10410u);
    /* 10410 nop */
 L_10414:
  C->pc = P(0x10414u);
  { cc_r = w[0] & 0x6u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 10414 andcc */
  if ((int32_t)cc_r < 0) { w[3] = w[3] | 0x6u;  /* 1041c or */ goto L_10424; }  /* 10418 bneg,a */
 L_10420:
  C->pc = P(0x10420u);
    /* 10420 nop */
 L_10424:
  C->pc = P(0x10424u);
  { cc_r = w[0] & 0x7u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 10424 andcc */
  if (0) { w[3] = w[3] | 0x7u;  /* 1042c or */ goto L_10434; }  /* 10428 bvs,a */
 L_10430:
  C->pc = P(0x10430u);
    /* 10430 nop */
 L_10434:
  C->pc = P(0x10434u);
  { cc_r = w[0] & 0x8u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 10434 andcc */
  { w[3] = w[3] | 0x8u;  /* 1043c or */ goto L_10444; }  /* 10438 ba */
 L_10444:
  C->pc = P(0x10444u);
  { cc_r = w[0] & 0x9u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 10444 andcc */
  { int c_ = cc_r != 0; w[3] = w[3] | 0x9u;  /* 1044c or */ if (c_) goto L_10454; }  /* 10448 bne */
 L_10450:
  C->pc = P(0x10450u);
    /* 10450 nop */
 L_10454:
  C->pc = P(0x10454u);
  { cc_r = w[0] & 0xau; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 10454 andcc */
  if ((int32_t)cc_r > 0) { w[3] = w[3] | 0xau;  /* 1045c or */ goto L_10464; }  /* 10458 bg,a */
 L_10460:
  C->pc = P(0x10460u);
    /* 10460 nop */
 L_10464:
  C->pc = P(0x10464u);
  { cc_r = w[0] & 0xbu; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 10464 andcc */
  if ((int32_t)cc_r >= 0) { w[3] = w[3] | 0xbu;  /* 1046c or */ goto L_10474; }  /* 10468 bge,a */
 L_10470:
  C->pc = P(0x10470u);
    /* 10470 nop */
 L_10474:
  C->pc = P(0x10474u);
  { cc_r = w[0] & 0xcu; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 10474 andcc */
  { int c_ = cc_r != 0; w[3] = w[3] | 0xcu;  /* 1047c or */ if (c_) goto L_10484; }  /* 10478 bgu */
 L_10480:
  C->pc = P(0x10480u);
    /* 10480 nop */
 L_10484:
  C->pc = P(0x10484u);
  { cc_r = w[0] & 0xdu; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 10484 andcc */
  { int c_ = 1; w[3] = w[3] | 0xdu;  /* 1048c or */ if (c_) goto L_10494; }  /* 10488 bcc */
 L_10490:
  C->pc = P(0x10490u);
    /* 10490 nop */
 L_10494:
  C->pc = P(0x10494u);
  { cc_r = w[0] & 0xeu; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 10494 andcc */
  if ((int32_t)cc_r >= 0) { w[3] = w[3] | 0xeu;  /* 1049c or */ goto L_104a4; }  /* 10498 bpos,a */
 L_104a0:
  C->pc = P(0x104a0u);
    /* 104a0 nop */
 L_104a4:
  C->pc = P(0x104a4u);
  { cc_r = w[0] & 0xfu; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 104a4 andcc */
  if (1) { w[3] = w[3] | 0xfu;  /* 104ac or */ goto L_104b4; }  /* 104a8 bvc,a */
 L_104b0:
  C->pc = P(0x104b0u);
    /* 104b0 nop */
 L_104b4:
  C->pc = P(0x104b4u);
  { uint32_t v_ = rt_mulscc(C, w[0], 0x0u, 0x104b4u); w[2] = v_; }  /* 104b4 mulscc */
    /* 104b8 bn */
  w[3] = w[3] | 0x0u;  /* 104bc or */
    /* 104c0 nop */
  { uint32_t v_ = rt_mulscc(C, w[0], 0x1u, 0x104c4u); (void)(v_); }  /* 104c4 mulscc */
  { int c_ = icc_test(C, 1); w[3] = w[3] | 0x1u;  /* 104cc or */ if (c_) goto L_104d4; }  /* 104c8 be */
 L_104d0:
  C->pc = P(0x104d0u);
    /* 104d0 nop */
 L_104d4:
  C->pc = P(0x104d4u);
  { uint32_t v_ = rt_mulscc(C, w[0], 0x2u, 0x104d4u); w[2] = v_; }  /* 104d4 mulscc */
  if (icc_test(C, 2)) { w[3] = w[3] | 0x2u;  /* 104dc or */ goto L_104e4; }  /* 104d8 ble,a */
 L_104e0:
  C->pc = P(0x104e0u);
    /* 104e0 nop */
 L_104e4:
  C->pc = P(0x104e4u);
  { uint32_t v_ = rt_mulscc(C, w[0], 0x3u, 0x104e4u); (void)(v_); }  /* 104e4 mulscc */
  if (icc_test(C, 3)) { w[3] = w[3] | 0x3u;  /* 104ec or */ goto L_104f4; }  /* 104e8 bl,a */
 L_104f0:
  C->pc = P(0x104f0u);
    /* 104f0 nop */
 L_104f4:
  C->pc = P(0x104f4u);
  { uint32_t v_ = rt_mulscc(C, w[0], 0x4u, 0x104f4u); w[2] = v_; }  /* 104f4 mulscc */
  { int c_ = icc_test(C, 4); w[3] = w[3] | 0x4u;  /* 104fc or */ if (c_) goto L_10504; }  /* 104f8 bleu */
 L_10500:
  C->pc = P(0x10500u);
    /* 10500 nop */
 L_10504:
  C->pc = P(0x10504u);
  { uint32_t v_ = rt_mulscc(C, w[0], 0x5u, 0x10504u); (void)(v_); }  /* 10504 mulscc */
  { int c_ = icc_test(C, 5); w[3] = w[3] | 0x5u;  /* 1050c or */ if (c_) goto L_10514; }  /* 10508 bcs */
 L_10510:
  C->pc = P(0x10510u);
    /* 10510 nop */
 L_10514:
  C->pc = P(0x10514u);
  { uint32_t v_ = rt_mulscc(C, w[0], 0x6u, 0x10514u); w[2] = v_; }  /* 10514 mulscc */
  if (icc_test(C, 6)) { w[3] = w[3] | 0x6u;  /* 1051c or */ goto L_10524; }  /* 10518 bneg,a */
 L_10520:
  C->pc = P(0x10520u);
    /* 10520 nop */
 L_10524:
  C->pc = P(0x10524u);
  { uint32_t v_ = rt_mulscc(C, w[0], 0x7u, 0x10524u); (void)(v_); }  /* 10524 mulscc */
  if (icc_test(C, 7)) { w[3] = w[3] | 0x7u;  /* 1052c or */ goto L_10534; }  /* 10528 bvs,a */
 L_10530:
  C->pc = P(0x10530u);
    /* 10530 nop */
 L_10534:
  C->pc = P(0x10534u);
  { uint32_t v_ = rt_mulscc(C, w[0], 0x8u, 0x10534u); w[2] = v_; }  /* 10534 mulscc */
  { w[3] = w[3] | 0x8u;  /* 1053c or */ goto L_10544; }  /* 10538 ba */
 L_10544:
  C->pc = P(0x10544u);
  { uint32_t v_ = rt_mulscc(C, w[0], 0x9u, 0x10544u); (void)(v_); }  /* 10544 mulscc */
  { int c_ = icc_test(C, 9); w[3] = w[3] | 0x9u;  /* 1054c or */ if (c_) goto L_10554; }  /* 10548 bne */
 L_10550:
  C->pc = P(0x10550u);
    /* 10550 nop */
 L_10554:
  C->pc = P(0x10554u);
  { uint32_t v_ = rt_mulscc(C, w[0], 0xau, 0x10554u); w[2] = v_; }  /* 10554 mulscc */
  if (icc_test(C, 10)) { w[3] = w[3] | 0xau;  /* 1055c or */ goto L_10564; }  /* 10558 bg,a */
 L_10560:
  C->pc = P(0x10560u);
    /* 10560 nop */
 L_10564:
  C->pc = P(0x10564u);
  { uint32_t v_ = rt_mulscc(C, w[0], 0xbu, 0x10564u); (void)(v_); }  /* 10564 mulscc */
  if (icc_test(C, 11)) { w[3] = w[3] | 0xbu;  /* 1056c or */ goto L_10574; }  /* 10568 bge,a */
 L_10570:
  C->pc = P(0x10570u);
    /* 10570 nop */
 L_10574:
  C->pc = P(0x10574u);
  { uint32_t v_ = rt_mulscc(C, w[0], 0xcu, 0x10574u); w[2] = v_; }  /* 10574 mulscc */
  { int c_ = icc_test(C, 12); w[3] = w[3] | 0xcu;  /* 1057c or */ if (c_) goto L_10584; }  /* 10578 bgu */
 L_10580:
  C->pc = P(0x10580u);
    /* 10580 nop */
 L_10584:
  C->pc = P(0x10584u);
  { uint32_t v_ = rt_mulscc(C, w[0], 0xdu, 0x10584u); (void)(v_); }  /* 10584 mulscc */
  { int c_ = icc_test(C, 13); w[3] = w[3] | 0xdu;  /* 1058c or */ if (c_) goto L_10594; }  /* 10588 bcc */
 L_10590:
  C->pc = P(0x10590u);
    /* 10590 nop */
 L_10594:
  C->pc = P(0x10594u);
  { uint32_t v_ = rt_mulscc(C, w[0], 0xeu, 0x10594u); w[2] = v_; }  /* 10594 mulscc */
  if (icc_test(C, 14)) { w[3] = w[3] | 0xeu;  /* 1059c or */ goto L_105a4; }  /* 10598 bpos,a */
 L_105a0:
  C->pc = P(0x105a0u);
    /* 105a0 nop */
 L_105a4:
  C->pc = P(0x105a4u);
  { uint32_t v_ = rt_mulscc(C, w[0], 0xfu, 0x105a4u); (void)(v_); }  /* 105a4 mulscc */
  if (icc_test(C, 15)) { w[3] = w[3] | 0xfu;  /* 105ac or */ goto L_105b4; }  /* 105a8 bvc,a */
 L_105b0:
  C->pc = P(0x105b0u);
    /* 105b0 nop */
 L_105b4:
  C->pc = P(0x105b4u);
  { cc_r = w[0] | 0x0u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 105b4 orcc */
    /* 105b8 bn */
  w[3] = w[3] | 0x0u;  /* 105bc or */
    /* 105c0 nop */
  { cc_r = w[0] | 0x1u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 105c4 orcc */
  { int c_ = cc_r == 0; w[3] = w[3] | 0x1u;  /* 105cc or */ if (c_) goto L_105d4; }  /* 105c8 be */
 L_105d0:
  C->pc = P(0x105d0u);
    /* 105d0 nop */
 L_105d4:
  C->pc = P(0x105d4u);
  { cc_r = w[0] | 0x2u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 105d4 orcc */
  if ((int32_t)cc_r <= 0) { w[3] = w[3] | 0x2u;  /* 105dc or */ goto L_105e4; }  /* 105d8 ble,a */
 L_105e0:
  C->pc = P(0x105e0u);
    /* 105e0 nop */
 L_105e4:
  C->pc = P(0x105e4u);
  { cc_r = w[0] | 0x3u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 105e4 orcc */
  if ((int32_t)cc_r < 0) { w[3] = w[3] | 0x3u;  /* 105ec or */ goto L_105f4; }  /* 105e8 bl,a */
 L_105f0:
  C->pc = P(0x105f0u);
    /* 105f0 nop */
 L_105f4:
  C->pc = P(0x105f4u);
  { cc_r = w[0] | 0x4u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 105f4 orcc */
  { int c_ = cc_r == 0; w[3] = w[3] | 0x4u;  /* 105fc or */ if (c_) goto L_10604; }  /* 105f8 bleu */
 L_10600:
  C->pc = P(0x10600u);
    /* 10600 nop */
 L_10604:
  C->pc = P(0x10604u);
  { cc_r = w[0] | 0x5u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 10604 orcc */
  { int c_ = 0; w[3] = w[3] | 0x5u;  /* 1060c or */ if (c_) goto L_10614; }  /* 10608 bcs */
 L_10610:
  C->pc = P(0x10610u);
    /* 10610 nop */
 L_10614:
  C->pc = P(0x10614u);
  { cc_r = w[0] | 0x6u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 10614 orcc */
  if ((int32_t)cc_r < 0) { w[3] = w[3] | 0x6u;  /* 1061c or */ goto L_10624; }  /* 10618 bneg,a */
 L_10620:
  C->pc = P(0x10620u);
    /* 10620 nop */
 L_10624:
  C->pc = P(0x10624u);
  { cc_r = w[0] | 0x7u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 10624 orcc */
  if (0) { w[3] = w[3] | 0x7u;  /* 1062c or */ goto L_10634; }  /* 10628 bvs,a */
 L_10630:
  C->pc = P(0x10630u);
    /* 10630 nop */
 L_10634:
  C->pc = P(0x10634u);
  { cc_r = w[0] | 0x8u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 10634 orcc */
  { w[3] = w[3] | 0x8u;  /* 1063c or */ goto L_10644; }  /* 10638 ba */
 L_10644:
  C->pc = P(0x10644u);
  { cc_r = w[0] | 0x9u; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 10644 orcc */
  { int c_ = cc_r != 0; w[3] = w[3] | 0x9u;  /* 1064c or */ if (c_) goto L_10654; }  /* 10648 bne */
 L_10650:
  C->pc = P(0x10650u);
    /* 10650 nop */
 L_10654:
  C->pc = P(0x10654u);
  { cc_r = w[0] | 0xau; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 10654 orcc */
  if ((int32_t)cc_r > 0) { w[3] = w[3] | 0xau;  /* 1065c or */ goto L_10664; }  /* 10658 bg,a */
 L_10660:
  C->pc = P(0x10660u);
    /* 10660 nop */
 L_10664:
  C->pc = P(0x10664u);
  { cc_r = w[0] | 0xbu; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 10664 orcc */
  if ((int32_t)cc_r >= 0) { w[3] = w[3] | 0xbu;  /* 1066c or */ goto L_10674; }  /* 10668 bge,a */
 L_10670:
  C->pc = P(0x10670u);
    /* 10670 nop */
 L_10674:
  C->pc = P(0x10674u);
  { cc_r = w[0] | 0xcu; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 10674 orcc */
  { int c_ = cc_r != 0; w[3] = w[3] | 0xcu;  /* 1067c or */ if (c_) goto L_10684; }  /* 10678 bgu */
 L_10680:
  C->pc = P(0x10680u);
    /* 10680 nop */
 L_10684:
  C->pc = P(0x10684u);
  { cc_r = w[0] | 0xdu; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 10684 orcc */
  { int c_ = 1; w[3] = w[3] | 0xdu;  /* 1068c or */ if (c_) goto L_10694; }  /* 10688 bcc */
 L_10690:
  C->pc = P(0x10690u);
    /* 10690 nop */
 L_10694:
  C->pc = P(0x10694u);
  { cc_r = w[0] | 0xeu; C->cc_op = CC_LOGIC; C->cc_r = cc_r; w[2] = cc_r; }  /* 10694 orcc */
  if ((int32_t)cc_r >= 0) { w[3] = w[3] | 0xeu;  /* 1069c or */ goto L_106a4; }  /* 10698 bpos,a */
 L_106a0:
  C->pc = P(0x106a0u);
    /* 106a0 nop */
 L_106a4:
  C->pc = P(0x106a4u);
  { cc_r = w[0] | 0xfu; C->cc_op = CC_LOGIC; C->cc_r = cc_r; (void)(cc_r); }  /* 106a4 orcc */
  if (1) { w[3] = w[3] | 0xfu;  /* 106ac or */ goto L_106b4; }  /* 106a8 bvc,a */
 L_106b0:
  C->pc = P(0x106b0u);
    /* 106b0 nop */
 L_106b4:
  C->pc = P(0x106b4u);
  w[8] = C->y;  /* 106b4 rdasr */
  __atomic_thread_fence(__ATOMIC_SEQ_CST); /* stbar */  /* 106b8 rdasr */
  C->y = w[0] ^ 0x3u;  /* 106bc wrasr */
  /* flush */  /* 106c0 flush */
  w[0] = 0x12345400u;  /* 106c4 sethi */
  (void)(0x400u);  /* 106c8 sethi */
  { uint32_t a_ = w[0], b_ = 0xau; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 106cc subcc */
  if (1) { C->w = w; r_ = rt_trap(C, ((0u + 0x8u) & 0x7f), P(0x106d0u)); w = C->w; if (r_ != P(0x106d4u)) return r_; }
 L_106d4:
  C->pc = P(0x106d4u);
  { uint32_t a_ = w[0], b_ = 0xau; cc_a = a_; cc_b = b_; cc_r = a_ - b_; C->cc_op = CC_SUB; C->cc_a = a_; C->cc_b = b_; C->cc_r = cc_r; (void)(cc_r); }  /* 106d4 subcc */
  if (cc_r == 0) { C->w = w; r_ = rt_trap(C, ((0u + 0x10u) & 0x7f), P(0x106d8u)); w = C->w; if (r_ != P(0x106dcu)) return r_; }
 L_106dc:
  C->pc = P(0x106dcu);
  if (icc_test(C, 2)) { C->w = w; r_ = rt_trap(C, ((w[1] + w[2]) & 0x7f), P(0x106dcu)); w = C->w; if (r_ != P(0x106e0u)) return r_; }
 L_106e0:
  C->pc = P(0x106e0u);
  C->w = w; return rt_illegal(C, P(0x106e0u), 0x0u);
}
