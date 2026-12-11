/* test_gvxtranslate.c - the SPARC translator (translator/sparc2c.c, gvxtranslate).
 *
 * Small SPARC ELF images are assembled here, one per instruction class (integer unit,
 * memory, FPU, control transfer and code discovery, a relocatable module, the run-time
 * hooks and overrides of an executable), translated, and compared byte for byte with the
 * golden output in tests/fixtures/gvxtranslate/<case>/.  The golden files were made by
 * the Python translator the C one replaced (equal on the whole corpus of GlobalView's
 * programs, modules and drivers when it was removed).  `--write DIR` writes the images.
 * Also: the embedded-image scan and the module cache key of gvxtranslate (`images`), and
 * the `c` command of the binary.
 */
#include "harness.h"
#include "sparc2c.h"
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef FIXTURES
#define FIXTURES "tests/fixtures/gvxtranslate"
#endif
#ifndef GVXTRANSLATE_BIN
#define GVXTRANSLATE_BIN "build/make/bin/gvxtranslate"
#endif

/* ------------------------------------------------------------------ a tiny assembler */
typedef struct { uint32_t w[1024]; int n; uint32_t base; } code_t;
static uint32_t pc_of(code_t *c) { return c->base + 4u * (uint32_t)c->n; }
static void E(code_t *c, uint32_t w) { c->w[c->n++] = w; }

enum { G0 = 0, G1 = 1, G2 = 2, G3 = 3, O0 = 8, O1 = 9, O2 = 10, O3 = 11, O7 = 15, L0 = 16, L1 = 17, I0 = 24, I7 = 31 };
static uint32_t ALU(int op3, int rd, int rs1, int rs2) { return 2u << 30 | (uint32_t)rd << 25 | (uint32_t)op3 << 19 | (uint32_t)rs1 << 14 | (uint32_t)rs2; }
static uint32_t ALUI(int op3, int rd, int rs1, int imm) { return 2u << 30 | (uint32_t)rd << 25 | (uint32_t)op3 << 19 | (uint32_t)rs1 << 14 | 1u << 13 | ((uint32_t)imm & 0x1fff); }
static uint32_t MEM(int op3, int rd, int rs1, int rs2) { return 3u << 30 | (uint32_t)rd << 25 | (uint32_t)op3 << 19 | (uint32_t)rs1 << 14 | (uint32_t)rs2; }
static uint32_t MEMI(int op3, int rd, int rs1, int imm) { return 3u << 30 | (uint32_t)rd << 25 | (uint32_t)op3 << 19 | (uint32_t)rs1 << 14 | 1u << 13 | ((uint32_t)imm & 0x1fff); }
static uint32_t SETHI(int rd, uint32_t v) { return (uint32_t)rd << 25 | 4u << 22 | (v >> 10); }
static uint32_t NOP(void) { return SETHI(0, 0); }
static uint32_t BR(int op2, int cond, int a, uint32_t from, uint32_t to) { return (uint32_t)a << 29 | (uint32_t)cond << 25 | (uint32_t)op2 << 22 | (((to - from) >> 2) & 0x3fffff); }
static uint32_t B(int cond, int a, uint32_t from, uint32_t to) { return BR(2, cond, a, from, to); }
static uint32_t FB(int cond, int a, uint32_t from, uint32_t to) { return BR(6, cond, a, from, to); }
static uint32_t CALL(uint32_t from, uint32_t to) { return 1u << 30 | (((to - from) >> 2) & 0x3fffffff); }
static uint32_t FPOP(int op3, int opf, int rd, int rs1, int rs2) { return 2u << 30 | (uint32_t)rd << 25 | (uint32_t)op3 << 19 | (uint32_t)rs1 << 14 | (uint32_t)opf << 5 | (uint32_t)rs2; }
static uint32_t RET(void) { return ALUI(0x38, 0, I7, 8); }
static uint32_t RETL(void) { return ALUI(0x38, 0, O7, 8); }
static uint32_t SAVE(void) { return ALUI(0x3c, 14, 14, -96); }
static uint32_t RESTORE(void) { return ALU(0x3d, 0, 0, 0); }
static uint32_t TA(int cond, int rs1, int imm) { return ALUI(0x3a, cond, rs1, imm); }

/* ------------------------------------------------------------------ an ELF writer */
typedef struct { const char *name; uint32_t value, size; int type, shndx; } tsym;
typedef struct { uint32_t off; int type; int sym; int32_t add; } trel;

