# PRD-MST contro ECL-MST — `bench-NVIDIA_RTX_PRO_4000_Blackwell-20261204-1557`

```
date: 2026-12-04T15:57:40+00:00
name, memory.total [MiB], driver_version, compute_cap, clocks.max.sm [MHz], clocks.max.memory [MHz]
NVIDIA RTX PRO 4000 Blackwell, 24467 MiB, 595.91.07, 12.0, 3090 MHz, 14001 MHz
Cuda compilation tools, release 13.2, V13.2.86
Build cuda_13.2.r13.2/compiler.37953736_0
CPU(s):                                  128
Model name:                              AMD EPYC 7B13 64-Core Processor
CPU(s) scaling MHz:                      47%
               total        used        free      shared  buff/cache   available
Mem:             251          34         123           0          95         217
TurboGraph: b08a3f3 
ECL-MST: db9000a 2023-12-01
REPS=3 RUNS=5
graphs: grid2d-2k rgg-4m-d8 rgg-1m-d32 rgg-250k-d128 er-1m-d32 er-250k-d128 real-pokec real-wiki-topcats real-gplus real-orkut grid2d-8k rgg-16m-d8 rgg-4m-d32 rgg-1m-d128 er-4m-d32 er-1m-d128 rmat-s22 rmat-s23 real-lj real-hollywood real-usa-road-rw
configurations:
  ecl-rep|ecl|bin/ecl-rep
  ecl-fix|ecl|bin/ecl-fix
  prd-cc|prd|-c 1.5 -t 0.2
  prd-cc-A|prd|-A
  prd-msf|prd|-m msf -c 1.5 -t 0.2
  fin-only|prd|-t 2
  prd-cc-csr|prd|-c 1.5 -t 0.2 -csr
  prd-cc-A-csr|prd|-A -csr
  prd-msf-csr|prd|-m msf -c 1.5 -t 0.2 -csr
```

## Tempi medi (ms, ± deviazione standard sulle ripetizioni)

