#include "../include/Mst.h"
#include "../include/Debug.h"
#include "../include/DHeap.h"
#include "../include/Graph.h"
#ifdef MST_STATS
#define QUICK_ON_PARTITION(reads, swaps)                                                           \
    (mst_stats.qs_reads += (reads), mst_stats.qs_writes += 2 * (unsigned long long)(swaps))
#define UF_ON_FIND() ((void)mst_stats.finds++)
#endif
#include "../include/Sorting.h"
#include "../include/UnionFInd.h"
#include "mst_internal.h"
#include "star.h"
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* One star of the quick star Kruskal: its edges sorted lazily, cur is the
 * lightest one not yet extracted. Kept small: the heap moves it by value. */
typedef struct
{
    double          min_weight; // cur->w inline, so the comparer never chases cur
    GraphEdge*      cur;
    quick_sort_iter sorting;
    int             id;
} q_step_iter;


static int dheap_q_comparer(const void* a, const void* b)
{
    const q_step_iter* qa = a;
    const q_step_iter* qb = b;

    return (qa->min_weight > qb->min_weight) - (qa->min_weight < qb->min_weight);
}

/* Drops, from the range the next QUICK_SORT_STEP will partition, the edges
 * whose far end already sits in the tree of u: they can never join the
 * forest, so they are not worth partitioning. The range is the top frame of
 * the iterator, the leftmost one still to be treated; all its edges share u,
 * so find(u) is computed once and the filter costs one find(v) per edge. The
 * survivors are compacted at the start of the range and the frame shrinks
 * with it (a frame left empty is popped). Only that frame is touched, so the
 * edges already returned stay valid. Frames below it are filtered when their
 * turn comes: by then more trees have merged and more edges are dropped. */
static void star_filter_top(quick_sort_iter* it, int* union_find)
{
    GraphEdge* star = (GraphEdge*)it->edges;

    while (it->top > 0)
    {
        quick_sort_frame* frame = &it->frames[it->top - 1];
        if (frame->p == frame->q) // one edge: it is the next minimum, the caller's union rejects it if internal
            return;

        int root = uf_find(union_find, star[frame->p].u);
        int kept = frame->p;
        for (int i = frame->p; i <= frame->q; i++)
            if (uf_find(union_find, star[i].v) != root)
                star[kept++] = star[i];

        if (kept > frame->p)
        {
            frame->q = kept - 1;
            return;
        }
        it->top--; // every edge was internal: nothing left in this range
    }
}

/****************************************************************************************** */
/*                                  K-BEST STAR KRUSKAL                                     */
/****************************************************************************************** */

/**
 * K-best keeps, for every star, a small buffer with its KB_K lightest edges
 * not yet extracted. A heap holds one entry per star, its head (the lightest
 * of them): the heap top is the lightest edge not yet extracted overall.
 * When the buffer of a star runs out the star is scanned again (a refill),
 * so a star is read about deg / KB_K times instead of being sorted.
 *
 * Which edges are "not yet extracted" is decided by the last edge taken from
 * the star: the edges of a star come out in (w, v) order, so every edge at
 * or below it has been taken already.
 */

/* The head of a star: the edge in the buffer slot `next` */
KB_FORCE_INLINE GraphEdge* kb_head(const kbest_star* star, GraphEdge* edges)
{
    return &edges[star->start + star->buffer[star->next]];
}

/****************************************************************************************** */
/*                                  HEAP OF THE HEADS                                       */
/****************************************************************************************** */

/**
 * 4-ary min-heap on the weight of the heads. K-best only ever touches the
 * root: the new head of the extracted star is heavier than the old one, so
 * it can only sink, and an exhausted star leaves from the root. So, unlike
 * DHeap, there is no position map and no sift-up.
 */
#define KB_HEAP_D 4

/* Sinks `head` from slot i as a hole: at every level the lightest child
 * moves up into the hole, and head is written once, where it stops */
KB_FORCE_INLINE void kb_heap_sink(kbest_head* heap, size_t size, size_t i, kbest_head head)
{
    while (true)
    {
        size_t first_child = KB_HEAP_D * i + 1;

        // BASE: i IS A LEAF
        if (first_child >= size)
        {
            break;
        }

        size_t children_end = first_child + KB_HEAP_D < size ? first_child + KB_HEAP_D : size;
        size_t lightest     = first_child;

        for (size_t child = first_child + 1; child < children_end; child++)
        {
            if (heap[child].w < heap[lightest].w)
            {
                lightest = child;
            }
        }

        // STOP CONDITION: NO CHILD IS LIGHTER, head FITS HERE
        if (heap[lightest].w >= head.w)
        {
            break;
        }

        heap[i] = heap[lightest];
        i       = lightest;
    }

    heap[i] = head;
}

/* Heap order on heap[0 .. size) in place, O(size): every inner node sinks,
 * from the last one up to the root */
void kb_heapify(kbest_head* heap, size_t size)
{
    // THE RADIX HEAP IS BUILT BY kb_drain ITSELF
    if (KB_RADIX || size <= 1)
    {
        return;
    }

    for (size_t i = (size - 2) / KB_HEAP_D + 1; i-- > 0;)
    {
        kb_heap_sink(heap, size, i, heap[i]);
    }
}

/****************************************************************************************** */
/*                                  SCANS OF A STAR                                         */
/****************************************************************************************** */

/*
 * First scan of a star, when it is loaded: nothing has been extracted yet,
 * and the stars come either from a fresh forest or from a segment just
 * filtered, so no internal edge is worth looking for. Every edge is
 * offered to the buffer and none is moved.
 */
KB_FORCE_INLINE int kb_scan_first(kbest_star* star, const GraphEdge* edges)
{
    const GraphEdge* star_edges = edges + star->start;
    kbest_buffer     buffer;

    buffer.len = 0;
    MST_STAT(kb_scan, star->deg);
    for (int i = 0; i < star->deg; i++)
    {
        kb_buffer_offer(&buffer, i, star_edges[i].w, star_edges[i].v);
    }

    return kb_store(star, &buffer);
}

