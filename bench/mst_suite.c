/*
 * MST suite: every CPU Kruskal variant, and Prim with a d-ary heap, on graphs with precise, named
 * characteristics, each result checked against the full-sort Kruskal
 * (forest size and weight).
 *
 *   make suite                       build at -O2 and run everything
 *   bin/mst_suite [filter] [runs]    only the cases whose name contains filter
 *
 * Families:
 *
 *   uniform    G(n, m): uniform endpoints, uniform weights. The baseline,
 *              and the worst case for structure-aware ideas.
 *   sbm        stochastic block model: blocks of equal size, most edges
 *              inside a block. "light-in": in-block edges weigh U(0, .5],
 *              bridges U(.5, 1], so the forest grows inside the communities
 *              first, as on real weighted social graphs.
 *   powerlaw   Chung-Lu: expected degree of vertex i ~ (i + 1)^(-1/(g-1)),
 *              a few huge hubs and a long tail.
 *   geometric  random points in the unit square, an edge between points
 *              closer than r, weight = distance: road-like, planar-ish,
 *              strongly local.
 *   ties       uniform graph with integer weights 1..100: many ties, a test
 *              for the (w, v) threshold of K-best.
 *   edge       tiny correctness cases: disconnected, isolated vertices,
 *              all weights equal, a single vertex.
 *   lollipop   a random graph with a path of n/2 vertices attached
 *              (Osipov, Sanders, Singler 2009): the forest needs heavy edges.
 *   badprim    weights falling with the lower endpoint: one decrease-key
 *              per edge for Prim, nothing to filter for Filter-Kruskal
 *              (Moret, Shapiro 1994).
 *   jsbm       block model with Jaccard weights (bench/jaccard.h): blocks of
 *              100, light edges inside communities, heavy bridges. The
 *              profile of the real social graphs, at any size.
 *   real       DOT and binary files of res/ and res/mst/
 *              (tools/fetch_mst_graphs.sh), skipped when missing.
 *
 * MST_CSV=<file> appends every run to a CSV (bench/record.h); when prim runs,
 * the CSR build it is given for free is timed once as the pseudo variant
 * "prim-csr".
 *
 * The edge list is restored outside the timer. Multi-edges may appear in the
 * random families: they do not change the forest weight.
 */
#define _POSIX_C_SOURCE 199309L /* clock_gettime under -std=c11 */
#include "../include/Graph.h"
#include "../include/Importer.h"
#include "../include/Mst.h"
#include "jaccard.h"
#include "record.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---- utilities ------------------------------------------------------------ */

static uint64_t rng_state = 88172645463325252ULL;

static uint64_t rnd(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return rng_state;
}

/* Uniform in (0, 1]: never 0, which means "no edge" in this library */
static double rnd_unit(void)
{
    return ((double)(rnd() >> 11) + 1.0) / 9007199254740992.0;
}

static int rnd_int(int n)
{
    return (int)(rnd() % (uint64_t)n);
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec / 1e6;
}

/* Growable edge buffer for the generators */
typedef struct
{
    GraphEdge* e;
    size_t     m, cap;
} Edges;