| grafo | m/n | ecl-rep | ecl-fix | prd-cc | prd-cc-A | prd-msf | fin-only | prd-cc-csr | prd-cc-A-csr | prd-msf-csr |
|---|---|---|---|---|---|---|---|---|---|---|
| grid2d-2k | 2.0 | 7.89 ±0.00 | 7.88 ±0.01 | 5.90 ±0.01 | 6.59 ±0.02 | 5.13 ±0.00 | **4.80 ±0.01** | 6.68 ±0.03 | 7.36 ±0.05 | 5.89 ±0.00 |
| rgg-4m-d8 | 4.0 | 7.87 ±0.01 | 7.67 ±0.01 | 6.58 ±0.01 | 8.01 ±0.03 | 6.07 ±0.00 | **6.05 ±0.00** | 8.03 ±0.01 | 9.49 ±0.05 | 7.50 ±0.00 |
| rgg-1m-d32 | 16.0 | 3.51 ±0.00 | 3.01 ±0.01 | **2.82 ±0.01** | 2.90 ±0.03 | 2.95 ±0.01 | 5.07 ±0.01 | 4.07 ±0.02 | 4.18 ±0.01 | 4.22 ±0.01 |
| rgg-250k-d128 | 63.3 | 3.13 ±0.00 | 1.75 ±0.01 | **1.68 ±0.06** | 1.76 ±0.07 | 2.12 ±0.00 | 5.84 ±0.00 | 2.92 ±0.01 | 2.92 ±0.06 | 3.30 ±0.00 |
| er-1m-d32 | 16.0 | 3.86 ±0.00 | 3.83 ±0.00 | **3.03 ±0.01** | 3.31 ±0.07 | 4.17 ±0.01 | 9.94 ±0.01 | 4.30 ±0.02 | 4.55 ±0.02 | 5.43 ±0.01 |
| er-250k-d128 | 64.0 | 11.84 ±0.01 | 2.88 ±0.01 | **1.74 ±0.01** | 1.80 ±0.04 | 2.74 ±0.01 | 8.75 ±0.01 | 2.94 ±0.01 | 2.99 ±0.07 | 3.93 ±0.01 |
| real-pokec | 13.7 | 6.89 ±0.00 | **6.80 ±0.00** | 8.73 ±0.47 | 7.83 ±0.05 | 6.93 ±0.02 | 10.74 ±0.02 | 10.59 ±0.44 | 9.77 ±0.05 | 8.82 ±0.03 |
| real-wiki-topcats | 14.2 | 37.39 ±0.11 | 35.71 ±0.25 | 8.35 ±0.50 | **6.93 ±0.03** | 6.95 ±0.01 | 12.83 ±0.01 | 9.82 ±0.43 | 9.06 ±0.02 | 8.98 ±0.00 |
| real-gplus | 113.7 | 8.65 ±0.02 | 5.52 ±0.02 | 3.39 ±0.79 | **2.70 ±0.09** | 3.08 ±0.01 | 4.10 ±0.01 | 4.35 ±0.46 | 3.54 ±0.07 | 3.95 ±0.04 |
| real-orkut | 38.1 | 61.87 ±0.05 | 68.94 ±0.34 | 56.37 ±0.02 | **40.98 ±0.88** | 42.33 ±1.40 | 53.11 ±0.02 | 65.42 ±0.04 | 50.82 ±1.18 | 52.35 ±0.60 |
| grid2d-8k | 2.0 | 132.56 ±0.19 | 132.54 ±0.09 | 142.28 ±1.24 | 167.28 ±0.62 | 118.74 ±0.07 | **104.06 ±0.17** | 154.74 ±0.60 | 180.04 ±0.24 | 131.67 ±0.23 |
| rgg-16m-d8 | 4.0 | 33.67 ±0.01 | 32.13 ±0.01 | 34.77 ±0.12 | 39.60 ±0.10 | 28.52 ±0.07 | **27.03 ±0.03** | 40.85 ±0.13 | 45.33 ±0.18 | 34.32 ±0.03 |
| rgg-4m-d32 | 16.0 | 12.88 ±0.00 | **11.99 ±0.00** | 12.53 ±0.28 | 14.41 ±0.14 | 12.84 ±0.01 | 21.97 ±0.01 | 17.45 ±0.10 | 19.55 ±0.03 | 17.97 ±0.01 |
| rgg-1m-d128 | 63.7 | 6.22 ±0.01 | 6.38 ±0.01 | 6.19 ±0.03 | **6.13 ±0.07** | 8.38 ±0.01 | 24.95 ±0.02 | 10.94 ±0.02 | 11.00 ±0.11 | 13.17 ±0.02 |
| er-4m-d32 | 16.0 | 18.00 ±0.01 | 18.68 ±0.02 | **13.48 ±0.13** | 16.62 ±0.10 | 17.09 ±0.02 | 43.26 ±0.10 | 18.67 ±0.40 | 21.77 ±0.05 | 22.23 ±0.04 |
| er-1m-d128 | 64.0 | 52.78 ±0.28 | 18.88 ±0.02 | 6.47 ±0.02 | **6.38 ±0.01** | 11.30 ±0.03 | 39.86 ±0.04 | 11.33 ±0.04 | 11.24 ±0.00 | 16.13 ±0.01 |
| rmat-s22 | 15.3 | 28.12 ±0.04 | 27.39 ±0.06 | 11.20 ±0.23 | **11.00 ±0.12** | 13.61 ±0.03 | 33.49 ±0.05 | 16.27 ±0.08 | 16.02 ±0.04 | 18.61 ±0.02 |
| rmat-s23 | 15.4 | 49.14 ±0.22 | 48.92 ±0.22 | **25.22 ±0.16** | 27.52 ±0.07 | 28.71 ±0.10 | 65.54 ±0.04 | 35.17 ±0.08 | 37.45 ±0.34 | 38.90 ±0.10 |
| real-lj | 8.7 | 19.50 ±0.01 | 19.55 ±0.01 | 17.95 ±0.01 | 17.32 ±0.64 | **14.04 ±0.05** | 15.46 ±0.01 | 20.91 ±0.02 | 19.88 ±0.12 | 16.87 ±0.05 |
| real-hollywood | 49.5 | 39.10 ±0.07 | 38.88 ±0.01 | 25.80 ±0.04 | 25.78 ±0.02 | 27.45 ±0.04 | **20.27 ±0.01** | 30.93 ±0.28 | 30.77 ±0.02 | 32.45 ±0.01 |
| real-usa-road-rw | 1.2 | 20.93 ±0.01 | **20.92 ±0.01** | 35.93 ±0.04 | 43.84 ±0.15 | 34.78 ±0.01 | 27.33 ±0.02 | 39.18 ±0.02 | 47.03 ±0.17 | 38.09 ±0.02 |