/*
 * Refill of a star whose buffer ran out. One pass over its edges:
 *   - an edge at or below the last one extracted was taken already: dropped;
 *   - an edge whose far end already sits in the tree of u can never join the
 *     forest: dropped;
 *   - the others are compacted at the start of the star and offered to the
 *     buffer.
 * Returns the edges in the new buffer, 0 when the star is exhausted.
 */
KB_FORCE_INLINE int kb_refill(kbest_star* star, GraphEdge* edges, int* union_find)
{
    GraphEdge*   star_edges = edges + star->start;
    int          kept       = 0;
    kbest_buffer buffer;

    // deg >= 1: THE HEAD JUST EXTRACTED IS STILL IN THE STAR
    int root_u = uf_find(union_find, star_edges[0].u);

    buffer.len = 0;
    MST_STAT(kb_refills, 1);
    MST_STAT(kb_refill_reads, star->deg);
    for (int i = 0; i < star->deg; i++)
    {
        const GraphEdge edge = star_edges[i];

        // ALREADY EXTRACTED: (w, v) <= THE LAST EDGE TAKEN FROM THE STAR
        if (!kb_lighter(star->last_w, star->last_v, edge.w, edge.v))
        {
            continue;
        }

        // INTERNAL EDGE: u AND v ARE IN THE SAME TREE ALREADY
        MST_STAT(kb_refill_finds, 1);
        if (uf_find(union_find, edge.v) == root_u)
        {
            continue;
        }

        // COMPACT: kept <= i, SO NOTHING UNREAD IS OVERWRITTEN
        star_edges[kept] = edge;
        kb_buffer_offer(&buffer, kept, edge.w, edge.v);
        kept++;
    }

    star->deg = kept;
    MST_STAT(kb_refill_kept, kept);
    return kb_store(star, &buffer);
}

/*
 * Moves the buffer of a star past the edges internal to the tree of u: they
 * can never join the forest, so they never go back to the heap. A skipped
 * edge counts as extracted, so the last extracted edge follows it. Returns
 * false when the buffer runs out.
 */
KB_FORCE_INLINE bool kb_skip_internal(kbest_star* star, GraphEdge* edges, int* union_find)
{
    int root_u = -1;

    for (; star->next < star->ready; star->next++)
    {
        const GraphEdge* edge = kb_head(star, edges);

        // find(u) ONCE, AND ONLY IF THE BUFFER STILL HAS AN EDGE
        if (root_u < 0)
        {
            root_u = uf_find(union_find, edge->u);
        }

        if (uf_find(union_find, edge->v) != root_u)
        {
            return true;
        }

        star->last_w = edge->w;
        star->last_v = edge->v;
        MST_STAT(kb_skipped, 1);
    }

    return false;
}

/****************************************************************************************** */
/*                                  K-BEST DRIVER                                           */
/****************************************************************************************** */

/* One 64-byte block per vertex, aligned to the cache line; NULL on error */
kbest_star* kb_alloc(int n)
{
    size_t bytes = (size_t)(n > 0 ? n : 1) * sizeof(kbest_star);

    // aligned_alloc WANTS A SIZE MULTIPLE OF THE ALIGNMENT
    bytes = (bytes + 63) & ~(size_t)63;
    return (kbest_star*)aligned_alloc(64, bytes);
}

/*
 * Loads the stars of list into their blocks, stars[u] = star of u, with
 * nothing extracted yet, and runs their first scan. The head of each star
 * goes to heads[]; returns how many. Only the blocks of the stars in list
 * are written: the heap built on heads[] never names any other.
 */
static int kb_load(kbest_star* stars, StarEdgeList list, kbest_head* heads)
{
    GraphEdge* const edges = list.edges;
    const size_t     m     = list.count;
    int              count = 0;

    // EACH RUN OF EQUAL u IS THE STAR OF u (THE LIST IS GROUPED BY SOURCE)
    for (size_t start = 0, end; start < m; start = end)
    {
        const int u = edges[start].u;
        for (end = start + 1; end < m && edges[end].u == u; end++)
            ;

        kbest_star* star = kb_open(stars, u, start, end - start);

        // A RUN IS NEVER EMPTY: THE BUFFER GETS AT LEAST ONE EDGE
        kb_scan_first(star, edges);
        heads[count++] = (kbest_head){.w = kb_head(star, edges)->w, .u = u};
    }

    return count;
}

#if KB_RADIX
/****************************************************************************************** */
/*                                  RADIX HEAP OF THE HEADS                                 */
/****************************************************************************************** */

/**
 * Kruskal extracts the heads in non decreasing order, and a new head is
 * never lighter than the last one extracted: the keys are monotone, so a
 * radix heap fits. Bucket 0 holds the keys equal to `last`, bucket b >= 1
 * the keys whose highest bit differing from `last` is b - 1. An extraction
 * from an empty bucket 0 empties the first non empty bucket into the lower
 * ones; every entry moves down at most 64 times, without comparisons
 * between entries.
 */
typedef struct
{
    uint64_t key;
    int      u;
} kb_radix_entry;

typedef struct
{
    kb_radix_entry* data;
    size_t          len;
    size_t          cap;
} kb_radix_bucket;

typedef struct
{
    kb_radix_bucket bucket[65];
    uint64_t        last;
    uint64_t        busy; /* bit b - 1 set: bucket b >= 1 not empty */
} kb_radix;

/* Order preserving map of a double to an unsigned key */
KB_FORCE_INLINE uint64_t kb_radix_key(double w)
{
    uint64_t bits;
    memcpy(&bits, &w, sizeof bits);
    return (bits >> 63) ? ~bits : bits | (1ULL << 63);
}

