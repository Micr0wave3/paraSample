#!/usr/bin/env bash
# Builds firmware/dsp and runs every test program in parallel.
# Works from any directory. Exits non-zero if the build fails, no tests are
# found, or any test program fails.
set -u
export PATH="/c/msys64/ucrt64/bin:$PATH"

root="$(cd "$(dirname "$0")/.." && pwd)"
src="$root/firmware/dsp"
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

tests=()
for t in "$build"/test_*; do
    [ -f "$t" ] || continue
    case "$t" in
        *.exe) tests+=("$t") ;;
    esac
done

if [ "${#tests[@]}" -eq 0 ]; then
    echo "FAIL no test programs found in $build"
    exit 1
fi

names=()
pids=()
for t in "${tests[@]}"; do
    name="$(basename "$t" .exe)"
    names+=("$name")
    "$t" >"$logs/$name.txt" 2>&1 &
    pids+=("$!")
done

failed=0
for i in "${!pids[@]}"; do
    name="${names[$i]}"
    if wait "${pids[$i]}"; then
        echo "PASS $name"
    else
        code=$?
        echo "FAIL $name (exit $code)"
        cat "$logs/$name.txt"
        failed=1
    fi
done

exit "$failed"
