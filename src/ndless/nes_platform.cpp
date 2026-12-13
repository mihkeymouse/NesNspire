/* The calculator under NesNspire (nes_platform.h).
 *
 * The screen. lcd_init(SCR_320x240_565) leaves the LCD controller (a PL111 at 0xC0000000) reading 16-bit pixels.
 * A CX before hardware revision W reads 240 lines of 320: the layout a game draws. The CX II and the hardware W
 * CX read 320 lines of 240, landscape pixel (x, y) at pixel 239 - y of line x. Either way a frame is written
 * into the next of three buffers of the program's own and the LCD is pointed at it (LCD_BASE), which it takes up
 * at its next refresh: nothing is copied and nothing tears. Any other screen gets Ndless's lcd_blit.
 * (PocketSNES frontend/platform_nspire.cpp: "flip"; ndspire src/app/platform_nspire.c.)
 *
 * The fast screen. On a CX before hardware W a game's frames can be 8-bit pixels instead: the PL111 looks each
 * up in its palette (256 entries at 0xC0000200, two to a word, each 5 bits of red, green and blue and green's
 * sixth in bit 15, the order of a 5:6:5 pixel's) when its control register's pixel size is 3 rather than 6: what
 * Ndless's lcd_init(SCR_320x240_8) sets. The same three buffers are used (their first halves) and flipped the
 * same way. The control register takes effect at once, in the middle of a refresh, so the LCD is first given a
 * buffer of zeros, which is black read either way, and the size is changed while it shows that (lcd_set_depth):
 * going from the menu to the game and back costs a black refresh, and never shows a picture read the wrong way.
 * The menu, the list and everything of the OS stay 16-bit.
 *
 * The timer. The first SP804 at 0x900C0000. On the CX II its clock select (0x900C0080) is shared with the OS's
 * USB timer and is never written: the timer is taken only if the OS does not run it, else its count is followed,
 * and its speed is timed against the CPU clock read from the clock register (ndspire's "own" and "borrowed").
 * On an older CX it is set to the 32768 Hz crystal and checked against the real-time clock while the program runs
 * (PocketSNES tickrate.h): only the timer's own two bits of the select are written (gpSP's R11t: the word's other
 * half is the block's second timer's, which the OS's USB code times its waits by; the device layer lets that code
 * run), the whole word 0xA as nSDL does only if the timer does not count that way. Everything is put back at
 * exit: by the device layer's hand-back, the last thing the program does (plat_timer_hand_back), since its USB
 * shutdowns are timed by this clock.
 *
 * The wait. While a USB device wants the OS (dev/nspire_os.h nspire_os_wanted: a sound adapter's queue, a
 * controller's reports), the frame's spare time is slept in the OS a tick at a time; with nothing wanting it the
 * wait is the spin it always was. */
#include <os.h>
#include <libndls.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "nes_platform.h"
#include "tickrate.h"
extern "C" {
#include "ptimer.h"
#include "dev/nspire_os.h"
}

#define REG(a) (*(volatile uint32_t *) (a))

/* ---------------------------------------------------------------- the timer ---- */

#define T(off)      REG(0x900C0000 + (off))
#define RTC_SECONDS REG(0x90090000)
#define TICK_HZ     32768u

enum { TIMER_NONE, TIMER_OWN, TIMER_BORROWED, TIMER_CRYSTAL };
static int timer_mode;
static uint32_t saved_load, saved_control, saved_clock, raw_last, timer_rate;
static int clock_whole, saved_raised;   /* an older CX: the whole select was written; the OS had the interrupt raised */
static uint64_t scale32;        /* 32.32: ticks a count (ptimer.h) */
static uint32_t ticks_acc, frac_acc, fallback_ticks;
static uint32_t cpu_mhz;

static uint32_t read_cpu_mhz(void)
{
    /* the CX II: 12 MHz x bits 24-29 of 0x90140030 (x33 = 396; x24 = 288 on USB power). Read only. */
    if (is_cx2) return ((REG(0x90140030) >> 24) & 0x3F) * 12;
    return 0;
}

