#include "../include/Debug.h"
#include "../include/Graph.h"
#include "../include/MstParallel.h"
#include "../include/UnionFInd.h"
#include "mst_internal.h"
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Threads: pthreads on POSIX, the native Win32 API on Windows (CreateThread
 * and WaitForSingleObject), behind the same two calls of parallel_run */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <pthread.h>
#endif

/****************************************************************************************** */
/*                                  PARALLEL HYBRID (pthreads)                              */
/****************************************************************************************** */

/*
 * The hybrid with its passes over the list split among threads. Each thread
 * owns one slice of the list for the whole run, made of whole stars, so the
 * block of a star and its light edges are only ever written by one thread:
 *
 *   edges[]   slice t keeps its alive (heavy) edges compacted at its start
 *   light[]   slice t writes its light edges at the same offsets: they are
 *             at most as many as its edges, so slices never overlap. The
 *             gaps between slices are never read: a K-best star knows its
 *             start, and the heap names only the stars written
 *   heads[]   slice t writes its heads from heads_at, the number of stars
 *             in the slices before it
 *
 * Per round:
 *
 *   1. comp[x] = root of x, by vertex ranges (parallel_label_roots, uf_root):
 *      the parallel passes then never write to the union-find;
 *   2. tau from a sample, single thread;
 *   3. the filter pass of every slice, in parallel (hybrid_filter_slice);
 *   4. the heads are packed, heapified, and kb_drain runs single thread: it
 *      is the only phase that merges trees.
 *
 * Before the rounds, FKB_SEED_ROUNDS rounds of the parallel Borůvka below
 * on the same slices: they leave them without internal edges.
 *
 * parallel_run starts threads - 1 threads (pthreads, or Win32 threads on
 * Windows) and runs share 0 on the caller. A few phases per round, so starting threads costs microseconds
 * against passes of milliseconds.
 */

/* Borůvka rounds before the rounds of the parallel hybrid */
#ifndef FKB_SEED_ROUNDS
#define FKB_SEED_ROUNDS 1
#endif

#ifndef FKB_THREADS
#define FKB_THREADS 4 /* threads of graph_mst_filter_kbest_kruskal_parallel when given <= 0 */
#endif

#define PARALLEL_MAX_THREADS 64

/* The slice of the list owned by one thread: whole stars only */
typedef struct
{
    size_t start;    /* first edge of the slice in edges[] and light[]          */
    size_t alive;    /* edges still alive, compacted at edges[start ..]         */
    size_t stars;    /* stars in the slice, counted by the Borůvka scan         */
    size_t heads_at; /* hybrid: first slot of the heads of the slice in heads[] */
    size_t heads;    /* hybrid: heads written by the last filter pass           */
} 
parallel_slice;

/*
 * What every parallel phase shares: the list cut in slices, the forest as a
 * union-find, and comp[x], the root of every vertex x. During a parallel
 * phase the union-find is only read; it is written single thread, between
 * phases.
 */
typedef struct
{
    GraphEdge*      edges;
    parallel_slice* slice;
    int*            union_find;
    int*            comp;
    int             threads;
    int             n;
} parallel_state;

/* The argument of one thread: the context shared by all threads, t, and
 * the phase it runs (the Win32 entry point has no room for it) */
typedef struct
{
    void* ctx;
    int   t;
    void* (*fn)(void*);
} parallel_task;

#ifdef _WIN32

typedef HANDLE parallel_thread;

/* Win32 wants DWORD WINAPI fn(LPVOID): the phase is called from here */
static DWORD WINAPI parallel_thread_main(LPVOID arg)
{
    parallel_task* task = (parallel_task*)arg;
    task->fn(task);
    return 0;
}

/* true when the thread started */
static bool parallel_thread_start(parallel_thread* th, parallel_task* task)
{
    *th = CreateThread(NULL, 0, parallel_thread_main, task, 0, NULL);
    return *th != NULL;
}

static void parallel_thread_join(parallel_thread th)
{
    WaitForSingleObject(th, INFINITE);
    CloseHandle(th);
}

