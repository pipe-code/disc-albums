#include "queue.h"
#include <stdlib.h>
#include <time.h>

static int *order, n;

static unsigned int rnd(unsigned int below)
{
    static int seeded;
    if (!seeded) { srand((unsigned int)time(NULL) ^ (unsigned int)clock()); seeded = 1; }
    return below ? (unsigned int)rand() % below : 0;
}

int queue_random_start(int ntracks) { return ntracks > 0 ? (int)rnd((unsigned int)ntracks) : 0; }

void queue_build(int ntracks, int first, int shuffle)
{
    free(order);
    n = ntracks > 0 ? ntracks : 0;
    order = malloc((n ? n : 1) * sizeof *order);
    if (first < 0 || first >= n) first = 0;
    if (!shuffle) { for (int i = 0; i < n; i++) order[i] = i; return; }
    if (!n) return;
    order[0] = first;
    for (int i = 0, k = 1; i < n; i++) if (i != first) order[k++] = i;
    for (int i = n - 1; i > 1; i--) {                     /* Fisher–Yates, sin mover la primera */
        int j = 1 + (int)rnd((unsigned int)i);
        int t = order[i]; order[i] = order[j]; order[j] = t;
    }
}

static int pos_of(int track)
{
    for (int i = 0; i < n; i++) if (order[i] == track) return i;
    return -1;
}

int queue_after(int track)
{
    int p = pos_of(track);
    return p >= 0 && p + 1 < n ? order[p + 1] : -1;
}

int queue_restart(int ntracks, int shuffle)
{
    int first = shuffle ? queue_random_start(ntracks) : 0;
    queue_build(ntracks, first, shuffle);
    return ntracks > 0 ? first : -1;
}

int queue_before(int track)
{
    int p = pos_of(track);
    return p > 0 ? order[p - 1] : -1;
}
