#include "../include/Mst.h"
#include "../include/Debug.h"
#include "../include/DHeap.h"
#include "../include/Graph.h"
#include "../include/Sorting.h"
#include "../include/UnionFInd.h"
#include "internal.h"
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
 * and the stars come either from a fresh forest or straight out of
 * filter_pass, so no internal edge is worth looking for. Every edge is
 * offered to the buffer and none is moved.
 */
KB_FORCE_INLINE int kb_scan_first(kbest_star* star, const GraphEdge* edges)
{
    const GraphEdge* star_edges = edges + star->start;
    kbest_buffer     buffer;

    buffer.len = 0;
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
    int root_u = kb_find(union_find, star_edges[0].u);

    buffer.len = 0;
    for (int i = 0; i < star->deg; i++)
    {
        const GraphEdge edge = star_edges[i];

        // ALREADY EXTRACTED: (w, v) <= THE LAST EDGE TAKEN FROM THE STAR
        if (!kb_lighter(star->last_w, star->last_v, edge.w, edge.v))
        {
            continue;
        }

        // INTERNAL EDGE: u AND v ARE IN THE SAME TREE ALREADY
        if (kb_find(union_find, edge.v) == root_u)
        {
            continue;
        }

        // COMPACT: kept <= i, SO NOTHING UNREAD IS OVERWRITTEN
        star_edges[kept] = edge;
        kb_buffer_offer(&buffer, kept, edge.w, edge.v);
        kept++;
    }

    star->deg = kept;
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
            root_u = kb_find(union_find, edge->u);
        }

        if (kb_find(union_find, edge->v) != root_u)
        {
            return true;
        }

        star->last_w = edge->w;
        star->last_v = edge->v;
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
 * Filter-Kruskal works in rounds. Each round picks a threshold tau and splits
 * the edges still alive in two:
 *   - light (w <= tau): about `target` edges, the only ones sorted and read
 *     by Kruskal in this round;
 *   - heavy (w > tau): left for the next rounds, untouched.
 * Before the split, the edges whose ends already share a tree are dropped:
 * the trees built by the earlier rounds make most of the heavy edges
 * internal, so they are never sorted at all.
 */


/*
 * Threshold tau of a round: the weight under which about `target` of the
 * `alive` edges lie. That is the quantile target / alive of their weights,
 * estimated on FILTER_SAMPLE random edges: the same fraction of the sample
 * lies below it, so tau is the sampled weight of that rank. Only that rank
 * is needed, so it is selected instead of sorting the sample.
 *
 * A wrong estimate costs time, never correctness. HUGE_VAL when the target
 * covers every alive edge: all of them are light and no sample is needed.
 */
/* The weight of rank target / alive in a sample of the alive weights */
double threshold_of_sample(sampled_weight* sample, size_t samples, size_t alive, size_t target)
{
    // RANK OF THE THRESHOLD IN THE SAMPLE: THE SAME FRACTION target / alive
    size_t rank = (size_t)((double)target / (double)alive * (double)samples);
    if (rank >= samples)
    {
        rank = samples - 1;
    }

    // QUICK_SELECT LEAVES THE ELEMENT OF THAT RANK IN ITS SORTED SLOT, sample[rank]
    QUICK_SELECT(sample, (int)samples, 0, (int)samples - 1, (int)rank);
    return sample[rank].w;
}

static double filter_threshold(const GraphEdge* edges, size_t alive, size_t target, uint64_t* rng)
{
    if (target >= alive)
    {
        return HUGE_VAL;
    }

    sampled_weight sample[FILTER_SAMPLE];
    size_t         samples = alive < FILTER_SAMPLE ? alive : FILTER_SAMPLE;

    for (size_t i = 0; i < samples; i++)
    {
        sample[i].w = edges[xorshift64(rng) % alive].w;
    }

    return threshold_of_sample(sample, samples, alive, target);
}

/*
 * One pass over the first *alive edges of the star list, in order:
 *   - an edge whose ends already share a tree is dropped: it can never join
 *     the forest, so it is never sorted;
 *   - one with w <= tau is copied to light[], to be sorted and read by Kruskal;
 *   - the others are compacted at the start of edges[], keeping their order,
 *     so the list stays grouped by source for the next round.
 * All the edges of a star share u: its root is found once per star, and the
 * pass costs one find(v) per edge. *alive becomes the number of edges kept;
 * returns the number of light edges.
 */