static void push(Edges* b, int u, int v, double w)
{
    if (b->m == b->cap)
    {
        b->cap = b->cap ? 2 * b->cap : 1024;
        b->e   = realloc(b->e, sizeof(GraphEdge) * b->cap);
        if (!b->e)
        {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
    }
    b->e[b->m++] = (GraphEdge){u, v, w};
}

static Graph* build(int n, Edges* b)
{
    Graph* g = graph_from_edges(n, false, b->e, b->m, GRAPH_STAR);
    free(b->e);
    return g;
}

/* ---- generators --------------------------------------------------------------- */

static Graph* gen_uniform(int n, double deg)
{
    Edges  b = {0};
    size_t m = (size_t)(n * deg / 2);
    for (size_t i = 0; i < m; i++)
    {
        int u = rnd_int(n), v;
        do
            v = rnd_int(n);
        while (v == u);
        push(&b, u, v, rnd_unit());
    }
    return build(n, &b);
}

static Graph* gen_complete(int n)
{
    Edges b = {0};
    for (int u = 0; u < n; u++)
        for (int v = u + 1; v < n; v++)
            push(&b, u, v, rnd_unit());
    return build(n, &b);
}

/* blocks of n / k vertices; deg_in edges per vertex inside its block on
 * average, deg_out towards other blocks */
static Graph* gen_sbm(int n, int k, double deg_in, double deg_out, bool light_in)
{
    Edges  b    = {0};
    int    size = n / k;
    size_t m_in = (size_t)(n * deg_in / 2), m_out = (size_t)(n * deg_out / 2);

    for (size_t i = 0; i < m_in; i++)
    {
        int base = rnd_int(k) * size, u = base + rnd_int(size), v;
        do
            v = base + rnd_int(size);
        while (v == u);
        push(&b, u, v, light_in ? 0.5 * rnd_unit() : rnd_unit());
    }
    for (size_t i = 0; i < m_out; i++)
    {
        int u = rnd_int(n), v;
        do
            v = rnd_int(n);
        while (v / size == u / size);
        push(&b, u, v, light_in ? 0.5 + 0.5 * rnd_unit() : rnd_unit());
    }
    return build(n, &b);
}

/* Block model with blocks of `size` vertices, weighted by the Jaccard
 * distance of the neighborhoods (duplicates merged) */
static Graph* gen_sbm_jaccard(int n, int size, double deg_in, double deg_out)
{
    Edges  b    = {0};
    int    k    = n / size;
    size_t m_in = (size_t)(n * deg_in / 2), m_out = (size_t)(n * deg_out / 2);

    for (size_t i = 0; i < m_in; i++)
    {
        int base = rnd_int(k) * size, u = base + rnd_int(size), v;
        do
            v = base + rnd_int(size);
        while (v == u);
        push(&b, u, v, 1.0);
    }
    for (size_t i = 0; i < m_out; i++)
    {
        int u = rnd_int(n), v;
        do
            v = rnd_int(n);
        while (v / size == u / size);
        push(&b, u, v, 1.0);
    }

    size_t     m;
    GraphEdge* w = jaccard_weights(n, b.e, b.m, &m);
    free(b.e);
    if (!w)
        return NULL;
    Graph* g = graph_from_edges(n, false, w, m, GRAPH_STAR);
    free(w);
    return g;
}

/* Chung-Lu: endpoints drawn proportionally to theta_i = (i + 1)^(-1/(gamma-1)) */
static Graph* gen_powerlaw(int n, double deg, double gamma)
{
    double* cum = malloc(sizeof(double) * (size_t)n);
    double  acc = 0;
    for (int i = 0; i < n; i++)
        cum[i] = acc += pow(i + 1.0, -1.0 / (gamma - 1.0));

    Edges  b = {0};
    size_t m = (size_t)(n * deg / 2);
    for (size_t i = 0; i < m; i++)
    {
        int ends[2];
        for (int j = 0; j < 2; j++)
        {
            double x  = rnd_unit() * acc;
            int    lo = 0, hi = n - 1;
            while (lo < hi)
            {
                int mid = (lo + hi) / 2;
                if (cum[mid] < x)
                    lo = mid + 1;
                else
                    hi = mid;
            }
            ends[j] = lo;
        }
        if (ends[0] != ends[1])
            push(&b, ends[0], ends[1], rnd_unit());
    }
    free(cum);
    return build(n, &b);
}

/* Random geometric graph on a grid of cells of side r, weight = distance */
static Graph* gen_geometric(int n, double deg)
{
    double  r     = sqrt(deg / (n * 3.14159265358979323846));
    int     cells = (int)(1.0 / r);
    double *x = malloc(sizeof(double) * (size_t)n), *y = malloc(sizeof(double) * (size_t)n);
    int *   head = malloc(sizeof(int) * (size_t)cells * cells), *next = malloc(sizeof(int) * (size_t)n);
    for (int c = 0; c < cells * cells; c++)
        head[c] = -1;
    for (int i = 0; i < n; i++)
    {
        x[i]   = rnd_unit();
        y[i]   = rnd_unit();
        int cx = (int)(x[i] * cells) % cells, cy = (int)(y[i] * cells) % cells;
        next[i]               = head[cy * cells + cx];
        head[cy * cells + cx] = i;
    }

    Edges b = {0};
    for (int i = 0; i < n; i++)
    {
        int cx = (int)(x[i] * cells) % cells, cy = (int)(y[i] * cells) % cells;
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++)
            {
                int nx = cx + dx, ny = cy + dy;
                if (nx < 0 || ny < 0 || nx >= cells || ny >= cells)
                    continue;
                for (int j = head[ny * cells + nx]; j >= 0; j = next[j])
                {
                    if (j <= i)
                        continue;
                    double d = hypot(x[i] - x[j], y[i] - y[j]);
                    if (d < r)
                        push(&b, i, j, d > 0 ? d : 1e-12);
                }
            }
    }
    free(x), free(y), free(head), free(next);
    return build(n, &b);
}

static Graph* gen_ties(int n, double deg, int max_w)
{
    Edges  b = {0};
    size_t m = (size_t)(n * deg / 2);
    for (size_t i = 0; i < m; i++)
    {
        int u = rnd_int(n), v;
        do
            v = rnd_int(n);
        while (v == u);
        push(&b, u, v, 1 + rnd_int(max_w));
    }
    return build(n, &b);
}

/* Lollipop (Osipov, Sanders, Singler 2009): a G(n/2, m) random graph with
 * random weights and a path of n/2 vertices hung from one of its vertices.
 * The forest needs every path edge, about half of them among the heavier
 * edges, so stopping early never pays */
static Graph* gen_lollipop(int n, double deg)
{
    Edges  b    = {0};
    int    half = n / 2;
    size_t m    = (size_t)(half * deg / 2);
    for (size_t i = 0; i < m; i++)
    {
        int u = rnd_int(half), v;
        do
            v = rnd_int(half);
        while (v == u);
        push(&b, u, v, rnd_unit());
    }
    push(&b, rnd_int(half), half, rnd_unit());
    for (int u = half; u < n - 1; u++)
        push(&b, u, u + 1, rnd_unit());
    return build(n, &b);
}

/* Bad for Jarnik-Prim and filtering (Moret, Shapiro 1994, as used by
 * Osipov, Sanders, Singler): random edges plus the path 0-1-...-n-1, weight
 * decreasing in the lower endpoint, w(u, v) = (n - u) n + (v - u). Prim from
 * vertex 0 takes the vertices in order and every new vertex lowers the key
 * of all its larger neighbours: one decrease-key per edge. In Kruskal order
 * the lower endpoint of a heavy edge is never in a tree yet, so the filter
 * drops nothing. Weights are distinct integers, exact in a double */
