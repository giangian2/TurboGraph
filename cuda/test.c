#include "./include/graph_cuda.h"
#include <stdio.h>

#define N 1000

int main(void)
{
    static int a[N], b[N], out[N];

    printf("GPUs: %d\n", cuda_device_count());
    for (int i = 0; i < N; i++)
    {
        a[i] = i;
        b[i] = 2 * i;
    }
    if (cuda_add(a, b, out, N) != 0)
        return 1;
    for (int i = 0; i < N; i++)
        if (out[i] != 3 * i)
        {
            printf("FAIL at %d: %d instead of %d\n", i, out[i], 3 * i);
            return 1;
        }
    printf("OK\n");
    return 0;
}