#else

typedef pthread_t parallel_thread;

/* true when the thread started */
static bool parallel_thread_start(parallel_thread* th, parallel_task* task)
{
    return pthread_create(th, NULL, task->fn, task) == 0;
}

static void parallel_thread_join(parallel_thread th)
{
    pthread_join(th, NULL);
}

#endif

/*
 * fn on `threads` threads, each with its own parallel_task, t = 0 on the
 * caller, and back when all are done. A thread that cannot start has its
 * share run on the caller: the shares are independent, the result is the
 * same.
 */
static void parallel_run(void* (*fn)(void*), void* ctx, int threads)
{
    parallel_thread tid[PARALLEL_MAX_THREADS];
    parallel_task   task[PARALLEL_MAX_THREADS];
    bool            started[PARALLEL_MAX_THREADS];

    for (int t = 0; t < threads; t++)
    {
        task[t] = (parallel_task){ctx, t, fn};
    }

    for (int t = 1; t < threads; t++)
    {
        started[t] = parallel_thread_start(&tid[t], &task[t]);
    }

    fn(&task[0]);

    for (int t = 1; t < threads; t++)
    {
        if (started[t])
        {
            parallel_thread_join(tid[t]);
        }
        else
        {
            fn(&task[t]);
        }
    }
}

/* The share [*from, *to) of thread t of count items split in equal ranges */
KB_FORCE_INLINE void parallel_thread_range(int count, int threads, int t, int* from, int* to)
{
    *from = (int)((int64_t)count * t / threads);
    *to   = (int)((int64_t)count * (t + 1) / threads);
}

/* Phase on a parallel_state: comp[x] = root of x for the vertex range of thread
 * t. uf_root only reads the union-find, so the threads never write to it */
static void* parallel_label_roots(void* arg)
{
    const parallel_task* task = (const parallel_task*)arg;
    parallel_state*      s    = (parallel_state*)task->ctx;
    const int            t    = task->t;
    int                  from, to;

    parallel_thread_range(s->n, s->threads, t, &from, &to);
    for (int x = from; x < to; x++)
    {
        s->comp[x] = uf_root(s->union_find, x);
    }
    return NULL;
}

/* Alive edges of all the slices */
static size_t parallel_alive_edges(const parallel_state* s)
{
    size_t alive = 0;
    for (int t = 0; t < s->threads; t++)
    {
        alive += s->slice[t].alive;
    }
    return alive;
}

/*
 * Cuts the list in `threads` slices of about m / threads edges, each moved
 * forward to the start of a star. A slice may end up empty (a star longer
 * than m / threads swallows the next cut): it then has no work.
 */
static void parallel_cut_slices(const GraphEdge* edges, size_t m, parallel_slice* slice,
                                int threads)
{
    size_t prev = 0;

    for (int t = 0; t < threads; t++)
    {
        size_t end = t == threads - 1 ? m : m * (size_t)(t + 1) / (size_t)threads;

        // A CUT INSIDE A STAR MOVES TO ITS END: THE STAR STAYS IN ONE SLICE
        while (end > 0 && end < m && edges[end].u == edges[end - 1].u)
        {
            end++;
        }
        if (end < prev)
        {
            end = prev;
        }

        slice[t] = (parallel_slice){.start = prev, .alive = end - prev};
        prev     = end;
    }
}

/*
 * Clamps threads (FKB_THREADS when <= 0), allocates the union-find, comp[]
 * and the slices, and cuts the list. false when an allocation fails;
 * parallel_state_free is safe either way.
 */