KB_FORCE_INLINE int kb_radix_index(const kb_radix* heap, uint64_t key)
{
    return key == heap->last ? 0 : 64 - __builtin_clzll(key ^ heap->last);
}

/* false when the bucket cannot grow */
KB_FORCE_INLINE bool kb_radix_push(kb_radix* heap, uint64_t key, int u)
{
    int              index  = kb_radix_index(heap, key);
    kb_radix_bucket* bucket = &heap->bucket[index];

    if (bucket->len == bucket->cap)
    {
        size_t          cap  = bucket->cap ? 2 * bucket->cap : 64;
        kb_radix_entry* data = (kb_radix_entry*)realloc(bucket->data, cap * sizeof *data);
        if (data == NULL)
        {
            return false;
        }
        bucket->data = data;
        bucket->cap  = cap;
    }

    bucket->data[bucket->len++] = (kb_radix_entry){.key = key, .u = u};
    if (index > 0)
    {
        heap->busy |= 1ULL << (index - 1);
    }
    return true;
}

/* The star of the lightest head; the heap must not be empty */
KB_FORCE_INLINE bool kb_radix_pop(kb_radix* heap, int* u)
{
    kb_radix_bucket* zero = &heap->bucket[0];

    if (zero->len == 0)
    {
        // THE FIRST NON EMPTY BUCKET: ITS MINIMUM BECOMES last, ITS ENTRIES MOVE DOWN
        int              index  = __builtin_ctzll(heap->busy) + 1;
        kb_radix_bucket* bucket = &heap->bucket[index];
        uint64_t         min    = bucket->data[0].key;

        for (size_t i = 1; i < bucket->len; i++)
        {
            min = bucket->data[i].key < min ? bucket->data[i].key : min;
        }

        heap->last = min;
        heap->busy &= ~(1ULL << (index - 1));

        size_t len  = bucket->len;
        bucket->len = 0;
        for (size_t i = 0; i < len; i++)
        {
            // EVERY ENTRY LANDS IN A BUCKET BELOW index: NEVER THIS ONE
            if (!kb_radix_push(heap, bucket->data[i].key, bucket->data[i].u))
            {
                return false;
            }
        }
    }

    *u = zero->data[--zero->len].u;
    return true;
}

static void kb_radix_free(kb_radix* heap)
{
    for (int b = 0; b < 65; b++)
    {
        free(heap->bucket[b].data);
    }
}
#endif
/*
 * The Kruskal loop of K-best: extracts the edge at the heap top, the
 * lightest not yet extracted, until the heap is empty or the forest has
 * n - 1 edges. The accepted edges are appended to MST[*mst_size ...].
 */
#if KB_RADIX
bool kb_drain(kbest_star* stars, kbest_head* heads, size_t size, GraphEdge* edges,
              int* union_find, int n, GraphEdge* MST, int* mst_size)
{
    kb_radix heap = {0};
    bool     ok   = true;

    for (size_t i = 0; i < size && ok; i++)
    {
        ok = kb_radix_push(&heap, kb_radix_key(heads[i].w), heads[i].u);
    }

    while (ok && *mst_size < n - 1 && size > 0)
    {
        // THE LIGHTEST HEAD: THE LIGHTEST EDGE NOT YET EXTRACTED
        int u;
        if (!kb_radix_pop(&heap, &u))
        {
            ok = false;
            break;
        }

#if KB_PREFETCH
        // BUCKET 0 POPS FROM ITS END: len - 1 IS THE NEXT STAR, len - 2 THE ONE AFTER.
        // THE NEXT STAR'S BLOCK WAS PREFETCHED ONE STEP AGO: ITS HEAD, OR ITS EDGES
        // WHEN A REFILL IS COMING, GO TO CACHE NOW; THE ONE AFTER GETS ITS BLOCK
        {
            const kb_radix_bucket* zero = &heap.bucket[0];
            if (zero->len >= 1)
            {
                const kbest_star* next = &stars[zero->data[zero->len - 1].u];
                __builtin_prefetch(kb_head(next, edges));
                if (next->next + 1 >= next->ready)
                {
                    // ITS LAST BUFFERED EDGE: THE REFILL WILL STREAM THE STAR FROM start
                    __builtin_prefetch(edges + next->start);
                    __builtin_prefetch(edges + next->start + 4);
                }
            }
            if (zero->len >= 2)
            {
                __builtin_prefetch(&stars[zero->data[zero->len - 2].u]);
            }
        }
#endif

        kbest_star*     star = &stars[u];
        const GraphEdge edge = *kb_head(star, edges);

        MST_STAT(kb_pops, 1);
        star->next++;

        // A merge happens only if u and v were in different trees: no cycle
        if (uf_union(union_find, edge.u, edge.v))
        {
            MST[(*mst_size)++] = edge;
        }

        // THE NEXT REFILL STARTS ABOVE THE LAST EDGE EXTRACTED
        star->last_w = edge.w;
        star->last_v = edge.v;

        // NEXT HEAD: FROM THE BUFFER IF IT STILL HAS ONE, OTHERWISE FROM A REFILL
        if (kb_skip_internal(star, edges, union_find) || kb_refill(star, edges, union_find) > 0)
        {
            // NOT LIGHTER THAN THE HEAD JUST EXTRACTED: THE KEYS STAY MONOTONE
            ok = kb_radix_push(&heap, kb_radix_key(kb_head(star, edges)->w), u);
        }
        else
        {
            size--; // EXHAUSTED STAR
        }

    }

    kb_radix_free(&heap);
    if (!ok)
    {
        LOG_ERROR("K-best radix heap allocation failed (%zu heads)", size);
    }
    return ok;
}
#else
bool kb_drain(kbest_star* stars, kbest_head* heap, size_t size, GraphEdge* edges,
              int* union_find, int n, GraphEdge* MST, int* mst_size)
{
    while (*mst_size < n - 1 && size > 0)
    {
        // THE HEAP TOP IS THE STAR HOLDING THE LIGHTEST EDGE NOT YET EXTRACTED
        const int       u    = heap[0].u;
        kbest_star*     star = &stars[u];
        const GraphEdge edge = *kb_head(star, edges);

        MST_STAT(kb_pops, 1);
        star->next++;

        // A merge happens only if u and v were in different trees: no cycle
        if (uf_union(union_find, edge.u, edge.v))
        {
            MST[(*mst_size)++] = edge;
        }

        // THE NEXT REFILL STARTS ABOVE THE LAST EDGE EXTRACTED
        star->last_w = edge.w;
        star->last_v = edge.v;

        // NEXT HEAD: FROM THE BUFFER IF IT STILL HAS ONE, OTHERWISE FROM A REFILL
        bool has_head =
            kb_skip_internal(star, edges, union_find) || kb_refill(star, edges, union_find) > 0;

        if (!has_head)
        {
            // EXHAUSTED STAR: THE LAST LEAF TAKES THE ROOT AND SINKS
            size--;
            if (size > 0)
            {
                kb_heap_sink(heap, size, 0, heap[size]);
            }
            continue;
        }

        // THE NEW HEAD IS HEAVIER THAN THE OLD ONE: IT CAN ONLY SINK
        kb_heap_sink(heap, size, 0, (kbest_head){.w = kb_head(star, edges)->w, .u = u});
    }

    return true;
}
#endif

