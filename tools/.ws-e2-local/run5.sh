#!/usr/bin/env bash
# WS-E2 slot run 5: the editor and the template route, again after each new commit of s103/ws-e2 (or of the verify
# scripts on s103/ws-e2-verify), on the same instance: an incremental build instead of a cold one each time.
set -uo pipefail
REPO=https://github.com/Arakuma-Studio/JasperEngine
heads() { git ls-remote $REPO refs/heads/s103/ws-e2 refs/heads/s103/ws-e2-verify 2>/dev/null | sort | md5sum; }
iter=0
while true; do
    iter=$((iter + 1))
    echo "=== ITERATION $iter at $(git rev-parse --short HEAD) $(date -u +%H:%MZ)"
    if tools/build.sh linux > build-linux.log 2>&1; then
        bash tools/.ws-e2-local/route.sh 2>&1
        rc=$?
    else
        grep -E "error:" build-linux.log | head -20
        rc=1
    fi
    echo "ITERATION-EXIT $iter $rc"
    mkdir -p build/ws-e2-out && cp build/android-template-route/*.log build/android-template-route/*.txt build/ws-e2-out/ 2>/dev/null
    [[ $rc == 0 ]] && exit 0
    old=$(heads)
    new=$old
    for i in $(seq 1 100); do sleep 30; new=$(heads); [[ "$new" != "$old" ]] && break; done
    [[ "$new" != "$old" ]] || { echo "no new commit in 50 min: stopping"; exit $rc; }
    sleep 20
    git fetch -q $REPO s103/ws-e2 && git checkout -q FETCH_HEAD -- . && git reset -q --soft FETCH_HEAD 2>/dev/null
    git fetch -q $REPO s103/ws-e2-verify && git checkout -q FETCH_HEAD -- tools/.ws-e2-local
    echo "updated to $(git rev-parse --short HEAD)"
done
