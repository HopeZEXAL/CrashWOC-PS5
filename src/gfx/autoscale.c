#include "gfx/autoscale.h"

#define WINDOW 15
#define SETTLE 8
/* Of 16.7 ms, the last copy to the window not counted. */
#define TOO_LONG 14.8
#define AIM 13.4
#define ROOM 12.4

/* Some 80% of a frame's time goes with its pixels. */
static double nw_autoscale_guess(double ms, int from, int to)
{
    double r = (double)to / from;
    return ms * (0.2 + 0.8 * r * r);
}

static void nw_autoscale_step(NwAutoscale *a, int q)
{
    a->q = q;
    a->skip = SETTLE;
    a->calm = 0.0;
}

int nw_autoscale(NwAutoscale *a, double now, double ms, int lo, int hi)
{
    if (!a->q) {
        a->q = hi;
        a->patience = 2.0;
        a->raised = -100.0;
    }
    if (a->q > hi || a->q < lo) {
        nw_autoscale_step(a, a->q > hi ? hi : lo);
        a->before = 0.0;
        a->stuck = 0;
    }
    if (a->skip > 0) {
        a->skip--;
        a->frames = 0;
        a->total = 0.0;
        return a->q;
    }
    a->total += ms > 60.0 ? 60.0 : ms; /* a load's one long frame is no reason */
    if (++a->frames < WINDOW) {
        return a->q;
    }
    double mean = a->total / a->frames;
    a->frames = 0;
    a->total = 0.0;
    if (a->before > 0.0 && mean > a->before * 0.95) { /* fewer pixels did not help: give them back */
        a->stuck = a->q + 1;
        a->stuck_until = now + 20.0;
        a->before = 0.0;
        if (a->q < hi) {
            nw_autoscale_step(a, a->q + 1);
        }
        return a->q;
    }
    a->before = 0.0;
    int floor = a->stuck && now < a->stuck_until ? a->stuck : lo;
    if (mean > TOO_LONG) {
        int q = a->q;
        while (q > floor && nw_autoscale_guess(mean, a->q, q) > AIM) {
            q--;
        }
        if (q < a->q) {
            if (now - a->raised < 5.0 && a->patience < 32.0) {
                a->patience *= 2.0; /* it went up for nothing */
            }
            a->before = mean;
            nw_autoscale_step(a, q);
        }
        a->calm = 0.0;
    } else if (a->q < hi && nw_autoscale_guess(mean, a->q, a->q + 1) < ROOM) {
        if (a->calm == 0.0) {
            a->calm = now;
        } else if (now - a->calm >= a->patience) {
            if (now - a->raised > 60.0) {
                a->patience = 2.0;
            }
            nw_autoscale_step(a, a->q + 1);
            a->raised = now;
        }
    } else {
        a->calm = 0.0;
    }
    return a->q;
}
