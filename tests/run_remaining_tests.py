#!/usr/bin/env python3
"""Linux-only extra OSPhase-1 tests 26–33. Run from the repository after make build.
Uses isolated work directories and process groups; never overwrites repository inputs.
Do not run concurrently with another OSPhase-1 simulation (clock key 300 is global).
"""
import argparse
import ctypes
import math
import os
from pathlib import Path
import re
import signal
import statistics
import subprocess
import tempfile
import time

BINARIES = ('process_generator.out', 'scheduler.out', 'clk.out', 'process.out', 'test_generator.out')
LIBC = ctypes.CDLL(None, use_errno=True)
LIBC.ftok.argtypes = [ctypes.c_char_p, ctypes.c_int]
LIBC.ftok.restype = ctypes.c_int
HEADER = '#id arrival runtime priority\n'
EVENT = re.compile(r'At time (\d+) process (\d+) (started|resumed|stopped|finished) arr (\d+) total (\d+) remain (\d+) wait (\d+)(?: TA (\d+) WTA (\d+\.\d{2}))?')


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def ipc_objects(kind, key):
    # /proc/sysvipc uses signed decimal keys. Normalize both to 32 bits.
    result = []
    for line in Path('/proc/sysvipc', kind).read_text().splitlines()[1:]:
        fields = line.split()
        if fields and (int(fields[0]) & 0xffffffff) == (key & 0xffffffff):
            result.append(int(fields[1]))
    return result


def keys(directory):
    keyfile = directory / 'keyfile'
    keyfile.touch(exist_ok=True)
    msg = LIBC.ftok(os.fsencode(keyfile), 65)
    sem = LIBC.ftok(os.fsencode(keyfile), 66)
    require(msg != -1 and sem != -1, 'ftok failed')
    return [('msg', msg), ('sem', sem), ('shm', 300)]


def present(keyset):
    return [(kind, key, ident) for kind, key in keyset for ident in ipc_objects(kind, key)]


def group_members(pgid):
    members = []
    for f in Path('/proc').glob('[0-9]*/stat'):
        try:
            raw = f.read_text()
            fields = raw[raw.rfind(')') + 2:].split()
            # state, ppid, pgrp, session ...
            if int(fields[2]) == pgid and fields[0] not in ('Z', 'X'):
                members.append((int(f.parent.name), fields[0]))
        except (OSError, ValueError, IndexError):
            continue
    return members


def group_signal(pgid, sig):
    try:
        os.killpg(pgid, sig)
    except ProcessLookupError:
        pass


