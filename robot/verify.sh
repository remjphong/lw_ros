#!/usr/bin/env bash
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"
sha=$(git rev-parse HEAD)
if [[ -n $(git status --porcelain --untracked-files=all -- platform kernel robot) ]]; then
    echo 'Commit changes under platform/, kernel/ and robot/ before recording QEMU evidence.' >&2
    exit 2
fi

limit=${ROBOT_TIMEOUT:-90}
if [[ ! $limit =~ ^[1-9][0-9]*$ ]]; then
    echo 'ROBOT_TIMEOUT must be a positive number of seconds.' >&2
    exit 2
fi
out=$(mktemp -d "${TMPDIR:-/tmp}/robotos-${sha:0:8}.XXXXXXXX")
cross=${CROSS:-arm-none-eabi-}
qemu=${QEMU:-qemu-system-arm}
echo "Logs: $out"
{
    echo "SHA=$sha"
    echo "ROBOT_TIMEOUT=$limit QEMU_TIMEOUT=${QEMU_TIMEOUT:-60}"
    uname -sm
    make --version
    "${cross}gcc" --version
    "${cross}size" --version
    "$qemu" --version
    python3 --version
    timeout --version
} >"$out/tools.txt" 2>&1
status=0
for scenario in demo preempt ipc load stress; do
    for run in 1 2 3; do
        log="$out/$scenario-$run.log"
        command=(timeout -k 5s "${limit}s" make -C platform "CROSS_COMPILE=$cross"
                 "QEMU=$qemu" "SCENARIO=$scenario" run size)
        {
            printf '%s\n' "SOURCE qemu SHA=$sha"
            printf 'COMMAND'
            printf ' %q' "${command[@]}"
            printf '\n'
        } >"$log"
        if "${command[@]}" >>"$log" 2>&1; then
            if python3 robot/decode.py --scenario "$scenario" --sha "$sha" "$log" >"$log.json.tmp"; then
                mv "$log.json.tmp" "$log.json"
                echo "PASS $scenario/$run"
            else
                rm -f "$log.json.tmp"
                echo "FAIL $scenario/$run: invalid trace ($log)" >&2
                status=1
            fi
        else
            code=$?
            echo "FAIL $scenario/$run: runner exit $code ($log)" >&2
            status=1
        fi
    done
done
exit "$status"
