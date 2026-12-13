// tests/cpu_diff.cpp: the two 6502 cores in lockstep (tests/cpu_diff.sh builds and runs it under qemu-arm).
//
// K6502_Step() of src/K6502_arm.S and the C++ one of src/K6502.cpp (compiled apart, every symbol of its
// object renamed ref_...) each run on a machine of their own: registers, RAM, cartridge RAM, bank pointers,
// and behind them tests/cpu_diff_rw.h's fake registers and mapper. Both machines start the same and get
// the same K6502_Step() calls: 1 to 200 clocks mostly (also 0, one instruction at a time, thousands), NMI
// and IRQ asked for at random. After every call everything must be the same in both: registers, flags,
// clocks, interrupt pins, RAM, the bank pointers, and the list of far reads and writes (address, data, the
// clock in g_wPassedClocks at the call). The cartridge RAM is compared every few calls.
//
// The programs are random: a pool of ROM banks, some of plain random bytes (all 256 opcodes, jumps all
// over), some written as instructions (long runs through the banks' ends, operands in RAM, its mirrors,
// the registers, the cartridge RAM, ROM, indexed over $FFFF, branches over pages, jumps to themselves and
// to the last bytes of a bank), and the same in RAM and the cartridge RAM. Every so often the registers
// and the program counter are set anew: into ROM, RAM, a mirror, the registers, around a bank's end.
// The fake mapper switches ROM banks and the cartridge RAM bank on writes and on reads, asks for interrupts,
// and now and then flips SRAM_PLAIN.
//
//   cpu-diff [-n steps] [-s seed] [-v]        prints one line; exit status 1 on a difference
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char BYTE;
typedef unsigned short WORD;

// The machine of the assembler core ...
BYTE RAM[0x800];
BYTE SRAM[0x2000];
BYTE *SRAMBANK;
extern BYTE *ROMBANK[4];        // in K6502_arm.S, next to the registers
BYTE SRAM_PLAIN;
extern WORD PC;
extern BYTE SP, F, A, X, Y;
extern BYTE IRQ_State, IRQ_Wiring, NMI_State, NMI_Wiring;
extern WORD g_wPassedClocks;
void K6502_Step(WORD wClocks);

// ... and of the C++ core
BYTE ref_RAM[0x800];
BYTE ref_SRAM[0x2000];
BYTE *ref_SRAMBANK;
BYTE *ref_ROMBANK[4];
BYTE ref_SRAM_PLAIN;
extern WORD ref_PC;
extern BYTE ref_SP, ref_F, ref_A, ref_X, ref_Y;
extern BYTE ref_IRQ_State, ref_IRQ_Wiring, ref_NMI_State, ref_NMI_Wiring;
extern WORD ref_g_wPassedClocks;
void ref_K6502_Step(WORD wClocks) __asm__("ref__Z10K6502_Stept");

#define NBANKS 12
static BYTE pool[NBANKS * 0x2000];
#define LOGMAX 400000

struct Machine {
  const char *name;
  BYTE *ram, *sram, **srambank, **rombank, *sram_plain;
  WORD *pc, *clocks;
  BYTE *sp, *f, *a, *x, *y, *irq_state, *irq_wiring, *nmi_state, *nmi_wiring;
  void (*step)(WORD);
  BYTE alt[0x2000];       // a second bank of cartridge RAM
  int bank[4];            // which bank of the pool each ROMBANK is
  int sbank;              // SRAMBANK: 0 SRAM, 1 alt, 2.. a ROM bank
  uint32_t rng;           // the fake registers' numbers
  unsigned nlog;
  uint32_t log[LOGMAX][2];
};
static Machine asm_m = { "asm", RAM, SRAM, &SRAMBANK, ROMBANK, &SRAM_PLAIN, &PC, &g_wPassedClocks,
                         &SP, &F, &A, &X, &Y, &IRQ_State, &IRQ_Wiring, &NMI_State, &NMI_Wiring, K6502_Step };
static Machine ref_m = { "c++", ref_RAM, ref_SRAM, &ref_SRAMBANK, ref_ROMBANK, &ref_SRAM_PLAIN, &ref_PC, &ref_g_wPassedClocks,
                         &ref_SP, &ref_F, &ref_A, &ref_X, &ref_Y, &ref_IRQ_State, &ref_IRQ_Wiring, &ref_NMI_State,
                         &ref_NMI_Wiring, ref_K6502_Step };