## Speedup su ecl-rep (media / media; > 1 = PRD più veloce)

| grafo | prd-cc | prd-cc-A | prd-msf | fin-only | prd-cc-csr | prd-cc-A-csr | prd-msf-csr | migliore lista di archi | migliore CSR |
|---|---|---|---|---|---|---|---|---|---|
| grid2d-2k | 1.34x | 1.20x | 1.54x | 1.64x | 1.18x | 1.07x | 1.34x | 1.64x fin-only | 1.34x prd-msf-csr |
| rgg-4m-d8 | 1.20x | 0.98x | 1.30x | 1.30x | 0.98x | 0.83x | 1.05x | 1.30x fin-only | 1.05x prd-msf-csr |
| rgg-1m-d32 | 1.24x | 1.21x | 1.19x | 0.69x | 0.86x | 0.84x | 0.83x | 1.24x prd-cc | 0.86x prd-cc-csr |
| rgg-250k-d128 | 1.86x | 1.78x | 1.47x | 0.54x | 1.07x | 1.07x | 0.95x | 1.86x prd-cc | 1.07x prd-cc-csr |
| er-1m-d32 | 1.27x | 1.17x | 0.92x | 0.39x | 0.90x | 0.85x | 0.71x | 1.27x prd-cc | 0.90x prd-cc-csr |
| er-250k-d128 | 6.80x | 6.58x | 4.33x | 1.35x | 4.03x | 3.96x | 3.02x | 6.80x prd-cc | 4.03x prd-cc-csr |
| real-pokec | 0.79x | 0.88x | 0.99x | 0.64x | 0.65x | 0.71x | 0.78x | 0.99x prd-msf | 0.78x prd-msf-csr |
| real-wiki-topcats | 4.48x | 5.39x | 5.38x | 2.91x | 3.81x | 4.13x | 4.16x | 5.39x prd-cc-A | 4.16x prd-msf-csr |
| real-gplus | 2.55x | 3.20x | 2.80x | 2.11x | 1.99x | 2.44x | 2.19x | 3.20x prd-cc-A | 2.44x prd-cc-A-csr |
| real-orkut | 1.10x | 1.51x | 1.46x | 1.17x | 0.95x | 1.22x | 1.18x | 1.51x prd-cc-A | 1.22x prd-cc-A-csr |
| grid2d-8k | 0.93x | 0.79x | 1.12x | 1.27x | 0.86x | 0.74x | 1.01x | 1.27x fin-only | 1.01x prd-msf-csr |
| rgg-16m-d8 | 0.97x | 0.85x | 1.18x | 1.25x | 0.82x | 0.74x | 0.98x | 1.25x fin-only | 0.98x prd-msf-csr |
| rgg-4m-d32 | 1.03x | 0.89x | 1.00x | 0.59x | 0.74x | 0.66x | 0.72x | 1.03x prd-cc | 0.74x prd-cc-csr |
| rgg-1m-d128 | 1.01x | 1.02x | 0.74x | 0.25x | 0.57x | 0.57x | 0.47x | 1.02x prd-cc-A | 0.57x prd-cc-csr |
| er-4m-d32 | 1.34x | 1.08x | 1.05x | 0.42x | 0.96x | 0.83x | 0.81x | 1.34x prd-cc | 0.96x prd-cc-csr |
| er-1m-d128 | 8.16x | 8.28x | 4.67x | 1.32x | 4.66x | 4.69x | 3.27x | 8.28x prd-cc-A | 4.69x prd-cc-A-csr |
| rmat-s22 | 2.51x | 2.56x | 2.07x | 0.84x | 1.73x | 1.76x | 1.51x | 2.56x prd-cc-A | 1.76x prd-cc-A-csr |
| rmat-s23 | 1.95x | 1.79x | 1.71x | 0.75x | 1.40x | 1.31x | 1.26x | 1.95x prd-cc | 1.40x prd-cc-csr |
| real-lj | 1.09x | 1.13x | 1.39x | 1.26x | 0.93x | 0.98x | 1.16x | 1.39x prd-msf | 1.16x prd-msf-csr |
| real-hollywood | 1.52x | 1.52x | 1.42x | 1.93x | 1.26x | 1.27x | 1.21x | 1.93x fin-only | 1.27x prd-cc-A-csr |
| real-usa-road-rw | 0.58x | 0.48x | 0.60x | 0.77x | 0.53x | 0.45x | 0.55x | 0.77x fin-only | 0.55x prd-msf-csr |

