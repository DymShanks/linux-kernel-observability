"""Validate the serial capture from scripts/vm.sh."""
import json
import sys
from statistics import median
from pathlib import Path

rows = [json.loads(x) for x in Path(sys.argv[1]).read_text().splitlines() if x.startswith('{')]
if len(rows) != 6:
    raise SystemExit(f"Expected 6 windows, got {len(rows)}")
for name in ['switches', 'fork', 'exec', 'exit', 'wake_n', 'sys_n', 'io_n']:
    total = sum(row[name] for row in rows)
    print(name, int(total))
    if total <= 0:
        raise SystemExit('No activity for ' + name)
for row in rows:
    if row['map_errors'] or row.get('ring_lost', 0):
        raise SystemExit('Loss recorded')
    for name in ['wake', 'sys', 'io']:
        value = row['sys_wall_us'] if name == 'sys' and 'sys_wall_us' in row else row[name + '_us']
        if row[name + '_n'] and not (0 < value < 1e8):
            raise SystemExit('Invalid latency')
        if not row[name + '_n'] and value is not None:
            raise SystemExit('Expected missing latency')
if not any(r['wake_p95_upper_us'] for r in rows):
    raise SystemExit('No wake histogram')
for r in rows:
    bound = r['wake_p95_upper_us']
    if bound is not None and (not r['wake_n'] or bound < 1 or int(bound) & (int(bound)-1)):
        raise SystemExit('Invalid histogram bound')
print('Trace checks passed')


modes = ['off', 'proc', 'trace']
if 'runq_n' in rows[0]:
    modes.append('sched')
    lines = Path(sys.argv[1]).read_text().splitlines()
    def windows(kind):
        return [json.loads(x.split(' ', 2)[2]) for x in lines if x.startswith('CHECK '+kind+' ')]
    idle = windows('idle')
    assert len(idle) == 3 and all(r['sys_n'] == 0 and r['syscall_id'] == 230 for r in idle)
    burst = windows('burst')
    forks = sum(r['fork'] for r in burst)
    created = sum(r['tasks_created'] for r in burst)
    print('Forks vs procfs', int(forks), int(created))
    assert forks >= 256 and abs(forks - created) <= 1
    assert all(r['sys_n'] is None and not r['sys_valid'] for r in burst)
    samples = windows('normal')
    waits = [int(x.split()[1]) for x in lines if x.startswith('WAIT_NS ')]
    assert len(waits) == 4 and samples and all(r['map_errors'] == 0 for r in samples)
    measured = sum(r['runq_n'] * (r['runq_us'] or 0) * 1000 for r in samples)
    ratio = measured / sum(waits)
    print('runq / worker schedstat', round(ratio, 3))
    # Machine-wide events include unrelated guest tasks.
    assert 0.75 < ratio < 1.35 and sum(r['requeue_n'] for r in samples) > 0
    assert sum(r['sys_n'] for r in samples) == 400
    assert sum(r['fork'] for r in samples) >= 4
    tiny = windows('tiny')
    assert any(r['call_errors'] for r in tiny)
    first = next(i for i, r in enumerate(tiny) if r['call_errors'])
    assert all(not r['sys_valid'] and r['sys_wall_us'] is None and r['sys_n'] is None
               for r in tiny[first:])
    print('Filtered syscalls and forced map pressure passed')
cost = {mode: [] for mode in modes}
for line in Path(sys.argv[1]).read_text().splitlines():
    if line.startswith('COST '):
        _, mode, *times = line.split()
        cost[mode].extend(map(float, times))
for mode, times in cost.items():
    if len(times) != 10 or min(times) <= 0:
        raise SystemExit('Incomplete cost run')
    print(mode, median(times), 'ns/getpid', round(100*(median(times)/median(cost['off'])-1), 2), '% delta')