/*
 * Kruskal on K-best scans of the stars, merged through a heap of 16-byte
 * heads. Every star keeps in buf its KB_K lightest edges above its threshold
 * (the last edge extracted from it); the heap top is the lightest edge not
 * yet extracted. A star is scanned again, filtered and compacted, only when
 * its buffer runs out. The list is compacted in place: pass a copy to keep
 * it. NULL on error or directed g.
 */
GraphEdge* graph_mst_kbest_star_kruskal(const Graph* g, StarEdgeList list, int* mst_size)
{
    GraphEdge* const edges = list.edges;

    if (g == NULL || edges == NULL || mst_size == NULL || g->directed)
    {
        LOG_ERROR("Kruskal needs an undirected graph and non NULL arguments");
        return NULL;
    }

    *mst_size = 0;

    size_t      max_edges  = g->n > 1 ? (size_t)(g->n - 1) : 1;
    GraphEdge*  MST        = (GraphEdge*)malloc(sizeof(GraphEdge) * max_edges);
    kbest_head* heap       = (kbest_head*)malloc(sizeof(kbest_head) * ((size_t)g->n + 1));
    int*        union_find = uf_create(g->n);
    kbest_star* stars      = kb_alloc(g->n);

    if (MST == NULL || heap == NULL || union_find == NULL || stars == NULL)
    {
        LOG_ERROR("K-best star Kruskal allocation failed (n=%d, m=%zu)", g->n, list.count);
        free(MST);
        MST = NULL;
        goto cleanup;
    }

    // the heads are built in place into a heap: no copy, no position map
    size_t tops = (size_t)kb_load(stars, list, heap);
    kb_heapify(heap, tops);
    if (!kb_drain(stars, heap, tops, edges, union_find, g->n, MST, mst_size))
    {
        free(MST);
        MST = NULL;
    }

    LOG_DEBUG("K-best star Kruskal: %d edges in the spanning forest", *mst_size);

cleanup:
    if (union_find != NULL)
        uf_free(union_find);
    free(stars);
    free(heap);
    return MST;
}

/*
 * Kruskal fed by lazily sorted stars merged through a heap: the heap top
 * is the lightest edge not yet extracted, and every star is sorted only as
 * far as the MST actually reads it.
 *
 * The edges come as a StarEdgeList: grouped by source, so the edges of a
 * star are contiguous. Each run of equal u is a star, sorted in place
 * inside its own slice. Star s owns the slice of frames at the same offset
 * as its edges: its edge count is its bound. NULL on error or directed g.
 */
GraphEdge* graph_mst_quick_star_kruskal(const Graph* g, StarEdgeList list, int* mst_size)
{
    GraphEdge* const edges = list.edges;
    const size_t     m     = list.count;

    if (g == NULL || edges == NULL || mst_size == NULL || g->directed)
    {
        LOG_ERROR("Kruskal needs an undirected graph and non NULL arguments");
        return NULL;
    }

    *mst_size = 0;

    /**
     * Don't waste computazion on the heap move downs: only compute for each star the k-lowest and use them.
     */
    size_t            max_edges  = g->n > 1 ? (size_t)(g->n - 1) : 1;
    GraphEdge*        MST        = (GraphEdge*)malloc(sizeof(GraphEdge) * max_edges);
    quick_sort_frame* frames     = (quick_sort_frame*)malloc(sizeof(quick_sort_frame) * (m > 0 ? m : 1));
    int*              union_find = uf_create(g->n);
    q_step_iter*      heap = dheap_create(g->n, DHEAP_DEFAULT_D, dheap_q_comparer, q_step_iter);

    if (MST == NULL || frames == NULL || union_find == NULL || heap == NULL)
    {
        LOG_ERROR("quick star Kruskal allocation failed (n=%d, m=%zu)", g->n, m);
        free(MST);
        MST = NULL;
        goto cleanup;
    }

    // INIT: ONE ITERATOR PER RUN OF EQUAL u, ITS LIGHTEST EDGE SETTLED. THE LIST
    // IS GROUPED BY SOURCE (StarEdgeList), SO THERE ARE AT MOST n RUNS: THE HEAP FITS
    int stars = 0;
    for (size_t start = 0, end; start < m; start = end)
    {
        for (end = start + 1; end < m && edges[end].u == edges[start].u; end++)
            ;

        GraphEdge*  star = edges + start;
        q_step_iter q_it = {.id = stars++};

        QUICK_SORT_ITER_INIT(&q_it.sorting, star, (int)(end - start), frames + start);
        q_it.cur        = QUICK_SORT_STEP(&q_it.sorting, star);
        q_it.min_weight = q_it.cur->w;
        dheap_insert(heap, q_it, dheap_q_comparer);
    }

    // EVERY EDGE IS IN ONE STAR ONLY: AT MOST m EXTRACTIONS
    while (*mst_size < g->n - 1 && !dheap_empty(heap))
    {
        q_step_iter* best = &heap[0]; // the star holding the lightest edge not yet extracted

        // A merge happens only if u and v were in different trees: no cycle
        if (uf_union(union_find, best->cur->u, best->cur->v))
            MST[(*mst_size)++] = *best->cur;

        star_filter_top(&best->sorting, union_find);
        GraphEdge* next_edge = QUICK_SORT_STEP(&best->sorting, (GraphEdge*)best->sorting.edges);

        if (next_edge == NULL)
        {
            q_step_iter exhausted;
            dheap_pop(heap, &exhausted, dheap_q_comparer);
            continue;
        }

        best->cur        = next_edge;
        best->min_weight = next_edge->w;
        dheap_update(heap, *best, dheap_q_comparer);
    }

    LOG_DEBUG("quick star Kruskal: %d edges in the spanning forest", *mst_size);

cleanup:
    if (heap != NULL)
        dheap_free(heap);
    if (union_find != NULL)
        uf_free(union_find);
    free(frames);
    return MST;
}

