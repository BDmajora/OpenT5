#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
ASSETS="${GAME_DIR:-$ROOT/../Call of Duty - Black Ops}"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}"

build_linux() {
    local build_dir="$ROOT/build/linux-native" toolchain="${LINUX_TOOLCHAIN:-}"
    local -a args=()
    if [[ -n "$toolchain" ]]; then
        [[ -f "$toolchain" ]] || { echo "Toolchain not found: $toolchain"; return 1; }
        args+=("-DCMAKE_TOOLCHAIN_FILE=$(realpath -- "$toolchain")")
    elif [[ "$(uname -s)" != Linux ]]; then
        echo 'Set LINUX_TOOLCHAIN to a Linux cross-compilation toolchain file.'
        return 1
    else
        args+=("-DCMAKE_C_COMPILER=${CC:-clang}" "-DCMAKE_CXX_COMPILER=${CXX:-clang++}")
    fi
    if [[ -n "${GAME_DIR:-}" || -d "$ASSETS" ]]; then
        args+=("-DBO1_GAME_DATA_DIR=$ASSETS")
    fi
    if [[ -n "${WAW_DIR:-}" ]]; then
        args+=("-DBO1_WAW_DATA_DIR=$WAW_DIR")
    fi
    cmake -S "$ROOT" -B "$build_dir" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF "${args[@]}"
    cmake --build "$build_dir" --config Release --target BO1Zombies --parallel "${JOBS}"
    echo "Built $build_dir/bin/BO1Zombies"
}

build_game() (
    set -euo pipefail
    local platform="$1" build_dir out host toolchain='' f
    local -a args=()
    build_dir="$ROOT/build/$platform"
    out="$build_dir/Release"
    host="$(uname -s)"
    for f in cmake rsync; do
        command -v "$f" >/dev/null || { echo "Missing dependency: $f"; exit 1; }
    done
    [[ -f "$ROOT/CMakeLists.txt" ]] || { echo 'No root CMakeLists.txt; configure the actual project build system first.'; exit 1; }
    [[ -d "$ASSETS/zone" && -d "$ASSETS/main" ]] || { echo "Invalid game installation: $ASSETS"; exit 1; }
    case "$platform" in
        Windows)
            toolchain="${WINDOWS_TOOLCHAIN:-}"
            if [[ -z "$toolchain" && "$host" != MINGW* && "$host" != MSYS* && "$host" != CYGWIN* ]]; then
                echo 'Set WINDOWS_TOOLCHAIN to the project-compatible Windows CMake toolchain file.'; exit 1
            fi ;;
        macOS)
            toolchain="${MACOS_TOOLCHAIN:-}"
            if [[ "$host" != Darwin && -z "$toolchain" ]]; then
                echo 'Set MACOS_TOOLCHAIN to a macOS cross-toolchain with a compatible Apple SDK.'; exit 1
            fi
            if [[ -n "${MACOS_ARCH:-}" ]]; then args+=("-DCMAKE_OSX_ARCHITECTURES=$MACOS_ARCH"); fi ;;
    esac
    if [[ -n "$toolchain" ]]; then
        [[ -f "$toolchain" ]] || { echo "Toolchain not found: $toolchain"; exit 1; }
        args+=("-DCMAKE_TOOLCHAIN_FILE=$(cd -- "$(dirname -- "$toolchain")" && pwd)/$(basename -- "$toolchain")")
    fi
    if [[ -n "${WAW_DIR:-}" ]]; then
        args+=("-DBO1_WAW_DATA_DIR=$WAW_DIR")
    fi
    mkdir -p "$out"
    echo "Copying assets into $out..."
    rsync -a --info=progress2 --exclude='/BlackOps.exe' --exclude='/BlackOpsMP.exe' --exclude='/players/' "$ASSETS/" "$out/"
    if [[ "$platform" == Windows ]]; then
        if [[ -f "$ROOT/src/binklib/binkw32.dll" ]]; then cp -f "$ROOT/src/binklib/binkw32.dll" "$out/"; fi
        for f in "$ROOT"/src/steam/redistributable_bin/*.dll; do
            [[ ! -f "$f" ]] || cp -f "$f" "$out/"
        done
    fi
    echo "Configuring $platform..."
    cmake -S "$ROOT" -B "$build_dir" \
        -DCMAKE_BUILD_TYPE=Release \
        "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=$out" \
        "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE=$out" \
        "-DCMAKE_LIBRARY_OUTPUT_DIRECTORY=$out" \
        "-DCMAKE_LIBRARY_OUTPUT_DIRECTORY_RELEASE=$out" \
        ${args[@]+"${args[@]}"}
    cmake --build "$build_dir" --config Release --parallel "$JOBS"
    echo "Build completed: $out"
    echo 'Verify the executable and platform runtime dependencies before distribution.'
)

# Runs the regression suites: quick is every windowless suite, full adds the GPU suites and the source audits.
run_tests() {
    local mode="${1:-quick}"
    make -C "$ROOT/tests" -j"$JOBS" check
    python3 "$ROOT/tests/audit/run_audit_tests.py"
    if [[ "$mode" == full ]]; then
        make -C "$ROOT/tests" check-gpu
        python3 "$ROOT/tests/audit/run_audit_tests.py" --project
    fi
    if [[ "$mode" == coverage ]]; then
        python3 "$ROOT/tools/coverage_all.py"
    fi
    echo "Tests passed ($mode)."
}

if [[ "${1:-}" == linux ]]; then
    build_linux
    exit
fi
if [[ "${1:-}" == tests ]]; then
    run_tests "${2:-quick}"
    exit
fi

while true; do
    printf '\n================================\n     Black Ops 1 Build Tool\n================================\n\n  1. Build for Linux\n  2. Build for Windows\n  3. Build for macOS\n  4. Run tests\n  5. Run all tests (GPU suites and audits)\n  6. Exit\n\n'
    read -r -p 'Select an option: ' choice || exit 0
    case "$choice" in
        1) platform=Linux ;;
        2) platform=Windows ;;
        3) platform=macOS ;;
        4|5)
            export ROOT JOBS
            export -f run_tests
            set +e
            bash -e -c 'run_tests "$1"' _ "$([[ "$choice" == 5 ]] && echo full || echo quick)"
            status=$?
            set -e
            if (( status != 0 )); then echo "Tests failed (exit $status)."; fi
            continue ;;
        6) exit 0 ;;
        *) echo 'Invalid selection.'; continue ;;
    esac
    # Run in a separate Bash process so build failures cannot disable errexit.
    export ROOT ASSETS JOBS
    export -f build_game build_linux
    set +e
    if [[ "$platform" == Linux ]]; then
        bash -e -c build_linux
    else
        bash -c 'build_game "$1"' _ "$platform"
    fi
    status=$?
    set -e
    if (( status != 0 )); then echo "Build failed (exit $status)."; fi
done