## Riassunto

| configurazione | media geom. su ecl-rep | min | max | grafi vinti |
|---|---|---|---|---|
| prd-cc | 1.58x | 0.58x | 8.16x | 17/21 |
| prd-cc-A | 1.54x | 0.48x | 8.28x | 15/21 |
| prd-msf | 1.52x | 0.60x | 5.38x | 17/21 |
| fin-only | 0.94x | 0.25x | 2.91x | 11/21 |
| prd-cc-csr | 1.19x | 0.53x | 4.66x | 9/21 |
| prd-cc-A-csr | 1.16x | 0.45x | 4.69x | 10/21 |
| prd-msf-csr | 1.17x | 0.47x | 4.16x | 12/21 |
| migliore PRD, lista di archi (a posteriori) | 1.79x | 0.77x | 8.28x | 19/21 |
| migliore PRD, CSR (a posteriori) | 1.28x | 0.55x | 4.69x | 13/21 |

Le righe "migliore" scelgono la configurazione a posteriori per ogni grafo: sono un limite superiore, non un risultato da riportare come tale.

## Budget adattivo (-A) contro budget fisso (prd-cc)

| grafo | prd-cc (round) | prd-cc-A (round) | guadagno -A | fin-only | prd-msf |
|---|---|---|---|---|---|
| grid2d-2k | 5.90 (2) | 6.59 (3) | 0.89x | 4.80 | 5.13 |
| rgg-4m-d8 | 6.58 (2) | 8.01 (4) | 0.82x | 6.05 | 6.07 |
| rgg-1m-d32 | 2.82 (2) | 2.90 (4) | 0.97x | 5.07 | 2.95 |
| rgg-250k-d128 | 1.68 (2) | 1.76 (5) | 0.96x | 5.84 | 2.12 |
| er-1m-d32 | 3.03 (3) | 3.31 (4) | 0.92x | 9.94 | 4.17 |
| er-250k-d128 | 1.74 (3) | 1.80 (4) | 0.97x | 8.75 | 2.74 |
| real-pokec | 8.73 (3) | 7.83 (3) | 1.11x | 10.74 | 6.93 |
| real-wiki-topcats | 8.35 (3) | 6.93 (3) | 1.20x | 12.83 | 6.95 |
| real-gplus | 3.39 (3) | 2.70 (7) | 1.25x | 4.10 | 3.08 |
| real-orkut | 56.37 (1) | 40.98 (5) | 1.38x | 53.11 | 42.33 |
| grid2d-8k | 142.28 (2) | 167.28 (3) | 0.85x | 104.06 | 118.74 |
| rgg-16m-d8 | 34.77 (2) | 39.60 (3) | 0.88x | 27.03 | 28.52 |
| rgg-4m-d32 | 12.53 (2) | 14.41 (3) | 0.87x | 21.97 | 12.84 |
| rgg-1m-d128 | 6.19 (3) | 6.13 (3) | 1.01x | 24.95 | 8.38 |
| er-4m-d32 | 13.48 (3) | 16.62 (3) | 0.81x | 43.26 | 17.09 |
| er-1m-d128 | 6.47 (3) | 6.38 (3) | 1.01x | 39.86 | 11.30 |
| rmat-s22 | 11.20 (3) | 11.00 (4) | 1.02x | 33.49 | 13.61 |
| rmat-s23 | 25.22 (3) | 27.52 (3) | 0.92x | 65.54 | 28.71 |
| real-lj | 17.95 (1) | 17.32 (3) | 1.04x | 15.46 | 14.04 |
| real-hollywood | 25.80 (1) | 25.78 (1) | 1.00x | 20.27 | 27.45 |
| real-usa-road-rw | 35.93 (1) | 43.84 (2) | 0.82x | 27.33 | 34.78 |

