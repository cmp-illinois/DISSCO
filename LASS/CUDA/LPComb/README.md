# CUDA low-pass comb filter

`LPCombFilter` implements a delayed feedback comb. `Reverb::do_reverb_SoundSample` calls `LPCombFilter::do_filter_bank_buffer` with one channel at a time and averages the outputs of its six combs. Reverb then applies the all-pass filter and wet/dry envelope on the CPU.

## Implementation

For an input sample `x`, the filter reads the oldest delay-line value `y`. It computes `state = y + lowPassGain * state` and writes `x + gain * state` back to the delay line. The filter outputs `y` and advances the ring cursor. A buffer may start with history left over from a previous call.

CUDA uploads one copy of the input channel and assigns a block to each comb. Within a delay-length window, all delayed samples are already known. Threads write those samples to adjacent output positions, then use a CUB block scan to establish the low-pass state for each slice and compute the feedback for the next window. Delay lines that fit stay in shared memory between windows. One device allocation holds the bank's scratch buffers. A second kernel averages the comb outputs in filter order. The backend copies back the average, the delay lines, and the final low-pass states. This preserves continuity across buffers, including when a subsequent call uses the CPU. Reverb resets its histories between multitrack channels. [CUB block scan](https://nvidia.github.io/cccl/unstable/cub/api/classcub_1_1BlockScan.html)

CUDA is attempted for a bank buffer of at least 32,768 samples when all delays are at least 128 samples and all filters have finite low-pass state and satisfy `abs(gain) + abs(lowPassGain) < 1`. These dispatch thresholds are heuristics. Other inputs, missing GPUs, and CUDA errors use the CPU path. Single-sample calls also use the CPU. The float scan changes the order of arithmetic, so the tests use numerical tolerances.

| File | Role |
| --- | --- |
| [`LPCombCuda.cu`](LPCombCuda.cu) | Runs the comb-bank scan and averaging kernels and transfers the output and state. |
| [`LPCombCuda.h`](LPCombCuda.h) | Declares the state exchanged with the backend and counts completed GPU bank calls. |
| [`LPCombCudaTest.cpp`](LPCombCudaTest.cpp) | Checks impulse responses, streamed state, dispatch around the size threshold, and the public multitrack reverb path against CPU samples. |
| [`LPCombBenchmark.cpp`](LPCombBenchmark.cpp) | Runs deterministic filter-bank and full reverb workloads and emits timing CSV. |
| [`compare_benchmark.py`](compare_benchmark.py) | Configures the shared report runner for LPComb. |
| `comparison_results.txt` | Generated report with correctness, benchmark timings, and run status. |

## Build

Use the [shared prerequisites](../README.md) and run these Bash commands from the DISSCO checkout root. On Colab, start the cell with `%%bash`, `set -e`, and `cd /content/DISSCO`. On ICRN, use the terminal in your GPU workspace. Build both versions on the same host with matching Release options.

```bash
if [[ -x build-lass-prereqs/bin/cmake ]]; then
    source build-lass-prereqs/bin/activate
fi

lass_flags=(
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_STANDARD=20
  -DCMAKE_MODULE_PATH="$PWD/cmake-modules" -DBUILD_TESTING=ON
)

cmake -S LASS -B build-lass-cpu "${lass_flags[@]}" -DLASS_ENABLE_CUDA=OFF
cmake --build build-lass-cpu --target lass-lpcomb-cpu-test lass-lpcomb-benchmark --parallel 4

cmake -S LASS -B build-lass-cuda "${lass_flags[@]}" \
  -DLASS_ENABLE_CUDA=ON -DCMAKE_CUDA_ARCHITECTURES="${LASS_CUDA_ARCH:-native}"
cmake --build build-lass-cuda --target lass-cuda-lpcomb-test lass-lpcomb-benchmark --parallel 4
```

The CUDA configuration should print `CUDA low-pass comb filtering enabled`. On a Delta login node, set `LASS_CUDA_ARCH` to the target GPU architecture before configuring. Use the GPU allocation for the correctness test and both benchmarks.

## Run and save the comparison

```bash
ctest --test-dir build-lass-cpu -R '^lass-lpcomb-cpu$' --output-on-failure
python3 LASS/CUDA/LPComb/compare_benchmark.py --run build-lass-cpu build-lass-cuda
```

The comparison runs GPU correctness first and saves `LASS/CUDA/LPComb/comparison_results.txt`. Add `--quick --repetitions 1` for one case per suite. `--suite filter` selects the comb bank and `--suite reverb` selects the full reverb call. Use `--output PATH` to retain multiple runs. Exit status `77` saves a skipped report when there is no usable GPU. Exit status `1` saves a failed report. Either status from correctness prevents benchmark timings from running.

Use `--large` to add 32-channel banks, longer buffers up to 256 seconds, and full reverb workloads up to 32 seconds across eight channels. The 128-second, 16-channel bank contains 98,304,000 samples at 48 kHz.

The standalone CUDA correctness command is `ctest --test-dir build-lass-cuda -R '^lass-cuda-lpcomb$' --output-on-failure`. The CPU test checks the buffer bank and reverb against scalar LASS calls. The CUDA test adds direct kernel impulses at delays of 1, 257, and 20,011 samples, including a delay line large enough for the global-memory path. Its streaming test also uses varied delays, negative and near-unit low-pass gains, partial windows, and a CPU buffer after two GPU calls to check state transfer. The multitrack test checks two independent channels and a changing wet/dry envelope. Each sample uses `abs(actual - cpu) <= 0.0002 + 0.001 * abs(cpu)`. The report includes maximum absolute and RMS errors, the largest fraction of that limit used, and the count of samples over the limit.

The `filter` suite measures the average of six combs for 1 to 32 seconds and 1 to 8 channels at 48 kHz. The `reverb` suite measures `Reverb::do_reverb_MultiTrack`, including the all-pass filter and envelope, for 1 to 8 seconds and 1 to 4 channels. The medians include buffer allocation and the CUDA transfers. Every CUDA warm-up and timed iteration must complete one GPU bank call per channel. `CPU/CUDA` is the speedup ratio, so `2.0x` means CUDA took half the time. Sampled magnitude sums provide a quick output check, while the correctness section checks individual samples.

For a shared result, include the report, source revision, CPU and GPU models, CUDA toolkit, and driver. A speedup depends on the device, buffer size, and the portion of reverb time spent in the comb bank.
