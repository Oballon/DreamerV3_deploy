#!/usr/bin/env bash
# Build and validate without opening a Receiver or Sender, or requesting motion.
set -Eeuo pipefail
repo="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$repo"

unit_only=0
sdk_root="${SDK_ROOT:-}"
onnx_root="${ONNX_RUNTIME_ROOT:-}"
jobs="${JOBS:-2}"
while (($#)); do
    case "$1" in
        --unit-only) unit_only=1; shift ;;
        --sdk-root) [[ $# -ge 2 ]] || { echo "Missing SDK root" >&2; exit 2; }
            sdk_root="$2"; shift 2 ;;
        --onnx-root) [[ $# -ge 2 ]] || { echo "Missing ONNX Runtime root" >&2; exit 2; }
            onnx_root="$2"; shift 2 ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
done
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo "Invalid JOBS" >&2; exit 2; }
mkdir -p logs
log_dir="$(mktemp -d "$repo/logs/preflight-$(date +%Y%m%d-%H%M%S)-XXXXXX")"
log_path="$log_dir/preflight.log"
touch "$log_path"
exec > >(tee -a "$log_path") 2>&1
trap 'rc=$?; printf "\nPreflight exit=%s; evidence=%s\n" "$rc" "$log_dir"' EXIT

printf 'Preflight log: %s\n' "$log_path"
date -Iseconds
uname -m
if git rev-parse --is-inside-work-tree >/dev/null 2>&1; then
    git log -1 --format='Commit: %H %s'
    git status --short
fi

cxx="${CXX:-c++}"
for test in test_dreamer_fault_diagnostics test_dreamer_timing_guard test_dreamer_command_limit test_dreamer_thermal_guard; do
    "$cxx" -std=c++17 -Wall -Wextra -Werror \
        "run_policy/offline/$test.cpp" -o "$log_dir/$test"
    "$log_dir/$test"
done
has_python=0
if command -v python3 >/dev/null && python3 -c 'import sys; sys.exit(sys.version_info < (3, 6))' >/dev/null 2>&1; then
    has_python=1
fi
if ((has_python)); then
    python3 -m unittest discover -s run_policy/offline -p 'test_*.py' -v
else
    echo "Python 3.6+ unavailable: verifier unit tests and numerical comparison pending."
fi
if ((unit_only)); then
    if ((!has_python)); then exit 3; fi
    echo "Unit-only checks complete. Native inference and deployment check not run."
    exit 0
fi

if [[ "$(uname -m)" != aarch64 && "$(uname -m)" != arm64 ]]; then
    echo "Full deployment preflight requires native Lite3 ARM; use --unit-only elsewhere." >&2
    exit 2
fi
command -v cmake >/dev/null || { echo "Missing cmake" >&2; exit 2; }
sha256sum --check policy/dreamerv3/offline.sha256
# Use a fresh build directory so old CMake library caches cannot select a different SDK/runtime.
build_dir="$(mktemp -d "$repo/build-preflight-XXXXXX")"
printf 'Build directory: %s\n' "$build_dir"
printf '%s\n' "$build_dir" > "$log_dir/build_dir.txt"
cmake_args=("$repo/run_policy/offline")
if [[ -n "$onnx_root" ]]; then
    onnx_root="$(realpath -- "$onnx_root")"
    cmake_args+=("-DONNX_RUNTIME_ROOT=$onnx_root")
fi
(cd "$build_dir" && cmake "${cmake_args[@]}" -DDREAMER_ENABLE_SHADOW=OFF)
cmake --build "$build_dir" --target dreamer_offline_check -- -j"$jobs"
if ((has_python)); then
    python3 run_policy/offline/dreamer_offline_fixture.py verify \
        --binary "$build_dir/dreamer_offline_check" \
        --actual "$log_dir/offline_actual.txt"
else
    "$build_dir/dreamer_offline_check" \
        policy/dreamerv3/lite3_walk_r256.onnx policy/dreamerv3/offline_fixture.txt \
        > "$log_dir/offline_actual.txt"
    echo "Native offline output saved; numerical parity still pending (Python 3.6+ unavailable)."
fi

# Match the already reviewed SDK exactly. Never relax the CMake hash guard.
reviewed_sha=a5fe3affebb5841840f012da19ebbb21da70d5b0daf47747ee60deebca085c7e
sdk_matches() {
    local candidate="$1" lib digest
    lib="$candidate/lib/libdeeprobotics_legged_sdk_aarch64.so"
    [[ -f "$lib" && -f "$candidate/include/receiver.h" ]] || return 1
    digest="$(sha256sum -- "$lib")" || return 1
    digest="${digest%% *}"
    printf 'SDK candidate: %s SHA256=%s\n' "$candidate" "$digest"
    [[ "$digest" == "$reviewed_sha" ]]
}
if [[ -n "$sdk_root" ]]; then
    sdk_root="$(realpath -- "$sdk_root")"
    if ! sdk_matches "$sdk_root"; then
        echo "Explicit SDK root does not match reviewed version. Stopping." >&2
        exit 4
    fi
else
    # Check the repository SDK and existing CMake caches, not the entire robot.
    candidates=("$repo/third_party/Lite3_MotionSDK" "/home/ysc/Lite3_MotionSDK")
    while IFS= read -r -d '' cache; do
        while IFS= read -r candidate; do
            [[ -n "$candidate" ]] && candidates+=("$candidate")
        done < <(sed -n 's/^SDK_ROOT:PATH=//p' "$cache")
    done < <(find "$repo" -maxdepth 4 -name CMakeCache.txt -type f -print0)
    for candidate in "${candidates[@]}"; do
        if sdk_matches "$candidate"; then
            sdk_root="$(realpath -- "$candidate")"
            break
        fi
    done
    if [[ -z "$sdk_root" ]]; then
        echo "No reviewed SDK found in the repository or existing CMake caches." >&2
        echo "Pass --sdk-root /path/to/the/previously-reviewed/SDK. Do not bypass SHA256." >&2
        exit 4
    fi
fi

echo "Reviewed SDK root: $sdk_root"
(cd "$build_dir" && cmake "${cmake_args[@]}" -DDREAMER_ENABLE_SHADOW=ON "-DSDK_ROOT=$sdk_root")
cmake --build "$build_dir" --target dreamer_deploy -- -j"$jobs"
# This subcommand exits before constructing the SDK Receiver/Sender.
"$build_dir/dreamer_deploy" --check-config
if ((!has_python)); then
    echo "PRECHECK PARTIAL: native compile and numeric configuration checked; parity pending."
    exit 3
fi
echo "PASS: offline parity, native build and numeric configuration checks only."
echo "No motion requested. This is not physical motion clearance."