static Graph* gen_bad_prim(int n, double deg)
{
    Edges  b = {0};
    size_t m = (size_t)(n * deg / 2);
    for (int u = 0; u < n - 1; u++)
        push(&b, u, u + 1, (double)(n - u) * n + 1);
    for (size_t i = 0; i < m; i++)
    {
        int u = rnd_int(n), v;
        do
            v = rnd_int(n);
        while (v == u);
        if (u > v)
        {
            int t = u;
            u     = v;
            v     = t;
        }
        if (v != u + 1)
            push(&b, u, v, (double)(n - u) * n + (v - u));
    }
    return build(n, &b);
}

/* Weights local to a vertex: w(u, v) = base(owner) + eps * noise, with
 * u < v (u is the source of the star holding the edge). The owner is u in
 * modes 0 and 1, v in mode 2; base is random per vertex in modes 0 and 2,
 * falling with the vertex id in mode 1 (the order of badprim, without its
 * path). Mode 3: w = max(base(u), base(v)) + eps * noise, base random,
 * the model of HDBSCAN's mutual reachability. eps = 0: every edge of a vertex weighs the same; large eps: the
 * weights are random */
static Graph* gen_local(int n, double deg, double eps, int mode)
{
    Edges   b    = {0};
    size_t  m    = (size_t)(n * deg / 2);
    double* base = malloc(sizeof(double) * (size_t)n);
    for (int u = 0; u < n; u++)
        base[u] = mode == 1 ? (double)(n - u) / n : rnd_unit();
    for (size_t i = 0; i < m; i++)
    {
        int u = rnd_int(n), v;
        do
            v = rnd_int(n);
        while (v == u);
        if (u > v)
        {
            int t = u;
            u     = v;
            v     = t;
        }
        double c = mode == 3 ? (base[u] > base[v] ? base[u] : base[v]) : base[mode == 2 ? v : u];
        push(&b, u, v, c + eps * rnd_unit());
    }
    free(base);
    return build(n, &b);
}

/* The graph HDBSCAN builds its tree on: n points in the unit square, in
 * 20 Gaussian blobs of spreads from 0.002 to 0.05 plus 20% uniform noise;
 * the k nearest neighbours of every point (a grid finds them), symmetrised;
 * weight = mutual reachability, max(core(u), core(v), d(u, v)), with
 * core(u) the distance to the minpts-th neighbour of u */
static Graph* gen_hdbscan(int n, int k, int minpts)
{
    const int blobs = 20;
    double    cx[20], cy[20], sd[20];
    for (int c = 0; c < blobs; c++)
    {
        cx[c] = 0.1 + 0.8 * rnd_unit();
        cy[c] = 0.1 + 0.8 * rnd_unit();
        sd[c] = 0.002 * pow(25.0, rnd_unit()); // 0.002 .. 0.05, log-uniform
    }
    double *x = malloc(sizeof(double) * (size_t)n), *y = malloc(sizeof(double) * (size_t)n);
    for (int i = 0; i < n; i++)
    {
        if (rnd_unit() < 0.2)
        {
            x[i] = rnd_unit();
            y[i] = rnd_unit();
            continue;
        }
        int    c = rnd_int(blobs);
        double r = sqrt(-2.0 * log(1.0 - rnd_unit())), a = 2.0 * 3.14159265358979323846 * rnd_unit();
        x[i]     = fmin(1.0, fmax(0.0, cx[c] + sd[c] * r * cos(a)));
        y[i]     = fmin(1.0, fmax(0.0, cy[c] + sd[c] * r * sin(a)));
    }

    // GRID OF ~4 POINTS PER CELL
    int  cells = (int)sqrt(n / 4.0);
    if (cells < 1)
        cells = 1;
    int *head = malloc(sizeof(int) * (size_t)cells * cells), *next = malloc(sizeof(int) * (size_t)n);
    for (int c = 0; c < cells * cells; c++)
        head[c] = -1;
    for (int i = 0; i < n; i++)
    {
        int gx = (int)(x[i] * cells), gy = (int)(y[i] * cells);
        gx = gx >= cells ? cells - 1 : gx, gy = gy >= cells ? cells - 1 : gy;
        next[i]               = head[gy * cells + gx];
        head[gy * cells + gx] = i;
    }

    // k NEAREST NEIGHBOURS: RINGS OF CELLS UNTIL THE RING IS FARTHER THAN THE k-th
    int*    nb = malloc(sizeof(int) * (size_t)n * k);
    double* nd = malloc(sizeof(double) * (size_t)n * k);
    for (int i = 0; i < n; i++)
    {
        int*    bi = nb + (size_t)i * k;
        double* di = nd + (size_t)i * k;
        int     found = 0;
        int     gx = (int)(x[i] * cells), gy = (int)(y[i] * cells);
        gx = gx >= cells ? cells - 1 : gx, gy = gy >= cells ? cells - 1 : gy;
        for (int ring = 0; ring <= cells; ring++)
        {
            if (found == k && (ring - 1) / (double)cells > di[k - 1])
                break;
            for (int dy = -ring; dy <= ring; dy++)
                for (int dx = -ring; dx <= ring; dx++)
                {
                    if (abs(dx) != ring && abs(dy) != ring)
                        continue;
                    int qx = gx + dx, qy = gy + dy;
                    if (qx < 0 || qy < 0 || qx >= cells || qy >= cells)
                        continue;
                    for (int j = head[qy * cells + qx]; j >= 0; j = next[j])
                    {
                        if (j == i)
                            continue;
                        double d = hypot(x[i] - x[j], y[i] - y[j]);
                        if (found == k && d >= di[k - 1])
                            continue;
                        int at = found < k ? found++ : k - 1;
                        while (at > 0 && di[at - 1] > d)
                        {
                            di[at] = di[at - 1];
                            bi[at] = bi[at - 1];
                            at--;
                        }
                        di[at] = d;
                        bi[at] = j;
                    }
                }
        }
    }

    Edges b = {0};
    for (int i = 0; i < n; i++)
        for (int t = 0; t < k; t++)
        {
            int j = nb[(size_t)i * k + t];
            // AN EDGE IN BOTH LISTS IS PUSHED ONCE, BY ITS SMALLER END
            bool mutual = false;
            for (int s2 = 0; s2 < k && !mutual; s2++)
                mutual = nb[(size_t)j * k + s2] == i;
            if (mutual && j < i)
                continue;
            double d  = nd[(size_t)i * k + t];
            double ci = nd[(size_t)i * k + minpts - 1], cj = nd[(size_t)j * k + minpts - 1];
            double w  = fmax(d, fmax(ci, cj));
            push(&b, i, j, w > 0 ? w : 1e-12);
        }
    free(x), free(y), free(head), free(next), free(nb), free(nd);
    return build(n, &b);
}

