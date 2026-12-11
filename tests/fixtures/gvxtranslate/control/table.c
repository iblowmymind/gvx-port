#include "cpu.h"
#include "decls.h"
const uint32_t rt_ntab = 31;
const struct rt_entry rt_tab[] = {
  {0x10000u, F_10000},
  {0x1000cu, F_10000},
  {0x10014u, F_10000},
  {0x10018u, F_10000},
  {0x10020u, F_10000},
  {0x10028u, F_10000},
  {0x10080u, F_10080},
  {0x10094u, F_10080},
  {0x100b8u, F_10080},
  {0x100c4u, F_10080},
  {0x100d0u, F_10080},
  {0x100dcu, F_10080},
  {0x10100u, F_10100},
  {0x1010cu, F_10100},
  {0x10148u, F_10100},
  {0x10150u, F_10100},
  {0x10158u, F_10100},
  {0x10160u, F_10100},
  {0x10180u, F_10180},
  {0x101c0u, F_101c0},
  {0x10200u, F_10200},
  {0x1025cu, F_10200},
  {0x10300u, F_10300},
  {0x10310u, F_10300},
  {0x10320u, F_10300},
  {0x10330u, F_10300},
  {0x10400u, F_10400},
  {0x10404u, F_10400},
  {0x10500u, F_10500},
  {0x10600u, F_10600},
  {0x10700u, F_10700},
};
const uint32_t rt_nimp = 0;
const struct { uint32_t pc; const char *name; } rt_imps[] = {
  {0, 0}};
const uint32_t rt_ncopy = 0;
const struct { uint32_t addr, size; const char *name; } rt_copies[] = {
  {0, 0, 0}};
const uint32_t rt_nsym = 12;
const struct rt_sym rt_syms[] = {
  {0x10000u, "main"},
  {0x10080u, "f_switch"},
  {0x10100u, "f_hash"},
  {0x10180u, "f_block"},
  {0x101c0u, "f_reltab"},
  {0x10200u, "f_branch"},
  {0x10300u, "blocks"},
  {0x10400u, "callee"},
  {0x10500u, "via_const"},
  {0x10600u, "via_data"},
  {0x10700u, "via_delay"},
  {0x20000u, "table_data"},
};