/****************************************************************************************** */
/*                                  FILTER-KRUSKAL                                          */
/****************************************************************************************** */

/**
 * Filter-Kruskal as published (Osipov, Sanders, Singler, ALENEX 2009):
 * quicksort with Kruskal moved inside it. A segment of the edge list is split
 * around a pivot into a light and a heavy part. The light part is solved
 * first, recursively; then the heavy part is filtered against the forest
 * found so far (the edges whose ends already share a tree are dropped) and
 * solved in turn. The filter runs before every heavy part, at every level of
 * the recursion, always against the most complete forest: an edge that
 * becomes internal is dropped by the next filter that meets it instead of
 * being sorted. Segments of at most `base` edges are read directly.
 *
 * On a StarEdgeList the split is stable: the edges of a star stay contiguous
 * and in order, so every segment is a StarEdgeList itself and find(u) is
 * computed once per star.
 */

/* Segments of at most FS_BASE * n edges are read directly. The paper only
 * asks for O(n) */
#ifndef FS_BASE
#define FS_BASE 0.25
#endif

/* A segment [lo, hi) of the edge list still to be solved. `filter`: drop its
 * internal edges first (a heavy part, filtered once its light part is done) */
typedef struct
{
    size_t lo, hi;
    bool   filter;
} fkr_task;

/* What the whole recursion shares */
typedef struct
{
    GraphEdge*      edges;      /* the list, reordered in place                    */
    GraphEdge*      aux;        /* the light part of a split, before it moves back */
    int*            union_find; /* the forest found so far                         */
    int*            comp;       /* root of every vertex, for a large filter        */
    sampled_weight* sample;     /* pivot sample, sqrt(m) + 2 slots                 */
    GraphEdge*      MST;
    int*            mst_size;
    int             n;
    uint64_t        rng;
} fkr_state;

/* Pivot of a segment: the median of a random sample of sqrt(k) of its
 * weights (the paper, Section 3.2). *strict is set when the median is also
 * the heaviest weight sampled: at least half of the segment may weigh
 * exactly p, so the split puts the edges equal to p on the heavy side */
static double fkr_pivot(const GraphEdge* edges, size_t lo, size_t hi, sampled_weight* sample,
                        uint64_t* rng, bool* strict)
{
    size_t k       = hi - lo;
    size_t samples = (size_t)sqrt((double)k);
    samples        = samples < 1 ? 1 : samples;
    double top     = -INFINITY;
    for (size_t i = 0; i < samples; i++)
    {
        sample[i].w = edges[lo + xorshift64(rng) % k].w;
        top         = sample[i].w > top ? sample[i].w : top;
    }
    QUICK_SELECT(sample, (int)samples, 0, (int)samples - 1, (int)(samples / 2));
    *strict = sample[samples / 2].w == top;
    return sample[samples / 2].w;
}

/* Root of every vertex, before the filter of a large segment: no merge
 * happens during a split, so the internal test becomes one load */
static void fkr_snapshot(fkr_state* st)
{
    for (int v = 0; v < st->n; v++)
    {
        st->comp[v] = uf_find(st->union_find, v);
    }
}

/*
 * One pass over [lo, hi), in order:
 *   - with `filter`, an edge whose ends already share a tree is dropped;
 *   - a light edge (w <= p, or w < p when strict) is copied to aux;
 *   - a heavy one is compacted at the start of the segment.
 * The light edges then move back behind the heavy ones: [lo, *heavy_end) is
 * the heavy part, [*heavy_end, returned end) the light part, both in their
 * original order, so the stars stay grouped. find(u) once per star; `comp`,
 * when not NULL, replaces the finds.
 */