/* Two cliques of 6 with no edge between them, plus 3 isolated vertices */
static Graph* gen_disconnected(void)
{
    Edges b = {0};
    for (int c = 0; c < 2; c++)
        for (int u = 0; u < 6; u++)
            for (int v = u + 1; v < 6; v++)
                push(&b, 6 * c + u, 6 * c + v, 1 + rnd_int(5));
    return build(15, &b);
}

/* Complete graph on 30 vertices, every weight 1: ties only */
static Graph* gen_all_equal(void)
{
    Edges b = {0};
    for (int u = 0; u < 30; u++)
        for (int v = u + 1; v < 30; v++)
            push(&b, u, v, 1.0);
    return build(30, &b);
}

/* A path where the last vertex has no star (all its neighbors are smaller) */
static Graph* gen_path(void)
{
    Edges b = {0};
    for (int u = 0; u < 99; u++)
        push(&b, u, u + 1, rnd_unit());
    return build(100, &b);
}

/* ---- variants --------------------------------------------------------------- */

typedef GraphEdge* (*mst_fn)(const Graph*, StarEdgeList, int*);

static GraphEdge* run_kruskal(const Graph* g, StarEdgeList l, int* s)
{
    return graph_mst_kruskal(g, star_as_edge_list(l), s);
}
static GraphEdge* run_quick(const Graph* g, StarEdgeList l, int* s)
{
    return graph_mst_quick_kruskal(g, star_as_edge_list(l), s);
}

/* Prim reads the adjacency of g (every case is a GRAPH_STAR graph), given
 * for free */
static GraphEdge* run_prim(const Graph* g, StarEdgeList l, int* s)
{
    (void)l;
    return graph_mst_prim(g, s);
}

static const struct
{
    const char* name;
    mst_fn      fn;
} VARIANTS[] = {
    {"kruskal", run_kruskal},
    {"quick", run_quick},
    {"q-star", graph_mst_quick_star_kruskal},
    {"filter", graph_mst_filter_star_kruskal},
    {"kbest", graph_mst_kbest_star_kruskal},
    {"prim", run_prim},
};
enum
{
    N_VARIANTS = sizeof(VARIANTS) / sizeof(VARIANTS[0])
};

/* ---- cases ------------------------------------------------------------------ */

typedef struct
{
    const char* name;
    const char* what;
    Graph* (*make)(const void* arg);
    const void* arg;
} Case;

typedef struct
{
    int    n, k;
    double a, b, c;
    bool   flag;
} Params;

#define P(...) (&(const Params){__VA_ARGS__})

static Graph* mk_uniform(const void* p)
{
    const Params* q = p;
    return gen_uniform(q->n, q->a);
}
static Graph* mk_complete(const void* p)
{
    return gen_complete(((const Params*)p)->n);
}
static Graph* mk_sbm(const void* p)
{
    const Params* q = p;
    return gen_sbm(q->n, q->k, q->a, q->b, q->flag);
}
static Graph* mk_powerlaw(const void* p)
{
    const Params* q = p;
    return gen_powerlaw(q->n, q->a, q->b);
}
static Graph* mk_geometric(const void* p)
{
    const Params* q = p;
    return gen_geometric(q->n, q->a);
}
static Graph* mk_ties(const void* p)
{
    const Params* q = p;
    return gen_ties(q->n, q->a, q->k);
}
static Graph* mk_lollipop(const void* p)
{
    const Params* q = p;
    return gen_lollipop(q->n, q->a);
}
static Graph* mk_bad_prim(const void* p)
{
    const Params* q = p;
    return gen_bad_prim(q->n, q->a);
}
static Graph* mk_local(const void* p)
{
    const Params* q = p;
    return gen_local(q->n, q->a, q->b, q->k);
}
static Graph* mk_hdbscan(const void* p)
{
    const Params* q = p;
    return gen_hdbscan(q->n, q->k, (int)q->a);
}
static Graph* mk_dot(const void* p)
{
    return graph_import_dot((const char*)p, GRAPH_STAR);
}
static Graph* mk_bin(const void* p)
{
    int        n;
    size_t     m;
    GraphEdge* e = bin_read((const char*)p, &n, &m);
    if (!e)
        return NULL;
    Graph* g = graph_from_edges(n, false, e, m, GRAPH_STAR);
    free(e);
    return g;
}
static Graph* mk_jsbm(const void* p)
{
    const Params* q = p;
    return gen_sbm_jaccard(q->n, q->k, q->a, q->b);
}
static Graph* mk_disconnected(const void* p)
{
    (void)p;
    return gen_disconnected();
}
static Graph* mk_all_equal(const void* p)
{
    (void)p;
    return gen_all_equal();
}
static Graph* mk_path(const void* p)
{
    (void)p;
    return gen_path();
}

