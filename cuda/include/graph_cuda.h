#ifndef GRAPH_CUDA_H
#define GRAPH_CUDA_H

#ifdef __cplusplus
extern "C" {
#endif

/* Number of usable GPUs, 0 if there is none. */
int cuda_device_count(void);

/* out[i] = a[i] + b[i], computed on the GPU. Returns 0, or -1 on error. */
int cuda_add(const int* a, const int* b, int* out, int n);

#ifdef __cplusplus
}
#endif

#endif