static bool parallel_state_init(parallel_state* s, StarEdgeList list, int n, int threads)
{
    threads = threads <= 0 ? FKB_THREADS : threads;
    threads = threads > PARALLEL_MAX_THREADS ? PARALLEL_MAX_THREADS : threads;

    *s = (parallel_state){
        .edges      = list.edges,
        .slice      = (parallel_slice*)malloc(sizeof(parallel_slice) * (size_t)threads),
        .union_find = uf_create(n),
        .comp       = (int*)malloc(sizeof(int) * (size_t)n),
        .threads    = threads,
        .n          = n,
    };

    if (s->slice == NULL || s->union_find == NULL || s->comp == NULL)
    {
        return false;
    }

    parallel_cut_slices(list.edges, list.count, s->slice, threads);
    return true;
}

static void parallel_state_free(parallel_state* s)
{
    if (s->union_find != NULL)
    {
        uf_free(s->union_find);
    }
    free(s->comp);
    free(s->slice);
}

/****************************************************************************************** */
/*                                  PARALLEL BORŮVKA (pthreads)                             */
/****************************************************************************************** */

/*
 * Borůvka on the slices of a parallel_state, used alone (graph_mst_boruvka_parallel)
 * and as the first rounds of the parallel hybrid. Every round:
 *
 *   1. comp[x] = root of x, by vertex ranges (parallel_label_roots);
 *   2. one pass per slice (boruvka_scan): an internal edge is dropped and
 *      the slice compacted, any other is a candidate for the lightest edge
 *      leaving comp[u] and comp[v], kept in the thread's own row of best[];
 *   3. by ranges of the roots (boruvka_reduce): the lightest candidate of
 *      every row, collected in row 0;
 *   4. single thread: the unions of row 0. Every component merges with at
 *      least one other, so the roots halve at least.
 *
 * One row of n per thread replaces the usual atomic write-min: on graphs
 * with hubs a large component is the target of most edges, and every thread
 * would contend for its single slot. The order (w, position) is total, so
 * the best edges form a forest even with ties. Positions are those after the
 * compaction of the round: an edge is written once, at its final slot,
 * before it becomes a candidate.
 */
typedef struct
{
    parallel_state* s;
    int*            best;   /* threads rows of n: lightest edge leaving each root, -1 = none */
    double*         best_w; /* its weight, so a compare reads no edge                       */
    int*            roots;  /* the roots of the components still alive                      */
    int             root_count;
} boruvka_ctx;

/* Allocates the rows of best[] and the roots, every vertex a root. false
 * when an allocation fails; boruvka_free is safe either way */
static bool boruvka_init(boruvka_ctx* b, parallel_state* s)
{
    size_t cells = (size_t)s->n * (size_t)s->threads;

    *b = (boruvka_ctx){
        .s          = s,
        .best       = (int*)malloc(sizeof(int) * cells),
        .best_w     = (double*)malloc(sizeof(double) * cells),
        .roots      = (int*)malloc(sizeof(int) * (size_t)s->n),
        .root_count = s->n,
    };

    if (b->best == NULL || b->best_w == NULL || b->roots == NULL)
    {
        return false;
    }

    for (int x = 0; x < s->n; x++)
    {
        b->roots[x] = x;
    }
    return true;
}

static void boruvka_free(boruvka_ctx* b)
{
    free(b->roots);
    free(b->best_w);
    free(b->best);
}

/* best[c] = edge k of weight w if it comes before best[c] in (w, k) order */
KB_FORCE_INLINE void boruvka_keep_lighter(int* best, double* best_w, int c, int k, double w)
{
    if (best[c] < 0 || w < best_w[c] || (w == best_w[c] && k < best[c]))
    {
        best[c]   = k;
        best_w[c] = w;
    }
}

