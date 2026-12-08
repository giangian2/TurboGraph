/*
 * Filter-Kruskal against K-best star Kruskal, the other CPU variants
 * (lazy star quicksort, lazy quicksort, full sort) and Prim with a d-ary heap
 * (on a CSR given for free), on large clustered and hub-dominated graphs.
 *
 *   make big                                   every graph found, median of 3
 *   make big BIG="orkut 5"                     only the names containing orkut, median of 5
 *   make big BIGFLAGS="-DKB_K=8"               K-best with 8 slots per star
 *   make big BIG="grid 5 filter,kbest"         the grid, only these two
 *   make big BIG='syn/c1m-d120$$ 5'            exactly that graph (see name_matches)
 *
 * Besides the named graphs below, every .bin in res/mst/grid
 * (tools/gen_mst_grid.sh) and in res/mst/hubs (tools/gen_mst_hubs.sh) is
 * measured. Each graph ends with one RESULT line, easy to grep.
 *
 * The graphs are the binary edge lists (bench/jaccard.h) that
 * tools/fetch_mst_graphs.sh downloads or generates; a missing file is
 * skipped. They are read straight into a StarEdgeList: the format is sorted
 * by (u, v) with u < v, already grouped by source. No adjacency structure
 * is built (the algorithms only read n from the graph), so a graph of 100M
 * edges fits: the list, one working copy and the light buffer of a round,
 * 16 bytes per edge each.
 *
 * BIGFLAGS is compiled into src/mst.c, so the parameters of the variants
 * (FS_BASE for Filter-Kruskal, KB_K for K-best, ...) can be changed per run.
 *
 * The forests are checked against each other (size and weight), not against
 * a full sort: three independent algorithms agreeing is the check.
 *
 * MST_CSV=<file> appends every run to a CSV (bench/record.h), with the CSR
 * build of Prim as the pseudo variant "prim-csr".
 */
#define _POSIX_C_SOURCE 200809L /* clock_gettime, strdup, dirent and getenv under -std=c11 */
#include "../include/Graph.h"
#include "../include/Mst.h"
#include "jaccard.h"
#include "record.h"
#include <dirent.h>
#include <math.h>
#include <time.h>

#define MAX_RUNS 64

#ifndef BIGFLAGS
#define BIGFLAGS ""
#endif

static const struct
{
    const char* name;
    const char* path;
    const char* what;
} GRAPHS[] = {
    {"syn/c1m-d120", "res/mst/big-c1m-d120.bin", "DC-SBM n 1M, blocks 1k, in 100 out 20, no hubs"},
    {"syn/c1m-d120-hub", "res/mst/big-c1m-d120-hub.bin", "same, hubs (gamma 2.5)"},
    {"syn/c300k-d300", "res/mst/big-c300k-d300.bin", "DC-SBM n 300k, blocks 1k, in 260 out 40, no hubs"},
    {"syn/c300k-d300-hub", "res/mst/big-c300k-d300-hub.bin", "same, hubs (gamma 2.5)"},
    {"real/gplus-ego", "res/mst/gplus-ego.bin", "Google+ ego networks"},
    {"real/pokec", "res/mst/pokec.bin", "Pokec social network"},
    {"real/orkut", "res/mst/orkut.bin", "Orkut social network"},
    {"hub/wiki-topcats", "res/mst/wiki-topcats.bin", "Wikipedia links, hubs up to deg 238k"},
    {"hub/hollywood", "res/mst/hollywood.bin", "actor collaborations, deg ~99, 20k hubs"},
    {"hub/indochina", "res/mst/indochina.bin", "web crawl, hubs up to deg 256k"},
};

typedef GraphEdge* (*mst_fn)(const Graph*, StarEdgeList, int*);

/* The variants on a plain EdgeList: a StarEdgeList is one */
static GraphEdge* run_quick(const Graph* g, StarEdgeList l, int* s)
{
    return graph_mst_quick_kruskal(g, star_as_edge_list(l), s);
}
static GraphEdge* run_kruskal(const Graph* g, StarEdgeList l, int* s)
{
    return graph_mst_kruskal(g, star_as_edge_list(l), s);
}

/* Prim needs an adjacency: the CSR of the graph being measured, built by
 * run_graph outside the timer (the Kruskal variants get their edge list for
 * free as well) */
static const Graph* prim_csr;

static GraphEdge* run_prim(const Graph* g, StarEdgeList l, int* s)
{
    (void)g, (void)l;
    return graph_mst_prim(prim_csr, s);
}

