# LASS CUDA filters

LASS uses optional CUDA backends for audio filters. See the [Biquad](Biquad/README.md) and [LPComb](LPComb/README.md) guides for each backend's build, tests, and comparison report.

## Requirements

| Dependency | Purpose |
| --- | --- |
| CMake 3.25 or newer, Make, and C/C++ compilers with C++20 support | Configure and build standalone LASS |
| libsndfile headers and link library | Required by the LASS build |
| Python 3.9 or newer | Run the comparison scripts |
| CUDA toolkit with `nvcc`, CUB headers, and a compatible host compiler | Compile the CUDA backends |
| NVIDIA GPU with a working driver | Run the CUDA test and benchmark |

Standalone LASS needs no Qt installation. The comparison scripts use the Python standard library. [NVIDIA's Linux installation guide](https://docs.nvidia.com/cuda/cuda-installation-guide-linux/) lists the supported GPUs, distributions, and host compilers for each toolkit.

### Ubuntu and Debian

From the DISSCO repository root, run the shared package installer. It uses the existing CUDA toolkit when `nvcc` is on `PATH` and installs the distribution's `nvidia-cuda-toolkit` package otherwise. It uses [requirements.txt](requirements.txt) to install CMake in a local virtual environment when the system version is missing or too old. Start with a Linux host whose NVIDIA driver already works.

```bash
bash LASS/CUDA/install_prereqs.sh
if [[ -x build-lass-prereqs/bin/cmake ]]; then
    source build-lass-prereqs/bin/activate
fi
```

If your GPU needs a newer toolkit than your distribution provides, install a compatible toolkit and put its `nvcc` on `PATH` before running the installer. [NVIDIA toolkit installation guide](https://docs.nvidia.com/cuda/cuda-installation-guide-linux/)

### Google Colab

Select a GPU under **Runtime → Change runtime type**. Put a DISSCO checkout containing these files at `/content/DISSCO`, then run this cell. [Google Colab FAQ](https://research.google.com/colaboratory/faq.html)

```bash
%%bash
set -e
cd /content/DISSCO
nvidia-smi -L
bash LASS/CUDA/install_prereqs.sh
```

Run the build and test commands from the filter README in `%%bash` cells, with `cd /content/DISSCO` at the start of each cell. Download the generated report from Colab's Files pane before ending the runtime.

### UIUC NCSA ICRN JupyterHub

Start a workspace with an A100 or H200 slice from the Hub Control Panel. In a VS Code workspace, open **View → Terminal**. Run the checks below, including `nvidia-smi -L` and `nvcc --version`, before using the filter's build instructions. If `nvcc` is missing, use a user-installed CUDA Toolkit compatible with the workspace's driver. If libsndfile is missing, use the user-owned installation below. [ICRN server options](https://docs.ncsa.illinois.edu/systems/icrn/en/latest/user_guide/accessing.html) · [ICRN VS Code](https://docs.ncsa.illinois.edu/systems/icrn/en/latest/user_guide/vscode.html) · [NVIDIA toolkit installation](https://docs.nvidia.com/cuda/cuda-installation-guide-linux/)

External API automation needs the running server's base URL and a short-lived token with access to that server. Request it at `/hub/token`. Authenticate to the server's `/api/status` endpoint before uploading or starting a kernel, using the `/user/…` server base without the VS Code application path or a query string. [JupyterHub token setup](https://jupyterhub.readthedocs.io/en/stable/howto/rest.html#create-an-api-token) · [Jupyter Server REST API](https://jupyter-server.readthedocs.io/en/stable/developers/rest-api.html)

### UIUC NCSA Delta

Load a CUDA toolkit and obtain an allocation for the GPU run. This example uses an A100 partition and a CUDA 13.2 module. Check the available module versions, partitions, and accounts before using the example. [Delta software](https://docs.ncsa.illinois.edu/systems/delta/en/latest/user_guide/software.html), [Delta GPU jobs](https://docs.ncsa.illinois.edu/systems/delta/en/latest/user_guide/running_jobs.html)

```bash
module spider cuda
module load cuda/13.2
accounts
sinfo -p gpuA100x4-interactive
export DELTA_GPU_ACCOUNT=your_gpu_account
srun --account="$DELTA_GPU_ACCOUNT" --partition=gpuA100x4-interactive \
  --time=00:30:00 --nodes=1 --ntasks=1 --cpus-per-task=4 \
  --mem=16g --gpus-per-node=1 --pty bash
```

Run both benchmarks inside the same GPU allocation so they use the same host. Check `printenv SLURM_JOB_ID` and `nvidia-smi -L` from the allocated shell. You can compile on a login node by setting the target GPU architecture explicitly, for example `LASS_CUDA_ARCH=80` for A100 in the Biquad build commands. Keep the same host compiler and libsndfile paths for both builds.

### libsndfile on a cluster without administrator access

If libsndfile is already available, use its installation prefix. A site module or an environment containing the libsndfile development files can provide it. Otherwise, build it into a directory you own. The example uses the upstream 1.2.2 source and disables optional codecs and utilities. [libsndfile 1.2.2 release](https://github.com/libsndfile/libsndfile/releases/tag/1.2.2)

```bash
git clone --depth 1 --branch 1.2.2 \
  https://github.com/libsndfile/libsndfile.git "$HOME/libsndfile-1.2.2-src"
export LASS_SNDFILE_PREFIX="$HOME/.local/libsndfile-1.2.2"
cmake -S "$HOME/libsndfile-1.2.2-src" -B "$HOME/libsndfile-1.2.2-build" \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$LASS_SNDFILE_PREFIX" \
  -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_SHARED_LIBS=ON -DBUILD_TESTING=OFF \
  -DBUILD_PROGRAMS=OFF -DBUILD_EXAMPLES=OFF -DENABLE_EXTERNAL_LIBS=OFF -DENABLE_MPEG=OFF
cmake --build "$HOME/libsndfile-1.2.2-build" --parallel 4
cmake --install "$HOME/libsndfile-1.2.2-build"
```

Set `LASS_SNDFILE_PREFIX` to the chosen installation and run the following commands in both the build and GPU job shells. Use `lib64` in place of `lib` if that is where the library is installed.

```bash
test -r "$LASS_SNDFILE_PREFIX/include/sndfile.h"
test -r "$LASS_SNDFILE_PREFIX/lib/libsndfile.so"
export CMAKE_PREFIX_PATH="$LASS_SNDFILE_PREFIX${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
export LD_LIBRARY_PATH="$LASS_SNDFILE_PREFIX/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
```

For a nonstandard layout, pass `-DSNDFILE_INCLUDE_DIR=...` and `-DSNDFILE_LIBRARY=...` explicitly when configuring both builds.

## Before building

Run these checks in the shell where you configured the environment. Check the GPU from the runtime or job allocation that will run the tests. `nvcc --version` reports the toolkit version. `nvidia-smi` reports the driver and GPU.

```bash
cmake --version
cc --version
c++ --version
make --version
python3 --version
nvcc --version
nvidia-smi -L
```

## Adding a CUDA filter

Give each filter its own directory under `LASS/CUDA/`.

1. Include the CUDA implementation and the headers needed to integrate it with LASS. Document when callers use the GPU and when they use the CPU path.
2. Write a `README.md` that explains each source file and script, the filter behavior, the build and run commands, and how to interpret the tests and benchmarks. Link to this guide for shared prerequisites.
3. Provide correctness tests and matched CPU/GPU benchmarks. Save a `comparison_results.txt` with the workloads, numerical tolerances and observed errors, timings, and CPU/GPU ratios. Make skipped or failed comparisons clear in the report and verify that GPU timing runs actually used CUDA.

`CudaRuntime.h`, `CudaRuntime.cu`, and `CudaRuntime.cuh` provide shared device detection and CUDA resource handling. `SampleComparison.h` measures sample errors. `benchmark_report.py` runs the test and benchmark executables and writes the report for each filter's comparison entry point.
