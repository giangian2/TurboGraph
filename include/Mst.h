#ifndef MST_H
#define MST_H

#include "../include/Graph.h"

/*
 * Minimum spanning forest of an undirected graph g by Kruskal. The edge list
 * holds the edges of g, each once (see EdgeList / StarEdgeList in Graph.h),
 * and is reordered in place. Returns a malloc'd array of the forest edges
 * (to free()), *mst_size receives its length: n - 1 if g is connected,
 * n - #components otherwise. NULL on error or directed g.
 *
 * The variants differ in how much they sort. Those that exploit the edges
 * being grouped by source take a StarEdgeList, the others any EdgeList.
 */
GraphEdge* graph_mst_kruskal(const Graph* g, EdgeList edges, int* mst_size);
GraphEdge* graph_mst_quick_kruskal(const Graph* g, EdgeList edges, int* mst_size);

GraphEdge* graph_mst_quick_star_kruskal(const Graph* g, StarEdgeList edges, int* mst_size);
GraphEdge* graph_mst_kbest_star_kruskal(const Graph* g, StarEdgeList edges, int* mst_size);
GraphEdge* graph_mst_filter_star_kruskal(const Graph* g, StarEdgeList edges, int* mst_size);

/*
 * Minimum spanning forest by Prim with a d-ary heap and decrease-key, on the
 * adjacency of g (no edge list): fastest on a GRAPH_STAR graph. Same result
 * contract as the Kruskal variants above.
 */
GraphEdge* graph_mst_prim(const Graph* g, int* mst_size);

/*
 * Operation counts of the Kruskal variants, compiled in only with
 * -DMST_STATS (the timed builds never see them). Reset before a call, read
 * after it.
 */
#ifdef MST_STATS
#include <stdio.h>
typedef struct
{
    unsigned long long kb_scan;         /* K-best: edges read by the first scans          */
    unsigned long long kb_refills;      /* refills                                         */
    unsigned long long kb_refill_reads; /* edges read by the refills                       */
    unsigned long long kb_refill_finds; /* find(v) in the refills                          */
    unsigned long long kb_refill_kept;  /* edges a refill keeps                            */
    unsigned long long kb_skipped;      /* buffered edges skipped as internal              */
    unsigned long long kb_pops;         /* heap extractions                                */
    unsigned long long qk_extracted;    /* qKruskal: edges handed out by the lazy sort (k) */
    unsigned long long fk_split_reads;  /* Filter-Kruskal: edges read by the splits        */
    unsigned long long fk_filter_tests; /* edges tested by a filter                        */
    unsigned long long fk_filter_drops; /* edges a filter dropped                          */
    unsigned long long fk_sorted;       /* edges sorted in the base segments               */
    unsigned long long fk_writes;       /* edges written by the splits and their copy back */
    unsigned long long qs_reads;        /* any quicksort: elements read by the partitions  */
    unsigned long long qs_writes;       /* elements written by their swaps, two per swap   */
    unsigned long long finds;           /* any variant: every find, two per union          */
} MstStats;

extern MstStats mst_stats;
void mst_stats_reset(void);
void mst_stats_print(FILE* out, const char* graph, const char* variant, size_t m);
#endif

#endif /* MST_H */
