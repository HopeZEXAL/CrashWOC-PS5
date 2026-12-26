#include <stdio.h>

#include "gfx/autoscale.h"

/* A GPU that takes base ms and px ms at full size. */
static int run(NwAutoscale *a, double *now, double secs, double base, double px, int lo, int hi, int *changes)
{
    int q = a->q ? a->q : hi;
    for (double end = *now + secs; *now < end;) {
        double r = q / 8.0, ms = base + px * r * r;
        *now += (ms > 16.7 ? ms : 16.7) / 1000.0;
        int n = nw_autoscale(a, *now, ms, lo, hi);
        *changes += n != q;
        q = n;
    }
    return q;
}

#define CHECK(c) do { if (!(c)) { printf("line %d: %s (q %d, %d changes)\n", __LINE__, #c, q, changes); return 1; } } while (0)

int main(void)
{
    NwAutoscale a = { 0 };
    double now = 1.0;
    int changes = 0, q;
    q = run(&a, &now, 10, 2, 8, 4, 8, &changes);
    CHECK(q == 8 && changes == 0);
    q = run(&a, &now, 1.5, 3, 22, 4, 8, &changes); /* heavy: down within a second and a half */
    CHECK(q < 8 && q > 4 && 3 + 22 * q * q / 64.0 < 15.5);
    int at = changes;
    q = run(&a, &now, 60, 3, 22, 4, 8, &changes); /* and no swinging */
    CHECK(changes - at <= 4);
    q = run(&a, &now, 40, 2, 8, 4, 8, &changes); /* light again: all the way back */
    CHECK(q == 8);
    q = run(&a, &now, 3, 2, 60, 4, 8, &changes);
    CHECK(q == 4);
    q = run(&a, &now, 60, 2, 8, 4, 8, &changes);
    CHECK(q == 8);
    at = changes;
    q = run(&a, &now, 10, 25, 0, 4, 8, &changes); /* not the pixels' doing: keeps most of them */
    CHECK(q >= 4 && changes - at <= 8);
    q = run(&a, &now, 0.1, 2, 8, 4, 6, &changes); /* out of the dock */
    CHECK(q <= 6);
    puts("autoscale: ok");
    return 0;
}