static const struct
{
    const char* name;
    mst_fn      fn;
} VARIANTS[] = {
    {"filter", graph_mst_filter_star_kruskal},
    {"kbest", graph_mst_kbest_star_kruskal},
    {"q-star", graph_mst_quick_star_kruskal},
    {"quick", run_quick},
    {"kruskal", run_kruskal},
    {"prim", run_prim},
};
enum
{
    N_VARIANTS = sizeof(VARIANTS) / sizeof(VARIANTS[0])
};

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

static int cmp_double(const void* a, const void* b)
{
    double x = *(const double*)a, y = *(const double*)b;
    return (x > y) - (x < y);
}

static double weight_of(const GraphEdge* e, int k)
{
    double s = 0;
    for (int i = 0; i < k; i++)
        s += e[i].w;
    return s;
}

/* Measures one graph: the variants in `mask` alternate inside each
 * repetition, so a slow phase of the machine hits all of them, not one.
 * Returns the number of forests that differ from the first variant's. */
static int run_graph(const char* name, const char* path, const char* what, int runs, unsigned mask)
{
    int        n;
    size_t     m;
    double     t0 = now_ms();
    GraphEdge* e  = bin_read(path, &n, &m);
    if (!e)
    {
        printf("%-24s skipped: %s missing (tools/fetch_mst_graphs.sh big)\n", name, path);
        return 0;
    }
    for (size_t k = 1; k < m; k++)
        if (e[k].u < e[k - 1].u)
        {
            fprintf(stderr, "%s: not grouped by source\n", path);
            exit(1);
        }

    Graph*     g    = graph_create(n, false, GRAPH_LIST); // empty: the algorithms read only n
    GraphEdge* work = malloc(sizeof(GraphEdge) * (m ? m : 1));
    if (!g || !work)
    {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    printf("\n%-24s %s\n  n %d, m %zu, avg degree %.1f (loaded in %.0f ms)\n", name, what, n, m,
           2.0 * (double)m / n, now_ms() - t0);
    StarShape shape = star_shape(e, m, n);
    printf("  stars %d, largest %d, max degree %d, top 1%% of stars hold %.1f%% of the edges "
           "(mean size %.0f), E[s^2]/E[s] %.0f\n",
           shape.stars, shape.max_star, shape.max_deg, shape.top_share, shape.top_mean, shape.es2);

    // PRIM READS A CSR: BUILT ONCE, OUTSIDE THE TIMER, ITS COST PRINTED APART
    Graph* csr   = NULL;
    int    prim  = -1;
    for (int v = 0; v < N_VARIANTS; v++)
        if (VARIANTS[v].fn == run_prim)
            prim = v;
    if (mask >> prim & 1)
    {
        double tc = now_ms();
        csr       = graph_from_edges(n, false, e, m, GRAPH_STAR);
        if (!csr)
        {
            fprintf(stderr, "out of memory building the CSR for Prim\n");
            exit(1);
        }
        prim_csr = csr;
        tc       = now_ms() - tc;
        printf("  CSR for prim built in %.0f ms (not in its time)\n", tc);
        record_run("big", name, "prim-csr", 0, tc, 1, n, m, &shape);
    }

    // EVERY RUN IS KEPT: THE MEDIAN IS REPORTED, MIN AND MAX SHOW THE SPREAD
    double times[N_VARIANTS][MAX_RUNS], best[N_VARIANTS], w[N_VARIANTS];
    int    size[N_VARIANTS];
    for (int v = 0; v < N_VARIANTS; v++)
        best[v] = 0, w[v] = 0, size[v] = 0;
    for (int r = 0; r < runs; r++)
        for (int v = 0; v < N_VARIANTS; v++)
        {
            if (!(mask >> v & 1))
                continue;
            memcpy(work, e, sizeof(GraphEdge) * m);
#ifdef MST_STATS
            mst_stats_reset();
#endif
            double     t   = now_ms();
            GraphEdge* mst = VARIANTS[v].fn(g, (StarEdgeList){work, m}, &size[v]);
            t              = now_ms() - t;
#ifdef MST_STATS
            if (r == 0)
                mst_stats_print(stderr, name, VARIANTS[v].name, m);
#endif
            times[v][r] = t;
            w[v] = mst ? weight_of(mst, size[v]) : -1;
            free(mst);
        }

    double lo[N_VARIANTS], hi[N_VARIANTS], raw[N_VARIANTS][MAX_RUNS]; // raw: in run order
    memcpy(raw, times, sizeof raw);
    for (int v = 0; v < N_VARIANTS; v++)
        if (mask >> v & 1)
        {
            qsort(times[v], (size_t)runs, sizeof(double), cmp_double);
            lo[v]   = times[v][0];
            hi[v]   = times[v][runs - 1];
            best[v] = runs % 2 ? times[v][runs / 2]
                               : (times[v][runs / 2 - 1] + times[v][runs / 2]) / 2;
        }

    int bad = 0, ref = -1;
    printf("  ");
    for (int v = 0; v < N_VARIANTS; v++)
    {
        if (!(mask >> v & 1))
            continue;
        if (ref < 0)
            ref = v;
        bool ok = size[v] == size[ref] && fabs(w[v] - w[ref]) <= 1e-9 * fabs(w[ref]);
        bad += !ok;
        printf("%s %.1f [%.0f-%.0f]%s   ", VARIANTS[v].name, best[v], lo[v], hi[v], ok ? "" : " (!)");
        for (int r = 0; r < runs; r++)
            record_run("big", name, VARIANTS[v].name, r, raw[v][r], ok, n, m, &shape);
    }
    printf("\n");
    // name, avg degree, top 1% share, E[s^2]/E[s], then the time of each variant (-1 = not run)
    printf("RESULT %s %.1f %.1f %.0f", name, 2.0 * (double)m / n, shape.top_share, shape.es2);
    for (int v = 0; v < N_VARIANTS; v++)
        printf(" %.1f", mask >> v & 1 ? best[v] : -1.0);
    printf("\n");
    fflush(stdout);

    free(work), free(e);
    graph_free(g);
    if (csr)
        graph_free(csr);
    return bad;
}

/* A filter selects the graphs whose name contains it; ending in '$' it
 * selects the one graph with exactly that name (syn/c1m-d120$ without
 * syn/c1m-d120-hub) */
static bool name_matches(const char* name, const char* filter)
{
    size_t len = strlen(filter);
    if (len > 0 && filter[len - 1] == '$')
        return strlen(name) == len - 1 && strncmp(name, filter, len - 1) == 0;
    return strstr(name, filter) != NULL;
}

static int cmp_str(const void* a, const void* b)
{
    return strcmp(*(char* const*)a, *(char* const*)b);
}

int main(int argc, char** argv)
{
    const char* filter = argc > 1 ? argv[1] : "";
    int         runs   = argc > 2 ? atoi(argv[2]) : 3;
    unsigned    mask   = 0;
    if (runs < 1)
        runs = 1;
    if (runs > MAX_RUNS)
        runs = MAX_RUNS;
    for (int v = 0; v < N_VARIANTS; v++) // comma separated names, all by default
        if (argc <= 3 || strstr(argv[3], VARIANTS[v].name))
            mask |= 1u << v;
    printf("median of %d [min-max], times in ms, build flags: \"%s\"\n", runs, BIGFLAGS);

    int bad = 0;
    for (size_t i = 0; i < sizeof GRAPHS / sizeof GRAPHS[0]; i++)
        if (name_matches(GRAPHS[i].name, filter))
            bad += run_graph(GRAPHS[i].name, GRAPHS[i].path, GRAPHS[i].what, runs, mask);

    // the generated families, each in name order
    static const struct
    {
        const char* dir;
        const char* prefix;
        const char* what;
    } FAMILIES[] = {
        {"res/mst/grid", "grid", "DC-SBM grid (tools/gen_mst_grid.sh)"},
        {"res/mst/hubs", "hubs", "hubs with grouped neighbourhoods (tools/gen_mst_hubs.sh)"},
    };
    for (size_t f = 0; f < sizeof FAMILIES / sizeof FAMILIES[0]; f++)
    {
        DIR* dir = opendir(FAMILIES[f].dir);
        if (!dir)
            continue;
        char*          names[1024];
        int            count = 0;
        struct dirent* d;
        while ((d = readdir(dir)) && count < 1024)
        {
            size_t len = strlen(d->d_name);
            if (len > 4 && strcmp(d->d_name + len - 4, ".bin") == 0)
                names[count++] = strdup(d->d_name);
        }
        closedir(dir);
        qsort(names, (size_t)count, sizeof(char*), cmp_str);
        for (int k = 0; k < count; k++)
        {
            char name[300], path[600];
            snprintf(name, sizeof name, "%s/%.*s", FAMILIES[f].prefix, (int)(strlen(names[k]) - 4),
                     names[k]);
            snprintf(path, sizeof path, "%s/%s", FAMILIES[f].dir, names[k]);
            if (name_matches(name, filter))
                bad += run_graph(name, path, FAMILIES[f].what, runs, mask);
            free(names[k]);
        }
    }

    printf("\n%s\n", bad ? "FORESTS DIFFER (!)" : "all forests agree");
    return bad != 0;
}