static const Case CASES[] = {
    {"edge/disconnected", "2 cliques + 3 isolated", mk_disconnected, NULL},
    {"edge/all-equal", "K30, every w = 1", mk_all_equal, NULL},
    {"edge/path", "path, last vertex starless", mk_path, NULL},

    {"uniform/dense", "n 4k, deg 1000", mk_uniform, P(.n = 4000, .a = 1000)},
    {"uniform/complete", "K2000", mk_complete, P(.n = 2000)},
    {"uniform/mid", "n 10k, deg 100", mk_uniform, P(.n = 10000, .a = 100)},
    {"uniform/sparse", "n 1M, deg 16", mk_uniform, P(.n = 1000000, .a = 16)},

    {"sbm/dense", "n 4k, 16 blocks, in 400 out 10", mk_sbm, P(.n = 4000, .k = 16, .a = 400, .b = 10)},
    {"sbm/dense-light-in", "same, light in-block", mk_sbm, P(.n = 4000, .k = 16, .a = 400, .b = 10, .flag = true)},
    {"sbm/sparse", "n 200k, blocks of 100, in 12 out 2", mk_sbm, P(.n = 200000, .k = 2000, .a = 12, .b = 2)},
    {"sbm/sparse-light-in", "same, light in-block", mk_sbm, P(.n = 200000, .k = 2000, .a = 12, .b = 2, .flag = true)},

    {"powerlaw/mid", "n 20k, deg 100, gamma 2.3", mk_powerlaw, P(.n = 20000, .a = 100, .b = 2.3)},
    {"powerlaw/sparse", "n 200k, deg 16, gamma 2.3", mk_powerlaw, P(.n = 200000, .a = 16, .b = 2.3)},

    {"geometric/sparse", "n 200k, deg 12, w = distance", mk_geometric, P(.n = 200000, .a = 12)},
    {"geometric/dense", "n 10k, deg 200, w = distance", mk_geometric, P(.n = 10000, .a = 200)},

    // the instances of Osipov, Sanders, Singler (2009), n = 2^16
    {"lollipop/sparse", "G(2^15) deg 16 + path of 2^15", mk_lollipop, P(.n = 65536, .a = 16)},
    {"lollipop/dense", "G(2^15) deg 256 + path of 2^15", mk_lollipop, P(.n = 65536, .a = 256)},
    {"badprim/sparse", "n 2^16, deg 16, w falls with min(u, v)", mk_bad_prim, P(.n = 65536, .a = 16)},
    {"badprim/dense", "n 2^16, deg 128, w falls with min(u, v)", mk_bad_prim, P(.n = 65536, .a = 128)},

    {"ties/dense", "n 2k, deg 500, w in 1..100", mk_ties, P(.n = 2000, .a = 500, .k = 100)},
    {"ties/sparse", "n 100k, deg 20, w in 1..100", mk_ties, P(.n = 100000, .a = 20, .k = 100)},

    {"jsbm/4k", "n 4k, blocks 100, in 30 out 3", mk_jsbm, P(.n = 4000, .k = 100, .a = 30, .b = 3)},
    {"jsbm/40k", "n 40k, same profile", mk_jsbm, P(.n = 40000, .k = 100, .a = 30, .b = 3)},
    {"jsbm/400k", "n 400k, same profile", mk_jsbm, P(.n = 400000, .k = 100, .a = 30, .b = 3)},
    {"jsbm/dense-4k", "n 4k, blocks 250, in 200 out 10", mk_jsbm, P(.n = 4000, .k = 250, .a = 200, .b = 10)},
    {"jsbm/dense-40k", "n 40k, same profile", mk_jsbm, P(.n = 40000, .k = 250, .a = 200, .b = 10)},

    /* Sweeps over the average degree. Run
     * only when asked by name ("sweep/"), never by the whole suite */
    {"sweep/uniform-10k-d16", "n 10k, deg 16", mk_uniform, P(.n = 10000, .a = 16)},
    {"sweep/uniform-10k-d24", "n 10k, deg 24", mk_uniform, P(.n = 10000, .a = 24)},
    {"sweep/uniform-10k-d32", "n 10k, deg 32", mk_uniform, P(.n = 10000, .a = 32)},
    {"sweep/uniform-10k-d48", "n 10k, deg 48", mk_uniform, P(.n = 10000, .a = 48)},
    {"sweep/uniform-10k-d64", "n 10k, deg 64", mk_uniform, P(.n = 10000, .a = 64)},
    {"sweep/uniform-10k-d128", "n 10k, deg 128", mk_uniform, P(.n = 10000, .a = 128)},
    {"sweep/uniform-10k-d256", "n 10k, deg 256", mk_uniform, P(.n = 10000, .a = 256)},
    {"sweep/uniform-10k-d512", "n 10k, deg 512", mk_uniform, P(.n = 10000, .a = 512)},
    {"sweep/uniform-10k-d1024", "n 10k, deg 1024", mk_uniform, P(.n = 10000, .a = 1024)},
    {"sweep/uniform-100k-d16", "n 100k, deg 16", mk_uniform, P(.n = 100000, .a = 16)},
    {"sweep/uniform-100k-d24", "n 100k, deg 24", mk_uniform, P(.n = 100000, .a = 24)},
    {"sweep/uniform-100k-d32", "n 100k, deg 32", mk_uniform, P(.n = 100000, .a = 32)},
    {"sweep/uniform-100k-d48", "n 100k, deg 48", mk_uniform, P(.n = 100000, .a = 48)},
    {"sweep/uniform-100k-d64", "n 100k, deg 64", mk_uniform, P(.n = 100000, .a = 64)},
    {"sweep/uniform-100k-d128", "n 100k, deg 128", mk_uniform, P(.n = 100000, .a = 128)},
    {"sweep/uniform-100k-d256", "n 100k, deg 256", mk_uniform, P(.n = 100000, .a = 256)},
    {"sweep/powerlaw-100k-d16", "n 100k, deg 16, gamma 2.3", mk_powerlaw, P(.n = 100000, .a = 16, .b = 2.3)},
    {"sweep/powerlaw-100k-d24", "n 100k, deg 24, gamma 2.3", mk_powerlaw, P(.n = 100000, .a = 24, .b = 2.3)},
    {"sweep/powerlaw-100k-d32", "n 100k, deg 32, gamma 2.3", mk_powerlaw, P(.n = 100000, .a = 32, .b = 2.3)},
    {"sweep/powerlaw-100k-d48", "n 100k, deg 48, gamma 2.3", mk_powerlaw, P(.n = 100000, .a = 48, .b = 2.3)},
    {"sweep/powerlaw-100k-d64", "n 100k, deg 64, gamma 2.3", mk_powerlaw, P(.n = 100000, .a = 64, .b = 2.3)},
    {"sweep/powerlaw-100k-d128", "n 100k, deg 128, gamma 2.3", mk_powerlaw, P(.n = 100000, .a = 128, .b = 2.3)},
    {"sweep/badprim-64k-d16", "n 2^16, deg 16", mk_bad_prim, P(.n = 65536, .a = 16)},
    {"sweep/badprim-64k-d24", "n 2^16, deg 24", mk_bad_prim, P(.n = 65536, .a = 24)},
    {"sweep/badprim-64k-d32", "n 2^16, deg 32", mk_bad_prim, P(.n = 65536, .a = 32)},
    {"sweep/badprim-64k-d48", "n 2^16, deg 48", mk_bad_prim, P(.n = 65536, .a = 48)},
    {"sweep/badprim-64k-d64", "n 2^16, deg 64", mk_bad_prim, P(.n = 65536, .a = 64)},
    {"sweep/badprim-64k-d128", "n 2^16, deg 128", mk_bad_prim, P(.n = 65536, .a = 128)},
    {"sweep/badprim-64k-d256", "n 2^16, deg 256", mk_bad_prim, P(.n = 65536, .a = 256)},
    {"sweep/jsbm-40k-d16", "n 40k, blocks 250, in 16 out 1", mk_jsbm, P(.n = 40000, .k = 250, .a = 16, .b = 1)},
    {"sweep/jsbm-40k-d32", "n 40k, blocks 250, in 32 out 1", mk_jsbm, P(.n = 40000, .k = 250, .a = 32, .b = 1)},
    {"sweep/jsbm-40k-d64", "n 40k, blocks 250, in 64 out 3", mk_jsbm, P(.n = 40000, .k = 250, .a = 64, .b = 3)},
    {"sweep/jsbm-40k-d128", "n 40k, blocks 250, in 128 out 6", mk_jsbm, P(.n = 40000, .k = 250, .a = 128, .b = 6)},

    {"sweep/local-src-random-e0", "n 64k, deg 64, owner src-random, eps 0", mk_local, P(.n = 65536, .a = 64, .b = 0, .k = 0)},
    {"sweep/local-src-random-e1e-4", "n 64k, deg 64, owner src-random, eps 1e-4", mk_local, P(.n = 65536, .a = 64, .b = 0.0001, .k = 0)},
    {"sweep/local-src-random-e1e-3", "n 64k, deg 64, owner src-random, eps 1e-3", mk_local, P(.n = 65536, .a = 64, .b = 0.001, .k = 0)},
    {"sweep/local-src-random-e1e-2", "n 64k, deg 64, owner src-random, eps 1e-2", mk_local, P(.n = 65536, .a = 64, .b = 0.01, .k = 0)},
    {"sweep/local-src-random-e1e-1", "n 64k, deg 64, owner src-random, eps 1e-1", mk_local, P(.n = 65536, .a = 64, .b = 0.1, .k = 0)},
    {"sweep/local-src-random-e1", "n 64k, deg 64, owner src-random, eps 1", mk_local, P(.n = 65536, .a = 64, .b = 1, .k = 0)},
    {"sweep/local-src-random-e10", "n 64k, deg 64, owner src-random, eps 10", mk_local, P(.n = 65536, .a = 64, .b = 10, .k = 0)},
    {"sweep/local-src-ordered-e0", "n 64k, deg 64, owner src-ordered, eps 0", mk_local, P(.n = 65536, .a = 64, .b = 0, .k = 1)},
    {"sweep/local-src-ordered-e1e-4", "n 64k, deg 64, owner src-ordered, eps 1e-4", mk_local, P(.n = 65536, .a = 64, .b = 0.0001, .k = 1)},
    {"sweep/local-src-ordered-e1e-3", "n 64k, deg 64, owner src-ordered, eps 1e-3", mk_local, P(.n = 65536, .a = 64, .b = 0.001, .k = 1)},
    {"sweep/local-src-ordered-e1e-2", "n 64k, deg 64, owner src-ordered, eps 1e-2", mk_local, P(.n = 65536, .a = 64, .b = 0.01, .k = 1)},
    {"sweep/local-src-ordered-e1e-1", "n 64k, deg 64, owner src-ordered, eps 1e-1", mk_local, P(.n = 65536, .a = 64, .b = 0.1, .k = 1)},
    {"sweep/local-src-ordered-e1", "n 64k, deg 64, owner src-ordered, eps 1", mk_local, P(.n = 65536, .a = 64, .b = 1, .k = 1)},
    {"sweep/local-src-ordered-e10", "n 64k, deg 64, owner src-ordered, eps 10", mk_local, P(.n = 65536, .a = 64, .b = 10, .k = 1)},
    {"sweep/local-far-random-e0", "n 64k, deg 64, owner far-random, eps 0", mk_local, P(.n = 65536, .a = 64, .b = 0, .k = 2)},
    {"sweep/local-far-random-e1e-4", "n 64k, deg 64, owner far-random, eps 1e-4", mk_local, P(.n = 65536, .a = 64, .b = 0.0001, .k = 2)},
    {"sweep/local-far-random-e1e-3", "n 64k, deg 64, owner far-random, eps 1e-3", mk_local, P(.n = 65536, .a = 64, .b = 0.001, .k = 2)},
    {"sweep/local-far-random-e1e-2", "n 64k, deg 64, owner far-random, eps 1e-2", mk_local, P(.n = 65536, .a = 64, .b = 0.01, .k = 2)},
    {"sweep/local-far-random-e1e-1", "n 64k, deg 64, owner far-random, eps 1e-1", mk_local, P(.n = 65536, .a = 64, .b = 0.1, .k = 2)},
    {"sweep/local-far-random-e1", "n 64k, deg 64, owner far-random, eps 1", mk_local, P(.n = 65536, .a = 64, .b = 1, .k = 2)},
    {"sweep/local-far-random-e10", "n 64k, deg 64, owner far-random, eps 10", mk_local, P(.n = 65536, .a = 64, .b = 10, .k = 2)},

    {"sweep/local-max-random-e0", "n 64k, deg 64, w = max(c(u), c(v)), eps 0", mk_local, P(.n = 65536, .a = 64, .b = 0, .k = 3)},
    {"sweep/local-max-random-e1e-4", "n 64k, deg 64, w = max(c(u), c(v)), eps 1e-4", mk_local, P(.n = 65536, .a = 64, .b = 0.0001, .k = 3)},
    {"sweep/local-max-random-e1e-3", "n 64k, deg 64, w = max(c(u), c(v)), eps 1e-3", mk_local, P(.n = 65536, .a = 64, .b = 0.001, .k = 3)},
    {"sweep/local-max-random-e1e-2", "n 64k, deg 64, w = max(c(u), c(v)), eps 1e-2", mk_local, P(.n = 65536, .a = 64, .b = 0.01, .k = 3)},
    {"sweep/local-max-random-e1e-1", "n 64k, deg 64, w = max(c(u), c(v)), eps 1e-1", mk_local, P(.n = 65536, .a = 64, .b = 0.1, .k = 3)},
    {"sweep/local-max-random-e1", "n 64k, deg 64, w = max(c(u), c(v)), eps 1", mk_local, P(.n = 65536, .a = 64, .b = 1, .k = 3)},
    {"sweep/local-max-random-e10", "n 64k, deg 64, w = max(c(u), c(v)), eps 10", mk_local, P(.n = 65536, .a = 64, .b = 10, .k = 3)},

    {"sweep/hdbscan-100k-k16", "2D blobs + noise, 16-NN, minpts 10", mk_hdbscan, P(.n = 100000, .k = 16, .a = 10)},
    {"sweep/hdbscan-100k-k32", "2D blobs + noise, 32-NN, minpts 10", mk_hdbscan, P(.n = 100000, .k = 32, .a = 10)},
    {"sweep/hdbscan-1m-k16", "2D blobs + noise, 16-NN, minpts 10", mk_hdbscan, P(.n = 1000000, .k = 16, .a = 10)},
    {"sweep/hdbscan-100k-k10m10", "2D blobs + noise, 10-NN, minpts 10", mk_hdbscan, P(.n = 100000, .k = 10, .a = 10)},
    {"sweep/hdbscan-100k-k32m32", "2D blobs + noise, 32-NN, minpts 32", mk_hdbscan, P(.n = 100000, .k = 32, .a = 32)},
    {"sweep/hdbscan-1m-k10m10", "2D blobs + noise, 10-NN, minpts 10", mk_hdbscan, P(.n = 1000000, .k = 10, .a = 10)},
    {"sweep/hdbscan-1m-k32m32", "2D blobs + noise, 32-NN, minpts 32", mk_hdbscan, P(.n = 1000000, .k = 32, .a = 32)},

    {"real/email-eu", "e-mail, departments", mk_dot, "res/mst/email-eu.dot"},
    {"real/facebook", "ego networks, communities", mk_dot, "res/mst/facebook.dot"},
    {"real/bitcoin-otc", "trust ratings, int weights", mk_dot, "res/mst/bitcoin-otc.dot"},
    {"real/astroph", "co-authorship, cliques", mk_dot, "res/mst/astroph.dot"},
    {"real/amazon", "co-purchase, communities", mk_dot, "res/mst/amazon.dot"},
    {"real/dblp", "co-authorship, power-law", mk_dot, "res/mst/dblp.dot"},
    {"real/bayarea", "roads, w = distance", mk_dot, "res/BayAreaUs_undirected.dot"},
    {"real/artist", "Facebook artist pages", mk_bin, "res/mst/artist.bin"},
    {"real/twitter-ego", "Twitter ego networks", mk_bin, "res/mst/twitter-ego.bin"},
    {"real/gplus-ego", "Google+ ego networks, dense", mk_bin, "res/mst/gplus-ego.bin"},
    {"real/pokec", "Pokec social network", mk_bin, "res/mst/pokec.bin"},
    {"real/youtube", "YouTube, sparse control", mk_bin, "res/mst/youtube.bin"},
};
enum
{
    N_CASES = sizeof(CASES) / sizeof(CASES[0])
};