static void set_bank(Machine *m, int slot, int bank) { m->bank[slot] = bank; m->rombank[slot] = pool + bank * 0x2000; }
static void set_sbank(Machine *m, int which) {
  m->sbank = which;
  *m->srambank = which == 0 ? m->sram : which == 1 ? m->alt : pool + (which - 2) * 0x2000;
}
static uint32_t next(uint32_t *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s; }

// The registers and the mapper: every call written down, with the clock it came at
static void note(Machine *m, unsigned kind, unsigned addr, unsigned data) {
  if (m->nlog < LOGMAX) { m->log[m->nlog][0] = kind << 24 | data << 16 | addr; m->log[m->nlog][1] = *m->clocks; }
  ++m->nlog;
}
static void mapper(Machine *m, uint32_t r) {
  if ((r & 3) == 0) set_bank(m, (r >> 2) & 3, (r >> 4) % NBANKS);
  if ((r & 0x3000) == 0) set_sbank(m, (r >> 14) % 5);                   // SRAM, alt, or one of three ROM banks
  if ((r & 0xff0000) == 0) *m->sram_plain ^= 2;
}
static unsigned io_read(Machine *m, unsigned addr) {
  uint32_t r = next(&m->rng);
  note(m, 1, addr, 0);
  if ((r & 0x700) == 0x100) *m->irq_state = *m->irq_wiring;             // as a read of $4015 takes an IRQ back
  if ((r & 0x700) == 0x200) *m->irq_state = 0;
  // A read may switch banks too. Only after one at $4000-$5FFF does K6502_Step() look its instructions up
  // again; after one below it goes on where it was, and so must the other core.
  if (addr >= 0x4000 ? (r & 0x800) : (r & 0x7800) == 0) mapper(m, next(&m->rng));
  return r & 0xff;
}
static void io_write(Machine *m, unsigned addr, unsigned data) {
  uint32_t r = next(&m->rng) ^ (addr * 2654435761u) ^ (data << 7);
  note(m, 2, addr, data);
  if ((r & 0x1f00) == 0x100) *m->nmi_state = 0;                         // as a write to $2000 may
  if ((r & 0x0f00) == 0x200) *m->irq_state = 0;
  if ((r & 0x0f00) == 0x300) *m->irq_state = *m->irq_wiring;
  if (addr >= 0x4018 && (r & 0x10000)) mapper(m, next(&m->rng));
}
extern "C" unsigned cpudiff_io_read(unsigned addr) { return io_read(&asm_m, addr); }
extern "C" void cpudiff_io_write(unsigned addr, unsigned data) { io_write(&asm_m, addr, data); }
extern "C" unsigned ref_cpudiff_io_read(unsigned addr) { return io_read(&ref_m, addr); }
extern "C" void ref_cpudiff_io_write(unsigned addr, unsigned data) { io_write(&ref_m, addr, data); }

// ---- random programs ----
static uint32_t gen = 1;
static unsigned rnd(void) { return next(&gen); }
static unsigned rnd_n(unsigned n) { return (rnd() >> 8) % n; }