typedef struct { uint8_t *p; size_t n, cap; } bytes;
static void put(bytes *b, const void *d, size_t n)
{
    if (b->n + n > b->cap) { b->cap = (b->n + n) * 2 + 256; b->p = realloc(b->p, b->cap); }
    memcpy(b->p + b->n, d, n);
    b->n += n;
}
static void p32(bytes *b, uint32_t v) { uint8_t x[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v}; put(b, x, 4); }
static void p16(bytes *b, uint16_t v) { uint8_t x[2] = {(uint8_t)(v >> 8), (uint8_t)v}; put(b, x, 2); }
static void align4(bytes *b) { while (b->n & 3) put(b, "", 1); }

/* sections: 1 .text, 2 .data, 3 .symtab, 4 .strtab, 5 .shstrtab, [6 .rela.text, 7 .rela.data] */
static bytes mkelf(int rel, code_t *text, const uint32_t *data, int ndata, const tsym *syms, int nsyms,
                   const trel *rt, int nrt, const trel *rd, int nrd, uint32_t entry)
{
    bytes f = {0}, strtab = {0}, shstr = {0}, symtab = {0}, relt = {0}, reld = {0};
    put(&strtab, "", 1);
    put(&shstr, "", 1);
    const char *snames[] = {"", ".text", ".data", ".symtab", ".strtab", ".shstrtab", ".rela.text", ".rela.data"};
    uint32_t sno[8] = {0};
    int nsec = rel ? 8 : 6;
    for (int i = 1; i < nsec; i++) { sno[i] = (uint32_t)shstr.n; put(&shstr, snames[i], strlen(snames[i]) + 1); }
    for (int k = 0; k < 16; k++) put(&symtab, "", 1);      /* the null symbol */
    for (int i = 0; i < nsyms; i++) {
        p32(&symtab, (uint32_t)strtab.n);
        put(&strtab, syms[i].name, strlen(syms[i].name) + 1);
        p32(&symtab, syms[i].value);
        p32(&symtab, syms[i].size);
        uint8_t info = (uint8_t)(1 << 4 | syms[i].type), other = 0;
        put(&symtab, &info, 1);
        put(&symtab, &other, 1);
        p16(&symtab, (uint16_t)syms[i].shndx);
    }
    for (int i = 0; i < nrt; i++) { p32(&relt, rt[i].off); p32(&relt, (uint32_t)(rt[i].sym + 1) << 8 | (uint32_t)rt[i].type); p32(&relt, (uint32_t)rt[i].add); }
    for (int i = 0; i < nrd; i++) { p32(&reld, rd[i].off); p32(&reld, (uint32_t)(rd[i].sym + 1) << 8 | (uint32_t)rd[i].type); p32(&reld, (uint32_t)rd[i].add); }
    /* header, then the contents, then the section headers */
    uint8_t eh[52] = {0x7f, 'E', 'L', 'F', 1, 2, 1};
    put(&f, eh, 52);
    uint32_t off[8] = {0}, size[8] = {0};
    off[1] = (uint32_t)f.n; for (int i = 0; i < text->n; i++) p32(&f, text->w[i]); size[1] = (uint32_t)f.n - off[1];
    off[2] = (uint32_t)f.n; for (int i = 0; i < ndata; i++) p32(&f, data[i]); size[2] = (uint32_t)f.n - off[2];
    off[3] = (uint32_t)f.n; put(&f, symtab.p, symtab.n); size[3] = (uint32_t)symtab.n;
    off[4] = (uint32_t)f.n; put(&f, strtab.p, strtab.n); size[4] = (uint32_t)strtab.n;
    off[5] = (uint32_t)f.n; put(&f, shstr.p, shstr.n); size[5] = (uint32_t)shstr.n;
    align4(&f);
    if (rel) {
        off[6] = (uint32_t)f.n; put(&f, relt.p, relt.n); size[6] = (uint32_t)relt.n;
        off[7] = (uint32_t)f.n; put(&f, reld.p, reld.n); size[7] = (uint32_t)reld.n;
    }
    align4(&f);
    uint32_t shoff = (uint32_t)f.n;
    for (int i = 0; i < nsec; i++) {
        uint32_t type = 0, flags = 0, addr = 0, link = 0, info = 0, ent = 0;
        switch (i) {
        case 1: type = 1; flags = 6; addr = rel ? 0 : text->base; break;
        case 2: type = 1; flags = 3; addr = rel ? 0 : 0x20000; break;
        case 3: type = 2; link = 4; info = 1; ent = 16; break;
        case 4: case 5: type = 3; break;
        case 6: type = 4; link = 3; info = 1; ent = 12; break;
        case 7: type = 4; link = 3; info = 2; ent = 12; break;
        }
        p32(&f, sno[i]); p32(&f, type); p32(&f, flags); p32(&f, addr); p32(&f, i ? off[i] : 0); p32(&f, i ? size[i] : 0);
        p32(&f, link); p32(&f, info); p32(&f, 4); p32(&f, ent);
    }
    /* the header's fields */
    uint8_t *h = f.p;
    h[16] = 0; h[17] = rel ? 1 : 2;     /* e_type */
    h[18] = 0; h[19] = 2;               /* e_machine SPARC */
    h[20] = 0; h[21] = 0; h[22] = 0; h[23] = 1;
    h[24] = (uint8_t)(entry >> 24); h[25] = (uint8_t)(entry >> 16); h[26] = (uint8_t)(entry >> 8); h[27] = (uint8_t)entry;
    h[32] = (uint8_t)(shoff >> 24); h[33] = (uint8_t)(shoff >> 16); h[34] = (uint8_t)(shoff >> 8); h[35] = (uint8_t)shoff;
    h[41] = 52;                         /* e_ehsize */
    h[47] = 40;                         /* e_shentsize */
    h[49] = (uint8_t)nsec;              /* e_shnum */
    h[51] = 5;                          /* e_shstrndx */
    free(strtab.p); free(shstr.p); free(symtab.p); free(relt.p); free(reld.p);
    return f;
}

