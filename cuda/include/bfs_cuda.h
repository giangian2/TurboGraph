#include "../../include/Traversal.h"
#include "../../include/Graph.h"

#ifndef GRAPH_CUDA_H
#define GRAPH_CUDA_H

#ifdef __cplusplus
extern "C" {
#endif

	int cuda_bfs(const Graph* g, Traversal* t, int root);

#ifdef __cplusplus
}
#endif

#endif

