#!/bin/bash
# All tests, or one fixed case (e.g. 03):
cd "$(dirname "$0")/.." || exit 1
if [ "$#" -eq 0 ]; then exec python3 tests/run_final_tests.py; fi
exec python3 tests/run_final_tests.py "$1"