static void timer_init(void)
{
    saved_load = T(0x00);
    saved_control = T(0x08);
    timer_mode = TIMER_NONE;
    if (is_cx2) {
        int os_runs = (saved_control & SP804_ENABLE) != 0;
        if (os_runs && (!(saved_control & SP804_32BIT) || (saved_control & SP804_ONESHOT)))
            return;   /* one-shot or 16-bit: the OS's; not followed, not taken */
        if (os_runs) timer_mode = TIMER_BORROWED;
        else {
            T(0x08) = 0;
            T(0x00) = 0xFFFFFFFFu;
            T(0x08) = 0x82;   /* enabled, free running, 32-bit, no interrupt */
            timer_mode = TIMER_OWN;
        }
        /* time it: 4,000,000 turns of SUBS + taken branch = 16M CPU cycles */
        uint32_t mhz = cpu_mhz ? cpu_mhz : 396, loops = 4000000;
        uint32_t a = T(0x04);
        __asm__ volatile ("1: subs %0, %0, #1\n\tbne 1b" : "+r" (loops) : : "cc");
        uint32_t b = T(0x04);
        uint32_t moved = a - b;   /* counts down */
        if (timer_mode == TIMER_BORROWED && (saved_control & SP804_PERIODIC) && b > a) moved = a + (saved_load - b) + 1;
        scale32 = ptimer_scale(moved, mhz, &timer_rate);
        if (!scale32 || (timer_mode == TIMER_BORROWED && !ptimer_borrowable(saved_control, saved_load, timer_rate))) {
            if (timer_mode == TIMER_OWN) { T(0x08) = 0; T(0x0C) = 1; T(0x00) = saved_load; T(0x08) = saved_control; }
            timer_mode = TIMER_NONE;
            return;
        }
        raw_last = T(0x04);
        return;
    }
    /* an older CX: free running from the 32768 Hz crystal */
    saved_clock = T(0x80);
    saved_raised = (T(0x10) & 1) != 0;
    int moves = 0;
    for (int whole = 0; whole < 2 && !moves; whole++) {
        uint32_t select = whole ? 0xAu : (saved_clock & ~3u) | 2u;   /* this timer's field: bits 1:0 */
        T(0x08) = 0;
        if (T(0x80) != select) T(0x80) = select;
        clock_whole = whole;
        T(0x00) = 0xFFFFFFFFu;
        T(0x08) = 0x82;
        /* at 32 kHz it moves dozens of times during this loop */
        uint32_t first = T(0x04);
        for (int i = 0; i < 400000 && !moves; i++) moves = T(0x04) != first;
    }
    if (!moves) {
        T(0x08) = 0;
        T(0x80) = saved_clock;
        if (!saved_raised) T(0x0C) = 1;
        T(0x00) = saved_load;
        T(0x08) = saved_control;
        return;
    }
    tick_rate_start(TICK_HZ);
    timer_mode = TIMER_CRYSTAL;
}

uint32_t plat_ticks(void)
{
    switch (timer_mode) {
    case TIMER_OWN:
    case TIMER_BORROWED:
        return ptimer_follow(T(0x04), &raw_last, timer_mode == TIMER_BORROWED && (saved_control & SP804_PERIODIC),
                             saved_load, scale32, &frac_acc, &ticks_acc);
    case TIMER_CRYSTAL:
        return tick_rate_ticks(~T(0x04), tick_rate_checked() ? 0 : RTC_SECONDS);
    }
    return fallback_ticks;
}

static void timer_restore(void)
{
    if (timer_mode) fallback_ticks = plat_ticks();   /* the ticks go on from where they were, by waiting only */
    if (timer_mode == TIMER_OWN) {
        T(0x08) = 0;
        T(0x0C) = 1;   /* clear its raw interrupt */
        T(0x00) = saved_load;
        T(0x08) = saved_control;
    } else if (timer_mode == TIMER_CRYSTAL) {
        T(0x08) = 0;
        /* the select: this timer's field as the OS had it, the rest as it is now (the whole word after 0xA) */
        uint32_t now = T(0x80), back = clock_whole ? saved_clock : (now & ~3u) | (saved_clock & 3u);
        if (back != now) T(0x80) = back;
        if (!saved_raised) T(0x0C) = 1;   /* its raw interrupt, unless the OS had it raised (gpSP QUIT6) */
        T(0x00) = saved_load;
        T(0x08) = saved_control;
    }
    timer_mode = TIMER_NONE;
}

