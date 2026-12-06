#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 1 || $# -gt 2 || ! -d "$1" ]]; then
    echo "Usage: bash Patches/build-patched-libogc.sh /path/to/libogc [wii-library-directory]" >&2
    exit 2
fi

if [[ -z "${DEVKITPRO:-}" || ! -f "$DEVKITPRO/cmake/Wii.cmake" ]]; then
    echo "DEVKITPRO must point to a devkitPro installation with cmake/Wii.cmake." >&2
    exit 2
fi

libogc_source="$(cd "$1" && pwd)"
patch_file="$(cd "$(dirname "$0")" && pwd)/libogc-motionplus.patch"
patch_dir="$(dirname "$patch_file")"
build_dir="$libogc_source/build-wii-motionplus"

if git -C "$libogc_source" apply --reverse --check "$patch_file" >/dev/null 2>&1; then
    echo "Motion Plus patch is already applied."
else
    git -C "$libogc_source" apply --check "$patch_file"
    git -C "$libogc_source" apply "$patch_file"
fi

cmake -S "$libogc_source" -B "$build_dir" \
    -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Wii.cmake"
cmake --build "$build_dir" --target wiiuse --parallel

archive="$build_dir/wiiuse/libwiiuse.a"
echo "Patched Wiiuse archive: $archive"

if [[ $# -eq 2 ]]; then
    install_dir="$(mkdir -p "$2" && cd "$2" && pwd)"
else
    install_dir="$patch_dir/lib/wii"
    mkdir -p "$install_dir"
    install_dir="$(cd "$install_dir" && pwd)"
fi

if [[ -n "$install_dir" ]]; then
    install -m 0644 "$archive" "$install_dir/libwiiuse.a"
    echo "Installed patched Wiiuse archive: $install_dir/libwiiuse.a"
fi
