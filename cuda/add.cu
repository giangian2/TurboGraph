#include "./include/graph_cuda.h"
#include <cuda_runtime.h>
#include <stdio.h>

/* Runs on the GPU, once per thread: each thread adds one element. */
__global__ void add_kernel(const int* a, const int* b, int* out, int n)
{
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i < n)
        out[i] = a[i] + b[i];
}

/* Runs on the CPU: copies the data over, launches the kernel, copies back. */
int cuda_add(const int* a, const int* b, int* out, int n)
{
    if (n <= 0)
        return -1;

    size_t    bytes = (size_t)n * sizeof(int);
    int*      d_a   = NULL;
    int*      d_b   = NULL;
    int*      d_out = NULL;
    const int threads = 256;
    const int blocks  = (n - 1) / threads + 1;

    cudaError_t err = cudaMalloc((void**)&d_a, bytes);
    if (err == cudaSuccess) err = cudaMalloc((void**)&d_b, bytes);
    if (err == cudaSuccess) err = cudaMalloc((void**)&d_out, bytes);
    if (err == cudaSuccess) err = cudaMemcpy(d_a, a, bytes, cudaMemcpyHostToDevice);
    if (err == cudaSuccess) err = cudaMemcpy(d_b, b, bytes, cudaMemcpyHostToDevice);
    if (err == cudaSuccess)
    {
        add_kernel<<<blocks, threads>>>(d_a, d_b, d_out, n);
        err = cudaGetLastError();
    }
    if (err == cudaSuccess) err = cudaMemcpy(out, d_out, bytes, cudaMemcpyDeviceToHost);

    cudaFree(d_a);
    cudaFree(d_b);
    cudaFree(d_out);

    if (err != cudaSuccess)
    {
        fprintf(stderr, "cuda_add: %s\n", cudaGetErrorString(err));
        return -1;
    }
    return 0;
}