int plat_timer_runs(void) { return timer_mode != TIMER_NONE; }
void plat_timer_hand_back(void) { timer_restore(); }
uint32_t plat_rtc_seconds(void) { return RTC_SECONDS; }

void plat_timer_text(char *text, unsigned size)
{
    static const char *const kind[] = { "none (the ticks move by waiting)", "own (the OS did not run it)",
                                        "borrowed (the OS's count followed, nothing written)",
                                        "the 32768 Hz crystal" };
    snprintf(text, size, "timer 900C0000: %s; at start load %08lx control %08lx select %08lx%s; CPU %lu MHz",
             kind[timer_mode], (unsigned long) saved_load, (unsigned long) saved_control, (unsigned long) saved_clock,
             timer_mode == TIMER_CRYSTAL ? (clock_whole ? ", select written whole (0xA)" : ", select: own field only")
                                         : ", select never written", (unsigned long) cpu_mhz);
}

void plat_timer_words(uint32_t w[6])
{
    w[0] = T(0x00);
    w[1] = T(0x04);
    w[2] = T(0x08);
    w[3] = T(0x80);
    w[4] = T(0x10);
    w[5] = (uint32_t) timer_mode;
}
uint32_t plat_cpu_mhz(void) { return cpu_mhz; }
uint32_t plat_time(void) { return (uint32_t) time(NULL); }

/* Bounded twice: never more than a second, and never more polls than a second holds at any clock (a timer that
 * stops while the program runs costs one long frame, not a hang). */
void plat_wait_until(uint32_t tick)
{
    if (!timer_mode) {
        if ((int32_t) (tick - fallback_ticks) > 0) fallback_ticks = tick;
        return;
    }
    if ((int32_t) (tick - plat_ticks()) > (int32_t) TICK_HZ) return;
    if (!nspire_os_wanted) {
        for (uint32_t i = 0; i < 20000000u && (int32_t) (tick - plat_ticks()) > 0; i++) {}
        return;
    }
    /* gpSP's rule (nspire/nspire.c nspire_wait_until): a device wants the OS: its tasks get the spare time, a
     * tick's sleep whenever the OS's tick comes before 'tick' (those sleeps count as idle) */
    nspire_os_idle = 1;
    for (uint32_t i = 0; i < 20000000u && (int32_t) (tick - plat_ticks()) > 0; i++)
        if (nspire_os_wanted) nspire_os_sleep_before(tick);
    nspire_os_idle = 0;
}

/* ---------------------------------------------------------------- the keys ---- */

static uint32_t keys_now[4], keys_old[4];
static int has_pad;

void plat_poll(void)
{
    volatile uint32_t *kp = (volatile uint32_t *) 0x900E0010;
    memcpy(keys_old, keys_now, sizeof keys_now);
    keys_now[0] = kp[0] | (on_key_pressed() ? 0x200 : 0);
    keys_now[1] = kp[1];
    keys_now[2] = kp[2];
    keys_now[3] = kp[3];
    /* on touchpad keypads the arrows come from the pad */
    if (has_pad) {
        touchpad_report_t report;
        uint32_t arrows = 0;
        memset(&report, 0, sizeof report);
        touchpad_scan(&report);
        switch ((tpad_arrow_t) report.arrow) {
        case TPAD_ARROW_UP:        arrows = 0x00010000; break;
        case TPAD_ARROW_UPRIGHT:   arrows = 0x00050000; break;
        case TPAD_ARROW_RIGHT:     arrows = 0x00040000; break;
        case TPAD_ARROW_RIGHTDOWN: arrows = 0x00140000; break;
        case TPAD_ARROW_DOWN:      arrows = 0x00100000; break;
        case TPAD_ARROW_DOWNLEFT:  arrows = 0x00500000; break;
        case TPAD_ARROW_LEFT:      arrows = 0x00400000; break;
        case TPAD_ARROW_LEFTUP:    arrows = 0x00410000; break;
        case TPAD_ARROW_CLICK:     arrows = 0x00000002; break;
        default: break;
        }
        keys_now[3] = (keys_now[3] & 0xFF00FFFD) | arrows;
    }
}

