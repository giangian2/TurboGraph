#ifndef GRAPH_MST_INTERNAL_H
#define GRAPH_MST_INTERNAL_H

#include "../include/Graph.h"
#include "../include/UnionFInd.h"
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Private to the library: the K-best pieces of mst.c.
 */

#define KB_FORCE_INLINE static inline __attribute__((always_inline))

/* Operation counters (include/Mst.h): nothing at all without -DMST_STATS */
#ifdef MST_STATS
#include "../include/Mst.h"
#define MST_STAT(field, amount) (mst_stats.field += (unsigned long long)(amount))
#else
#define MST_STAT(field, amount) ((void)0)
#endif

#ifndef KB_K
#define KB_K 3 /* buffer slots per star: the star stays 64 bytes up to KB_K = 10 */
#endif

/* The filter of a large Filter-Kruskal segment reads a root snapshot comp[]
 * instead of calling find */
#ifndef FS_SNAPSHOT
#define FS_SNAPSHOT 1
#endif

/* (w, v) comparison without short circuit: no data dependent jumps */
#ifndef KB_BRANCHLESS
#define KB_BRANCHLESS 0
#endif

/* The radix heap prefetches the stars about to be popped, and their edges
 * when a refill is coming */
#ifndef KB_PREFETCH
#define KB_PREFETCH 1
#endif


/* Heads in a radix heap (monotone keys) instead of the 4-ary heap */
#ifndef KB_RADIX
#define KB_RADIX 1
#endif

/* One star, one 64-byte block (one cache line): extracting from a star
 * touches only its own block */
typedef struct
{
    double  last_w;       /* last edge extracted from the star: its weight          */
    int     last_v;       /* and its far end; (-INFINITY, -1) before the first one  */
    int     start;        /* first edge of the star in the edge list                */
    int     deg;          /* edges still in the star, shrinks at every refill       */
    uint8_t next;         /* next buffer slot to hand to Kruskal                    */
    uint8_t ready;        /* valid buffer slots                                     */
    int     buffer[KB_K]; /* positions inside the star, lightest first              */
} __attribute__((aligned(64))) kbest_star;

_Static_assert(sizeof(kbest_star) == 64, "one cache line per star");

/* Heap entry: the head of a star, i.e. its lightest edge not yet extracted.
 * The weight is copied here, so the heap never reads the stars. */
typedef struct
{
    double w; /* weight of the head */
    int    u; /* the star it belongs to */
} kbest_head;

/* A sampled weight: Sorting.h works on any record with a double field w */
typedef struct
{
    double w;
} sampled_weight;

/* Xorshift64: a cheap pseudo random generator, always from the same seed,
 * so the same graph always gets the same rounds */
static inline uint64_t xorshift64(uint64_t* state)
{
    *state ^= *state << 13;
    *state ^= *state >> 7;
    *state ^= *state << 17;
    return *state;
}

/* Called once per round: out of line in mst.c. kb_drain returns false when
 * its radix heap cannot grow (out of memory). */
kbest_star* kb_alloc(int n);
void        kb_heapify(kbest_head* heap, size_t size);
bool        kb_drain(kbest_star* stars, kbest_head* heap, size_t size, GraphEdge* edges,
                     int* union_find, int n, GraphEdge* MST, int* mst_size);


/* ---- per edge: forced inline in mst.c --------------------------------------------------- */

/* (w, v) order of the edges of one star. Equal weights are broken by the far
 * end v, so no two edges of a star compare equal and the last edge extracted
 * splits the star exactly into taken and not taken. */
KB_FORCE_INLINE bool kb_lighter(double w1, int v1, double w2, int v2)
{
#if KB_BRANCHLESS
    // EVALUATED WHOLE: setcc AND or, NO JUMP THE PREDICTOR CAN MISS
    return (w1 < w2) | ((w1 == w2) & (v1 < v2));
#else
    return w1 < w2 || (w1 == w2 && v1 < v2);
#endif
}

/****************************************************************************************** */
/*                                  BUFFER OF A STAR                                        */
/****************************************************************************************** */

/**
 * The KB_K lightest edges seen so far by one scan of a star, lightest first,
 * kept by insertion sort. The keys (w, v) are copied next to the positions:
 * every edge of the star is compared with the buffer, and reading the keys
 * through the star would cost two dependent loads per comparison.
 *
 * It lives only for the scan: what survives in the star is the positions
 * (kb_store), since after the scan every key is read only once.
 */
typedef struct
{
    int    pos[KB_K];
    double w[KB_K];
    int    v[KB_K];
    int    len;
} kbest_buffer;

KB_FORCE_INLINE void kb_buffer_offer(kbest_buffer* buffer, int pos, double w, int v)
{
    // FULL AND NOT LIGHTER THAN THE WORST SLOT: THE EDGE DOES NOT ENTER
    if (buffer->len == KB_K && !kb_lighter(w, v, buffer->w[KB_K - 1], buffer->v[KB_K - 1]))
    {
        return;
    }

    // A FREE SLOT AT THE END, OR THE WORST ONE IS OVERWRITTEN
    int slot = buffer->len < KB_K ? buffer->len++ : KB_K - 1;

    // THE HEAVIER SLOTS SHIFT RIGHT UNTIL THE EDGE FITS
    while (slot > 0 && kb_lighter(w, v, buffer->w[slot - 1], buffer->v[slot - 1]))
    {
        buffer->pos[slot] = buffer->pos[slot - 1];
        buffer->w[slot]   = buffer->w[slot - 1];
        buffer->v[slot]   = buffer->v[slot - 1];
        slot--;
    }

    buffer->pos[slot] = pos;
    buffer->w[slot]   = w;
    buffer->v[slot]   = v;
}

/* Copies the positions of a finished scan into the star; returns how many */
KB_FORCE_INLINE int kb_store(kbest_star* star, const kbest_buffer* buffer)
{
    for (int slot = 0; slot < buffer->len; slot++)
    {
        star->buffer[slot] = buffer->pos[slot];
    }

    star->next  = 0;
    star->ready = (uint8_t)buffer->len;
    return buffer->len;
}

/* Opens the star of u on edges[start .. start + deg): nothing extracted yet */
KB_FORCE_INLINE kbest_star* kb_open(kbest_star* stars, int u, size_t start, size_t deg)
{
    kbest_star* star = &stars[u];

    star->start  = (int)start;
    star->deg    = (int)deg;
    star->last_w = -INFINITY; // NOTHING EXTRACTED YET: BELOW EVERY (w, v)
    star->last_v = -1;
    return star;
}


#endif /* GRAPH_MST_INTERNAL_H */