static size_t filter_pass(GraphEdge* edges, size_t* alive, GraphEdge* light, double tau,
                          int* union_find, const int* comp)
{
    size_t kept        = 0;
    size_t light_count = 0;
    int    current_u   = -1;
    int    root_u      = -1;

    for (size_t i = 0; i < *alive; i++)
    {
        GraphEdge edge = edges[i];

        // A NEW STAR STARTS: find(u) ONCE FOR ALL ITS EDGES
        if (edge.u != current_u)
        {
            current_u = edge.u;
            root_u    = comp ? comp[edge.u] : uf_find(union_find, edge.u);
        }

        // INTERNAL EDGE: u AND v ARE IN THE SAME TREE ALREADY
        if ((comp ? comp[edge.v] : uf_find(union_find, edge.v)) == root_u)
        {
            continue;
        }

        if (edge.w <= tau)
        {
            light[light_count++] = edge;
        }
        else
        {
            // COMPACT: kept <= i, SO NOTHING UNREAD IS OVERWRITTEN
            edges[kept++] = edge;
        }
    }

    *alive = kept;
    return light_count;
}

/* The sequential pass: the whole list, the union-find with path compression */
static size_t filter_pass_kbest(GraphEdge* edges, size_t* alive, GraphEdge* light, double tau,
                                int* union_find, const int* comp, kbest_star* stars,
                                kbest_head* heads)
{
    return filter_pass_kbest_with(edges, alive, light, 0, tau, union_find, comp, stars, heads);
}

/*
 * Starting size of the light part of a Filter-Kruskal round, in multiples
 * of n: doubled at every round. Overridable to compare it with the hybrid at
 * the same target (bench/mst_big.c)
 */
#ifndef FS_TARGET
#define FS_TARGET 2
#endif

/* Average degree below which the hybrid runs the plain full-sort Kruskal */
#ifndef FKB_SPARSE_DEGREE
#define FKB_SPARSE_DEGREE 10.0
#endif

/* Ablation only: 1 sorts the light edges of a round whole instead of lazily */
#ifndef FS_FULLSORT
#define FS_FULLSORT 0
#endif

/*
 * Filter-Kruskal in rounds on a list grouped by source. Each round picks a
 * threshold tau that leaves about `target` of the alive edges light, filters
 * the list (see filter_pass), then runs the usual Kruskal loop on the light
 * edges only, sorted lazily. The heavy edges are not touched again until the
 * next round, when the trees built meanwhile let the filter drop most of
 * them. `target` starts at FS_TARGET * n and doubles every round, so the early rounds
 * settle the forest on few edges. Every light edge weighs <= tau < every
 * edge kept, so the edges are consumed in Kruskal order.
 *
 * The list is reordered in place. NULL on error or directed g.
 */
GraphEdge* graph_mst_filter_star_kruskal(const Graph* g, StarEdgeList list, int* mst_size)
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
    size_t            capacity   = m > 0 ? m : 1;
    GraphEdge*        MST        = (GraphEdge*)malloc(sizeof(GraphEdge) * max_edges);
    GraphEdge*        light      = (GraphEdge*)malloc(sizeof(GraphEdge) * capacity);
    quick_sort_frame* frames     = (quick_sort_frame*)malloc(sizeof(quick_sort_frame) * capacity);
    int*              union_find = uf_create(g->n);
    int*              comp       = (int*)malloc(sizeof(int) * ((size_t)g->n + 1));

    if (MST == NULL || light == NULL || frames == NULL || union_find == NULL || comp == NULL)
    {
        LOG_ERROR("filter star Kruskal allocation failed (n=%d, m=%zu)", g->n, m);
        free(MST);
        MST = NULL;
        goto cleanup;
    }

    uint64_t rng    = 88172645463325252ULL;
    size_t   alive  = m;
    size_t   target = (size_t)FS_TARGET * (size_t)g->n;

    while (*mst_size < g->n - 1 && alive > 0)
    {
        double tau = filter_threshold(edges, alive, target, &rng);

#if KB_FASTFIND
        // SAME ROOT SNAPSHOT AS THE HYBRID: THE TWO SHARE AN IDENTICAL FILTER PASS
        for (int v = 0; v < g->n; v++)
        {
            comp[v] = kb_find(union_find, v);
        }
#endif
        size_t light_count =
            filter_pass(edges, &alive, light, tau, union_find, KB_FASTFIND ? comp : NULL);

#if FS_FULLSORT
        // ABLATION: THE LIGHT EDGES SORTED WHOLE, THEN READ IN ORDER (NO LAZINESS)
        if (light_count > 0)
        {
            QUICK_SORT(light, (int)light_count, 0, (int)light_count - 1);
            for (size_t i = 0; i < light_count && *mst_size < g->n - 1; i++)
            {
                if (uf_union(union_find, light[i].u, light[i].v))
                {
                    MST[(*mst_size)++] = light[i];
                }
            }
        }
        target *= 2;
        continue;
#endif

        // THE LIGHT EDGES COME OUT BY WEIGHT, SORTED ONLY AS FAR AS THE FOREST NEEDS
        quick_sort_iter sorting;
        if (light_count > 0 && QUICK_SORT_ITER_INIT(&sorting, light, (int)light_count, frames))
        {
            GraphEdge* min_edge;

            while (*mst_size < g->n - 1 && (min_edge = QUICK_SORT_STEP(&sorting, light)) != NULL)
            {
                // A merge happens only if u and v were in different trees: no cycle
                if (uf_union(union_find, min_edge->u, min_edge->v))
                {
                    MST[(*mst_size)++] = *min_edge;
                }
            }
        }

        target *= 2;
    }

    LOG_DEBUG("filter star Kruskal: %d edges in the spanning forest", *mst_size);

