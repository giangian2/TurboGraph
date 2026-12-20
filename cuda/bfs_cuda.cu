#include "./include/bfs_cuda.h"
#include <cuda_runtime.h>
#include <stdio.h>


int bfs_cuda(
	const Graph* g, 
	Traversal* t, 
	int root)
{
	size_t 		bytes = sizeof(g->data);
	const int 	threads = 256;
	const int 	blocks = (int)(g->m / threads) + 1;

	const char*		d_csr;
	int*			d_explored; 
	unsigned long long*	d_bfs_state;
	unsigned int*		d_dist;	
	unsigned int*		d_parent;
	unsigned int*		d_edge_u;
	unsigned int* 		d_block_explored;

	int h_explored = 1;

	cudaError_t err = cudaMalloc(d_csr, bytes);
	if(err == cudaSuccess) err = cudaMalloc((void**)&d_block_explored, sizeof(unsigned int) * blocks);
	if(err == cudaSuccess) err = cudaMalloc((void**)&d_edge_u, sizeof(unsigned int) * g->m);
	if(err == cudaSuccess) err = cudaMalloc((void**)&d_explored, sizeof(int));
	if(err == cudaSuccess) err = cudaMalloc((void**)&d_bfs_state, sizeof(unsigned long long)* g->n);
	if(err == cudaSuccess) err = cudaMalloc((void**)&d_parent, sizeof(unsigned int) * g->n);
	if(err == cudaSuccess) err = cudaMalloc((void**)&d_dist, sizeof(unsigned int)* g->n);
	if(err == cudaSuccess) err = cudaMemset(d_dist, 0xFF, sizeof(unsigned int) * g->n).
	if(err == cudaSuccess) err = cudaMemset(d_bfs_state, 0xFF, sizeof(unsigned long long) * g->n);
	if(err == cudaSuccess) err = cudaMemset(d_block_explored, 0x00, sizeof(unsigned int) * blocks);
	if(err == cudaSuccess) err = cudaMemcpy(d_csr, g->data, bytes, cudaMemcpyHostToDevice);
	if(err == cudaSuccess) err = cudaMemcpy(d_explored, h_eplored, sizeof(int), cudaMemcpyHostToDevice);

	Star* star 		= (Star*)g->data;
	size_t offset_heads 	= star->o_heads;
	size_t offset_to 	= star->o_to;
	size_t offset_w		= star->o_w;

	if(err == cudaSuccess)
	{
		scatter_kernel<<<((g->n / threads) + 1), threads>>>(csr, g->n, g->m, offset_to, edge_u);
		err = cudaGetLastError();
	}

	unsigned int* h_block_explored = (unsigned int*)malloc(sizeof(unsigned int) * blocks);

	for (unsigned int level = 0u; err ==cudaSuccess ; ++level)
	{
    		/* 1. Azzera il flag per blocco prima di ogni step */
    		if(err == cudaSuccess) err = cudaMemset(d_block_explored, 0, sizeof(unsigned int) * blocks);

    		/* 2. Lancia lo step della BFS */
    		bfs_step_kernel<<<blocks, threads>>>(d_csr_data, n_arcs, o_heads, level, d_dist, d_parent, d_block_explored, d_edge_u);

		err = cudaGetLastErrro();

    		if(err == cudaSuccess) err = cudaDeviceSynchronize();

    		/* 3. Controlla se almeno un blocco ha fatto lavoro */
    		if(err == cudaSuccess) err = ecudaMemcpy(h_block_explored, d_block_explored, sizeof(unsigned int) * blocks, cudaMemcpyDeviceToHost);
	
    		int any_explored = 0;
    		for (unsigned int b = 0u; b < blocks; ++b)
    		{
        		if (h_block_explored[b] != 0u)
        		{
            			any_explored = 1;
            			break;
        		}
    		}

    		if (!any_explored) break;
	}
	
	if(err == cudaSuccess) err = cudaMemcpy(t->parent, d_parent, sizeof(unsigned int) * g->n, cudaMemcpyDeviceToHost);
	if(err == cudaSuccess) err = cudaMemcpy(t->dist, d_dist, sizeof(unsigned int) * g->n, cudaMemcpyDeviceToHost);

	//FREE GPU
        cudaFree(d_bfs_state);
        cudaFree(d_dist);
        cudaFree(d_parent);
        cudaFree(d_explored);
        cudaFree(d_block_explored);
        cudaFree(d_csr);
        //FREE HOST
        free(h_block_explored);

	if(err != cudaSuccess)
	{
		fprintf(stderr, "cuda_bfs: %s\n", cudaGetErrorString(err));
		return -1;
	}
	
	return 0;
}

/*
   Vertex centric
 */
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

/*
   Edge centric
 */
__global__ void bfs_step_kernel(
	const char* csr_data,
    	unsigned int n_arcs,
    	size_t o_heads,
    	unsigned int level,
	unsigned int* dist,
	unsigned int* parent,
	unsigned int* block_explored,   /* dimensione: gridDim.x, inizializzato a 0 */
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
	/* Riduzione a livello di warp (senza atomiche) */
	unsigned int mask = __activemask();
	if (__any_sync(mask, did_work))
	{
		s_explored = 1u; //piu wrap possono scrivere cointepornaeamente ma non è un problema
	}
	__syncthreads();

	/* Un solo thread per blocco scrive nella sua casella dedicata */
	if (threadIdx.x == 0 && s_explored)
	{
		block_explored[blockIdx.x] = 1u;
	}
}