def wait_until(fn, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if fn():
            return True
        time.sleep(0.05)
    return bool(fn())


def read_log(directory):
    path = directory / 'scheduler.log'
    if not path.exists():
        return []
    return [x for x in path.read_text().splitlines() if x and not x.startswith('#')]


def diagnostics(directory):
    f = directory / 'console.txt'
    if f.exists():
        lines = f.read_text(errors='replace').splitlines()
        print('  console tail: ' + ' | '.join(lines[-5:]))
    print('  logs: ' + str(directory))


class Suite:
    def __init__(self, repo, root):
        self.repo = repo
        self.root = root

    def folder(self, name, jobs=None, resources=''):
        d = self.root / name
        d.mkdir()
        for b in BINARIES:
            (d / b).symlink_to(self.repo / b)
        if jobs is not None:
            (d / 'processes.txt').write_text(HEADER + ''.join(' '.join(map(str, j)) + '\n' for j in jobs))
        (d / 'resources.txt').write_text(resources)
        return d

    def launch(self, d, choices, mode='normal', timeout=150, predicate=None, validate=None):
        keyset = keys(d)
        require(not present(keyset), 'IPC already exists; stop other simulations first: ' + str(present(keyset)))
        p = None
        try:
            with (d / 'console.txt').open('wb') as out:
                p = subprocess.Popen(['./process_generator.out'], cwd=d, stdin=subprocess.PIPE,
                                     stdout=out, stderr=subprocess.STDOUT, start_new_session=True)
                try:
                    p.stdin.write(choices.encode())
                    p.stdin.close()
                except BrokenPipeError:
                    pass
                if mode in ('stress', 'interrupt'):
                    require(wait_until(lambda: predicate(p) or p.poll() is not None, timeout) and predicate(p),
                            'did not reach expected scheduler state before timeout/exit')
                    group_signal(p.pid, signal.SIGINT)
                try:
                    code = p.wait(timeout=timeout if mode not in ('stress', 'interrupt') else 5)
                except subprocess.TimeoutExpired:
                    raise AssertionError('generator timed out') from None
                if mode == 'invalid':
                    require(code != 0, f'invalid-only input should fail, got exit {code}')
                    require(not (d / 'scheduler.log').exists(), 'scheduler started for invalid input')
                    console = (d / 'console.txt').read_text(errors='replace')
                    require(validate in console, f'expected diagnostic: {validate}')
                elif mode == 'normal':
                    require(code == 0, f'generator exit code {code}')
                # Stress is intentionally interrupted; its cleanup is tested separately.
                if mode != 'stress':
                    clean = wait_until(lambda: not present(keyset) and not group_members(p.pid), 3)
                    require(clean, 'IPC/process cleanup incomplete: IPC=' + str(present(keyset))
                            + ', live processes=' + str(group_members(p.pid)))
        except BaseException:
            diagnostics(d)
            raise
        finally:
            # Safety net, not counted as successful project cleanup. Only our own session
            # and IPC keys which were absent before launch are touched.
            if p is not None:
                if group_members(p.pid):
                    group_signal(p.pid, signal.SIGKILL)
                try:
                    p.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    pass
                for kind, _, ident in present(keyset):
                    flag = {'msg': '-q', 'sem': '-s', 'shm': '-m'}[kind]
                    subprocess.run(['ipcrm', flag, str(ident)], capture_output=True)

    def exact(self, name, jobs, choices, events):
        d = self.folder(name, jobs)
        expected = expected_log(jobs, events)
        (d / 'expected.log').write_text('\n'.join(expected) + '\n')
        finishes = {i: t for t, i, state in events if state == 'finished'}
        (d / 'expected.perf').write_text(perf(jobs, finishes))
        self.launch(d, choices)
        actual = read_log(d)
        require(actual == expected, 'log mismatch; compare ' + str(d / 'expected.log') + ' and scheduler.log')
        require((d / 'scheduler.perf').read_text() == perf(jobs, finishes), 'performance mismatch; see ' + str(d))

    def case26(self):
        self.exact('26_rr_zero_switch', [(1,1,4,0),(2,2,3,0),(3,3,1,0)], '2\n2\n0\n', [
            (1,1,'started'),(3,1,'stopped'),(3,2,'started'),(5,2,'stopped'),(5,3,'started'),
            (6,3,'finished'),(6,1,'resumed'),(8,1,'finished'),(8,2,'resumed'),(9,2,'finished')])

    def case27(self):
        self.exact('27_idle_periods', [(1,3,2,0),(2,8,1,0),(3,8,2,0)], '1\n', [
            (3,1,'started'),(5,1,'finished'),(8,2,'started'),(9,2,'finished'),(10,3,'started'),(12,3,'finished')])

    def case28(self):
        cap = int(Path('/proc/sys/kernel/msgmnb').read_text())
        count = cap // 16 + 32
        require(count <= 100000, 'queue unusually large; stress size exceeds safety limit')
        jobs = [(1,1,2,0)] + [(i,3,1,0) for i in range(2,count+2)]
        d = self.folder('28_large_arrival_batch', jobs)
        print(f'  {count} arrivals at t=3, {count*16} payload bytes > default queue capacity {cap}.', flush=True)
        def reached(_):
            lines = read_log(d)
            return ('At time 3 process 1 finished arr 1 total 2 remain 0 wait 0 TA 2 WTA 1.00' in lines
                    and 'At time 4 process 2 started arr 3 total 1 remain 1 wait 1' in lines)
        self.launch(d, '1\n', mode='stress', timeout=20, predicate=reached)
        print('  Batch drained and first next job dispatched; stopped intentionally (not a full run).', flush=True)

    def case29(self):
        self.exact('29_normal_cleanup', [(1,1,1,0)], '1\n', [(1,1,'started'),(2,1,'finished')])

    def case30(self):
        d = self.folder('30_interrupt_cleanup', [(1,1,20,0),(2,1,20,0)])
        self.launch(d, '2\n1\n1\n', mode='interrupt', timeout=15,
                    predicate=lambda p: any(s in ('T','t') for _,s in group_members(p.pid))
                    and any('process 1 stopped' in x for x in read_log(d)))

    def case31(self):
        for name, jobs, resource, choices, diagnostic in [
            ('arrival_zero',[(1,0,2,0)],'','1\n','no valid processes'),
            ('release_after_runtime',[(1,1,4,0)],'1 x 1 5\n','3\n','Invalid resource'),
            ('overlap',[(1,1,5,0)],'1 x 1 4\n1 y 3 5\n','3\n','Overlapping resource'),
            ('reverse_overlap',[(1,1,5,0)],'1 y 3 5\n1 x 1 4\n','3\n','Overlapping resource'),
            ('capture_zero',[(1,1,4,0)],'1 x 0 2\n','3\n','Invalid resource'),
            ('capture_equal_release',[(1,1,4,0)],'1 x 2 2\n','3\n','Invalid resource'),
            ('unknown_process',[(1,1,4,0)],'2 x 1 2\n','3\n','Invalid resource'),
            ('duplicate_interval',[(1,1,4,0)],'1 x 1 2\n1 x 1 2\n','3\n','Overlapping resource'),
        ]:
            d = self.folder('31_'+name,jobs,resource)
            self.launch(d,choices,mode='invalid',timeout=8,validate=diagnostic)
            print('  PASS '+name,flush=True)
        d = self.folder('31_adjacent_intervals',[(1,1,4,0)],'1 x 1 2\n1 y 2 4\n')
        self.launch(d,'3\n')
        validate_log(d,[(1,1,4,0)])
        print('  PASS adjacent intervals accepted',flush=True)

    def case32(self):
        self.exact('32_aging_floor',[(1,1,26,0),(2,24,1,0),(3,1,1,1)],'4\n',[
            (1,1,'started'),(27,1,'finished'),(28,2,'started'),(29,2,'finished'),(30,3,'started'),(31,3,'finished')])

    def case33(self):
        seed=42
        source=self.folder('33_generated_input')
        proc=subprocess.run(['./test_generator.out',str(seed)],cwd=source,input='3\n2\n',text=True,capture_output=True,timeout=5)
        require(proc.returncode==0,'test_generator failed')
        jobs=[tuple(map(int,l.split())) for l in (source/'processes.txt').read_text().splitlines() if l.strip() and not l.startswith('#')]
        require(len(jobs)==3,'generator did not produce 3 jobs')
        for alg,choices in [(1,'1\n'),(2,'2\n3\n1\n'),(3,'3\n'),(4,'4\n')]:
            d=self.folder('33_random_alg'+str(alg),jobs,(source/'resources.txt').read_text())
            self.launch(d,choices,timeout=180)
            validate_log(d,jobs)
            print(f'  PASS algorithm {alg} (seed {seed}; lifecycle, timing and performance invariants)',flush=True)


def expected_log(jobs, events):
    job={i:(a,r) for i,a,r,_ in jobs}
    rem={i:r for i,a,r,_ in jobs}
    running=None
    start=None
    out=[]
    for t,i,state in events:
        a,r=job[i]
        if state in ('started','resumed'):
            require(running is None,'bad fixture: overlapping CPU')
            running,start=i,t
        else:
            require(running==i,'bad fixture: wrong running process')
            rem[i]-=t-start
            running=None
        wait=t-a-(r-rem[i])
        line=f'At time {t} process {i} {state} arr {a} total {r} remain {rem[i]} wait {wait}'
        if state=='finished':
            require(rem[i]==0,'bad fixture: unfinished process')
            line+=f' TA {t-a} WTA {(t-a)/r:.2f}'
        out.append(line)
    return out


def perf(jobs, finishes):
    wtas=[(finishes[i]-a)/r for i,a,r,_ in jobs]
    waiting=sum(finishes[i]-a-r for i,a,r,_ in jobs)
    return (f'CPU utilization = {100*sum(r for _,_,r,_ in jobs)//max(finishes.values())}%\n'
            f'Avg WTA = {statistics.mean(wtas):.2f}\nAvg Waiting = {waiting//len(jobs)}\n'
            f'Std WTA = {statistics.pstdev(wtas):.2f}\n')


def validate_log(d,jobs):
    """Independent lifecycle/CPU accounting, not a full random scheduling oracle."""
    by_id={i:(a,r) for i,a,r,_ in jobs}
    rem={i:r for i,a,r,_ in jobs}
    states={i:'new' for i in by_id}
    running=None
    start=0
    prev=-1
    finishes={}
    for l in read_log(d):
        m=EVENT.fullmatch(l)
        require(m is not None,'invalid log line: '+l)
        t,i=int(m[1]),int(m[2]); state=m[3]; a,r,remaining,wait=map(int,m.group(4,5,6,7))
        require(i in by_id and by_id[i]==(a,r) and t>=prev and t>=a,'wrong job/time: '+l)
        prev=t
        if state in ('started','resumed'):
            require(running is None and states[i]==('new' if state=='started' else 'stopped'),'bad dispatch: '+l)
            running,start=i,t
        else:
            require(running==i and states[i] in ('started','resumed') and (t>start or (state=='stopped' and t==start)),'bad stop/finish: '+l)
            rem[i]-=t-start
            running=None
        require(remaining==rem[i] and 0<=remaining<=r and wait==t-a-(r-remaining) and wait>=0,'bad accounting: '+l)
        if state=='finished':
            require(remaining==0 and m[8] is not None and int(m[8])==t-a and abs(float(m[9])-(t-a)/r)<=0.00500001,'bad finish: '+l)
            finishes[i]=t
        else:
            require(remaining>0 and m[8] is None,'bad non-finish: '+l)
        states[i]=state
    require(running is None and len(finishes)==len(jobs),'not every job finished')
    expected=perf(jobs,finishes).splitlines()
    actual=(d/'scheduler.perf').read_text().splitlines()
    require(len(actual)==4,'bad performance file')
    for i,(x,y) in enumerate(zip(expected,actual)):
        if i in (1,3):
            require(x.split(' = ')[0]==y.split(' = ')[0] and abs(float(x.split(' = ')[1])-float(y.split(' = ')[1]))<=0.0100001,'performance mismatch: '+y+' vs '+x)
        else:
            require(x==y,'performance mismatch: '+y+' vs '+x)


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--repo',type=Path,default=Path.cwd())
    ap.add_argument('cases',nargs='*',type=int,help='optional test numbers, e.g. 26 27 30')
    args=ap.parse_args()
    repo=args.repo.resolve()
    for b in BINARIES:
        require(os.access(repo/b,os.X_OK),f'Missing {b}; run make build first')
    require(not ipc_objects('shm',300),'Clock shared memory key 300 already exists. Stop other simulations and investigate first.')
    cases=args.cases or list(range(26,34))
    require(all(26<=n<=33 for n in cases) and len(set(cases))==len(cases),'choose distinct cases from 26–33')
    root=Path(tempfile.mkdtemp(prefix='osphase1-extra-'))
    print('Test files and logs: '+str(root),flush=True)
    suite=Suite(repo,root)
    failed=[]
    for n in cases:
        print(f'RUN  {n}',flush=True)
        try:
            getattr(suite,f'case{n}')()
        except Exception as ex:
            failed.append(n)
            print(f'FAIL {n}: {ex}',flush=True)
        else:
            print(f'PASS {n}',flush=True)
    print(f'Passed: {len(cases)-len(failed)}   Failed: {len(failed)}',flush=True)
    if failed:
        print('Failed cases: '+', '.join(map(str,failed)))
    return bool(failed)


if __name__=='__main__':
    raise SystemExit(main())
