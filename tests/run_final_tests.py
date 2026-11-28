#!/usr/bin/env python3
"""Final Linux regression suite: fixed traces 01–25, 34–35; extra groups 26–33."""
from pathlib import Path
import shutil
import tempfile
import difflib
from run_remaining_tests import Suite, BINARIES, require, ipc_objects, read_log
import os
import sys

def main():
    repo = Path(__file__).resolve().parent.parent
    tests = repo / 'tests'
    selected = [int(sys.argv[1])] if len(sys.argv) > 1 else list(range(1, 36))
    require(all(1 <= n <= 35 for n in selected), "Test number must be 01–35")
    fixed = [n for n in selected if n <= 25 or n >= 34]
    fixtures = {}
    for n in fixed:
        matches = [p for p in tests.glob(f'{n:02d}_*') if p.is_dir()]
        require(len(matches) == 1, f'Test {n:02d}: expected exactly one fixture directory, found {len(matches)}')
        d = matches[0]
        for f in ('processes.txt', 'input.txt', 'expected.log', 'expected.perf'):
            require((d / f).is_file(), f'Missing {d / f}')
        fixtures[n] = d
    for b in BINARIES:
        require(os.access(repo / b, os.X_OK), f'Missing {b}; run make build first')
    require(not ipc_objects('shm', 300), 'Clock key 300 already exists; stop other simulations first.')
    root = Path(tempfile.mkdtemp(prefix='osphase1-final-'))
    print(f'All test logs: {root}', flush=True)
    suite = Suite(repo, root)
    failed = []
    for n in selected:
        print(f'RUN  {n:02d}', flush=True)
        try:
            if n in fixtures:
                src = fixtures[n]
                d = suite.folder(src.name)
                for f in ('processes.txt', 'input.txt', 'expected.log', 'expected.perf', 'resources.txt'):
                    if (src / f).is_file():
                        shutil.copyfile(src / f, d / f)
                suite.launch(d, (d / 'input.txt').read_text())
                actual = read_log(d)
                expected = (d / 'expected.log').read_text().splitlines()
                expected = [x for x in expected if x and not x.startswith('#')]
                expected_perf = (d / 'expected.perf').read_text().splitlines()
                actual_perf = (d / 'scheduler.perf').read_text().splitlines()
                for name, x, y in [('scheduler.log', expected, actual), ('scheduler.perf', expected_perf, actual_perf)]:
                    if x != y:
                        print('\n'.join(difflib.unified_diff(x, y, fromfile='expected '+name, tofile='actual '+name)), flush=True)
                        raise AssertionError(f'{name} mismatch; see {d}')
            else:
                getattr(suite, f'case{n}')()
        except Exception as exc:
            failed.append(n)
            print(f'FAIL {n:02d}: {exc}', flush=True)
        else:
            print(f'PASS {n:02d}', flush=True)
    print(f'Passed: {len(selected)-len(failed)}   Failed: {len(failed)}', flush=True)
    if failed:
        print('Failed cases: '+', '.join(f'{n:02d}' for n in failed), flush=True)
    return bool(failed)

if __name__ == '__main__':
    raise SystemExit(main())