int plat_keys_raw(void)
{
    volatile uint32_t *kp = (volatile uint32_t *) 0x900E0010;
    if (kp[0] | kp[1] | kp[2] | kp[3]) return 1;
    if (on_key_pressed()) return 1;
    touchpad_report_t report;
    memset(&report, 0, sizeof report);
    touchpad_scan(&report);   /* (Ndless: nothing pressed without a touchpad) */
    return report.pressed != 0;
}

int plat_key_down(int key)
{
    if (key <= 0 || key > 128) return 0;
    return (keys_now[(key - 1) >> 5] >> ((key - 1) & 31)) & 1;
}

int plat_key_pressed(int key)
{
    if (key <= 0 || key > 128) return 0;
    return ((keys_now[(key - 1) >> 5] & ~keys_old[(key - 1) >> 5]) >> ((key - 1) & 31)) & 1;
}

/* ---------------------------------------------------------------- the screen ---- */

#define LCD_BASE    REG(0xC0000010)
#define LCD_CURRENT REG(0xC000002C)   /* the address the LCD reads now */
#define PIXELS      (PLAT_W * PLAT_H)
#define FRAMES      3

enum { OUT_BLIT = -1 };   /* else PLAT_LANDSCAPE or PLAT_PORTRAIT */

/* The program is loaded at the OS malloc's alignment, so the buffers start at the first cache line boundary
 * inside frame_mem: no variable shares a 32-byte line with a pixel the LCD reads. */
static uint16_t frame_mem[FRAMES * PIXELS + 16];
static uint16_t *frame[FRAMES];
static uint32_t frame_phys[FRAMES];     /* where the LCD reads them */
static uint32_t frame_look[FRAMES];     /* what each was last made black for */
static int frame_fresh[FRAMES];         /* ... if ever */
static int output = OUT_BLIT, next_frame, lcd_ours;
static uint16_t *drawing;
static uint32_t os_lcd_base;

#define LCD_CONTROL REG(0xC0000018)
#define LCD_PALETTE ((volatile uint32_t *) 0xC0000200)
static int lcd_depth = 16;          /* bits a pixel the LCD reads now */
static int drawing_depth;           /* ... and of the frame being drawn */
static uint8_t frame_depth[FRAMES]; /* what each buffer was last made black as */
static int palette_lost = 1;
static uint16_t palette_now[256];   /* the LCD's palette as written (its own format) */

/* Writes back and drops a range's cached lines. */
static void flush_dcache(const void *start, size_t size)
{
    uintptr_t a = (uintptr_t) start & ~31u, end = (uintptr_t) start + size;
    for (; a < end; a += 32) __asm__ volatile ("mcr p15, 0, %0, c7, c14, 1" : : "r" (a));
    __asm__ volatile ("mcr p15, 0, %0, c7, c10, 4" : : "r" (0));
}

static void drain_write_buffer(void)
{
    __asm__ volatile ("mcr p15, 0, %0, c7, c10, 4" : : "r" (0) : "memory");
}

/* The physical address of a virtual one from the MMU's tables, as Ndless's lcd_compat reads them (the tables are
 * mapped 1:1); a second-level table is only read when it sits in a 1:1 mapped section. 0xFFFFFFFF/E: none. */