/* Step 2: compaction of slice t, and its candidates in row t of best[] */
static void* boruvka_scan(void* arg)
{
    const parallel_task* task   = (const parallel_task*)arg;
    boruvka_ctx*         b      = (boruvka_ctx*)task->ctx;
    const int            t      = task->t;
    parallel_slice*      slice  = &b->s->slice[t];
    GraphEdge*           edges  = b->s->edges;
    const int*           comp   = b->s->comp;
    int*                 best   = b->best + (size_t)t * (size_t)b->s->n;
    double*              best_w = b->best_w + (size_t)t * (size_t)b->s->n;
    size_t               kept   = slice->start;
    size_t               stars  = 0;
    int                  star   = -1;

    // ONLY THE ROOTS ARE READ BACK: ONLY THEIRS ARE RESET
    for (int i = 0; i < b->root_count; i++)
    {
        best[b->roots[i]] = -1;
    }

    for (size_t k = slice->start; k < slice->start + slice->alive; k++)
    {
        GraphEdge edge = edges[k];
        int       cu   = comp[edge.u];
        int       cv   = comp[edge.v];

        // STARS ONLY SHRINK: THE COUNT OF THIS SCAN BOUNDS EVERY LATER ONE
        if (edge.u != star)
        {
            star = edge.u;
            stars++;
        }

        // INTERNAL EDGE: NEVER AGAIN
        if (cu == cv)
        {
            continue;
        }

        // COMPACT: kept <= k, AND A SLOT BELOW kept IS NEVER WRITTEN AGAIN
        edges[kept] = edge;
        boruvka_keep_lighter(best, best_w, cu, (int)kept, edge.w);
        boruvka_keep_lighter(best, best_w, cv, (int)kept, edge.w);
        kept++;
    }

    slice->alive = kept - slice->start;
    slice->stars = stars;
    return NULL;
}

/* Step 3: for the roots of thread t, the lightest candidate of every row,
 * collected in row 0 */
static void* boruvka_reduce(void* arg)
{
    const parallel_task* task = (const parallel_task*)arg;
    boruvka_ctx*         b    = (boruvka_ctx*)task->ctx;
    const int            t    = task->t;
    const size_t         n    = (size_t)b->s->n;
    int                  from, to;

    parallel_thread_range(b->root_count, b->s->threads, t, &from, &to);

    for (int i = from; i < to; i++)
    {
        int c = b->roots[i];

        for (int row = 1; row < b->s->threads; row++)
        {
            size_t at = (size_t)row * n + (size_t)c;
            if (b->best[at] >= 0)
            {
                boruvka_keep_lighter(b->best, b->best_w, c, b->best[at], b->best_w[at]);
            }
        }
    }
    return NULL;
}

/*
 * One Borůvka round: steps 1-3 in parallel, then the unions of the best
 * edges and the new roots on one thread. The slices lose their internal
 * edges. Returns the edges added to the forest: 0 when no edge leaves any
 * component.
 */
static int boruvka_round(boruvka_ctx* b, GraphEdge* MST, int* mst_size)
{
    parallel_run(parallel_label_roots, b->s, b->s->threads);
    parallel_run(boruvka_scan, b, b->s->threads);
    parallel_run(boruvka_reduce, b, b->s->threads);

    // AN EDGE BEST FOR BOTH ITS COMPONENTS IS ADDED ONCE: THE SECOND UNION FAILS
    int* union_find = b->s->union_find;
    int  merged     = 0;
    for (int i = 0; i < b->root_count; i++)
    {
        int k = b->best[b->roots[i]];
        if (k >= 0 && uf_union(union_find, b->s->edges[k].u, b->s->edges[k].v))
        {
            MST[(*mst_size)++] = b->s->edges[k];
            merged++;
        }
    }

    // THE ROOTS STILL ROOTS: THE OTHERS WERE ABSORBED
    int root_count = 0;
    for (int i = 0; i < b->root_count; i++)
    {
        if (uf_is_root(union_find, b->roots[i]))
        {
            b->roots[root_count++] = b->roots[i];
        }
    }
    b->root_count = root_count;

    return merged;
}

/****************************************************************************************** */
/*                              PARALLEL HYBRID ROUNDS (pthreads)                           */
/****************************************************************************************** */

/* The state of the hybrid rounds on top of the shared parallel_state */
typedef struct
{
    parallel_state* s;
    GraphEdge*      light; /* m: slice t writes its light edges from slice[t].start */
    kbest_star*     stars;
    kbest_head*     heads; /* n + 1: slice t writes its heads from slice[t].heads_at */
    double          tau;
} hybrid_ctx;

