/* The internal scale that keeps the GPU's frame inside a 60 Hz one, in quarters of the GS's own size. */
#ifndef NUWORLD_GFX_AUTOSCALE_H
#define NUWORLD_GFX_AUTOSCALE_H

#include <stdint.h>

#define NW_AUTOSCALE_ONE 4 /* 854x448 */

typedef struct NwAutoscale {
    int q;              /* 0: not begun */
    int skip;           /* frames still drawn at the last scale */
    int frames;
    double total;       /* ms */
    double raised;      /* when it last went up */
    double calm;        /* since when it has had room to go up; 0: not */
    double patience;    /* how long it must have that room */
    double before;      /* the frame's ms before the last step down */
    int stuck;          /* the scale below which the frame got no faster: something else holds it */
    double stuck_until;
} NwAutoscale;

/* ms: a finished frame's GPU time, now in seconds; returns the scale, lo..hi, for the next frame. */
int nw_autoscale(NwAutoscale *a, double now, double ms, int lo, int hi);

#endif
