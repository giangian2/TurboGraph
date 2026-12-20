#include "./include/bfs_cuda.h"
#include <cuda_runtime.h>
#include <stdio.h>
#include <stdlib.h>

__global__ void scatter_kernel(
    const char* csr_data,
    unsigned int n,
    unsigned int n_arcs,
    size_t o_to,
    unsigned int* edge_u);

__global__ void bfs_step_kernel(
    const char* csr_data,
    unsigned int n_arcs,
    size_t o_heads,
    unsigned int level,
    unsigned int* dist,
    unsigned int* parent,
    unsigned int* block_explored,
    const unsigned int* edge_u);

int bfs_cuda(
    const Graph* g,
    Traversal* t,
    int root)
{
    if (!g || !t || !g->data || root < 0 || (unsigned int)root >= g->n)
        return -1;

    const Star* star    = (const Star*)g->data;
    size_t bytes        = star->bytes;
    unsigned int n      = g->n;
    unsigned int n_arcs = star->n_arcs;

    const unsigned int threads        = 256u;
    const unsigned int blocks         = (n_arcs > 0u) ? ((n_arcs + threads - 1u) / threads) : 1u;
    const unsigned int scatter_blocks = (n > 0u) ? ((n + threads - 1u) / threads) : 1u;

    size_t offset_heads = star->o_heads;
    size_t offset_to    = star->o_to;

    char* d_csr                     = NULL;
    unsigned int* d_dist            = NULL;
    unsigned int* d_parent          = NULL;
    unsigned int* d_edge_u          = NULL;
    unsigned int* d_block_explored  = NULL;
    unsigned int* h_block_explored  = NULL;

    unsigned int root_u = (unsigned int)root;
    unsigned int zero   = 0u;

    cudaError_t err = cudaMalloc((void**)&d_csr, bytes);
    if (err == cudaSuccess) err = cudaMalloc((void**)&d_block_explored, sizeof(unsigned int) * blocks);
    if (err == cudaSuccess) err = cudaMalloc((void**)&d_edge_u, sizeof(unsigned int) * (n_arcs > 0u ? n_arcs : 1u));
    if (err == cudaSuccess) err = cudaMalloc((void**)&d_parent, sizeof(unsigned int) * n);
    if (err == cudaSuccess) err = cudaMalloc((void**)&d_dist, sizeof(unsigned int) * n);

    if (err == cudaSuccess) err = cudaMemset(d_dist, 0xFF, sizeof(unsigned int) * n);
    if (err == cudaSuccess) err = cudaMemset(d_parent, 0xFF, sizeof(unsigned int) * n);
    if (err == cudaSuccess) err = cudaMemcpy(d_csr, g->data, bytes, cudaMemcpyHostToDevice);

    /* Imposta la sorgente a distanza 0 */
    if (err == cudaSuccess) err = cudaMemcpy(d_dist + root_u, &zero, sizeof(unsigned int), cudaMemcpyHostToDevice);
    if (err == cudaSuccess) err = cudaMemcpy(d_parent + root_u, &root_u, sizeof(unsigned int), cudaMemcpyHostToDevice);

    if (err == cudaSuccess && n_arcs > 0u)
    {
        scatter_kernel<<<scatter_blocks, threads>>>(d_csr, n, n_arcs, offset_to, d_edge_u);
        err = cudaGetLastError();
        if (err == cudaSuccess) err = cudaDeviceSynchronize();
    }

    h_block_explored = (unsigned int*)malloc(sizeof(unsigned int) * blocks);
    if (!h_block_explored)
        err = cudaErrorMemoryAllocation;

    for (unsigned int level = 0u; err == cudaSuccess && n_arcs > 0u; ++level)
    {
        err = cudaMemset(d_block_explored, 0, sizeof(unsigned int) * blocks);
        if (err != cudaSuccess) break;

        bfs_step_kernel<<<blocks, threads>>>(
            d_csr, n_arcs, offset_heads, level,
            d_dist, d_parent, d_block_explored, d_edge_u);
        err = cudaGetLastError();
        if (err != cudaSuccess) break;

        err = cudaDeviceSynchronize();
        if (err != cudaSuccess) break;

        err = cudaMemcpy(h_block_explored, d_block_explored,
                         sizeof(unsigned int) * blocks, cudaMemcpyDeviceToHost);
        if (err != cudaSuccess) break;

        int any_explored = 0;
        for (unsigned int b = 0u; b < blocks; ++b)
        {
            if (h_block_explored[b] != 0u)
            {
                any_explored = 1;
                break;
            }
        }

        if (!any_explored)
            break;
    }

    if (err == cudaSuccess) err = cudaMemcpy(t->parent, d_parent, sizeof(unsigned int) * n, cudaMemcpyDeviceToHost);
    if (err == cudaSuccess) err = cudaMemcpy(t->dist, d_dist, sizeof(unsigned int) * n, cudaMemcpyDeviceToHost);

    cudaFree(d_edge_u);
    cudaFree(d_dist);
    cudaFree(d_parent);
    cudaFree(d_block_explored);
    cudaFree(d_csr);
    free(h_block_explored);

    if (err != cudaSuccess)
    {
        fprintf(stderr, "bfs_cuda: %s\n", cudaGetErrorString(err));
        return -1;
    }

    return 0;
}

__global__ void scatter_kernel(
    const char* csr_data,
    unsigned int n,
    unsigned int n_arcs,
    size_t o_to,
    unsigned int* edge_u)
{
    unsigned int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= n) return;

    const unsigned int* to = (const unsigned int*)(csr_data + o_to);

    unsigned int first_edge_u = to[i];
    unsigned int last_edge_u  = (i + 1u < n) ? to[i + 1u] : n_arcs;

    for (unsigned int j = first_edge_u; j < last_edge_u; ++j)
    {
        edge_u[j] = i;
    }
}

__global__ void bfs_step_kernel(
    const char* csr_data,
    unsigned int n_arcs,
    size_t o_heads,
    unsigned int level,
    unsigned int* dist,
    unsigned int* parent,
    unsigned int* block_explored,
    const unsigned int* edge_u)
{
    __shared__ unsigned int s_explored;
    if (threadIdx.x == 0) s_explored = 0u;
    __syncthreads();

    unsigned int i = blockIdx.x * blockDim.x + threadIdx.x;
    int did_work = 0;

    if (i < n_arcs)
    {
        unsigned int u = edge_u[i];
        if (dist[u] == level)
        {
            const unsigned int* heads = (const unsigned int*)(csr_data + o_heads);
            unsigned int v = heads[i];
            if (atomicCAS(&dist[v], 0xFFFFFFFFu, level + 1u) == 0xFFFFFFFFu)
            {
                parent[v] = u;
                did_work = 1;
            }
        }
    }

    unsigned int mask = __activemask();
    if (__any_sync(mask, did_work))
    {
        s_explored = 1u;
    }
    __syncthreads();

    if (threadIdx.x == 0 && s_explored)
    {
        block_explored[blockIdx.x] = 1u;
    }
}