/* ------------------------------------------------------------------ the cases */
#define T0 0x10000u

/* the integer unit: every ALU operation in both operand forms, the cc setters followed by
   every branch condition (statically known and not), save/restore, %y, stbar, traps */
static bytes case_alu(void)
{
    code_t c = {.base = T0};
    E(&c, SAVE());
    static const int ops[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x0a, 0x0b, 0x0c, 0x0e, 0x0f, 0x10, 0x11,
                              0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x1a, 0x1b, 0x1c, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23,
                              0x24, 0x25, 0x26, 0x27};
    for (unsigned i = 0; i < sizeof ops / sizeof *ops; i++) {
        E(&c, ALU(ops[i], L0, I0, O1));
        E(&c, ALUI(ops[i], G1, G2, -5));
        E(&c, ALUI(ops[i], G0, L1, 7));
    }
    /* cc setters (subcc, addcc, andcc, a multiply step) each followed by all 16 conditions */
    static const int setters[] = {0x14, 0x10, 0x11, 0x24, 0x12};
    for (unsigned s = 0; s < sizeof setters / sizeof *setters; s++)
        for (int cond = 0; cond < 16; cond++) {
            E(&c, ALUI(setters[s], cond & 1 ? G0 : O2, O0, cond));
            uint32_t here = pc_of(&c);
            E(&c, B(cond, cond & 2 ? 1 : 0, here, here + 12));
            E(&c, ALUI(0x02, O3, O3, cond));
            E(&c, NOP());
        }
    E(&c, ALU(0x28, L0, 0, 0));          /* rd %y */
    E(&c, ALU(0x28, 0, 15, 0));          /* stbar */
    E(&c, ALUI(0x30, 0, O0, 3));         /* wr %o0, 3, %y */
    E(&c, ALU(0x3b, 0, O0, 0));          /* flush */
    E(&c, SETHI(O0, 0x12345400));
    E(&c, SETHI(G0, 0x400));
    E(&c, ALUI(0x14, G0, O0, 10));
    E(&c, TA(8, G0, 8));                 /* ta 8 */
    E(&c, ALUI(0x14, G0, O0, 10));
    E(&c, TA(1, G0, 0x10));              /* te 0x10 after a subcc */
    E(&c, ALU(0x3a, 2, O1, O2));         /* tle %o1 + %o2 */
    E(&c, 0x00000000u);                  /* unimp */
    E(&c, ALU(0x29, L0, 0, 0));          /* rd %psr: illegal in user mode */
    E(&c, RET());
    E(&c, RESTORE());
    tsym s[] = {{"alu_main", T0, 4u * (uint32_t)c.n, 2, 1}};
    return mkelf(0, &c, NULL, 0, s, 1, NULL, 0, NULL, 0, T0);
}

/* memory: every load and store, register and immediate addresses, doubles, atomics, FSR */
static bytes case_mem(void)
{
    code_t c = {.base = T0};
    static const int ops[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x09, 0x0a, 0x0d, 0x0f, 0x20, 0x21, 0x23, 0x24, 0x25, 0x27};
    for (unsigned i = 0; i < sizeof ops / sizeof *ops; i++) {
        E(&c, MEM(ops[i], O2, O0, O1));
        E(&c, MEMI(ops[i], L1, O0, -8));
        E(&c, MEMI(ops[i], G1, G0, 0x40));
        E(&c, MEMI(ops[i], O3, I0, 0));
        E(&c, MEM(ops[i], O3, I0, G0));
        E(&c, MEM(ops[i], G0, G0, L0));
    }
    E(&c, RETL());
    E(&c, NOP());
    tsym s[] = {{"mem_main", T0, 4u * (uint32_t)c.n, 2, 1}};
    return mkelf(0, &c, NULL, 0, s, 1, NULL, 0, NULL, 0, T0);
}