/* The filter pass of slice t, with the first K-best scan of its stars */
static void* hybrid_filter_slice(void* arg)
{
    const parallel_task* task  = (const parallel_task*)arg;
    hybrid_ctx*          h     = (hybrid_ctx*)task->ctx;
    const int            t     = task->t;
    parallel_state*      s     = h->s;
    parallel_slice*      slice = &s->slice[t];

    slice->heads = filter_pass_kbest_with(
        s->edges + slice->start, &slice->alive, h->light + slice->start, slice->start, h->tau,
        s->union_find, s->comp, h->stars, h->heads + slice->heads_at);
    return NULL;
}

/* tau of a round on the alive edges of every slice (filter_threshold on a
 * list made of pieces): a random alive index is mapped to its slice */
static double hybrid_sample_threshold(const parallel_state* s, size_t alive, size_t target,
                                      uint64_t* rng)
{
    if (target >= alive)
    {
        return HUGE_VAL;
    }

    sampled_weight sample[FILTER_SAMPLE];
    size_t         samples = alive < FILTER_SAMPLE ? alive : FILTER_SAMPLE;

    for (size_t i = 0; i < samples; i++)
    {
        size_t r = xorshift64(rng) % alive;
        int    t = 0;

        while (r >= s->slice[t].alive)
        {
            r -= s->slice[t].alive;
            t++;
        }

        sample[i].w = s->edges[s->slice[t].start + r].w;
    }

    return threshold_of_sample(sample, samples, alive, target);
}

/**
 * The hybrid of graph_mst_filter_kbest_kruskal, seeded by FKB_SEED_ROUNDS
 * Borůvka rounds, with its passes over the list run by `threads` pthreads
 * (FKB_THREADS when <= 0). The forest has the same weight; with ties it may
 * hold other edges. Extra memory over the sequential hybrid: n ints of
 * roots and threads * n (int, double) Borůvka candidates.
 *
 * The list is reordered in place. NULL on error or directed g.
 *
 * @author Gianluca Bianchi
 * @version 0.1.19
 */
GraphEdge* graph_mst_filter_kbest_kruskal_parallel(const Graph* g, StarEdgeList list, int* mst_size,
                                                   int threads)
{
    const size_t m = list.count;

    if (g == NULL || mst_size == NULL || g->directed || (m > 0 && list.edges == NULL))
    {
        LOG_ERROR("Kruskal needs an undirected graph and non NULL arguments");
        return NULL;
    }

    // THE STARS AND THE CANDIDATES HOLD EDGE POSITIONS IN int
    if (m > (size_t)INT_MAX)
    {
        LOG_ERROR("parallel hybrid: %zu edges, more than int positions hold", m);
        return NULL;
    }

    *mst_size = 0;

    const int      n         = g->n;
    size_t         max_edges = n > 1 ? (size_t)(n - 1) : 1;
    parallel_state s;
    boruvka_ctx    b = {0};
    hybrid_ctx     h = {
            .s     = &s,
            .light = (GraphEdge*)malloc(sizeof(GraphEdge) * (m > 0 ? m : 1)),
            .stars = kb_alloc(n),
            .heads = (kbest_head*)malloc(sizeof(kbest_head) * ((size_t)n + 1)),
    };
    GraphEdge* MST = (GraphEdge*)malloc(sizeof(GraphEdge) * max_edges);
    bool       ok  = parallel_state_init(&s, list, n, threads) && boruvka_init(&b, &s);

    if (!ok || MST == NULL || h.light == NULL || h.stars == NULL || h.heads == NULL)
    {
        LOG_ERROR("parallel hybrid allocation failed (n=%d, m=%zu, threads=%d)", n, m, s.threads);
        free(MST);
        MST = NULL;
        goto cleanup;
    }

    // BORŮVKA ROUNDS ON THE SAME SLICES: THEY LEAVE THEM WITHOUT INTERNAL EDGES
    for (int r = 0; r < FKB_SEED_ROUNDS && *mst_size < n - 1; r++)
    {
        if (boruvka_round(&b, MST, mst_size) == 0)
        {
            break;
        }
    }

    // ROOM FOR THE HEADS OF EVERY SLICE: AT MOST ONE PER STAR
    for (int t = 0, at = 0; t < s.threads; t++)
    {
        s.slice[t].heads_at = (size_t)at;
        at += (int)s.slice[t].stars;
    }

    uint64_t rng    = 88172645463325252ULL;
    size_t   target = (size_t)(FKB_TARGET * (double)n);

    while (*mst_size < n - 1)
    {
        size_t alive = parallel_alive_edges(&s);
        if (alive == 0)
        {
            break;
        }

        h.tau = hybrid_sample_threshold(&s, alive, target, &rng);

        parallel_run(parallel_label_roots, &s, s.threads);
        parallel_run(hybrid_filter_slice, &h, s.threads);

        // THE HEADS OF THE SLICES MOVE LEFT INTO ONE RUN: EVERY heads_at >= WHAT PRECEDES IT
        size_t tops = 0;
        for (int t = 0; t < s.threads; t++)
        {
            memmove(h.heads + tops, h.heads + s.slice[t].heads_at,
                    sizeof(kbest_head) * s.slice[t].heads);
            tops += s.slice[t].heads;
        }

        if (tops > 0)
        {
            kb_heapify(h.heads, tops);
            kb_drain(h.stars, h.heads, tops, h.light, s.union_find, n, MST, mst_size);
        }

        target *= 2;
    }

    LOG_DEBUG("parallel hybrid: %d edges in the spanning forest", *mst_size);

cleanup:
    boruvka_free(&b);
    parallel_state_free(&s);
    free(h.heads);
    kb_free(h.stars);
    free(h.light);
    return MST;
}