static size_t fkr_split(fkr_state* st, size_t lo, size_t hi, double p, bool strict, bool filter,
                        const int* comp, size_t* heavy_end)
{
    GraphEdge* const e         = st->edges;
    size_t           kept      = lo;
    size_t           light     = 0;
    int              current_u = -1;
    int              root_u    = -1;

    MST_STAT(fk_split_reads, hi - lo);
    if (filter)
    {
        MST_STAT(fk_filter_tests, hi - lo);
    }
    for (size_t i = lo; i < hi; i++)
    {
        const GraphEdge edge = e[i];

        if (filter)
        {
            // A NEW STAR STARTS: find(u) ONCE FOR ALL ITS EDGES
            if (edge.u != current_u)
            {
                current_u = edge.u;
                root_u    = comp ? comp[edge.u] : uf_find(st->union_find, edge.u);
            }

            // INTERNAL EDGE: u AND v ARE IN THE SAME TREE ALREADY
            if ((comp ? comp[edge.v] : uf_find(st->union_find, edge.v)) == root_u)
            {
                MST_STAT(fk_filter_drops, 1);
                continue;
            }
        }

        if (strict ? edge.w < p : edge.w <= p)
        {
            st->aux[light++] = edge;
        }
        else
        {
            // COMPACT: kept <= i, SO NOTHING UNREAD IS OVERWRITTEN
            e[kept++] = edge;
        }
    }

    MST_STAT(fk_writes, (kept - lo) + 2 * light); // a light edge goes to aux and back
    memcpy(e + kept, st->aux, sizeof(GraphEdge) * light);
    *heavy_end = kept;
    return kept + light;
}

/* Kruskal on [lo, hi) in the order it is in */
static void fkr_scan(fkr_state* st, size_t lo, size_t hi)
{
    for (size_t i = lo; i < hi && *st->mst_size < st->n - 1; i++)
    {
        if (uf_union(st->union_find, st->edges[i].u, st->edges[i].v))
        {
            st->MST[(*st->mst_size)++] = st->edges[i];
        }
    }
}

/* Drops the internal edges of [lo, hi), compacting the rest in order;
 * returns the new end */
static size_t fkr_filter(fkr_state* st, size_t lo, size_t hi)
{
    size_t end;
    // A SPLIT WHERE NOTHING IS LIGHT: ONLY THE FILTER AND THE COMPACTION
    fkr_split(st, lo, hi, -INFINITY, true, true, NULL, &end);
    return end;
}

/* Small segment, Filter-Kruskal: sort it, then Kruskal */
static void fkr_read_sorted(fkr_state* st, size_t lo, size_t hi)
{
    MST_STAT(fk_sorted, hi - lo);
    if (hi - lo > 1)
    {
        QUICK_SORT(st->edges + lo, (int)(hi - lo), 0, (int)(hi - lo) - 1);
    }
    fkr_scan(st, lo, hi);
}

/*
 * The recursion, as an explicit stack of segments of the one list: the light
 * part is pushed last, so it is always solved before the heavy part, and the
 * edges are consumed in Kruskal order. Returns false on allocation failure.
 */
static bool fkr_solve(fkr_state* st, size_t m, size_t base)
{
    size_t    cap   = 64;
    size_t    top   = 0;
    fkr_task* stack = (fkr_task*)malloc(sizeof(fkr_task) * cap);
    bool      ok    = stack != NULL;

    if (ok)
    {
        stack[top++] = (fkr_task){0, m, false};
    }

    while (ok && top > 0 && *st->mst_size < st->n - 1)
    {
        fkr_task task = stack[--top];
        size_t   lo = task.lo, hi = task.hi;

        // SMALL SEGMENT: FILTERED IF IT IS A HEAVY PART, THEN READ DIRECTLY
        if (hi - lo <= base)
        {
            if (task.filter)
            {
                hi = fkr_filter(st, lo, hi);
            }
            fkr_read_sorted(st, lo, hi);
            continue;
        }

        // A LARGE FILTER READS EVERY VERTEX ANYWAY: SNAPSHOT THE ROOTS ONCE
        const int* comp = NULL;
#if FS_SNAPSHOT
        if (task.filter && hi - lo >= (size_t)st->n)
        {
            fkr_snapshot(st);
            comp = st->comp;
        }
#endif

        bool   strict;
        double p = fkr_pivot(st->edges, lo, hi, st->sample, &st->rng, &strict);
        size_t mid;
        size_t end = fkr_split(st, lo, hi, p, strict, task.filter, comp, &mid);

        // ONE SIDE EMPTY: SPLIT AGAIN WITH THE OTHER COMPARISON (THE FILTER IS DONE)
        if (mid == lo || mid == end)
        {
            strict = !strict;
            end    = fkr_split(st, lo, end, p, strict, false, NULL, &mid);
        }

        if (mid == lo || mid == end)
        {
            if (task.filter)
            {
                // p WAS SAMPLED BEFORE THE FILTER, WHICH MAY HAVE DROPPED EVERY EDGE
                // OF WEIGHT p: SPLIT THE FILTERED SEGMENT AGAIN, AROUND ONE OF ITS OWN
                stack[top++] = (fkr_task){lo, end, false};
                continue;
            }
            // STILL ONE SIDE EMPTY AND p TAKEN FROM THESE VERY EDGES: EVERY WEIGHT
            // IS p, SO ANY ORDER IS KRUSKAL ORDER
            fkr_scan(st, lo, end);
            continue;
        }

        if (top + 2 > cap)
        {
            cap *= 2;
            fkr_task* grown = (fkr_task*)realloc(stack, sizeof(fkr_task) * cap);
            if (grown == NULL)
            {
                ok = false;
                break;
            }
            stack = grown;
        }

        // HEAVY PART [lo, mid) BELOW, LIGHT PART [mid, end) ON TOP: LIGHT FIRST
        stack[top++] = (fkr_task){lo, mid, true};
        stack[top++] = (fkr_task){mid, end, false};
    }

    free(stack);
    return ok;
}