/* the FPU: every FPop1 and FPop2, and every fbfcc condition (annulled and not) */
static bytes case_fpu(void)
{
    code_t c = {.base = T0};
    static const int f1[] = {0x01, 0x02, 0x05, 0x06, 0x09, 0x0a, 0x29, 0x2a, 0x2b, 0x41, 0x42, 0x43, 0x45, 0x46, 0x47, 0x49, 0x4a,
                             0x4b, 0x4d, 0x4e, 0x4f, 0x69, 0x6e, 0xc4, 0xc6, 0xc7, 0xc8, 0xc9, 0xcb, 0xcc, 0xcd, 0xce, 0xd1, 0xd2, 0xd3};
    for (unsigned i = 0; i < sizeof f1 / sizeof *f1; i++) {
        E(&c, FPOP(0x34, f1[i], 5, 9, 14));
        E(&c, FPOP(0x34, f1[i], 8, 4, 2));
    }
    static const int f2[] = {0x51, 0x52, 0x53, 0x55, 0x56, 0x57};
    for (unsigned i = 0; i < sizeof f2 / sizeof *f2; i++) E(&c, FPOP(0x35, f2[i], 0, 3, 7));
    E(&c, FPOP(0x34, 0x7f, 1, 2, 3));    /* an FPop1 that does not exist */
    for (int cond = 0; cond < 16; cond++) {
        E(&c, FPOP(0x35, 0x52, 0, 2, 4));
        uint32_t here = pc_of(&c);
        E(&c, FB(cond, cond & 1, here, here + 12));
        E(&c, FPOP(0x34, 0x01, 1, 0, 2));
        E(&c, NOP());
    }
    E(&c, RETL());
    E(&c, NOP());
    tsym s[] = {{"fpu_main", T0, 4u * (uint32_t)c.n, 2, 1}};
    return mkelf(0, &c, NULL, 0, s, 1, NULL, 0, NULL, 0, T0);
}

/* control transfer and code discovery: direct calls (a struct-returning one with unimp),
   indirect calls and jumps, returns, a PIC switch table, a perfect-hash table, a block
   table, a base-relative table, annulled branches, delay slots holding a trap, a CTI, an
   illegal instruction; code found through constants, delay-slot constants and data words */