/* ---- runner ----------------------------------------------------------------- */

static double weight_of(const GraphEdge* e, int k)
{
    double s = 0;
    for (int i = 0; i < k; i++)
        s += e[i].w;
    return s;
}

static bool file_exists(const char* path)
{
    FILE* f = fopen(path, "r");
    if (f)
        fclose(f);
    return f != NULL;
}

/* Runs every variant on one case; returns the number of mismatches */
/* Variants to run, as in bench/mst_big.c ("filter,kbest"); NULL: all. The
 * full-sort reference always runs, the others are checked against it. */
static const char* only_variants;

static int run_case(const Case* c, int runs)
{
    if ((c->make == mk_dot || c->make == mk_bin) && !file_exists((const char*)c->arg))
    {
        printf("%-22s skipped: %s missing (tools/fetch_mst_graphs.sh)\n", c->name, (const char*)c->arg);
        return 0;
    }

    rng_state = 88172645463325252ULL; // every case is reproducible on its own
    Graph* g  = c->make(c->arg);
    if (!g)
    {
        printf("%-22s graph build failed\n", c->name);
        return 1;
    }

    StarEdgeList star  = graph_star_edge_list(g);
    size_t       m     = star.count;
    size_t       bytes = sizeof(GraphEdge) * (m ? m : 1);
    GraphEdge*   work  = malloc(bytes);
    if (!work || (m > 0 && !star.edges))
    {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }

    printf("%-22s %-34s n %8d  m %9zu  deg %6.1f |", c->name, c->what, g->n, m,
           g->n ? 2.0 * (double)m / g->n : 0.0);

    StarShape shape = star_shape(star.edges, m, g->n);
    if (!only_variants || strstr(only_variants, "prim"))
    {
        double t0  = now_ms();
        Graph* csr = graph_from_edges(g->n, false, star.edges, m, GRAPH_STAR);
        record_run("suite", c->name, "prim-csr", 0, now_ms() - t0, csr != NULL, g->n, m, &shape);
        if (csr)
            graph_free(csr);
    }

    int    ref_size = -1, bad = 0;
    double ref_w    = 0, best[N_VARIANTS], times[64];
    if (runs > 64)
        runs = 64;

    for (int v = 0; v < N_VARIANTS; v++)
    {
        int        size = 0;
        GraphEdge* mst  = NULL;
        best[v]         = 1e30;
        if (v > 0 && only_variants && !strstr(only_variants, VARIANTS[v].name))
        {
            printf(" %9s ", "-");
            continue;
        }
        for (int r = 0; r < runs; r++)
        {
            free(mst);
            if (m)
                memcpy(work, star.edges, bytes);
#ifdef MST_STATS
            mst_stats_reset();
#endif
            double t0 = now_ms();
            mst       = VARIANTS[v].fn(g, (StarEdgeList){m ? work : NULL, m}, &size);
            double dt = now_ms() - t0;
#ifdef MST_STATS
            if (r == 0)
                mst_stats_print(stderr, c->name, VARIANTS[v].name, m);
#endif
            times[r]  = dt;
            if (dt < best[v])
                best[v] = dt;
        }

        int    s = mst ? size : 0;
        double w = mst ? weight_of(mst, s) : 0;
        free(mst);
        if (v == 0)
        {
            ref_size = s;
            ref_w    = w;
        }
        bool ok = s == ref_size && fabs(w - ref_w) <= 1e-9 * fabs(ref_w);
        bad += !ok;
        printf(" %9.2f%s", best[v], ok ? " " : "!");
        for (int r = 0; r < runs; r++)
            record_run("suite", c->name, VARIANTS[v].name, r, times[r], ok, g->n, m, &shape);
    }

    // the fastest variant, the full-sort reference excluded
    int win = 1;
    for (int v = 2; v < N_VARIANTS; v++)
        if (best[v] < best[win] || best[win] >= 1e30)
            win = v;
    printf(" | %s\n", VARIANTS[win].name);

    free(work);
    free(star.edges);
    graph_free(g);
    return bad;
}

int main(int argc, char** argv)
{
    const char* filter = argc > 1 ? argv[1] : "";
    int         runs   = argc > 2 ? atoi(argv[2]) : 3;
    if (runs < 1)
        runs = 1;
    only_variants = argc > 3 ? argv[3] : NULL;

    printf("times in ms, best of %d; '!' = forest size or weight differs from the full-sort Kruskal\n\n",
           runs);
    printf("%-22s %-34s %-41s |", "case", "graph", "");
    for (int v = 0; v < N_VARIANTS; v++)
        printf(" %10s", VARIANTS[v].name);
    printf(" | fastest\n");

    int bad = 0;
    for (int i = 0; i < N_CASES; i++)
        if (strstr(CASES[i].name, filter) &&
            (strncmp(CASES[i].name, "sweep/", 6) != 0 || strstr(filter, "sweep") != NULL))
            bad += run_case(&CASES[i], runs);

    printf("\n%s\n", bad ? "MISMATCHES FOUND" : "all forests agree with the reference");
    return bad != 0;
}