static const BYTE op_len[256] = {       // operand bytes
  0,1,0,0,1,1,1,0,0,1,0,0,2,2,2,0, 1,1,0,0,1,1,1,0,0,2,0,0,2,2,2,0, 2,1,0,0,1,1,1,0,0,1,0,0,2,2,2,0, 1,1,0,0,1,1,1,0,0,2,0,0,2,2,2,0,
  0,1,0,0,1,1,1,0,0,1,0,0,2,2,2,0, 1,1,0,0,1,1,1,0,0,2,0,0,2,2,2,0, 0,1,0,0,1,1,1,0,0,1,0,0,2,2,2,0, 1,1,0,0,1,1,1,0,0,2,0,0,2,2,2,0,
  1,1,1,0,1,1,1,0,0,1,0,0,2,2,2,0, 1,1,0,0,1,1,1,0,0,2,0,0,0,2,0,0, 1,1,1,0,1,1,1,0,0,1,0,0,2,2,2,0, 1,1,0,0,1,1,1,0,0,2,0,0,2,2,2,0,
  1,1,1,0,1,1,1,0,0,1,0,0,2,2,2,0, 1,1,0,0,1,1,1,0,0,2,0,0,2,2,2,0, 1,1,1,0,1,1,1,0,0,1,0,0,2,2,2,0, 1,1,0,0,1,1,1,0,0,2,0,0,2,2,2,0,
};
static int is_flow(unsigned op) {
  return op == 0x00 || op == 0x20 || op == 0x40 || op == 0x4c || op == 0x60 || op == 0x6c || (op & 0x1f) == 0x10;
}
// An address for an operand: mostly RAM, but every kind of memory, and the edges
static unsigned data_addr(void) {
  switch (rnd_n(32)) {
    case 0: case 1: return 0x0800 + rnd_n(0x1800);                      // the RAM's mirrors
    case 2: case 3: case 4: return 0x2000 + rnd_n(0x2000);              // PPU registers
    case 5: case 6: return 0x4000 + rnd_n(0x2000);                      // APU, mapper
    case 7: case 8: case 9: return 0x6000 + rnd_n(0x2000);              // cartridge RAM
    case 10: case 11: case 12: case 13: case 14: case 15: return 0x8000 + rnd_n(0x8000);
    case 16: return 0xff00 + rnd_n(0x100);                              // an index goes over the top
    case 17: return (rnd_n(8) << 13) - 4 + rnd_n(8) & 0xffff;           // around where the kind of memory changes
    case 18: return 0x7f8 + rnd_n(16);
    default: return rnd_n(0x800);
  }
}
// A place to jump to from an instruction at offset off of a bank: near, the ends of banks, RAM, anywhere
static unsigned code_addr(unsigned off) {
  unsigned slot = 0x8000 + (rnd_n(4) << 13);
  switch (rnd_n(16)) {
    case 0: return slot + 0x1ff0 + rnd_n(0x20) & 0xffff;                // a bank's end (and the next one's start)
    case 1: return rnd_n(0x800);
    case 2: return rnd_n(0x10000);
    case 3: return 0x6000 + rnd_n(0x2000);
    default: return slot + ((off + rnd_n(0x200) - 0x100) & 0x1fff);
  }
}
// Instructions from p[at] up to p[end], as if the code sat at an address ending in the same 13 bits
static void write_code(BYTE *p, unsigned at, unsigned end) {
  while (at < end) {
    unsigned op, r = rnd_n(256), a;
    if (r < 200) { do op = rnd_n(256); while (is_flow(op) || (op & 3) == 3 || (op & 0xf) == 2 && op != 0xa2); }   // an instruction that goes on
    else if (r < 222) op = 0x10 + (rnd_n(8) << 5);                      // a branch
    else if (r < 232) op = 0x20;
    else if (r < 238) op = 0x60;
    else if (r < 244) op = 0x4c;
    else if (r < 247) op = 0x6c;
    else if (r < 249) op = 0x40;
    else if (r < 250) op = 0x00;
    else if (r < 253 && at + 4 <= end) {                                // a program waiting: LDA Zpg and a branch back to it, or nearly that
      unsigned v = rnd_n(12);
      p[at++] = v == 0 ? 0xa6 : v == 1 ? 0xa4 : 0xa5;
      p[at++] = rnd_n(4) ? rnd_n(8) : rnd_n(256);
      p[at++] = 0x10 + (rnd_n(8) << 5);
      p[at++] = v == 2 ? 0xfb : v == 3 ? 0xfd : 0xfc;
      continue;
    }
    else op = rnd_n(256);
    p[at++] = op;
    if (op == 0x4c && rnd_n(4) == 0) a = 0x8000 + (rnd_n(4) << 13) + at - 1;    // to itself, if the bank is there
    else if (op == 0x4c || op == 0x20) a = code_addr(at);
    else if (op == 0x6c && rnd_n(2)) a = rnd_n(0x800) | (rnd_n(4) ? 0 : 0xff);  // the pointer at a page's end too
    else a = data_addr();
    if ((op & 0x1f) == 0x10) a = rnd_n(4) ? rnd_n(64) - 32 : rnd_n(256);        // mostly short branches
    if (op_len[op] >= 1 && at < end) p[at++] = a & 0xff;
    if (op_len[op] >= 2 && at < end) p[at++] = a >> 8;
  }
}
static void fill_random(BYTE *p, unsigned n) { for (unsigned i = 0; i < n; ++i) p[i] = rnd() >> 11; }