static bytes case_control(uint32_t *data, int *ndata)
{
    code_t c = {.base = T0};
    uint32_t f_callee = 0x10400, f_const = 0x10500, f_data = 0x10600, f_delay = 0x10700, blocks = 0x10300;
    uint32_t f_switch = 0x10080, f_hash = 0x10100, f_block = 0x10180, f_reltab = 0x101c0, f_branch = 0x10200;
    /* main */
    E(&c, SAVE());
    uint32_t p = pc_of(&c);
    E(&c, CALL(p, f_callee)); E(&c, NOP());
    p = pc_of(&c);
    E(&c, CALL(p, f_callee)); E(&c, NOP()); E(&c, 0x00000010u);    /* struct-returning: unimp 16 */
    E(&c, ALUI(0x38, O7, L0, 0)); E(&c, NOP());                     /* call %l0 */
    E(&c, ALUI(0x38, L1, L0, 4)); E(&c, NOP());                     /* jmpl %l0+4, %l1 */
    E(&c, SETHI(O1, f_const)); E(&c, ALUI(0x02, O1, O1, (int)(f_const & 0x3ff)));
    p = pc_of(&c);
    E(&c, B(1, 1, p, p + 16)); E(&c, SETHI(O2, f_delay));            /* be,a L ; sethi %hi(F),%o2 */
    E(&c, NOP()); E(&c, NOP());
    E(&c, ALUI(0x02, O2, O2, (int)(f_delay & 0x3ff)));              /* L: or %o2,%lo(F),%o2 */
    E(&c, RET()); E(&c, RESTORE());
    /* a PIC dense switch: cmp ; bgu ; sll ; call .+8 ; sethi ; or ; add ; ld ; jmp ; nop ; table ; cases */
    while (pc_of(&c) < f_switch) E(&c, NOP());
    E(&c, ALUI(0x14, G0, O0, 3));
    p = pc_of(&c);
    E(&c, B(12, 0, p, f_switch + 56 + 48));
    E(&c, ALUI(0x25, O0, O0, 2));
    uint32_t anchor = pc_of(&c);
    E(&c, CALL(anchor, anchor + 8)); E(&c, SETHI(G1, 0));
    E(&c, ALUI(0x02, G1, G1, 28));
    E(&c, ALU(0x00, O0, O0, G1));
    E(&c, MEM(0x00, O0, O7, O0));
    E(&c, ALU(0x38, 0, O7, O0)); E(&c, NOP());
    for (int k = 0; k < 4; k++) E(&c, f_switch + 56 + 12u * (uint32_t)k - anchor);
    for (int k = 0; k < 4; k++) { E(&c, ALUI(0x02, O0, G0, k)); E(&c, RETL()); E(&c, NOP()); }
    E(&c, RETL()); E(&c, NOP());
    /* a perfect-hash table: and ; ... ; call .+8 ; sethi ; or ; ld [slot+4] ; jmp ; (key, offset) slots */
    while (pc_of(&c) < f_hash) E(&c, NOP());
    E(&c, ALUI(0x01, O1, O0, 0x18));                                 /* and %o0,0x18: slots of 8 bytes, 4 of them */
    anchor = pc_of(&c);
    E(&c, CALL(anchor, anchor + 8)); E(&c, SETHI(G1, 0));
    E(&c, ALUI(0x02, G1, G1, 32));
    E(&c, ALU(0x00, O1, O1, G1));
    E(&c, ALU(0x00, O1, O1, O7));
    E(&c, MEMI(0x00, O2, O1, 4));
    E(&c, ALU(0x38, 0, O7, O2)); E(&c, NOP());
    for (int k = 0; k < 4; k++) { E(&c, 100u + (uint32_t)k); E(&c, f_hash + 72 + 8u * (uint32_t)k - anchor); }
    for (int k = 0; k < 4; k++) { E(&c, RETL()); E(&c, ALUI(0x02, O0, G0, k)); }
    /* a block table: sethi/or B ; and ; sll ; jmp B + idx */
    while (pc_of(&c) < f_block) E(&c, NOP());
    E(&c, SETHI(L1, blocks)); E(&c, ALUI(0x02, L1, L1, (int)(blocks & 0x3ff)));
    E(&c, ALUI(0x01, O2, O0, 3)); E(&c, ALUI(0x25, O2, O2, 4));
    E(&c, ALU(0x38, 0, L1, O2)); E(&c, NOP());
    /* a base-relative table: sethi/add T ; cmp ; bgu ; sll ; ld [rI + rB] ; jmp rO + rB */
    while (pc_of(&c) < f_reltab) E(&c, NOP());
    uint32_t rtab = 0x20010;
    E(&c, SETHI(L1, rtab)); E(&c, ALUI(0x00, L1, L1, (int)(rtab & 0x3ff)));
    E(&c, ALUI(0x14, G0, O0, 2));
    p = pc_of(&c);
    E(&c, B(12, 0, p, p + 20));
    E(&c, ALUI(0x25, O0, O0, 2));
    E(&c, MEM(0x00, O3, O0, L1));
    E(&c, ALU(0x38, 0, O3, L1)); E(&c, NOP());
    E(&c, RETL()); E(&c, NOP());
    /* branches: a loop, never and always annulled, delay slots with a trap, a CTI, an illegal
       instruction, a jmpl with a link register */
    while (pc_of(&c) < f_branch) E(&c, NOP());
    uint32_t loop = pc_of(&c);
    E(&c, ALUI(0x14, O0, O0, 1));
    p = pc_of(&c);
    E(&c, B(9, 0, p, loop)); E(&c, NOP());
    p = pc_of(&c);
    E(&c, B(0, 1, p, p + 64)); E(&c, NOP());                         /* bn,a */
    p = pc_of(&c);
    E(&c, B(8, 1, p, p + 12)); E(&c, NOP()); E(&c, NOP());           /* ba,a */
    p = pc_of(&c);
    E(&c, B(8, 0, p, p + 12)); E(&c, TA(8, G0, 3)); E(&c, NOP());    /* ba with ta 3 in the slot */
    p = pc_of(&c);
    E(&c, B(1, 0, p, p + 8)); E(&c, B(8, 0, p + 4, p + 16));         /* a dcti couple */
    E(&c, NOP()); E(&c, NOP());
    p = pc_of(&c);
    E(&c, B(1, 1, p, p + 12)); E(&c, ALU(0x29, 0, 0, 0));            /* an illegal instruction in a delay slot */
    E(&c, NOP());
    p = pc_of(&c);
    E(&c, B(3, 0, p, p + 12)); E(&c, 0x00000000u);                   /* unimp in a delay slot */
    E(&c, NOP());
    E(&c, ALUI(0x38, G2, O0, 8)); E(&c, NOP());                       /* jmpl %o0+8, %g2 */
    E(&c, NOP());
    E(&c, RETL()); E(&c, NOP());
    while (pc_of(&c) < blocks) E(&c, NOP());
    for (int k = 0; k < 4; k++) { E(&c, ALUI(0x02, O0, G0, k)); E(&c, RETL()); E(&c, NOP()); E(&c, NOP()); }
    while (pc_of(&c) < f_callee) E(&c, NOP());
    E(&c, RETL()); E(&c, ALUI(0x02, O0, G0, 1));
    while (pc_of(&c) < f_const) E(&c, 0);
    E(&c, RETL()); E(&c, ALUI(0x02, O0, G0, 2));
    while (pc_of(&c) < f_data) E(&c, 0);
    E(&c, RETL()); E(&c, ALUI(0x02, O0, G0, 3));
    while (pc_of(&c) < f_delay) E(&c, 0);
    E(&c, RETL()); E(&c, ALUI(0x02, O0, G0, 4));
    /* .data: a function pointer, a pointer into the middle of code, the relative table */
    int n = 0;
    data[n++] = f_data;
    data[n++] = f_callee + 4;
    data[n++] = 0x12345678u;
    data[n++] = 7;
    for (int k = 0; k < 3; k++) data[n++] = (blocks + 16u * (uint32_t)k) - rtab;
    *ndata = n;
    tsym s[] = {{"main", T0, 0x80, 2, 1}, {"f_switch", f_switch, 0x80, 2, 1}, {"f_hash", f_hash, 0x80, 2, 1},
                {"f_block", f_block, 0x40, 2, 1}, {"f_reltab", f_reltab, 0x40, 2, 1}, {"f_branch", f_branch, 0x100, 2, 1},
                {"blocks", blocks, 64, 0, 1}, {"callee", f_callee, 8, 2, 1},
                {"via_const", f_const, 8, 0, 1}, {"via_data", f_data, 8, 0, 1}, {"via_delay", f_delay, 8, 0, 1},
                {"weird\"name\\", f_delay, 8, 1, 1}, {"table_data", 0x20000, 16, 1, 2}};
    return mkelf(0, &c, data, n, s, 13, NULL, 0, NULL, 0, T0);
}