static uint32_t mmu_lookup(uint32_t va)
{
    uint32_t ttb;
    __asm__ volatile ("mrc p15, 0, %0, c2, c0, 0" : "=r" (ttb));
    const uint32_t *table = (const uint32_t *) (ttb & 0xFFFFC000);
    uint32_t d1 = table[va >> 20];
    switch (d1 & 3) {
    case 2: return (d1 & 0xFFF00000) | (va & 0xFFFFF);
    case 0: return 0xFFFFFFFF;
    }
    uint32_t pt = (d1 & 3) == 1 ? (d1 & 0xFFFFFC00) : (d1 & 0xFFFFF000);
    uint32_t pt_section = table[pt >> 20];
    if ((pt_section & 3) != 2 || (pt_section & 0xFFF00000) != (pt & 0xFFF00000)) return 0xFFFFFFFE;
    uint32_t d2 = (d1 & 3) == 1 ? ((const uint32_t *) pt)[(va >> 12) & 0xFF] : ((const uint32_t *) pt)[(va >> 10) & 0x3FF];
    switch (d2 & 3) {
    case 1: return (d2 & 0xFFFF0000) | (va & 0xFFFF);   /* 64 KB page */
    case 2: return (d2 & 0xFFFFF000) | (va & 0xFFF);    /* 4 KB page */
    case 3: return (d2 & 0xFFFFFC00) | (va & 0x3FF);    /* 1 KB page */
    }
    return 0xFFFFFFFF;
}

/* Where the LCD would read a buffer, or 0 if it is not mapped or not in one piece. */
static uint32_t buffer_physical(const uint16_t *buffer)
{
    uint32_t va = (uint32_t) buffer, pa = mmu_lookup(va);
    if (pa >= 0xFFFFFFFE) return 0;
    for (uint32_t off = 1024; off < PIXELS * 2; off += 1024)
        if (mmu_lookup(va + off) != pa + off) return 0;
    return pa;
}

/* The LCD's layout from its registers: clocks a line (timing 2), lines (timing 1), 5:6:5 pixels (control). */
static int lcd_layout_is(uint32_t width, uint32_t height)
{
    uint32_t clocks_per_line = ((REG(0xC0000008) >> 16) & 0x3FF) + 1;
    uint32_t lines = (REG(0xC0000004) & 0x3FF) + 1;
    uint32_t bpp = (REG(0xC0000018) >> 1) & 7;
    return clocks_per_line == width && lines == height && bpp == 6;
}

static void screen_setup(void)
{
    os_lcd_base = LCD_BASE;
    lcd_ours = 1;
    lcd_depth = 16;
    output = OUT_BLIT;
    int all = 1;
    for (int k = 0; k < FRAMES; k++) {
        frame_phys[k] = buffer_physical(frame[k]);
        frame_fresh[k] = 0;
        if (!frame_phys[k]) all = 0;
    }
    if (lcd_layout_is(PLAT_H, PLAT_W)) {
        /* without a lookup of where the buffers are, only a CX II is known to show them from where they are mapped */
        if (!all && is_cx2) {
            for (int k = 0; k < FRAMES; k++) frame_phys[k] = (uint32_t) frame[k];
            all = 1;
        }
        if (all) output = PLAT_PORTRAIT;
    } else if (lcd_layout_is(PLAT_W, PLAT_H)) {
        if (all) output = PLAT_LANDSCAPE;
    }
}

int plat_init(void)
{
    has_pad = is_touchpad;
    cpu_mhz = read_cpu_mhz();
    if (!lcd_init(SCR_320x240_565)) return 0;
    timer_init();
    uint16_t *base = (uint16_t *) (((uintptr_t) frame_mem + 31) & ~(uintptr_t) 31);
    for (int k = 0; k < FRAMES; k++) frame[k] = base + k * PIXELS;
    memset(frame_mem, 0, sizeof frame_mem);
    flush_dcache(frame_mem, sizeof frame_mem);   /* never read afterwards */
    screen_setup();
    return 1;
}

static void lcd_set_depth(int depth);

static void lcd_hand_back(void)
{
    if (!lcd_ours) return;
    lcd_ours = 0;
    lcd_set_depth(16);
    if (os_lcd_base) LCD_BASE = os_lcd_base;
    lcd_init(SCR_TYPE_INVALID);
}

void plat_suspend(void) { lcd_hand_back(); }

void plat_resume(void)
{
    if (lcd_ours) return;
    if (lcd_init(SCR_320x240_565)) screen_setup();
}

/* The screen back. The timer stays until the device layer's hand-back (plat_timer_hand_back, from the exit
 * handler main's return runs last). */
void plat_shutdown(void)
{
    lcd_hand_back();
}

