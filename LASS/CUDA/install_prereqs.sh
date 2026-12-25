#!/usr/bin/env bash
set -euo pipefail

if ! command -v apt-get >/dev/null; then
    echo 'This installer uses apt. See LASS/CUDA/README.md for shared cluster setup.' >&2
    exit 1
fi

script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_root=$(cd -- "$script_dir/../.." && pwd)
apt=(apt-get)
if (( EUID != 0 )); then
    apt=(sudo apt-get)
fi

packages=(build-essential libsndfile1-dev python3 python3-venv)
if ! command -v nvcc >/dev/null; then
    packages+=(nvidia-cuda-toolkit)
fi

"${apt[@]}" update
"${apt[@]}" install -y --no-install-recommends "${packages[@]}"

if ! command -v cmake >/dev/null ||
   ! dpkg --compare-versions "$(cmake --version | awk 'NR == 1 { print $3 }')" ge 3.25; then
    prereq_env="$repo_root/build-lass-prereqs"
    python3 -m venv "$prereq_env"
    "$prereq_env/bin/python" -m pip install -r "$script_dir/requirements.txt"
    printf 'Activate the environment in your build shell with\n  source %q\n' \
        "$prereq_env/bin/activate"
fi
