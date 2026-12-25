# CUDA biquad filter

LASS mixes a sound's partials before applying `BiQuadFilter`. The CUDA backend accelerates that filter step through `Filter::do_filter_MultiTrack`. Sound-level reverb and spatialization can follow it. The tests build their inputs in memory and need no audio files or playback device.

## Implementation

The CPU and CUDA paths use the same five normalized coefficients for the low-pass, high-pass, band-pass, notch, peaking EQ, low-shelf, and high-shelf modes. Each output sample uses the current input, two previous inputs, and two previous outputs. CUDA batches independent channels and assigns a thread block to each 1,024-sample tile. A block scan computes the effect of each eight-sample slice on the filter state. A second kernel carries the state between tiles within each channel, and a third evaluates the slices from those starting states. Block loads and stores group adjacent samples into coalesced memory accesses. The implementation allocates one workspace per batch. Batches go up to 16 Mi samples, with longer single channels processed in their own batch. The different arithmetic order can produce small sample differences. [CUB block load](https://nvidia.github.io/cccl/unstable/cub/api/classcub_1_1BlockLoad.html) · [CUB block scan](https://nvidia.github.io/cccl/unstable/cub/api/classcub_1_1BlockScan.html)

A CUDA build attempts GPU filtering when the instance has clean filter history, its coefficients are finite, and the multitrack input has at least 32,768 samples across all channels. That threshold is a heuristic. The filter uses the CPU path for shorter input, existing filter history, an unavailable GPU, or a CUDA error. Each subsequent channel starts with zero history. Single-sample calls use the CPU recurrence.

| File | Role |
| --- | --- |
| [`BiquadCuda.cu`](BiquadCuda.cu) | Selects a usable GPU, transfers buffers, launches the chunk kernels, and tracks completed CUDA calls. |
| [`BiquadCuda.h`](BiquadCuda.h) | Declares the normalized coefficient format and backend interface. |
| [`BiquadCudaTest.cpp`](BiquadCudaTest.cpp) | Compares CUDA samples with a CPU reference and checks that the public two-channel filter uses CUDA. |
| [`BiquadBenchmark.cpp`](BiquadBenchmark.cpp) | Builds against either backend and emits CSV for identical filter-only and sound-render workloads. |
| [`compare_benchmark.py`](compare_benchmark.py) | Configures the [shared report runner](../benchmark_report.py) for Biquad. It can also compare two existing benchmark CSVs. |
| `comparison_results.txt` | Generated report with correctness statistics, benchmark comparisons, and the run status. |

## Build

Complete the [shared CUDA setup](../README.md), then run these Bash commands from the DISSCO repository root. On Colab, start the cell with `%%bash`, `set -e`, and `cd /content/DISSCO`. Use the same checkout, host compiler, and Release options for both builds.

```bash
if [[ -x build-lass-prereqs/bin/cmake ]]; then
    source build-lass-prereqs/bin/activate
fi

lass_flags=(
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_STANDARD=20
  -DCMAKE_MODULE_PATH="$PWD/cmake-modules" -DBUILD_TESTING=ON
)

cmake -S LASS -B build-lass-cpu "${lass_flags[@]}" -DLASS_ENABLE_CUDA=OFF
cmake --build build-lass-cpu --target lass-biquad-benchmark --parallel 4

cmake -S LASS -B build-lass-cuda "${lass_flags[@]}" \
  -DLASS_ENABLE_CUDA=ON -DCMAKE_CUDA_ARCHITECTURES="${LASS_CUDA_ARCH:-native}"
cmake --build build-lass-cuda \
  --target lass-cuda-biquad-test lass-biquad-benchmark --parallel 4
```

`native` targets the GPUs visible to CMake at configuration time. For a build on a Delta login node, set `LASS_CUDA_ARCH` to the architecture of the allocated GPU, such as `80` for A100. The CUDA configuration must print `CUDA biquad filtering enabled`. If the `lass-cuda-biquad-test` target is missing, check `nvcc --version` and configure again. If changing the toolkit or host compiler, use a fresh build directory. [CMake CUDA architectures](https://cmake.org/cmake/help/latest/prop_tgt/CUDA_ARCHITECTURES.html)

## Run and save the comparison

Run inside a GPU session or allocation. The default run checks correctness first, then measures both benchmark suites with one warm-up and three timed repetitions per case.

```bash
python3 LASS/CUDA/Biquad/compare_benchmark.py --run build-lass-cpu build-lass-cuda
```

The command prints the comparison and saves it to `LASS/CUDA/Biquad/comparison_results.txt`. It overwrites the previous report on each run. Pass `--output PATH` to keep separate reports. Use `--quick --repetitions 1` for the smallest case in each suite, or `--suite filter` / `--suite render` to select one suite. Exit status `0` means success, `1` means failure, and `77` means there was no usable GPU. The report records failed and skipped runs. A successful correctness test is required before timing begins.

Use `--large` for more channel counts, longer buffers, and larger renders. For the extended filter measurements alone, run `python3 LASS/CUDA/Biquad/compare_benchmark.py --run build-lass-cpu build-lass-cuda --large --suite filter`.

To rerun correctness on its own, use `ctest --test-dir build-lass-cuda -R '^lass-cuda-biquad$' --output-on-failure`. A CTest result of `Skipped` indicates an unavailable GPU. On Delta, check `nvidia-smi -L` inside the GPU allocation. If an executable has a missing shared library, use `ldd ./build-lass-cuda/lass-cuda-biquad-test` and check the `LD_LIBRARY_PATH` from the [shared setup](../README.md#libsndfile-on-a-cluster-without-administrator-access).

You can also save the raw timings and compare them later. Use the same options for both executables. CSV import reports timings and sampled magnitudes.

```bash
./build-lass-cpu/lass-biquad-benchmark > cpu.csv
./build-lass-cuda/lass-biquad-benchmark > cuda.csv
python3 LASS/CUDA/Biquad/compare_benchmark.py cpu.csv cuda.csv --output timing_only.txt
```

## Read the results

- **Correctness.** Direct kernel cases cover moderate feedback, repeated-pole feedback, and near-unit poles. The longest probe has 1,048,583 samples and a partial final tile. The public-path test uses unequal channel lengths, an empty channel, and different input phases. It checks the output shape and requires GPU completion for each nonempty channel. The report includes the sample count, maximum absolute error, RMS error, maximum fraction of the tolerance used, and the number of samples that exceeded it. Each sample must satisfy `abs(CUDA - CPU) <= atol + rtol * abs(CPU)`. The absolute tolerance `atol` is `0.0002` except for the near-unit-pole cases, which use `0.001`. The relative tolerance `rtol` is `0.001` for every case.
- **Filter timings.** The default `filter` suite applies the biquad to 48 kHz buffers spanning 1 to 32 seconds and 2 to 8 channels. Extended cases include 256 seconds in stereo, 32 channels at 8 seconds, and 128 seconds across 16 channels. The last case contains 98,304,000 samples. The median wall time includes allocations, transfers, and the synchronous result from the filter API.
- **Render timings.** The `render` suite measures a full LASS `Sound::render` call with modulation, mixing, and the biquad. `--large` adds 16- and 32-second renders with eight channels. At fixed duration and channel count, adding partials increases CPU synthesis work while the filter processes the same number of samples. The CUDA executable verifies that each channel used CUDA for every iteration in both suites.
- **Speedup and sampled magnitudes.** `CPU/CUDA` divides the CPU median time by the CUDA median time. A value of `2.0x` means CUDA took half as long and `0.5x` means it took twice as long. The sampled magnitude sums and their difference are output sanity checks. Use the correctness section for sample-level agreement.

When sharing a benchmark, include the report, source revision, CPU and GPU models, and the output of `nvcc --version` and `nvidia-smi`. Run the two builds on the same host and keep the workload options matched.
