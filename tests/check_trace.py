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
    if row['map_errors'] or row['ring_lost']:
        raise SystemExit('Loss recorded')
    for name in ['wake', 'sys', 'io']:
        value = row[name + '_us']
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


cost = {mode: [] for mode in ('off', 'proc', 'trace')}
for line in Path(sys.argv[1]).read_text().splitlines():
    if line.startswith('COST '):
        _, mode, *times = line.split()
        cost[mode].extend(map(float, times))
for mode, times in cost.items():
    if len(times) != 10 or min(times) <= 0:
        raise SystemExit('Incomplete cost run')
    print(mode, median(times), 'ns/getpid', round(100*(median(times)/median(cost['off'])-1), 2), '% delta')