int plat_layout(void) { return output == PLAT_PORTRAIT ? PLAT_PORTRAIT : PLAT_LANDSCAPE; }

const char *plat_output_name(void)
{
    return output == PLAT_PORTRAIT ? "turned flip" : output == PLAT_LANDSCAPE ? "flip" : "lcd_blit";
}

/* The LCD reads the buffer about to be written only when frames come faster than it refreshes: wait for it to
 * move on (bounded: an LCD that stopped costs a moment, not a hang). */
static void lcd_leave(int k)
{
    uint32_t start = frame_phys[k], end = start + PIXELS * 2;
    for (int polls = 0; polls < 1000000; polls++) {
        uint32_t at = LCD_CURRENT;
        if (at < start || at >= end) break;
    }
}

/* ---- the fast screen ---- */

int plat_fast_screen(void) { return output == PLAT_LANDSCAPE && has_colors && !is_cx2; }

/* a 5:6:5 colour as the palette holds one */
static uint16_t palette_entry(uint16_t c) { return (uint16_t) (((c >> 1) & 0x7FE0) | (c & 0x1F) | ((c & 0x20) << 10)); }

static void palette_write(int first, int count)
{
    for (int w = first >> 1; w <= (first + count - 1) >> 1; w++)
        LCD_PALETTE[w] = palette_now[2 * w] | ((uint32_t) palette_now[2 * w + 1] << 16);
}

void plat_palette8(int first, const uint16_t *colors, int count)
{
    if (first < 1 || count < 1 || first + count > PLAT_GRAY_FIRST) return;
    for (int i = 0; i < count; i++) palette_now[first + i] = palette_entry(colors[i]);
    palette_write(first, count);
}

/* The LCD reads buffer k (its refresh after LCD_BASE was pointed there has begun). Bounded as lcd_leave is. */
static void lcd_arrive(int k)
{
    uint32_t start = frame_phys[k], end = start + PIXELS * 2;
    for (int polls = 0; polls < 3000000; polls++) {
        uint32_t at = LCD_CURRENT;
        if (at >= start && at < end) break;
    }
}

/* The size of the pixels the LCD reads: 16 or 8 bits. Through a black buffer, so nothing is seen read wrongly. */
static void lcd_set_depth(int depth)
{
    if (output != PLAT_LANDSCAPE || lcd_depth == depth) return;
    int k = next_frame;
    lcd_leave(k);
    memset(frame[k], 0, PIXELS * 2);
    frame_fresh[k] = 0;
    if (depth == 8) {
        /* black at 0 and everywhere a frame's colours are not yet; the 16 greys */
        memset(palette_now, 0, sizeof palette_now);
        for (int g = 0; g < 16; g++)
            palette_now[PLAT_GRAY_FIRST + g] = palette_entry((uint16_t) (((g * 31 / 15) << 11) | ((g * 63 / 15) << 5) | (g * 31 / 15)));
        palette_write(0, 256);
        palette_lost = 1;
    }
    drain_write_buffer();
    LCD_BASE = frame_phys[k];
    next_frame = (k + 1) % FRAMES;
    lcd_arrive(k);
    LCD_CONTROL = (LCD_CONTROL & ~0xEu) | ((depth == 8 ? 3u : 6u) << 1);
    lcd_depth = depth;
}

uint8_t *plat_frame_begin8(uint32_t look, int *buffer, int *lost)
{
    lcd_set_depth(8);
    int k = next_frame;
    lcd_leave(k);
    if (!frame_fresh[k] || frame_look[k] != look || frame_depth[k] != 8) {
        memset(frame[k], 0, PIXELS);
        frame_fresh[k] = 1;
        frame_look[k] = look;
        frame_depth[k] = 8;
    }
    drawing = frame[k];
    drawing_depth = 8;
    *buffer = k;
    *lost = palette_lost;
    palette_lost = 0;
    return (uint8_t *) drawing;
}

uint16_t *plat_frame_begin(uint32_t look)
{
    lcd_set_depth(16);
    int k = next_frame;
    if (output != OUT_BLIT) lcd_leave(k);
    if (!frame_fresh[k] || frame_look[k] != look || frame_depth[k] != 16) {
        memset(frame[k], 0, PIXELS * 2);
        frame_fresh[k] = 1;
        frame_look[k] = look;
        frame_depth[k] = 16;
    }
    drawing = frame[k];
    drawing_depth = 16;
    return drawing;
}

