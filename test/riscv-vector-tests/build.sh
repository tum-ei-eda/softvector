#!/bin/bash
# Builds the riscv-vector-tests (https://github.com/chipsalliance/riscv-vector-tests)
# for RV32 and VLEN 128, as programs for link.ld. They do not depend on
# softvector.
#
# Usage: build.sh <output directory> [regex of the instructions, default: all]
#
# Needs git, go, a C++ compiler, riscv64-unknown-elf-gcc, and an installed Spike
# (SPIKE_INSTALL, default: the one in the PATH). RISCV_CC, CXX and JOBS replace
# the compilers and the number of parallel jobs. About 10 CPU minutes and
# 3 GB in TMPDIR for all tests.
#
# Does the same as the Makefile of the riscv-vector-tests, which only supports
# their own linker script.

set -euo pipefail

COMMIT=f76bff121dce91b6b23e1d37be77a5e44af914c3
ISA=rv32gcv_zvl128b
ABI=ilp32d
SPLIT=5000 # Assembly lines per program, with 10000 some do not fit into the ROM

if [ $# -lt 1 ]; then
  echo "Usage: $0 <output directory> [regex of the instructions]" >&2
  exit 1
fi
mkdir -p "$1"
OUT="$(cd "$1" && pwd)"
PATTERN="${2:-.*}"
LINK="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/link.ld"
JOBS="${JOBS:-$(nproc)}"
RISCV_CC="${RISCV_CC:-riscv64-unknown-elf-gcc}"
SPIKE_INSTALL="${SPIKE_INSTALL:-$(dirname "$(dirname "$(command -v spike)")")}"

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
cd "$WORK"
mkdir stage1 bin patch stage2

echo "Getting the riscv-vector-tests"
git init -q src
git -C src fetch -q --depth 1 https://github.com/chipsalliance/riscv-vector-tests.git "$COMMIT"
git -C src checkout -q FETCH_HEAD
git -C src submodule update -q --init --depth 1

echo "Building the tools"
(cd src && go build -o ../generator . && go build -o ../merger merger/merger.go)
"${CXX:-g++}" -std=c++17 -O2 "-I$SPIKE_INSTALL/include" "-L$SPIKE_INSTALL/lib" \
  src/pspike/pspike.cc -lriscv -lfesvr "-Wl,-rpath,$SPIKE_INSTALL/lib" -o pspike

compile() { # <assembly file> <linker script> <program>
  "$RISCV_CC" -march=$ISA -mabi=$ABI -static -mcmodel=medany -nostdlib -nostartfiles \
    -DENTROPY=0xdeadbeef -DLFSR_BITS=9 -Isrc/env/riscv-test-env/p -Isrc/macros/general \
    "-T$2" "$1" -o "$3"
}
# Stage 1 computes the expected results on Spike
stage1() {
  compile "stage1/$1.S" src/env/riscv-test-env/p/link.ld "bin/$1"
  ./pspike --isa=$ISA "bin/$1" > "patch/$1.patch"
  rm "bin/$1"
}
# Stage 2 is the program that compares with them
stage2() {
  compile "stage2/$1.S" "$LINK" "$OUT/$1"
}
each() { # <function>: runs it for every test, fails if one of them does
  xargs -P "$JOBS" -I{} bash -euo pipefail -c "$1 {}" < tests
}
export -f compile stage1 stage2
export ISA ABI OUT LINK RISCV_CC

echo "Generating the tests"
./generator -VLEN 128 -XLEN 32 -march $ISA -split=$SPLIT -integer=false -pattern="$PATTERN" \
  -testfloat3level=2 -repeat=1 -configs src/configs/ -stage1output stage1/ > /dev/null
find stage1 -name '*.S' -printf '%f\n' | sed 's/\.S$//' | sort > tests
if [ ! -s tests ]; then
  echo "No instruction matches '$PATTERN'" >&2
  exit 1
fi

echo "Computing the expected results of $(wc -l < tests) tests"
each stage1
./merger -stage1output stage1/ -stage2output stage2/ -stage2patch patch/

echo "Building the programs"
each stage2
echo "$(wc -l < tests) programs in $OUT"
