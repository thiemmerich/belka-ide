#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
macos=0
if [[ "$(uname -s)" == "Darwin" ]]; then
    macos=1
fi

build_type="Release"
for arg in "$@"; do
    case "$arg" in
        --release) build_type="Release" ;;
        --debug) build_type="Debug" ;;
        -h|--help)
            echo "Uso: scripts/build.sh [--release|--debug]"
            exit 0
            ;;
        *)
            echo "Opção desconhecida: $arg" >&2
            exit 2
            ;;
    esac
done

if [[ $macos -eq 1 ]] && command -v brew >/dev/null 2>&1; then
    export CMAKE_PREFIX_PATH="$(brew --prefix qt)${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
    export PKG_CONFIG_PATH="$(brew --prefix qt)/lib/pkgconfig:$(brew --prefix)/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
fi

modules=(Qt6Core Qt6Gui Qt6Widgets Qt6Network Qt6Concurrent Qt6Svg Qt6Test libgit2 vterm)
if [[ $macos -eq 0 ]]; then
    modules+=(gl)
fi

missing=()
for tool in cmake ninja pkg-config g++; do
    command -v "$tool" >/dev/null 2>&1 || missing+=("$tool")
done
for module in "${modules[@]}"; do
    pkg-config --exists "$module" 2>/dev/null || missing+=("$module")
done

if [[ ${#missing[@]} -gt 0 ]]; then
    echo "Faltam dependências de build: ${missing[*]}" >&2
    echo "Instale com: scripts/install-deps.sh (use --yes para instalar no apt)." >&2
    exit 1
fi

cmake -S "$root" -B "$root/build" -G Ninja -DCMAKE_BUILD_TYPE="$build_type"
if [[ -z "${CI:-}" ]]; then
    cores=$(nproc 2>/dev/null || sysctl -n hw.ncpu)
    export CMAKE_BUILD_PARALLEL_LEVEL="${CMAKE_BUILD_PARALLEL_LEVEL:-$(( cores > 3 ? cores / 2 : 1 ))}"
    nice -n 10 cmake --build "$root/build"
else
    cmake --build "$root/build"
fi
