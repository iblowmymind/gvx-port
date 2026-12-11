#include "cpu.h"
#include "decls.h"
const uint32_t rt_ntab = 8;
const struct rt_entry rt_tab[] = {
  {0x10000u, F_10000},
  {0x1000cu, F_10000},
  {0x10014u, F_10000},
  {0x1001cu, F_1001c},
  {0x10028u, F_1001c},
  {0x10100u, F_10100},
  {0x10140u, F_10140},
  {0x10180u, F_10180},
};
const uint32_t rt_nimp = 0;
const struct { uint32_t pc; const char *name; } rt_imps[] = {
  {0, 0}};
const uint32_t rt_ncopy = 0;
const struct { uint32_t addr, size; const char *name; } rt_copies[] = {
  {0, 0, 0}};
const uint32_t rt_nsym = 5;
const struct rt_sym rt_syms[] = {
  {0x10000u, "do_checkout"},
  {0x1001cu, "XR_IncrementalLoadELF"},
  {0x10100u, "lm_checkout"},
  {0x10140u, "XR_ILElfRelocate"},
  {0x10180u, "l_date"},
};
