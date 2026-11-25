#!/bin/bash
# Run from the PROJECT folder (the one with process_generator.out), after "make build":
#     bash tests/run_tests.sh            -> runs every test
#     bash tests/run_tests.sh 06         -> runs only tests whose folder name starts with 06
#     bash tests/run_tests.sh 1          -> runs 10-19 (prefix match)
# Each test takes a few seconds to 90 seconds (the simulated clock ticks in real seconds).
cd "$(dirname "$0")/.." || exit 1
pass=0; fail=0
for dir in tests/${1}*/; do
    [ -f "$dir/processes.txt" ] || continue
    name=$(basename "$dir")
    cp "$dir/processes.txt" processes.txt
    # HPF tests bring their own resources.txt; for the others remove any stale one
    if [ -f "$dir/resources.txt" ]; then cp "$dir/resources.txt" resources.txt; else rm -f resources.txt; fi
    rm -f scheduler.log scheduler.perf
    # setsid -w: the generator ends the simulation with killpg(), which would also kill this script
    setsid -w timeout 150 ./process_generator.out < "$dir/input.txt" > /dev/null 2>&1
    sleep 1
    ok=1
    diff <(grep -v '^#' scheduler.log 2>/dev/null) "$dir/expected.log" > /dev/null || ok=0
    diff scheduler.perf "$dir/expected.perf" > /dev/null 2>&1 || ok=0
    if [ $ok -eq 1 ]; then echo "PASS  $name"; pass=$((pass+1))
    else echo "FAIL  $name   (compare: diff <(grep -v '^#' scheduler.log) $dir/expected.log)"; fail=$((fail+1)); fi
done
echo "Passed: $pass   Failed: $fail"
