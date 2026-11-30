#ifndef GRAPH_MST_INTERNAL_H
#define GRAPH_MST_INTERNAL_H

#include "../include/Graph.h"
#include "../include/UnionFInd.h"
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Private to the library: what mst.c shares with mst_parallel.c, the
 * parallel hybrid reusing the K-best and Filter-Kruskal pieces.
 */

/*
 * Starting size of the light part of a hybrid round, in multiples of n
 * (Filter-Kruskal uses 2): doubled at every round
 */
#ifndef FKB_TARGET
#define FKB_TARGET 2
#endif

#define KB_FORCE_INLINE static inline __attribute__((always_inline))

#ifndef KB_K
#define KB_K 3 /* buffer slots per star: the star stays 64 bytes up to KB_K = 10 */
#endif

/* K-best finds through kb_find (no bounds check, path halving); the
 * sequential hybrid filters with a root snapshot comp[] per round */
#ifndef KB_FASTFIND
#define KB_FASTFIND 1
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

// WEIGHTS SAMPLED TO PICK THE THRESHOLD OF A ROUND
#define FILTER_SAMPLE 1024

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
double      threshold_of_sample(sampled_weight* sample, size_t samples, size_t alive, size_t target);


/* ---- per edge: forced inline in mst.c and in mst_parallel.c ------------------------------ */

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

/*
 * Root of u for the hot loops of K-best: the union-find pointer is parent[]
 * itself, every index is a vertex of the graph, so no bounds check. Path
 * halving: every node visited is hooked to its grandparent, one pass.
 */
KB_FORCE_INLINE int kb_find(int* parent, int u)
{
#if KB_FASTFIND
    while (parent[u] != UF_NULL_VALUE)
    {
        const int up = parent[u];
        const int gp = parent[up];
        if (gp == UF_NULL_VALUE)
        {
            return up;
        }
        parent[u] = gp;
        u         = gp;
    }
    return u;
#else
    return uf_find(parent, u);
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

/*
 * filter_pass for the hybrid, with the first K-best scan of every star
 * folded in: each light edge is offered to the buffer of its star while it
 * is copied to light[], so kb_load does not read the light edges again.
 * When the source changes, the star just closed is stored and its head goes
 * to heads[]. Same drops and same compaction as filter_pass.
 *
 * comp, when not NULL, holds the root of every vertex taken at the start of
 * the round, so the union-find is only read.
 *
 * The light buffer grows on demand: the light part of a round is a few
 * percent of m, so *light starts small (*light_cap edges) and doubles when a
 * round fills it. The stars record positions, not pointers, so a move is
 * harmless.
 *
 * *alive becomes the number of edges kept; returns the number of stars with
 * light edges (their heads are in heads[0 ..)), SIZE_MAX when the buffer
 * cannot grow (the list is then half filtered: the caller gives up).
 */
KB_FORCE_INLINE size_t filter_pass_kbest_with(GraphEdge* edges, size_t* alive, GraphEdge** light,
                                              size_t* light_cap, double tau, int* union_find,
                                              const int* comp, kbest_star* stars,
                                              kbest_head* heads)
{
    GraphEdge*   buffer_out  = *light;
    size_t       kept        = 0;
    size_t       light_count = 0;
    size_t       star_start  = 0; // first light edge of the current star
    size_t       count       = 0;
    int          current_u   = -1;
    int          root_u      = -1;
    kbest_buffer buffer;

    buffer.len = 0;
    for (size_t i = 0; i < *alive; i++)
    {
        GraphEdge edge = edges[i];

        // A NEW STAR STARTS: CLOSE THE PREVIOUS ONE, find(u) ONCE FOR ALL ITS EDGES
        if (edge.u != current_u)
        {
            if (buffer.len > 0)
            {
                kbest_star* star =
                    kb_open(stars, current_u, star_start, light_count - star_start);
                kb_store(star, &buffer);
                heads[count++] = (kbest_head){.w = buffer.w[0], .u = current_u};
            }

            current_u  = edge.u;
            root_u     = comp ? comp[edge.u] : kb_find(union_find, edge.u);
            star_start = light_count;
            buffer.len = 0;
        }

        // INTERNAL EDGE: u AND v ARE IN THE SAME TREE ALREADY
        if ((comp ? comp[edge.v] : kb_find(union_find, edge.v)) == root_u)
        {
            continue;
        }

        if (edge.w <= tau)
        {
            // POSITION INSIDE THE STAR, AS kb_scan_first WOULD GIVE IT
            // FULL BUFFER: RARE, SO THE BRANCH IS PREDICTED
            if (light_count == *light_cap)
            {
                size_t     cap   = 2 * *light_cap;
                GraphEdge* grown = (GraphEdge*)realloc(buffer_out, sizeof(GraphEdge) * cap);
                if (grown == NULL)
                {
                    return SIZE_MAX;
                }
                *light     = buffer_out = grown;
                *light_cap = cap;
            }

            kb_buffer_offer(&buffer, (int)(light_count - star_start), edge.w, edge.v);
            buffer_out[light_count++] = edge;
        }
        else
        {
            // COMPACT: kept <= i, SO NOTHING UNREAD IS OVERWRITTEN
            edges[kept++] = edge;
        }
    }

    // THE LAST STAR HAS NO SUCCESSOR TO CLOSE IT
    if (buffer.len > 0)
    {
        kbest_star* star = kb_open(stars, current_u, star_start, light_count - star_start);
        kb_store(star, &buffer);
        heads[count++] = (kbest_head){.w = buffer.w[0], .u = current_u};
    }

    *alive = kept;
    return count;
}

#endif /* GRAPH_MST_INTERNAL_H */
