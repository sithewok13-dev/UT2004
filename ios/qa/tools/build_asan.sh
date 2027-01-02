#!/bin/sh
# Builds the Linux client with AddressSanitizer + LeakSanitizer into build/linux64-asan.
# Release builds already use FMallocAnsi (plain malloc, SDLLaunch.cpp / UCC.cpp), so ASan and
# LSan see every engine allocation on its own; nothing else needs rerouting.
set -e
cd "$(dirname "$0")/../../.."
F="-fsanitize=address -fno-omit-frame-pointer -g"
cmake -S . -B build/linux64-asan -G "Ninja Multi-Config" \
  -DCMAKE_C_FLAGS="$F" -DCMAKE_CXX_FLAGS="$F" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address" -DCMAKE_SHARED_LINKER_FLAGS="-fsanitize=address"
cmake --build build/linux64-asan --config Release -j"${JOBS:-$(nproc)}"