cleanup:
    if (union_find != NULL)
        uf_free(union_find);
    free(comp);
    free(frames);
    free(light);
    return MST;
}


/*
 * One Borůvka round before the hybrid rounds: 1 = on (bench/mst_big.c
 * compares the two through BIGFLAGS)
 */
#ifndef FKB_BORUVKA
#define FKB_BORUVKA 0
#endif

/* (w, index) order of the edges of the list: total, so every vertex picks
 * one lightest edge and the picks of all vertices form a forest */
KB_FORCE_INLINE bool boruvka_lighter(const GraphEdge* edges, size_t a, size_t b)
{
    return edges[a].w < edges[b].w || (edges[a].w == edges[b].w && a < b);
}

#if FKB_BORUVKA
/*
 * One Borůvka round on the list, with no contracted graph: the lightest
 * edge of every vertex belongs to the MST (cut property), so all of them go
 * to the forest and to the union-find at once. One pass over the list, then
 * n unions. Every vertex leaves the round in a tree of >= 2 vertices (unless
 * it is isolated), so at least half of the trees are merged before the first
 * filter_pass, and that pass drops every edge they made internal.
 *
 * lightest is scratch of n entries. The list is only read.
 */
static void boruvka_seed(const GraphEdge* edges, size_t m, int n, int* lightest, int* union_find,
                         GraphEdge* MST, int* mst_size)
{
    // -1: NO EDGE SEEN YET
    memset(lightest, 0xFF, sizeof(int) * (size_t)n);

    for (size_t k = 0; k < m; k++)
    {
        int u = edges[k].u, v = edges[k].v;

        if (lightest[u] < 0 || boruvka_lighter(edges, k, (size_t)lightest[u]))
        {
            lightest[u] = (int)k;
        }
        if (lightest[v] < 0 || boruvka_lighter(edges, k, (size_t)lightest[v]))
        {
            lightest[v] = (int)k;
        }
    }

    // AN EDGE PICKED BY BOTH ITS ENDS IS ADDED ONCE: THE SECOND UNION FAILS
    for (int x = 0; x < n; x++)
    {
        if (lightest[x] >= 0 && uf_union(union_find, edges[lightest[x]].u, edges[lightest[x]].v))
        {
            MST[(*mst_size)++] = edges[lightest[x]];
        }
    }
}
#endif

/**

 * Hybrid of Filter-Kruskal and K-best. The rounds are those of
 * graph_mst_filter_star_kruskal: a global threshold tau from a sample, one
 * filter_pass that drops the internal edges, moves the light ones (w <= tau)
 * to a buffer and compacts the heavy ones in place. The light buffer comes
 * out of the pass still grouped by source, so it is a StarEdgeList itself:
 * K-best reads it (one scan per star, a heap of heads) instead of a global
 * lazy quicksort. Every light edge weighs <= tau < every heavy one, so the
 * rounds consume the edges in Kruskal order. `target` starts at FKB_TARGET * n
 * and doubles every round.
 *
 * The list is reordered in place. NULL on error or directed g.
 * 
 * @author Gianluca Bianchi
 * @version 0.1.17
 */
