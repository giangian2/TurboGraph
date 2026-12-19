#include "./include/graph_cuda.h"
#include <cuda_runtime.h>

int cuda_device_count(void)
{
    int n = 0;
    return cudaGetDeviceCount(&n) == cudaSuccess ? n : 0;
}