/* a relocatable: calls and branches through relocations, relocated sethi and simm13
   fields, data relocations pointing into the code */
static bytes case_module(uint32_t *data, int *ndata)
{
    code_t c = {.base = 0};
    E(&c, SAVE());
    E(&c, CALL(4, 4));                         /* call ext (R_SPARC_WDISP30, undefined) */
    E(&c, NOP());
    E(&c, CALL(12, 12));                       /* call local (WDISP30 to a section symbol) */
    E(&c, NOP());
    E(&c, SETHI(O0, 0));                       /* sethi %hi(table) (HI22) */
    E(&c, ALUI(0x02, O0, O0, 0));              /* or %o0,%lo(table) (LO10) */
    E(&c, MEMI(0x00, O1, O0, 0));              /* ld [%o0+%lo(x)] (LO10) */
    E(&c, MEMI(0x00, O2, G0, 0));              /* ld [%g0+%lo(x)] (13) */
    E(&c, ALUI(0x14, G0, O1, 0));
    E(&c, B(1, 0, 40, 40));                    /* be (WDISP22) */
    E(&c, NOP());
    E(&c, B(8, 1, 48, 48));                    /* ba,a (WDISP22) */
    E(&c, NOP());
    E(&c, RET());
    E(&c, RESTORE());
    uint32_t local = 4u * (uint32_t)c.n;
    E(&c, RETL());
    E(&c, NOP());
    int n = 0;
    data[n++] = 0; data[n++] = 0; data[n++] = 0;
    *ndata = n;
    tsym s[] = {{"modmain", 0, local, 2, 1}, {"local", local, 8, 2, 1}, {"ext", 0, 0, 0, 0}, {"table", 0, 12, 1, 2}};
    /* symbol indexes are 0-based over s[] (the writer adds the null symbol) */
    trel rt[] = {{4, 7, 2, 0}, {12, 7, 1, 0}, {20, 9, 3, 4}, {24, 12, 3, 4}, {28, 12, 3, 8}, {32, 11, 3, 0},
                 {40, 8, 1, 0}, {48, 8, 0, 8}};
    trel rd[] = {{0, 3, 0, 0}, {4, 3, 1, 0}, {8, 3, 2, 0}};
    return mkelf(1, &c, data, n, s, 4, rt, 8, rd, 3, 0);
}