GraphEdge* graph_mst_filter_kbest_kruskal(const Graph* g, StarEdgeList list, int* mst_size)
{
    GraphEdge* const edges = list.edges;
    const size_t     m     = list.count;

    if (g == NULL || edges == NULL || mst_size == NULL || g->directed)
    {
        LOG_ERROR("Kruskal needs an undirected graph and non NULL arguments");
        return NULL;
    }

    // SPARSE GRAPH: ALMOST EVERY EDGE READ JOINS THE FOREST, NONE BECOMES INTERNAL
    // IN BULK, SO ROUNDS AND STARS ARE PURE OVERHEAD: ONE SORT AND KRUSKAL
    if (g->n > 0 && 2.0 * (double)m < FKB_SPARSE_DEGREE * (double)g->n)
    {
        return graph_mst_kruskal(g, star_as_edge_list(list), mst_size);
    }

    *mst_size = 0;

    size_t      max_edges  = g->n > 1 ? (size_t)(g->n - 1) : 1;
    GraphEdge*  MST        = (GraphEdge*)malloc(sizeof(GraphEdge) * max_edges);
    GraphEdge*  light      = (GraphEdge*)malloc(sizeof(GraphEdge) * (m > 0 ? m : 1));
    kbest_head* init       = (kbest_head*)malloc(sizeof(kbest_head) * ((size_t)g->n + 1));
    int*        union_find = uf_create(g->n);
    kbest_star* stars      = kb_alloc(g->n);
    int*        comp       = (int*)malloc(sizeof(int) * ((size_t)g->n + 1));

    if (MST == NULL || light == NULL || init == NULL || union_find == NULL || stars == NULL ||
        comp == NULL)
    {
        LOG_ERROR("filter K-best Kruskal allocation failed (n=%d, m=%zu)", g->n, m);
        free(MST);
        MST = NULL;
        goto cleanup;
    }

    uint64_t rng    = 88172645463325252ULL;
    size_t   alive  = m;
    size_t   target = (size_t)(FKB_TARGET * (double)g->n);

#if FKB_BORUVKA
    // THE HEADS ARRAY IS FREE UNTIL THE FIRST ROUND: n ints OF SCRATCH FOR THE PICKS
    boruvka_seed(edges, m, g->n, (int*)(void*)init, union_find, MST, mst_size);
#endif

    while (*mst_size < g->n - 1 && alive > 0)
    {
        double tau = filter_threshold(edges, alive, target, &rng);

        // THE LIGHT EDGES ARE STILL GROUPED BY SOURCE: K-BEST READS THEM AS STARS,
        // LOADED BY THE FILTER PASS ITSELF
#if KB_FASTFIND
        // ROOT SNAPSHOT: NO MERGE HAPPENS DURING THE PASS, SO comp[v] STAYS EXACT
        // AND THE INTERNAL TEST IS ONE LOAD INSTEAD OF A WALK
        for (int v = 0; v < g->n; v++)
        {
            comp[v] = kb_find(union_find, v);
        }
#endif
        size_t tops =
            filter_pass_kbest(edges, &alive, light, tau, union_find, KB_FASTFIND ? comp : NULL,
                              stars, init);

        if (tops > 0)
        {
            kb_heapify(init, tops);
            if (!kb_drain(stars, init, tops, light, union_find, g->n, MST, mst_size))
            {
                free(MST);
                MST = NULL;
                goto cleanup;
            }
        }

        target *= 2;
    }

    LOG_DEBUG("filter K-best Kruskal: %d edges in the spanning forest", *mst_size);

cleanup:
    if (union_find != NULL)
        uf_free(union_find);
    free(stars);
    free(init);
    free(light);
    free(comp);
    return MST;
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
 * Prim (Jarnik-Prim) with an indexed d-ary heap and decrease-key, on the
 * adjacency of g: the textbook O(m log n) baseline the Kruskal variants are
 * measured against.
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

/* Working arrays of one Prim run, n entries each */
typedef struct
{
    prim_node* heap;
    double*    key;
    int*       parent;
    uint8_t*   state;
} prim_state;

static inline __attribute__((always_inline)) void prim_with(const Graph* g, prim_state* p,
                                                             GraphEdge* MST, int* mst_size,
                                                             IterOutFn expand, IterNextFn next)
{
    for (int root = 0; root < g->n; root++)
    {
        if (p->state[root] != PRIM_UNSEEN)
        {
            continue;
        }

        // A VERTEX NOT YET IN THE FOREST STARTS A NEW TREE: A DISCONNECTED g GIVES A FOREST
        p->key[root]   = 0.0;
        p->state[root] = PRIM_FRONTIER;
        dheap_insert(p->heap, ((prim_node){0.0, root}), prim_cmp);

        // THE FRONTIER VERTEX CLOSEST TO THE TREE MOVES IN, WITH THE EDGE THAT BROUGHT IT
        prim_node top;
        while (dheap_pop(p->heap, &top, prim_cmp) == DHEAP_OK)
        {
            int u       = top.id;
            p->state[u] = PRIM_TREE;

            // THE ROOT OF A TREE HAS NO EDGE
            if (p->parent[u] >= 0)
            {
                MST[(*mst_size)++] = (GraphEdge){p->parent[u], u, p->key[u]};
            }

            GraphIter it;
            expand(g, u, &it);

            int    v;
            double w;
            while (next(&it, &v, &w))
            {
                uint8_t s = p->state[v];

                // ONLY A LIGHTER EDGE TO A VERTEX OUTSIDE THE TREE MOVES IT
                if (s == PRIM_TREE || (s == PRIM_FRONTIER && w >= p->key[v]))
                {
                    continue;
                }

                p->key[v]    = w;
                p->parent[v] = u;

                if (s == PRIM_UNSEEN)
                {
                    p->state[v] = PRIM_FRONTIER;
                    dheap_insert(p->heap, ((prim_node){w, v}), prim_cmp);
                }
                else
                {
                    dheap_update(p->heap, ((prim_node){w, v}), prim_cmp);
                }
            }
        }
    }
}

/* Star instance: the CSR iterators are inline constants, no call per arc */
static void prim_star(const Graph* g, prim_state* p, GraphEdge* MST, int* mst_size)
{
    prim_with(g, p, MST, mst_size, star_iter_out, star_iter_next);
}

/**
 * Minimum spanning forest of an undirected g by Prim, on its adjacency.
 * Fastest on a GRAPH_STAR graph; any other representation goes through its
 * vtable, one indirect call per arc. Returns a malloc'd array of the forest
 * edges, *mst_size receives its length. NULL on error or directed g.
 *
 * @author Gianluca Bianchi
 * @version 0.1.18
 */
GraphEdge* graph_mst_prim(const Graph* g, int* mst_size)
{
    if (g == NULL || mst_size == NULL || g->directed)
    {
        LOG_ERROR("Prim needs an undirected graph and non NULL arguments");
        return NULL;
    }

    *mst_size = 0;

    const int  n         = g->n;
    size_t     max_edges = n > 1 ? (size_t)(n - 1) : 1;
    GraphEdge* MST       = (GraphEdge*)malloc(sizeof(GraphEdge) * max_edges);
    prim_state p         = {
        .heap   = dheap_create((size_t)n, DHEAP_DEFAULT_D, prim_cmp, prim_node),
        .key    = (double*)malloc(sizeof(double) * (size_t)n),
        .parent = (int*)malloc(sizeof(int) * (size_t)n),
        .state  = (uint8_t*)calloc((size_t)n, sizeof(uint8_t)),
    };

    if (MST == NULL || p.heap == NULL || p.key == NULL || p.parent == NULL || p.state == NULL)
    {
        LOG_ERROR("Prim allocation failed (n=%d)", n);
        free(MST);
        MST = NULL;
        goto cleanup;
    }

    // 0xFF BYTES = -1: NO PARENT YET
    memset(p.parent, 0xFF, sizeof(int) * (size_t)n);

    // DISPATCH: ONCE PER CALL, NEVER PER ARC
    if (g->repr == GRAPH_STAR)
    {
        prim_star(g, &p, MST, mst_size);
    }
    else
    {
        prim_with(g, &p, MST, mst_size, g->ops->iter_out, g->ops->iter_next);
    }

    LOG_DEBUG("Prim: %d edges in the spanning forest", *mst_size);

cleanup:
    if (p.heap != NULL)
        dheap_free(p.heap);
    free(p.state);
    free(p.parent);
    free(p.key);
    return MST;
}
