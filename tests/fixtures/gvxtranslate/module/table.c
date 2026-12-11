#include "cpu.h"
#include "decls.h"
#include "modhdr.h"
uint32_t MODSEC[256];
static const struct rt_entry mod_tab[] = {
  {0x1000000u, F_1000000},
  {0x1000008u, F_1000000},
  {0x100000cu, F_1000000},
  {0x1000014u, F_1000000},
  {0x1000040u, F_1000040},
};
static const struct rt_sym mod_syms[] = {
  {0x1000000u, "modmain"},
  {0x1000040u, "local"},
  {0x2000000u, "table"},
  {0, 0}};
__attribute__((visibility("default"))) const struct rt_modinfo gvx_module = {
  RT_MODINFO_MAGIC, 1, 5, mod_tab, 3, mod_syms, MODSEC, "module.elf"};
