#!/usr/bin/env bash

set -euo pipefail

mode="cpu"
suite="all"
output=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --mode)
            mode="${2:?--mode requires a value}"
            shift 2
            ;;
        --suite)
            suite="${2:?--suite requires a value}"
            shift 2
            ;;
        --output)
            output="${2:?--output requires a value}"
            shift 2
            ;;
        *)
            echo "::error::Unknown argument: $1" >&2
            exit 2
            ;;
    esac
done

repo_root="$(git rev-parse --show-toplevel)"
build_dir="${BUILD_DIR:-/tmp/themis-phase2-gpu-tests}"
output="${output:-test_results_${suite}_${mode}.json}"
[[ "$mode" == "gpu" || "$mode" == "cpu" ]] || {
    echo "::error::Unsupported mode: $mode" >&2
    exit 2
}

declare -A targets=(
    [gpu-fallback]="module_gpu_test_gpu_fallback_all_paths_focused"
    [gpu-timeout]="module_gpu_test_gpu_wave_a_timeout_closure_focused"
    [gpu-exhaust]="module_gpu_test_gpu_resource_exhaustion_focused"
    [gpu-closure]="module_gpu_test_gpu_wave_a_timeout_closure_focused"
)
declare -A tests=(
    [gpu-fallback]="test_gpu_fallback_all_paths_gpu_FocusedTests"
    [gpu-timeout]="test_gpu_wave_a_timeout_closure_gpu_FocusedTests"
    [gpu-exhaust]="test_gpu_resource_exhaustion_gpu_FocusedTests"
    [gpu-closure]="test_gpu_wave_a_timeout_closure_gpu_FocusedTests"
)

[[ "$suite" == "all" || -n "${targets[$suite]:-}" ]] || {
    echo "::error::Unsupported suite: $suite" >&2
    exit 2
}

configure_args=(
    -DCMAKE_BUILD_TYPE=Debug
    -DTHEMIS_BUILD_TESTS=ON
    -DTHEMIS_BUILD_BENCHMARKS=OFF
    -DTHEMIS_RELEASE_BUILD=OFF
    -DTHEMIS_PERF_AUTO_ENABLE=OFF
    -DTHEMIS_BENCHMARK_AUTO_ENABLE_CORE_RUNTIME=OFF
    -DTHEMIS_ENABLE_LLM=OFF
    -DTHEMIS_ALLOW_MISSING_ROCKSDB=ON
    -DTHEMIS_DIAGNOSTIC_MODE=ON
)
if [[ "$mode" == "gpu" ]]; then
    configure_args+=(
        -DTHEMIS_ENABLE_GPU=ON
        -DTHEMIS_GPU_AUTO_DETECT=OFF
        -DTHEMIS_ENABLE_CUDA=ON
    )
else
    configure_args+=(
        -DTHEMIS_ENABLE_GPU=OFF
        -DTHEMIS_GPU_AUTO_DETECT=OFF
        -DTHEMIS_ENABLE_CUDA=OFF
    )
fi

cmake -S "$repo_root" -B "$build_dir" -G Ninja "${configure_args[@]}"

selected_suites=()
if [[ "$suite" == "all" ]]; then
    selected_suites=(gpu-fallback gpu-timeout gpu-exhaust gpu-closure)
else
    selected_suites=("$suite")
fi

selected_targets=()
for name in "${selected_suites[@]}"; do
    selected_targets+=("${targets[$name]}")
done
cmake --build "$build_dir" --target "${selected_targets[@]}" --parallel 4

results=()
for name in "${selected_suites[@]}"; do
    test_name="${tests[$name]}"
    if ! ctest --test-dir "$build_dir" --output-on-failure -R "^${test_name}$" --timeout 180; then
        echo "::error::Wave A suite failed: $name" >&2
        exit 1
    fi
    results+=("{\"suite\":\"$name\",\"test\":\"$test_name\",\"mode\":\"$mode\",\"status\":\"passed\"}")
done

mkdir -p "$(dirname "$output")"
printf '{"mode":"%s","results":[%s]}\n' \
    "$mode" \
    "$(IFS=,; echo "${results[*]}")" > "$output"
echo "Wave A results written to $output"