void plat_frame_overlay(const uint16_t *screen, int x, int y, int w, int h)
{
    if (!drawing) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > PLAT_W) w = PLAT_W - x;
    if (y + h > PLAT_H) h = PLAT_H - y;
    if (w <= 0 || h <= 0) return;
    if (drawing_depth == 8) {
        /* a byte a pixel: the grey its green is nearest (what is laid over is white, black and between) */
        for (int j = 0; j < h; j++) {
            const uint16_t *s = screen + (y + j) * PLAT_W + x;
            uint8_t *d = (uint8_t *) drawing + (y + j) * PLAT_W + x;
            for (int i = 0; i < w; i++) d[i] = (uint8_t) (PLAT_GRAY_FIRST + ((s[i] >> 7) & 15));
        }
        return;
    }
    if (output == PLAT_PORTRAIT) {
        for (int j = 0; j < h; j++) {
            const uint16_t *s = screen + (y + j) * PLAT_W + x;
            uint16_t *d = drawing + x * PLAT_H + (PLAT_H - 1 - (y + j));
            for (int i = 0; i < w; i++, d += PLAT_H) *d = s[i];
        }
    } else {
        for (int j = 0; j < h; j++)
            memcpy(drawing + (y + j) * PLAT_W + x, screen + (y + j) * PLAT_W + x, (size_t) w * 2);
    }
}

void plat_frame_black(int x, int y, int w, int h)
{
    if (!drawing) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > PLAT_W) w = PLAT_W - x;
    if (y + h > PLAT_H) h = PLAT_H - y;
    if (w <= 0 || h <= 0) return;
    if (drawing_depth == 8) {
        for (int j = 0; j < h; j++) memset((uint8_t *) drawing + (y + j) * PLAT_W + x, 0, (size_t) w);
        return;
    }
    if (output == PLAT_PORTRAIT) {
        for (int i = 0; i < w; i++)
            memset(drawing + (x + i) * PLAT_H + (PLAT_H - y - h), 0, (size_t) h * 2);
    } else {
        for (int j = 0; j < h; j++) memset(drawing + (y + j) * PLAT_W + x, 0, (size_t) w * 2);
    }
}

void plat_frame_present(void)
{
    if (!drawing) return;
    if (output == OUT_BLIT) {
        lcd_blit(drawing, SCR_320x240_565);   /* (it reads the buffer: this one is never shown from where it is) */
    } else {
        drain_write_buffer();
        LCD_BASE = frame_phys[next_frame];
        next_frame = (next_frame + 1) % FRAMES;
    }
    drawing = NULL;
}

void plat_present_screen(const uint16_t *screen)
{
    if (output == OUT_BLIT) {
        lcd_blit((void *) screen, SCR_320x240_565);
        return;
    }
    lcd_set_depth(16);
    int k = next_frame;
    lcd_leave(k);
    uint16_t *d = frame[k];
    frame_fresh[k] = 0;   /* a game's frame has to start from black again */
    if (output == PLAT_PORTRAIT) {
        /* in strips of 16 lines, whose pixels stay in the data cache while each column of them becomes 16
         * pixels in a row of the buffer (PocketSNES rotate.cpp) */
        for (int yb = 0; yb < PLAT_H; yb += 16) {
            const uint16_t *s = screen + yb * PLAT_W;
            uint32_t *row = (uint32_t *) (d + (PLAT_H - 16 - yb));
            for (int x = 0; x < PLAT_W; x++, s++, row += PLAT_H / 2)
                for (int i = 0; i < 8; i++)
                    row[i] = s[(15 - 2 * i) * PLAT_W] | ((uint32_t) s[(14 - 2 * i) * PLAT_W] << 16);
        }
    } else
        memcpy(d, screen, PIXELS * 2);
    drain_write_buffer();
    LCD_BASE = frame_phys[k];
    next_frame = (k + 1) % FRAMES;
    drawing = NULL;
}