static int verbose;
static unsigned long long steps_run, clocks_run, far_calls, single[256];

static unsigned peek(Machine *m, unsigned addr) {       // for the statistics only
  if (addr < 0x2000) return m->ram[addr & 0x7ff];
  if (addr >= 0x8000) return m->rombank[(addr >> 13) & 3][addr & 0x1fff];
  if (addr >= 0x6000) return (*m->srambank)[addr & 0x1fff];
  return 0x100;
}

// The same change to both machines
#define BOTH(expr) do { Machine *m = &asm_m; expr; m = &ref_m; expr; } while (0)

static void new_scene(void) {
  unsigned pc, r = rnd_n(64);
  if (r < 30) pc = 0x8000 + rnd_n(0x8000);
  else if (r < 40) pc = 0x8000 + (rnd_n(4) << 13) + 0x1ff0 + rnd_n(0x18);       // to a bank's end
  else if (r < 48) pc = rnd_n(0x800);
  else if (r < 51) pc = 0x7f0 + rnd_n(0x20);                                     // to the RAM's end
  else if (r < 53) pc = 0x800 + rnd_n(0x1800);
  else if (r < 57) pc = 0x6000 + rnd_n(0x2000);
  else if (r < 59) pc = 0x7ff0 + rnd_n(0x20);
  else if (r < 61) pc = 0x2000 + rnd_n(0x4000);                                  // in the registers
  else if (r < 63) pc = 0xfff0 + rnd_n(0x20) & 0xffff;                           // over the top
  else pc = 0x1ff0 + rnd_n(0x20);
  unsigned a = rnd(), b = rnd(), c = rnd();
  BOTH(*m->pc = pc; *m->a = a; *m->x = a >> 8; *m->y = a >> 16; *m->sp = a >> 24; *m->f = (b & 0x300) ? b | 0x20 : b);
  if ((b & 0xc00) == 0) BOTH(*m->f = b);                                         // any byte, bit 5 clear too
  if (rnd_n(4) == 0) BOTH(set_bank(m, c & 3, (c >> 2) % NBANKS));
  if (rnd_n(8) == 0) {                                                           // banks in a row, as most games have them
    unsigned first = rnd_n(NBANKS - 3);
    BOTH(for (int i = 0; i < 4; ++i) set_bank(m, i, first + i));
  }
  if (rnd_n(16) == 0) BOTH(set_sbank(m, (c >> 8) % 5));
  if (rnd_n(64) == 0) BOTH(*m->sram_plain ^= 2);
  if (rnd_n(8) == 0) {                                                           // new RAM: bytes or instructions
    static BYTE fresh[0x800];
    unsigned at = rnd_n(0x700), n = 1 + rnd_n(0x100);
    if (rnd_n(2)) fill_random(fresh, n); else write_code(fresh, 0, n);
    BOTH(memcpy(m->ram + at, fresh, n));
  }
  if (rnd_n(32) == 0) {                                                          // and in the cartridge RAM
    static BYTE fresh[0x800];
    unsigned at = rnd_n(0x1800), n = 1 + rnd_n(0x800);
    if (rnd_n(2)) fill_random(fresh, n); else write_code(fresh, 0, n);
    int second = rnd_n(2);
    BOTH(memcpy((second ? m->alt : m->sram) + at, fresh, n));
  }
  unsigned w = rnd_n(64) ? 0x0101 : rnd();                                       // the pins' wiring: 1 as K6502_Init() sets it
  BOTH(*m->nmi_wiring = w & 3; *m->irq_wiring = (w >> 8) & 3; *m->nmi_state = *m->nmi_wiring; *m->irq_state = *m->irq_wiring);
}

struct Regs { unsigned pc, sp, f, a, x, y, clocks, nmi, irq; };
static Regs regs_of(Machine *m) { Regs r = { *m->pc, *m->sp, *m->f, *m->a, *m->x, *m->y, *m->clocks, *m->nmi_state, *m->irq_state }; return r; }
static void print_regs(const char *what, const Regs &r) {
  printf("  %-6s PC %04x A %02x X %02x Y %02x S %02x F %02x clocks %5u NMI_State %u IRQ_State %u\n",
         what, r.pc, r.a, r.x, r.y, r.sp, r.f, r.clocks, r.nmi, r.irq);
}