/* an executable with the symbols the translator hooks and overrides */
static bytes case_hooks(void)
{
    code_t c = {.base = T0};
    uint32_t lm = 0x10100, rel = 0x10140, ldate = 0x10180;
    E(&c, SAVE());
    uint32_t p = pc_of(&c);
    E(&c, CALL(p, lm)); E(&c, NOP());
    p = pc_of(&c);
    E(&c, CALL(p, lm)); E(&c, NOP());
    E(&c, RET()); E(&c, RESTORE());
    uint32_t il = pc_of(&c);
    E(&c, SAVE());
    p = pc_of(&c);
    E(&c, CALL(p, rel)); E(&c, NOP());
    E(&c, RET()); E(&c, RESTORE());
    while (pc_of(&c) < lm) E(&c, NOP());
    E(&c, RETL()); E(&c, NOP());
    while (pc_of(&c) < rel) E(&c, NOP());
    E(&c, RETL()); E(&c, NOP());
    while (pc_of(&c) < ldate) E(&c, NOP());
    E(&c, RETL()); E(&c, NOP());
    /* the string l_date's override looks for, in .data */
    static uint32_t data[4];
    const unsigned char *str = (const unsigned char *)"%d-%[^-]-%d\0\0\0\0";
    for (int k = 0; k < 4; k++) data[k] = (uint32_t)str[4 * k] << 24 | (uint32_t)str[4 * k + 1] << 16 | (uint32_t)str[4 * k + 2] << 8 | str[4 * k + 3];
    tsym s[] = {{"do_checkout", T0, il - T0, 2, 1}, {"XR_IncrementalLoadELF", il, 24, 2, 1}, {"lm_checkout", lm, 8, 2, 1},
                {"XR_ILElfRelocate", rel, 8, 2, 1}, {"l_date", ldate, 8, 2, 1}, {"timeStamp", ldate, 8, 2, 1}};
    return mkelf(0, &c, data, 4, s, 6, NULL, 0, NULL, 0, T0);
}

/* ------------------------------------------------------------------ comparison */
static char *slurp(const char *p, size_t *n)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long l = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)l + 1);
    *n = fread(b, 1, (size_t)l, f);
    b[*n] = 0;
    fclose(f);
    return b;
}

static char TMP[256];

static void write_bytes(const char *p, bytes *b)
{
    FILE *f = fopen(p, "wb");
    fwrite(b->p, 1, b->n, f);
    fclose(f);
}

/* translate the image and compare every golden file of the case */
static void check_case(const char *name, bytes *img, int object)
{
    char elf[512], out[512], gold[512];
    snprintf(elf, sizeof elf, "%s/%s.elf", TMP, name);
    snprintf(out, sizeof out, "%s/%s.out", TMP, name);
    snprintf(gold, sizeof gold, "%s/%s", FIXTURES, name);
    write_bytes(elf, img);
    struct s2c_opts o = {0};
    o.object = object;
    o.max_per_file = 30;
    char err[512];
    int rc = sparc2c(elf, NULL, 0, out, &o, err, sizeof err);
    if (rc) HARNESS_FAIL("%s: %s", name, err);
    REQUIRE(rc == 0);
    /* the same files on both sides */
    const char *files[64];
    int nf = 0, nout = 0;
    DIR *d = opendir(gold);
    struct dirent *e;
    while (d && (e = readdir(d))) if (e->d_name[0] != '.' && nf < 63) files[nf++] = strdup(e->d_name);
    if (d) closedir(d);
    files[nf] = NULL;
    d = opendir(out);
    while (d && (e = readdir(d))) nout += e->d_name[0] != '.';
    if (d) closedir(d);
    CHECK_EQ(nout, nf);
    int compared = 0;
    for (int i = 0; files[i]; i++) {
        char g[600], p[600];
        snprintf(g, sizeof g, "%s/%s", gold, files[i]);
        snprintf(p, sizeof p, "%s/%s", out, files[i]);
        size_t gn, pn;
        char *gb = slurp(g, &gn), *pb = slurp(p, &pn);
        if (!gb && !pb) continue;
        if (!gb || !pb) { HARNESS_FAIL("%s/%s: only in %s", name, files[i], gb ? "the golden output" : "the translation"); free(gb); free(pb); continue; }
        if (!strcmp(files[i], "meta.json")) {
            /* the golden file names the image @ELF@ */
            char *at = strstr(pb, elf);
            if (at) { memmove(at + 5, at + strlen(elf), strlen(at + strlen(elf)) + 1); memcpy(at, "@ELF@", 5); pn = strlen(pb); }
        }
        compared++;
        if (gn != pn || memcmp(gb, pb, gn)) {
            size_t k = 0;
            while (k < gn && k < pn && gb[k] == pb[k]) k++;
            HARNESS_FAIL("%s/%s differs from the golden file at byte %zu", name, files[i], k);
        }
        free(gb); free(pb);
    }
    for (int i = 0; i < nf; i++) free((void *)files[i]);
    CHECK(compared >= 3);
}