/**
 * Minimum spanning forest by Borůvka on a StarEdgeList, its passes split
 * among `threads` pthreads (FKB_THREADS when <= 0): the parallel baseline of
 * graph_mst_filter_kbest_kruskal_parallel, on the same slices.
 *
 * The list is compacted in place. NULL on error or directed g.
 *
 * @author Gianluca Bianchi
 * @version 0.1.19
 */
GraphEdge* graph_mst_boruvka_parallel(const Graph* g, StarEdgeList list, int* mst_size, int threads)
{
    const size_t m = list.count;

    if (g == NULL || mst_size == NULL || g->directed || (m > 0 && list.edges == NULL))
    {
        LOG_ERROR("Borůvka needs an undirected graph and non NULL arguments");
        return NULL;
    }

    // THE CANDIDATES HOLD EDGE POSITIONS IN int
    if (m > (size_t)INT_MAX)
    {
        LOG_ERROR("parallel Borůvka: %zu edges, more than int positions hold", m);
        return NULL;
    }

    *mst_size = 0;

    const int      n         = g->n;
    size_t         max_edges = n > 1 ? (size_t)(n - 1) : 1;
    parallel_state s;
    boruvka_ctx    b   = {0};
    GraphEdge*     MST = (GraphEdge*)malloc(sizeof(GraphEdge) * max_edges);
    bool           ok  = parallel_state_init(&s, list, n, threads) && boruvka_init(&b, &s);

    if (!ok || MST == NULL)
    {
        LOG_ERROR("parallel Borůvka allocation failed (n=%d, m=%zu, threads=%d)", n, m, s.threads);
        free(MST);
        MST = NULL;
        goto cleanup;
    }

    // UNTIL THE FOREST IS COMPLETE OR NO EDGE LEAVES ANY COMPONENT
    while (*mst_size < n - 1 && boruvka_round(&b, MST, mst_size) > 0)
    {
        // EVERY ROUND AT LEAST HALVES THE COMPONENTS
    }

    LOG_DEBUG("parallel Borůvka: %d edges in the spanning forest", *mst_size);

cleanup:
    boruvka_free(&b);
    parallel_state_free(&s);
    return MST;
}
