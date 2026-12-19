/*
 * Machine-readable output shared by bench/mst_suite.c and bench/mst_big.c:
 * the shape of the stars of a graph and one CSV row per timed run.
 *
 *   MST_CSV=results/x.csv bin/mst_big ...     append every run to x.csv
 *   MST_TAG=fullsort                          label of the build (default "")
 *
 * Without MST_CSV nothing is written and the benches print as before. The
 * header is written only when the file is empty, so several runs (and both
 * benches) can append to the same file. Every run is kept, not only the
 * best or the median: the notebook (docs/paper/analysis.ipynb, branch mst-evaluation) computes the
 * statistics and shows the spread.
 */
#ifndef BENCH_RECORD_H
#define BENCH_RECORD_H

#include "../include/Graph.h"
#include <stdio.h>
#include <stdlib.h>

#ifndef BIGFLAGS
#define BIGFLAGS ""
#endif

/* Shape of the stars, the quantities that decide between filter and K-best
 * (docs/MST.md, "The rule") */
typedef struct
{
    int    stars;     // vertices with at least one edge in their star
    int    max_star;  // edges of the largest star
    int    max_deg;   // largest degree (both endpoints counted)
    double top_share; // % of the edges held by the 1% largest stars
    double top_mean;  // mean size of the 1% largest stars: the predictor
    double es2;       // E[s^2] / E[s], the star an edge picked at random sits in
} StarShape;

static int record__cmp_int_desc(const void* a, const void* b)
{
    int x = *(const int*)a, y = *(const int*)b;
    return (x < y) - (x > y);
}

static inline StarShape star_shape(const GraphEdge* e, size_t m, int n)
{
    StarShape s    = {0};
    int*      size = calloc((size_t)(n ? n : 1), sizeof(int));
    int*      deg  = calloc((size_t)(n ? n : 1), sizeof(int));
    if (!size || !deg)
    {
        fprintf(stderr, "out of memory in star_shape\n");
        exit(1);
    }
    double s2 = 0;
    for (size_t i = 0; i < m; i++)
        size[e[i].u]++, deg[e[i].u]++, deg[e[i].v]++;
    for (int u = 0; u < n; u++)
    {
        s.stars += size[u] > 0;
        s2 += (double)size[u] * size[u];
        s.max_deg = deg[u] > s.max_deg ? deg[u] : s.max_deg;
    }
    qsort(size, (size_t)n, sizeof(int), record__cmp_int_desc);
    size_t top = 0;
    for (int i = 0; i < s.stars / 100; i++)
        top += (size_t)size[i];
    s.max_star  = n ? size[0] : 0;
    s.top_share = m ? 100.0 * (double)top / (double)m : 0;
    s.top_mean  = s.stars >= 100 ? (double)top / (double)(s.stars / 100) : 0;
    s.es2       = m ? s2 / (double)m : 0;
    free(size), free(deg);
    return s;
}

/* The CSV named by MST_CSV, opened once in append mode; NULL when unset */
static FILE* record__file(void)
{
    static FILE* f    = NULL;
    static int   done = 0;
    if (!done)
    {
        done             = 1;
        const char* path = getenv("MST_CSV");
        if (path && *path)
        {
            f = fopen(path, "a");
            if (!f)
            {
                perror(path);
                exit(1);
            }
            fseek(f, 0, SEEK_END);
            if (ftell(f) == 0)
                fprintf(f, "bench,tag,flags,graph,variant,run,ms,ok,n,m,avg_deg,stars,max_star,"
                           "max_deg,top_share,top_mean,es2\n");
        }
    }
    return f;
}

/* One timed run. `ok` = the forest agrees with the reference of the bench.
 * Graph names and variants contain no comma; flags are quoted. */
static inline void record_run(const char* bench, const char* graph, const char* variant, int run,
                              double ms, int ok, int n, size_t m, const StarShape* s)
{
    FILE* f = record__file();
    if (!f)
        return;
    const char* tag = getenv("MST_TAG");
    fprintf(f, "%s,%s,\"%s\",%s,%s,%d,%.3f,%d,%d,%zu,%.2f,%d,%d,%d,%.2f,%.1f,%.1f\n", bench,
            tag ? tag : "", BIGFLAGS, graph, variant, run, ms, ok, n, m,
            n ? 2.0 * (double)m / n : 0.0, s->stars, s->max_star, s->max_deg, s->top_share,
            s->top_mean, s->es2);
    fflush(f);
}

#endif
