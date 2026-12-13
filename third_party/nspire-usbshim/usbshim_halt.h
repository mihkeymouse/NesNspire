/* TI's open of an interrupt pipe sends the device CLEAR_FEATURE(ENDPOINT_HALT)
 * and gives up on the pipe when that one request gets no answer in 5 s
 * (2026-12-02). Read from the CX II's OS 6.4.0.74 code (the 512 KB capture of
 * 109c0000-10a40000, calc-logs/usbaudio-20261114b); the addresses below are
 * that OS's.
 *
 * What the code does. usbd_setup_pipe (10a05fd8), after the controller's own
 * open of the pipe:
 *  - an endpoint other than 0 whose device has the quirk bit 0x4000
 *    (10a06088) or whose type is INTERRUPT (10a06094-10a0609c) goes to
 *    10a060e4: usbd_clear_endpoint_stall (10a08c48), which resets the host's
 *    data toggle (the pipe's methods + 16) and then sends the request with
 *    usbd_do_request's 5000 ms limit; a result other than 0 or 17 (STALLED)
 *    frees the pipe and fails the open, the endpoint's count left up
 *    (usbd_open_pipe_intr opens EXCLUSIVE: every later open of it says 8,
 *    IN USE) and the controller's queue head left linked;
 *  - any other endpoint (bulk) only has the host's toggle reset (10a060a0:
 *    10a07c14, the same method + 16), no request.
 * Behind the owner's hub 214b:7260 that request to the 8BitDo 2dc8:310b (a
 * full-speed device, through the hub's transaction translator) went
 * unanswered for 5 s in 4 attaches of 7 (r13, the CX's r19 evening, Nov 26,
 * Dec 2), each time right after the device had answered other requests; on
 * the adapter's own port it never did. The pad was given up each time.
 *
 * What this header does, on that OS only (the code compared word for word),
 * while it is in (usbshim_nohalt_set(1) ... (0)): one word.
 *  - 10a0609c `beq 10a060e4` -> `mov r0, r0`: an interrupt endpoint is set up
 *    as a bulk one is, its host toggle reset and no request sent. A device
 *    the OS has just configured has its toggles at DATA0 already
 *    (SET_CONFIGURATION resets them: USB 2.0 9.4.5), and Linux and Windows
 *    send no CLEAR_FEATURE(HALT) when they open a pipe. The toggle method
 *    exists for every interrupt pipe: usbd_clear_endpoint_stall answers 18
 *    when it is missing (10a08c7c-10a08c84, 10a08ce8) and the open then
 *    fails, and interrupt pipes open.
 * Meant to be in only around a driver's opens of a device the OS configured
 * for it moments before: a pipe closed and opened again on the same
 * configuration (the Bluetooth dongle's event pipe after a recovery) needs
 * the request to put the device's toggle back to DATA0 as well.
 * One aligned word (no instruction is ever half written); CPU interrupts are
 * masked for it, the data cache line is written out and the instruction cache
 * emptied (as usbshim_awake.h). usbshim_nohalt_set(0) puts the OS's word back;
 * a program that died between the two leaves it out until the OS restarts,
 * and the next usbshim_nohalt_set() finds the changed word and knows it.
 *
 * Tests: with USBSHIM_TEST the fake OS provides the three hooks below. */
#ifndef USBSHIM_HALT_H
#define USBSHIM_HALT_H

#include <stdint.h>

#ifdef USBSHIM_TEST

/* The fake OS's: whether it is "the known OS"; whether the change is in; put
 * it in or take it out. Weak: a fake OS without them is an OS that is not
 * known (nothing is done). */
int usbshim_test_nohalt_known(void) __attribute__((weak));
int usbshim_test_nohalt_get(void) __attribute__((weak));
void usbshim_test_nohalt_put(int on) __attribute__((weak));

static inline int usbshim_nohalt_known(void)
{
    return usbshim_test_nohalt_known && usbshim_test_nohalt_get && usbshim_test_nohalt_put &&
           usbshim_test_nohalt_known();
}

static inline int usbshim_nohalt_state(void)
{
    return usbshim_nohalt_known() ? usbshim_test_nohalt_get() : -1;
}

static inline int usbshim_nohalt_set(int on)
{
    if (!usbshim_nohalt_known())
        return -1;
    usbshim_test_nohalt_put(on != 0);
    return usbshim_test_nohalt_get();
}

#else

struct usbshim_nohalt_word { uint32_t at, was, put; };

/* The word changed. */
static const struct usbshim_nohalt_word usbshim_nohalt_site = {
    0x10a0609cu, 0x0a000010u, 0xe1a00000u        /* beq 10a060e4 -> mov r0, r0 */
};