static int same(int with_sram) {
  Machine *p = &asm_m, *q = &ref_m;
  if (*p->pc != *q->pc || *p->sp != *q->sp || *p->f != *q->f || *p->a != *q->a || *p->x != *q->x || *p->y != *q->y) return 0;
  if (*p->clocks != *q->clocks || *p->nmi_state != *q->nmi_state || *p->irq_state != *q->irq_state) return 0;
  if (*p->nmi_wiring != *q->nmi_wiring || *p->irq_wiring != *q->irq_wiring || *p->sram_plain != *q->sram_plain) return 0;
  if (p->rng != q->rng || p->sbank != q->sbank || memcmp(p->bank, q->bank, sizeof p->bank)) return 0;
  if (p->nlog != q->nlog || memcmp(p->log, q->log, (p->nlog < LOGMAX ? p->nlog : LOGMAX) * sizeof p->log[0])) return 0;
  if (memcmp(p->ram, q->ram, 0x800)) return 0;
  if (with_sram && (memcmp(p->sram, q->sram, 0x2000) || memcmp(p->alt, q->alt, 0x2000))) return 0;
  return 1;
}

static void report(const Regs &before, unsigned clocks, const int *bank_before) {
  Machine *p = &asm_m, *q = &ref_m;
  printf("cpu_diff: DIFFERENT at step %llu: K6502_Step( %u )\n", steps_run, clocks);
  print_regs("before", before);
  printf("  banks before %d %d %d %d, at PC:", bank_before[0], bank_before[1], bank_before[2], bank_before[3]);
  for (int i = 0; i < 8; ++i) printf(" %02x", peek(q, (before.pc + i) & 0xffff));
  printf("\n");
  print_regs("c++", regs_of(q));
  print_regs("asm", regs_of(p));
  printf("  banks c++ %d %d %d %d s %d SRAM_PLAIN %d, asm %d %d %d %d s %d SRAM_PLAIN %d\n", q->bank[0], q->bank[1], q->bank[2], q->bank[3],
         q->sbank, *q->sram_plain, p->bank[0], p->bank[1], p->bank[2], p->bank[3], p->sbank, *p->sram_plain);
  for (unsigned i = 0; i < 0x800; ++i)
    if (p->ram[i] != q->ram[i]) { printf("  RAM[%03x] c++ %02x asm %02x\n", i, q->ram[i], p->ram[i]); break; }
  for (unsigned i = 0; i < 0x2000; ++i)
    if (p->sram[i] != q->sram[i] || p->alt[i] != q->alt[i]) {
      printf("  cartridge RAM at %04x: SRAM c++ %02x asm %02x, second bank c++ %02x asm %02x\n", i, q->sram[i], p->sram[i], q->alt[i], p->alt[i]);
      break;
    }
  printf("  far calls: c++ %u, asm %u\n", q->nlog, p->nlog);
  for (unsigned i = 0; i < p->nlog || i < q->nlog; ++i) {
    int differ = i >= p->nlog || i >= q->nlog || memcmp(p->log[i], q->log[i], sizeof p->log[i]);
    if (i < 12 || differ) {
      for (Machine *m = q; m; m = m == q ? p : NULL)
        if (i < m->nlog) printf("  %s call %u: %s %04x data %02x at clock %u\n", m->name, i, (m->log[i][0] >> 24) == 1 ? "read " : "write",
                                m->log[i][0] & 0xffff, (m->log[i][0] >> 16) & 0xff, m->log[i][1]);
      if (differ) break;
    }
  }
}

