#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -f "$tmp/pages" "$tmp/replay" "$tmp/dispatch.spv" "$tmp/vert.spv" "$tmp/frag.spv"; rmdir "$tmp"' EXIT
runtime=../../runtime
flags=(-std=gnu11 -O2 -Wall -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections -I "$runtime")
clang "${flags[@]}" pages_test.c -o "$tmp/pages"
"$tmp/pages"
glslc --target-env=opengl dispatch.comp -o "$tmp/dispatch.spv"
glslc --target-env=opengl triangle.vert -o "$tmp/vert.spv"
glslc --target-env=opengl triangle.frag -o "$tmp/frag.spv"
clang "${flags[@]}" -DGL_REPLAY_TEST replay_test.c gl_replay.c "$runtime/gfx_shader.c" -o "$tmp/replay" -lSDL3 -lGL -lcrypto
cd "$tmp"
timeout --kill-after=5s 120s ./replay || {
    status=$?
    echo "OpenGL replay failed (exit $status, timeout 120s)" >&2
    exit "$status"
}
