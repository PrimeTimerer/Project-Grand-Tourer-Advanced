"""Read-only, one-run HALT reconciliation and Present-return floor summary."""
import argparse
import csv
import json
import math
from pathlib import Path
import re
from collections import Counter

BINS = ('unread', 'timer_same', 'timer_changed', 'event_same', 'event_changed', 'fast_same', 'fast_changed')
STATES = ('armed', 'consumed', 'retired')


def routes(lines):
    out = Counter()
    reasons = []
    samples = []
    hz = None
    for line in lines:
        if line.startswith('[gcm-halt-reason196]'):
            m = re.search(r'\bnotify_behind=(\d+)/(\d+)', line)
            if not m:
                raise ValueError('missing 0196 reference')
            reasons.append(tuple(map(int, m.groups())))
        if not line.startswith('[gcm-route212]'):
            continue
        pairs = {name: (int(n), int(ticks)) for name, n, ticks in re.findall(r'(\w+)=(\d+)/(\d+)', line)}
        values = dict((k, int(v)) for k, v in re.findall(r'\b(hz|priority|late_notify|exact)=(\d+)', line))
        if not values['exact'] or not values['hz'] or hz not in (None, values['hz']):
            raise ValueError('invalid route clock or engine reconciliation')
        hz = values['hz']
        for keys in (BINS, STATES):
            if tuple(sum(pairs[k][i] for k in keys) for i in (0, 1)) != pairs['behind']:
                raise ValueError('route partition mismatch')
        if values['late_notify'] > pairs['behind'][0] or any(pairs['retry'][i] > pairs['behind'][i] for i in (0, 1)):
            raise ValueError('invalid overlapping subset')
        samples.append(pairs['behind'])
        for k in (*BINS, *STATES, 'behind', 'retry'):
            out[k + '_n'] += pairs[k][0]
            out[k + '_ticks'] += pairs[k][1]
        out['late_notify'] += values['late_notify']
        out['priority'] += values['priority']
    if samples and reasons != samples:
        raise ValueError('0196/0212 batch sequence mismatch')
    return dict(status='balanced' if samples else 'not_recorded', full_batches=len(samples),
                qpc_hz=hz, totals=dict(out) if samples else None,
                note='Only complete 256-wait batches. States partition the same population as outcomes. '
                     'Retries and late notifications overlap. No writer identity inferred.')


def floor(rows):
    groups = {'all': [], '6k_plus': [], '12k': [], '15k': []}
    for row in rows:
        ms = float(row['interval_ms'])
        if not math.isfinite(ms) or ms < 0:
            raise ValueError('invalid frame interval')
        if not ms:
            continue
        packets = int(row['packet_delta'])
        groups['all'].append(ms)
        if packets >= 6000:
            groups['6k_plus'].append(ms)
        if 11400 <= packets < 12600:
            groups['12k'].append(ms)
        if 14400 <= packets < 15600:
            groups['15k'].append(ms)
    def stats(values):
        v = sorted(values)
        if not v:
            return {'n': 0}
        slow = sum(i > 20 for i in values)
        return dict(n=len(v), p50=v[math.ceil(.50*len(v))-1], p95=v[math.ceil(.95*len(v))-1],
                    p99=v[math.ceil(.99*len(v))-1], max_ms=v[-1], over_20=slow,
                    over_20_pct=round(100*slow/len(v), 3))
    return {k: stats(v) for k, v in groups.items()}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('capture', type=Path, nargs='?')
    ap.add_argument('--selftest', action='store_true')
    args = ap.parse_args()
    if args.selftest:
        line = '[gcm-route212] hz=1000 behind=7/70 ' + ' '.join(k+'=1/10' for k in BINS)
        line += ' armed=5/50 consumed=1/10 retired=1/10 retry=3/30 late_notify=1 priority=1 exact=1'
        ref = '[gcm-halt-reason196] notify_behind=7/70'
        assert routes([line, ref])['totals']['timer_same_n'] == 1
        assert routes([ref])['totals'] is None
        for bad in ([line], [line, ref, ref], [line.replace('1/10','1/11',1), ref],
                    [line.replace('armed=5','armed=3'), ref], [line.replace('exact=1','exact=0'), ref]):
            try:
                routes(bad)
            except ValueError:
                continue
            raise AssertionError('corrupt sample accepted')
        rows = [dict(interval_ms=t, packet_delta=p) for p,t in [(11400,20),(12599,21),(12600,22),(12000,0)]]
        assert floor(rows)['12k']['over_20_pct'] == 50
        print('ROUTE212 SELFTEST PASS')
        return
    if not args.capture:
        ap.error('capture directory required')
    with (args.capture / 'play_err.txt').open(encoding='utf-8-sig', errors='replace') as f:
        stats = routes(f)
    with (args.capture / 'frames.csv').open(encoding='utf-8-sig', newline='') as f:
        presentation = floor(csv.DictReader(f))
    print(json.dumps(dict(halt=stats, present_return_ms=presentation), ensure_ascii=True, indent=2))


if __name__ == '__main__':
    main()
