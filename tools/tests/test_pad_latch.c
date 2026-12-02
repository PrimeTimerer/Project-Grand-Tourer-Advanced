/* [GT6 0212] Offline test of the pad press latch (ps3recomp\libs\input\pad_latch.h, the code cellPadGetData uses).
 * A synthetic button timeline (down / up events with times in ms) is read by simulated cellPadGetData calls at a fixed
 * interval; the snapshot a read sees is the real button level at that time, the events are fed to the latch in
 * time order up to the read, exactly as the SDL poll does. The first include path is the repo's input folder:
 * build_pad_latch.cmd <dir>. */
#include <stdio.h>
#include <string.h>
#include "pad_latch.h"

#define A 0x4000u   /* cross */
#define B 0x0008u   /* start */

typedef struct { int t; int down; uint16_t bit; } Ev;

/* Runs reads at t = interval, 2*interval, ... up to end_ms. seen[r] = the packet of read r. Returns the read count. */
static int run(const Ev* ev, int nev, int interval, int end_ms, int use_latch, uint16_t* seen, int max)
{
    PadLatch l; memset(&l, 0, sizeof l);
    uint16_t level = 0;
    int e = 0, n = 0;
    for (int t = interval; t <= end_ms && n < max; t += interval) {
        while (e < nev && ev[e].t <= t) {
            if (use_latch) { if (ev[e].down) pad_latch_down(&l, ev[e].bit); else pad_latch_up(&l, ev[e].bit); }
            if (ev[e].down) level |= ev[e].bit; else level &= (uint16_t)~ev[e].bit;
            e++;
        }
        seen[n++] = use_latch ? pad_latch_deliver(&l, level) : level;
    }
    return n;
}

/* number of rising edges of bit in the packet sequence (an edge detector, as a menu does) */
static int edges(const uint16_t* s, int n, uint16_t bit)
{
    int c = 0; uint16_t prev = 0;
    for (int i = 0; i < n; i++) { if ((s[i] & bit) && !(prev & bit)) c++; prev = s[i]; }
    return c;
}
static int frames_with(const uint16_t* s, int n, uint16_t bit)
{
    int c = 0; for (int i = 0; i < n; i++) if (s[i] & bit) c++; return c;
}

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } else { printf("ok:   "); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
    uint16_t s[256]; int n;
    const int intervals[2] = { 16, 33 };
    for (int k = 0; k < 2; k++) {
        const int iv = intervals[k];
        /* 1. a 5 ms press between two reads: without the latch it is lost, with it seen once */
        { Ev ev[] = { { iv + 3, 1, A }, { iv + 8, 0, A } };
          n = run(ev, 2, iv, iv * 6, 0, s, 256);
          CHECK(edges(s, n, A) == 0, "[%d ms] no latch: the 5 ms press is lost (the bug)", iv);
          n = run(ev, 2, iv, iv * 6, 1, s, 256);
          CHECK(edges(s, n, A) == 1 && frames_with(s, n, A) == 1, "[%d ms] latch: the 5 ms press is seen once (edges %d, packets %d)", iv, edges(s, n, A), frames_with(s, n, A)); }
        /* 2. a long press (300 ms) is continuous, same as the snapshot alone */
        { Ev ev[] = { { 40, 1, A }, { 340, 0, A } };
          uint16_t ref[256]; int nr = run(ev, 2, iv, iv * 30, 0, ref, 256);
          n = run(ev, 2, iv, iv * 30, 1, s, 256);
          CHECK(n == nr && !memcmp(s, ref, (size_t)n * sizeof s[0]), "[%d ms] a long press reads exactly as without the latch", iv);
          CHECK(edges(s, n, A) == 1, "[%d ms] a long press has one edge (no phantom double press)", iv); }
        /* 3. press-release-press inside one read interval, button down in the last packet: a press is visible */
        { Ev ev[] = { { 2, 1, A }, { iv * 4, 0, A }, { iv * 4 + 2, 1, A }, { iv * 4 + 4, 0, A }, { iv * 4 + 6, 1, A } };
          n = run(ev, 5, iv, iv * 10, 1, s, 256);
          CHECK(edges(s, n, A) == 2, "[%d ms] a release and a press inside one interval shows a new press (edges %d)", iv, edges(s, n, A)); }
        /* 3b. the same from an idle button: down-up-down in one interval, ends held */
        { Ev ev[] = { { iv + 1, 1, A }, { iv + 3, 0, A }, { iv + 5, 1, A } };
          n = run(ev, 3, iv, iv * 6, 1, s, 256);
          CHECK(edges(s, n, A) == 1, "[%d ms] down-up-down from idle: one press", iv); }
        /* 4. no input, no press */
        { n = run(NULL, 0, iv, iv * 20, 1, s, 256);
          int any = 0; for (int i = 0; i < n; i++) any |= s[i];
          CHECK(!any, "[%d ms] no input, no press", iv); }
        /* 5. two buttons, one short, one long, independent */
        { Ev ev[] = { { 10, 1, B }, { iv + 2, 1, A }, { iv + 6, 0, A }, { iv * 5, 0, B } };
          n = run(ev, 4, iv, iv * 8, 1, s, 256);
          CHECK(edges(s, n, A) == 1 && frames_with(s, n, A) == 1 && edges(s, n, B) == 1, "[%d ms] a short press does not disturb a held button", iv); }
        /* 6. a repeated down event (a hat going from up to up-right) is not a second press */
        { PadLatch l; memset(&l, 0, sizeof l);
          pad_latch_down(&l, A);
          const uint16_t p1 = pad_latch_deliver(&l, A);
          pad_latch_down(&l, A);
          const uint16_t p2 = pad_latch_deliver(&l, A);
          pad_latch_up(&l, A);
          const uint16_t p3 = pad_latch_deliver(&l, 0);
          const uint16_t p4 = pad_latch_deliver(&l, 0);
          CHECK(p1 == A && p2 == A && p3 == 0 && p4 == 0, "[%d ms] a repeated down and a later release leave no phantom (%04X %04X %04X %04X)", iv, p1, p2, p3, p4); }
    }
    /* 7. a drain read (len = 0) does not take the press: the caller only calls deliver for a delivered packet */
    { PadLatch l; memset(&l, 0, sizeof l);
      pad_latch_down(&l, A); pad_latch_up(&l, A);
      CHECK(l.pending == A, "the press waits in the latch until a packet is delivered");
      CHECK(pad_latch_deliver(&l, 0) == A && pad_latch_deliver(&l, 0) == 0, "delivered once, then gone"); }
    printf(fails ? "RESULT: %d FAILED\n" : "RESULT: all passed\n", fails);
    return fails ? 1 : 0;
}