int main(int argc, char **argv) {
  unsigned long long steps = 1000000;
  unsigned seed = 1;
  for (int i = 1; i < argc; ++i) {
    if (!strcmp(argv[i], "-n") && i + 1 < argc) steps = strtoull(argv[++i], NULL, 0);
    else if (!strcmp(argv[i], "-s") && i + 1 < argc) seed = strtoul(argv[++i], NULL, 0);
    else if (!strcmp(argv[i], "-v")) verbose = 1;
  }
  gen = seed * 2654435761u + 12345;
  if (!gen) gen = 1;

  // The ROM: a third of the banks random bytes, the others instructions; an interrupt's vectors in each
  for (int b = 0; b < NBANKS; ++b) {
    BYTE *p = pool + b * 0x2000;
    if (b % 3 == 0) fill_random(p, 0x2000); else write_code(p, 0, 0x2000);
    for (int v = 0x1ffa; v < 0x2000; v += 2) {
      unsigned a = rnd_n(8) ? code_addr(rnd_n(0x2000)) : rnd_n(0x10000);
      if (rnd_n(4)) { p[v] = a; p[v + 1] = a >> 8; }
    }
  }
  fill_random(asm_m.ram, 0x800);
  write_code(asm_m.ram, 0x200, 0x600);
  fill_random(asm_m.sram, 0x2000);
  write_code(asm_m.sram, 0x800, 0x1c00);
  fill_random(asm_m.alt, 0x2000);
  write_code(asm_m.alt, 0x1000, 0x2000);
  memcpy(ref_m.ram, asm_m.ram, 0x800);
  memcpy(ref_m.sram, asm_m.sram, 0x2000);
  memcpy(ref_m.alt, asm_m.alt, 0x2000);
  unsigned b0 = rnd();
  BOTH(for (int i = 0; i < 4; ++i) set_bank(m, i, (b0 >> (i * 4)) % NBANKS); set_sbank(m, 0); *m->sram_plain = b0 >> 30 & 2;
       m->rng = seed + 77; *m->clocks = 0);
  new_scene();

  unsigned scene_left = 0;
  for (steps_run = 0; steps_run < steps; ++steps_run) {
    if (scene_left == 0) { new_scene(); scene_left = 1 + rnd_n(rnd_n(4) ? 40 : 400); }
    --scene_left;

    unsigned r = rnd(), clocks;
    switch (r & 15) {
      case 0: case 1: case 2: clocks = 1; break;                        // an instruction at a time
      case 3: clocks = (r >> 4) & 7; break;
      case 4: clocks = 113; break;
      case 5: clocks = ((r >> 4) & 0xff) ? 200 + ((r >> 12) % 3000) : (r >> 12) & 0xffff;
              break;
      default: clocks = 1 + ((r >> 4) % 200); break;
    }
    r = rnd();
    if ((r & 3) == 0) BOTH(*m->clocks = 0);                              // else what the last call ran too many
    else if ((r & 0xfc) == 0) BOTH(*m->clocks = (r >> 8) & 31);
    else if ((r & 0xfffc) == 0x100) BOTH(*m->clocks = r >> 16);
    if ((r & 0xf0000) == 0) BOTH(*m->nmi_state = 0);
    if ((r & 0x700000) == 0) BOTH(*m->irq_state = 0);
    if ((r & 0x3f000000) == 0) BOTH(*m->irq_state = *m->irq_wiring);

    Regs before = regs_of(&ref_m);
    int bank_before[4];
    memcpy(bank_before, ref_m.bank, sizeof bank_before);
    if ((int)clocks - (int)before.clocks == 1 && before.nmi == *ref_m.nmi_wiring && before.irq == *ref_m.irq_wiring) {
      unsigned op = peek(&ref_m, before.pc);
      if (op < 256) ++single[op];
    }
    if (verbose) { printf("step %llu: K6502_Step( %u )\n", steps_run, clocks); print_regs("before", before); }

    BOTH(m->nlog = 0; m->step(clocks));

    clocks_run += clocks;
    far_calls += ref_m.nlog;
    if (!same(scene_left == 0 || (steps_run & 15) == 0)) { report(before, clocks, bank_before); return 1; }
    if (ref_m.nlog > LOGMAX) { printf("cpu_diff: the list of far calls is too short for step %llu\n", steps_run); return 1; }
  }
  if (!same(1)) { printf("cpu_diff: DIFFERENT cartridge RAM at the end\n"); return 1; }
  int ops = 0;
  for (int i = 0; i < 256; ++i) ops += single[i] != 0;
  printf("cpu_diff: seed %u: %llu steps, %llu clocks, %llu far reads and writes, %d of 256 opcodes also run alone: no difference\n",
         seed, steps_run, clocks_run, far_calls, ops);
  return 0;
}
