/* generated: per-module address mapping for a relocatable translated by sparc2c */
#undef P
extern uint32_t MODSEC[256];
#define P(x) (MODSEC[(uint32_t)(x) >> 24] + ((uint32_t)(x) & 0xffffffu))
#define RIMM13(p) ((uint32_t)((int32_t)(LD32(p) << 19) >> 19))
#define RT_MODINFO_MAGIC 0x47565831u
struct rt_modinfo { uint32_t magic, version, ntab; const struct rt_entry *tab; uint32_t nsym;
                    const struct rt_sym *syms; uint32_t *secbase; const char *name; };
extern const struct rt_modinfo gvx_module;