static uint32_t datab[64];
static int ndatab;

TEST(alu) { bytes b = case_alu(); check_case("alu", &b, 0); free(b.p); }
TEST(mem) { bytes b = case_mem(); check_case("mem", &b, 0); free(b.p); }
TEST(fpu) { bytes b = case_fpu(); check_case("fpu", &b, 0); free(b.p); }
TEST(control) { bytes b = case_control(datab, &ndatab); check_case("control", &b, 0); free(b.p); }
TEST(module) { bytes b = case_module(datab, &ndatab); check_case("module", &b, 1); free(b.p); }
TEST(hooks) { bytes b = case_hooks(); check_case("hooks", &b, 0); free(b.p); }

static int run_bin(char *const argv[], const char *outfile)
{
    pid_t p = fork();
    if (p == 0) {
        FILE *f = fopen(outfile, "w");
        if (f) { dup2(fileno(f), 1); dup2(fileno(f), 2); }
        execv(argv[0], argv);
        _exit(127);
    }
    int st;
    waitpid(p, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* modules embedded in a container are found, their extent and cache key are right (the key
   rt_modules.c computes: FNV-1a 64 and the length) */
TEST(images_and_key)
{
    bytes m = case_module(datab, &ndatab);
    bytes f = {0};
    put(&f, "container header ", 17);
    put(&f, "\x7f" "ELF\x01\x02\x01 not an image", 21);
    size_t off = f.n;
    put(&f, m.p, m.n);
    put(&f, "trailer", 7);
    char path[512], out[512];
    snprintf(path, sizeof path, "%s/container", TMP);
    snprintf(out, sizeof out, "%s/images.out", TMP);
    write_bytes(path, &f);
    char *argv[] = {GVXTRANSLATE_BIN, "images", path, NULL};
    CHECK_EQ(run_bin(argv, out), 0);
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < m.n; i++) { h ^= m.p[i]; h *= 0x100000001b3ull; }
    char want[1024];
    snprintf(want, sizeof want, "%s\t%#zx\t%zu\t%016llx-%zx\n", path, off, m.n, (unsigned long long)h, m.n);
    size_t n;
    char *got = slurp(out, &n);
    CHECK_STREQ(got, want);
    free(got); free(f.p); free(m.p);
}

/* the binary's c command gives the library's output */
TEST(c_command)
{
    bytes b = case_mem();
    char elf[512], outd[512], log[512], g[600], p[600];
    snprintf(elf, sizeof elf, "%s/cmd.elf", TMP);
    snprintf(outd, sizeof outd, "%s/cmd.out", TMP);
    snprintf(log, sizeof log, "%s/cmd.log", TMP);
    write_bytes(elf, &b);
    char *argv[] = {GVXTRANSLATE_BIN, "c", "--max-per-file", "30", elf, outd, NULL};
    CHECK_EQ(run_bin(argv, log), 0);
    snprintf(g, sizeof g, "%s/mem/f0000.c", FIXTURES);
    snprintf(p, sizeof p, "%s/f0000.c", outd);
    size_t gn, pn;
    char *gb = slurp(g, &gn), *pb = slurp(p, &pn);
    CHECK(gb && pb && gn == pn && !memcmp(gb, pb, gn));
    free(gb); free(pb); free(b.p);
    char *bad[] = {GVXTRANSLATE_BIN, "c", log, outd, NULL};       /* not an ELF file */
    CHECK(run_bin(bad, log) != 0);
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "--write")) {
        /* the images, for making golden files */
        mkdir(argv[2], 0755);
        struct { const char *n; bytes b; } c[] = {{"alu", case_alu()}, {"mem", case_mem()}, {"fpu", case_fpu()},
                                                 {"control", case_control(datab, &ndatab)}, {"module", case_module(datab, &ndatab)},
                                                 {"hooks", case_hooks()}};
        for (unsigned i = 0; i < sizeof c / sizeof *c; i++) {
            char p[512];
            snprintf(p, sizeof p, "%s/%s.elf", argv[2], c[i].n);
            write_bytes(p, &c[i].b);
        }
        return 0;
    }
    snprintf(TMP, sizeof TMP, "/tmp/gvxt-test-XXXXXX");
    const char *td = getenv("TMPDIR");
    if (td && *td) snprintf(TMP, sizeof TMP, "%s/gvxt-test-XXXXXX", td);
    if (!mkdtemp(TMP)) { perror("mkdtemp"); return 2; }
    RUN(alu);
    RUN(mem);
    RUN(fpu);
    RUN(control);
    RUN(module);
    RUN(hooks);
    RUN(images_and_key);
    RUN(c_command);
    char cmd[300];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", TMP);
    if (system(cmd)) {}
    return harness_done();
}