/* Allocates the state, runs the recursion, frees what is not the result */
static GraphEdge* fkr_run(const Graph* g, StarEdgeList list, int* mst_size, double base_n,
                          const char* name)
{
    const size_t m = list.count;
    (void)name; // only the log macros read it, and they compile to nothing without DEBUG

    *mst_size = 0;

    size_t    max_edges = g->n > 1 ? (size_t)(g->n - 1) : 1;
    size_t    base      = (size_t)(base_n * (double)g->n);
    fkr_state st        = {
        .edges      = list.edges,
        .aux        = (GraphEdge*)malloc(sizeof(GraphEdge) * (m > 0 ? m : 1)),
        .union_find = uf_create(g->n),
        .comp       = (int*)malloc(sizeof(int) * ((size_t)g->n + 1)),
        .sample     = (sampled_weight*)malloc(sizeof(sampled_weight) * ((size_t)sqrt((double)m) + 2)),
        .MST      = (GraphEdge*)malloc(sizeof(GraphEdge) * max_edges),
        .mst_size = mst_size,
        .n        = g->n,
        .rng      = 88172645463325252ULL,
    };

    if (st.aux == NULL || st.union_find == NULL || st.comp == NULL || st.sample == NULL ||
        st.MST == NULL)
    {
        LOG_ERROR("%s allocation failed (n=%d, m=%zu)", name, g->n, m);
        free(st.MST);
        st.MST = NULL;
    }
    else if (!fkr_solve(&st, m, base > 16 ? base : 16))
    {
        LOG_ERROR("%s: allocation failed during the recursion", name);
        free(st.MST);
        st.MST = NULL;
    }

    LOG_DEBUG("%s: %d edges in the spanning forest", name, *mst_size);

    if (st.union_find != NULL)
        uf_free(st.union_find);
    free(st.aux);
    free(st.comp);
    free(st.sample);
    return st.MST;
}

/*
 * Filter-Kruskal on a list grouped by source: the recursion above, small
 * segments sorted and scanned. The list is reordered in place. NULL on error
 * or directed g.
 */
GraphEdge* graph_mst_filter_star_kruskal(const Graph* g, StarEdgeList list, int* mst_size)
{
    if (g == NULL || list.edges == NULL || mst_size == NULL || g->directed)
    {
        LOG_ERROR("Kruskal needs an undirected graph and non NULL arguments");
        return NULL;
    }
    return fkr_run(g, list, mst_size, FS_BASE, "filter star Kruskal");
}

GraphEdge* graph_mst_quick_kruskal(const Graph* g, EdgeList list, int* mst_size)
{
    GraphEdge* const edges = list.edges;
    const size_t     m     = list.count;

    if (g == NULL || edges == NULL || mst_size == NULL || g->directed)
    {
        LOG_ERROR("Kruskal needs an undirected graph and non NULL arguments");
        return NULL;
    }

    *mst_size = 0;

    size_t            max_edges  = g->n > 1 ? (size_t)(g->n - 1) : 1;
    GraphEdge*        MST        = (GraphEdge*)malloc(sizeof(GraphEdge) * max_edges);
    quick_sort_frame* frames     = (quick_sort_frame*)malloc(sizeof(quick_sort_frame) * (m > 0 ? m : 1));
    int*              union_find = uf_create(g->n);
    if (MST == NULL || frames == NULL || union_find == NULL)
    {
        free(MST);
        free(frames);
        if (union_find != NULL)
        {
            uf_free(union_find);
        }
        return NULL;
    }

    quick_sort_iter sorting;

    // No edges: nothing to sort, the forest is empty
    if (m > 0 && QUICK_SORT_ITER_INIT(&sorting, edges, (int)m, frames))
    {
        GraphEdge* min_edge_i;

        // The edges come out by weight, sorted only as far as the forest needs
        while (*mst_size < g->n - 1 && (min_edge_i = QUICK_SORT_STEP(&sorting, edges)) != NULL)
        {
            MST_STAT(qk_extracted, 1);
            // A merge happens only if u and v were in different trees: no cycle
            if (uf_union(union_find, min_edge_i->u, min_edge_i->v))
            {
                MST[(*mst_size)++] = *min_edge_i;
            }
        }
    }

    free(frames);
    uf_free(union_find);
    return MST;
}

GraphEdge* graph_mst_kruskal(const Graph* g, EdgeList list, int* mst_size)
{
    GraphEdge* const edges = list.edges;
    const size_t     m     = list.count;

    if (g == NULL || edges == NULL || mst_size == NULL || g->directed)
    {
        LOG_ERROR("Kruskal needs an undirected graph and non NULL arguments");
        return NULL;
    }

    *mst_size = 0;

    // The MST has at most n - 1 edges: fewer when g is disconnected (a forest)
    size_t     max_edges  = g->n > 1 ? (size_t)(g->n - 1) : 1;
    GraphEdge* MST        = (GraphEdge*)malloc(sizeof(GraphEdge) * max_edges);
    int*       union_find = uf_create(g->n);
    if (MST == NULL || union_find == NULL)
    {
        free(MST);
        if (union_find != NULL)
        {
            uf_free(union_find);
        }
        return NULL;
    }

    QUICK_SORT(edges, (int)m, 0, (int)m - 1);

    LOG_DEBUG("Ordering edges done with quick sort!");

    for (size_t i = 0; *mst_size < g->n - 1 && i < m; i++)
    {
        // A merge happens only if u and v were in different trees: no cycle
        if (uf_union(union_find, edges[i].u, edges[i].v))
        {
            MST[(*mst_size)++] = edges[i];
        }
    }

    LOG_DEBUG("Kruskal: %d edges in the spanning forest", *mst_size);

    uf_free(union_find);
    return MST;
}

/****************************************************************************************** */
/*                                  PRIM                                                    */
/****************************************************************************************** */

/*
 * Prim (Jarnik-Prim) with an indexed d-ary heap and decrease-key, on the CSR
 * of g (a GRAPH_STAR graph, built by the caller outside the timing): the
 * textbook O(m log n) baseline the Kruskal variants are measured against.
 *
 * The heap holds one entry per vertex on the frontier, keyed by the lightest
 * edge known from the tree to it; key[] and parent[] mirror it outside the
 * heap, so the relaxation test reads one double and never touches the heap.
 * A vertex is in one of three states: unseen, on the frontier (in the heap),
 * in the tree. Ties need no care: every MST has the same weight.
 */