-A rispetto a prd-cc: media geometrica 0.976x, peggiore 0.81x, migliore 1.38x.

## Costo dell'input CSR (conversione dentro il tempo misurato)

| grafo | prd-cc-csr − prd-cc | prd-cc-A-csr − prd-cc-A | prd-msf-csr − prd-msf |
|---|---|---|---|
| grid2d-2k | +0.78 ms (+13%) | +0.77 ms (+12%) | +0.76 ms (+15%) |
| rgg-4m-d8 | +1.45 ms (+22%) | +1.48 ms (+18%) | +1.43 ms (+24%) |
| rgg-1m-d32 | +1.25 ms (+44%) | +1.27 ms (+44%) | +1.27 ms (+43%) |
| rgg-250k-d128 | +1.23 ms (+73%) | +1.16 ms (+66%) | +1.17 ms (+55%) |
| er-1m-d32 | +1.27 ms (+42%) | +1.24 ms (+37%) | +1.26 ms (+30%) |
| er-250k-d128 | +1.20 ms (+69%) | +1.19 ms (+66%) | +1.19 ms (+43%) |
| real-pokec | +1.86 ms (+21%) | +1.93 ms (+25%) | +1.89 ms (+27%) |
| real-wiki-topcats | +1.47 ms (+18%) | +2.13 ms (+31%) | +2.03 ms (+29%) |
| real-gplus | +0.97 ms (+29%) | +0.84 ms (+31%) | +0.87 ms (+28%) |
| real-orkut | +9.05 ms (+16%) | +9.84 ms (+24%) | +10.02 ms (+24%) |
| grid2d-8k | +12.45 ms (+9%) | +12.76 ms (+8%) | +12.93 ms (+11%) |
| rgg-16m-d8 | +6.08 ms (+17%) | +5.73 ms (+14%) | +5.80 ms (+20%) |
| rgg-4m-d32 | +4.92 ms (+39%) | +5.14 ms (+36%) | +5.13 ms (+40%) |
| rgg-1m-d128 | +4.76 ms (+77%) | +4.87 ms (+79%) | +4.79 ms (+57%) |
| er-4m-d32 | +5.19 ms (+39%) | +5.15 ms (+31%) | +5.15 ms (+30%) |
| er-1m-d128 | +4.86 ms (+75%) | +4.86 ms (+76%) | +4.83 ms (+43%) |
| rmat-s22 | +5.07 ms (+45%) | +5.02 ms (+46%) | +5.00 ms (+37%) |
| rmat-s23 | +9.95 ms (+39%) | +9.94 ms (+36%) | +10.19 ms (+35%) |
| real-lj | +2.96 ms (+17%) | +2.56 ms (+15%) | +2.84 ms (+20%) |
| real-hollywood | +5.13 ms (+20%) | +4.99 ms (+19%) | +4.99 ms (+18%) |
| real-usa-road-rw | +3.25 ms (+9%) | +3.19 ms (+7%) | +3.31 ms (+10%) |

