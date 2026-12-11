#include "cpu.h"
#include "decls.h"
const uint32_t rt_ntab = 4;
const struct rt_entry rt_tab[] = {
  {0x10000u, F_10000},
  {0x106d4u, F_10000},
  {0x106dcu, F_10000},
  {0x106e0u, F_10000},
};
const uint32_t rt_nimp = 0;
const struct { uint32_t pc; const char *name; } rt_imps[] = {
  {0, 0}};
const uint32_t rt_ncopy = 0;
const struct { uint32_t addr, size; const char *name; } rt_copies[] = {
  {0, 0, 0}};
const uint32_t rt_nsym = 1;
const struct rt_sym rt_syms[] = {
  {0x10000u, "alu_main"},
};