/* The code around it, as the capture has it. */
static const struct usbshim_nohalt_word usbshim_nohalt_ctx[] = {
    { 0x10a05fd8u, 0xe92d41f0u, 0 },   /* usbd_setup_pipe: push {r4-r8, lr} */
    { 0x10a06070u, 0xe5963000u, 0 },   /* ldr r3, [r6]: the endpoint's descriptor */
    { 0x10a06074u, 0xe5d32002u, 0 },   /* ldrb r2, [r3, #2]: bEndpointAddress */
    { 0x10a06078u, 0xe312000fu, 0 },   /* tst r2, #15 */
    { 0x10a0607cu, 0x0a000009u, 0 },   /* beq 10a060a8: endpoint 0, nothing */
    { 0x10a0608cu, 0x1a000014u, 0 },   /* bne 10a060e4: the quirk 0x4000 */
    { 0x10a06090u, 0xe5d3e003u, 0 },   /* ldrb lr, [r3, #3]: bmAttributes */
    { 0x10a06094u, 0xe20e3003u, 0 },   /* and r3, lr, #3 */
    { 0x10a06098u, 0xe3530003u, 0 },   /* cmp r3, #3: INTERRUPT */
    { 0x10a060a0u, 0xe1a00007u, 0 },   /* mov r0, r7: the pipe */
    { 0x10a060a4u, 0xeb0006dau, 0 },   /* bl 10a07c14: the host toggle reset */
    { 0x10a060e4u, 0xe1a00007u, 0 },   /* mov r0, r7 */
    { 0x10a060e8u, 0xeb000ad6u, 0 },   /* bl 10a08c48: usbd_clear_endpoint_stall */
    { 0x10a060ecu, 0xe3500011u, 0 },   /* cmp r0, #17 */
    { 0x10a07c14u, 0xe92d4008u, 0 },   /* the toggle reset: push {r3, lr} */
    { 0x10a07c18u, 0xe5903030u, 0 },   /* ldr r3, [r0, #48]: the pipe's methods */
    { 0x10a07c20u, 0xe593f010u, 0 },   /* ldr pc, [r3, #16]: its toggle reset */
    { 0x10a08c7cu, 0xe5933010u, 0 },   /* usbd_clear_endpoint_stall: ldr r3, [r3, #16] (the same method) */
};

static inline uint32_t usbshim_nohalt_rd(uint32_t at)
{
    return *(const volatile uint32_t *) (uintptr_t) at;
}

/* 1: this OS's code is the code read (the changed word holds the OS's word or
 * ours). */
static inline int usbshim_nohalt_known(void)
{
    static int8_t known = -1;
    unsigned i;
    uint32_t v;
    if (known >= 0)
        return known;
    known = 1;
    for (i = 0; i < sizeof usbshim_nohalt_ctx / sizeof usbshim_nohalt_ctx[0]; i++)
        if (usbshim_nohalt_rd(usbshim_nohalt_ctx[i].at) != usbshim_nohalt_ctx[i].was)
            known = 0;
    v = usbshim_nohalt_rd(usbshim_nohalt_site.at);
    if (v != usbshim_nohalt_site.was && v != usbshim_nohalt_site.put)
        known = 0;
    return known;
}

/* 1 the change is in, 0 the OS's word, -1 not this OS. */
static inline int usbshim_nohalt_state(void)
{
    if (!usbshim_nohalt_known())
        return -1;
    return usbshim_nohalt_rd(usbshim_nohalt_site.at) == usbshim_nohalt_site.put;
}

/* on: the change in; 0: the OS's word back. Returns the state after (1 or 0
 * when it worked), -1: not this OS, nothing done. */
static inline int usbshim_nohalt_set(int on)
{
    uint32_t cpsr, off;
    volatile uint32_t *p = (volatile uint32_t *) (uintptr_t) usbshim_nohalt_site.at;
    uint32_t want = on ? usbshim_nohalt_site.put : usbshim_nohalt_site.was;

    if (!usbshim_nohalt_known())
        return -1;
    __asm__ volatile("mrs %0, cpsr\n\torr %1, %0, #0x80\n\tmsr cpsr_c, %1" : "=&r"(cpsr), "=&r"(off) : : "memory");
    if (*p != want) {
        *p = want;
        /* the word out of the data cache into memory, the write buffer drained, the instruction cache emptied */
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" : : "r"(usbshim_nohalt_site.at & ~31u) : "memory");
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" : : "r"(0) : "memory");
        __asm__ volatile("mcr p15, 0, %0, c7, c5, 0" : : "r"(0) : "memory");
    }
    __asm__ volatile("msr cpsr_c, %0" : : "r"(cpsr) : "memory");
    return usbshim_nohalt_state();
}

#endif
#endif
