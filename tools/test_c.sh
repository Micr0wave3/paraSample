#!/usr/bin/env bash
# Builds one C project and runs its test programs in parallel.
# Usage: test_c.sh <project dir, relative to the repository root or absolute>
# Works from any directory. Exits non-zero if the build fails, no tests are
# found, or any test program fails.
set -u
export PATH="/c/msys64/ucrt64/bin:$PATH"

root="$(cd "$(dirname "$0")/.." && pwd)"
if [ $# -ne 1 ]; then
    echo "usage: $0 <project dir>"
    exit 2
fi
case "$1" in
    /* | ?:*) src="$1" ;;
    *) src="$root/$1" ;;
esac
if [ ! -f "$src/CMakeLists.txt" ]; then
    echo "FAIL no CMakeLists.txt in $src"
    exit 1
fi
build="$src/build"
logs="$build/test-logs"

rm -rf "$logs"
mkdir -p "$logs"

if ! cmake -S "$src" -B "$build" -G Ninja >"$logs/configure.txt" 2>&1; then
    cat "$logs/configure.txt"
    echo "FAIL configure"
    exit 1
fi

if ! cmake --build "$build" >"$logs/build.txt" 2>&1; then
    cat "$logs/build.txt"
    echo "FAIL build"
    exit 1
fi

# The test list comes from the sources, so executables left behind by renamed
# or deleted tests are never run.
names=()
for s in "$src"/tests/test_*.c; do
    [ -f "$s" ] || continue
    names+=("$(basename "$s" .c)")
done

if [ "${#names[@]}" -eq 0 ]; then
    echo "FAIL no test programs found in $src/tests"
    exit 1
fi

# At most half the processor cores, so the PC stays usable.
jobs=$(( $(nproc) / 2 ))
[ "$jobs" -ge 1 ] || jobs=1

# Each test leaves its output and exit code in the log folder.
printf '%s\n' "${names[@]}" | xargs -P "$jobs" -I{} bash -c \
    '"$1/$3.exe" >"$2/$3.txt" 2>&1; echo $? >"$2/$3.code"' _ "$build" "$logs" {}

failed=0
for name in "${names[@]}"; do
    code="$(cat "$logs/$name.code" 2>/dev/null)"
    if [ "$code" = 0 ]; then
        echo "PASS $name"
    else
        echo "FAIL $name (exit ${code:-unknown, did not run})"
        cat "$logs/$name.txt" 2>/dev/null
        failed=1
    fi
done

exit "$failed"