typedef struct
{
    double w;  /* weight of the lightest edge from the tree to id */
    int    id; /* the vertex */
} prim_node;

static int prim_cmp(const void* a, const void* b)
{
    double x = ((const prim_node*)a)->w;
    double y = ((const prim_node*)b)->w;
    return (x > y) - (x < y);
}

enum
{
    PRIM_UNSEEN   = 0,
    PRIM_FRONTIER = 1,
    PRIM_TREE     = 2
};

/**
 * Minimum spanning forest of an undirected g by Prim, on its CSR. g must be
 * a GRAPH_STAR graph. Returns a malloc'd array of the forest edges,
 * *mst_size receives its length. NULL on error, directed g or another
 * representation.
 *
 * @author Gianluca Bianchi
 * @version 0.2.0
 */
GraphEdge* graph_mst_prim(const Graph* g, int* mst_size)
{
    if (g == NULL || mst_size == NULL || g->directed || g->repr != GRAPH_STAR)
    {
        LOG_ERROR("Prim needs an undirected GRAPH_STAR graph and non NULL arguments");
        return NULL;
    }

    *mst_size = 0;

    // THE CSR: THE NEIGHBOURS OF u ARE to[heads[u] .. heads[u + 1]), WEIGHTS IN w[]
    const Star*   star  = (const Star*)g->data;
    const int*    heads = st_heads(star);
    const int*    to    = st_to(star);
    const double* w     = st_w(star);

    const int  n         = g->n;
    size_t     max_edges = n > 1 ? (size_t)(n - 1) : 1;
    GraphEdge* MST       = (GraphEdge*)malloc(sizeof(GraphEdge) * max_edges);
    prim_node* heap      = dheap_create((size_t)n, DHEAP_DEFAULT_D, prim_cmp, prim_node);
    double*    key       = (double*)malloc(sizeof(double) * (size_t)n);
    int*       parent    = (int*)malloc(sizeof(int) * (size_t)n);
    uint8_t*   state     = (uint8_t*)calloc((size_t)n, sizeof(uint8_t));

    if (MST == NULL || heap == NULL || key == NULL || parent == NULL || state == NULL)
    {
        LOG_ERROR("Prim allocation failed (n=%d)", n);
        free(MST);
        MST = NULL;
        goto cleanup;
    }

    // 0xFF BYTES = -1: NO PARENT YET
    memset(parent, 0xFF, sizeof(int) * (size_t)n);

    for (int root = 0; root < n; root++)
    {
        if (state[root] != PRIM_UNSEEN)
        {
            continue;
        }

        // A VERTEX NOT YET IN THE FOREST STARTS A NEW TREE: A DISCONNECTED g GIVES A FOREST
        key[root]   = 0.0;
        state[root] = PRIM_FRONTIER;
        dheap_insert(heap, ((prim_node){0.0, root}), prim_cmp);

        // THE FRONTIER VERTEX CLOSEST TO THE TREE MOVES IN, WITH THE EDGE THAT BROUGHT IT
        prim_node top;
        while (dheap_pop(heap, &top, prim_cmp) == DHEAP_OK)
        {
            int u    = top.id;
            state[u] = PRIM_TREE;

            // THE ROOT OF A TREE HAS NO EDGE
            if (parent[u] >= 0)
            {
                MST[(*mst_size)++] = (GraphEdge){parent[u], u, key[u]};
            }

            for (int i = heads[u]; i < heads[u + 1]; i++)
            {
                int     v  = to[i];
                double  wv = w[i];
                uint8_t s  = state[v];

                // ONLY A LIGHTER EDGE TO A VERTEX OUTSIDE THE TREE MOVES IT
                if (s == PRIM_TREE || (s == PRIM_FRONTIER && wv >= key[v]))
                {
                    continue;
                }

                key[v]    = wv;
                parent[v] = u;

                if (s == PRIM_UNSEEN)
                {
                    state[v] = PRIM_FRONTIER;
                    dheap_insert(heap, ((prim_node){wv, v}), prim_cmp);
                }
                else
                {
                    dheap_update(heap, ((prim_node){wv, v}), prim_cmp);
                }
            }
        }
    }

    LOG_DEBUG("Prim: %d edges in the spanning forest", *mst_size);

cleanup:
    if (heap != NULL)
        dheap_free(heap);
    free(state);
    free(parent);
    free(key);
    return MST;
}

#ifdef MST_STATS
MstStats mst_stats;

void mst_stats_reset(void)
{
    memset(&mst_stats, 0, sizeof mst_stats);
}

/* One line, every count also divided by m */
void mst_stats_print(FILE* out, const char* graph, const char* variant, size_t m)
{
    const MstStats* s = &mst_stats;
    double          d = m ? (double)m : 1.0;
    fprintf(out,
            "STATS %s %s m=%zu kb_scan=%.3f kb_refills=%llu kb_refill_reads=%.3f "
            "kb_refill_finds=%.3f kb_refill_kept=%.3f kb_skipped=%llu kb_pops=%llu "
            "qk_k=%llu qk_k/m=%.4f fk_split=%.3f fk_filter_tests=%.3f fk_filter_drops=%.3f "
            "fk_sorted=%.4f fk_writes=%.3f qs_reads=%.3f qs_writes=%.3f finds=%.3f\n",
            graph, variant, m, s->kb_scan / d, s->kb_refills, s->kb_refill_reads / d,
            s->kb_refill_finds / d, s->kb_refill_kept / d, s->kb_skipped, s->kb_pops,
            s->qk_extracted, s->qk_extracted / d, s->fk_split_reads / d, s->fk_filter_tests / d,
            s->fk_filter_drops / d, s->fk_sorted / d, s->fk_writes / d, s->qs_reads / d,
            s->qs_writes / d, s->finds / d);
}
#endif
