#!/usr/bin/env python3
"""The numbers asked of a crossplay test, from the Diagnostics setting's records
(sd:/apps/melee-unlocked/logs/diag/game-*.bin, read by gamelog.py) and, for desyncs and
the match's transport, the client's log (sd:/apps/melee-unlocked/logs/log.txt).

    yg_report.py [--log LOG.txt] GAME.bin...

Per game: frames per second (frames played / time), the round trip to the
opponent (median, 95th percentile), jitter (mean change of the round trip
between consecutive pad packets), gaps in the opponent's pad packets over 50
and 100 ms (what loss looks like when pads are resent until acked), frames
waiting for inputs, rollbacks. From the log: the YouGame transport (direct
or the room relay), room reconnects and every desync line.
"""
import os
import re
import statistics
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gamelog  # noqa: E402


def report(path):
    text, polls, packets = gamelog.read(path)[:3]
    print(f'== {os.path.basename(path)}')
    if len(polls) < 2:
        print('  too short')
        return
    span_s = (polls[-1]['t_us'] - polls[0]['t_us']) / 1e6
    frames = polls[-1]['frame'] - polls[0]['frame']
    retraces = sum(p['retraces'] for p in polls)
    print(f'  length {span_s:.1f} s, {frames} frames: {frames / span_s:.2f} FPS (video {retraces / span_s:.2f} Hz)')
    pings = [p['ping_100us'] / 10 for p in packets if p['ping_100us']]
    if pings:
        jitter = statistics.mean(abs(a - b) for a, b in zip(pings, pings[1:])) if len(pings) > 1 else 0
        print(f'  ping: median {statistics.median(pings):.1f} ms, p95 {gamelog.percentile(pings, 0.95):.1f} ms, '
              f'max {max(pings):.1f} ms; jitter {jitter:.2f} ms')
    gaps = [(b['t_us'] - a['t_us']) / 1000 for a, b in zip(packets, packets[1:])]
    if gaps:
        print(f'  opponent packets: {len(packets)}, gaps >50 ms: {sum(g > 50 for g in gaps)}, '
              f'>100 ms: {sum(g > 100 for g in gaps)}, longest {max(gaps):.0f} ms')
    waits = sum(p['answer'] == 1 for p in polls)
    rolled = [p['rolled'] for p in polls if p['rolled']]
    print(f'  frames waiting for inputs: {waits} ({100 * waits / len(polls):.2f}% of polls); '
          f'rollbacks: {len(rolled)} (longest {max(rolled) if rolled else 0} frames)')


def log_lines(path):
    keep = re.compile(r'yg: (matched|the opponent answered|own UDP failed|every seat agreed|room relay|'
                      r'the room socket dropped|back in the room|connect failed)|desync:|client: matchmaking')
    desyncs = 0
    print(f'== {os.path.basename(path)}')
    for line in open(path, encoding='utf-8', errors='replace'):
        if keep.search(line):
            print('  ' + line.rstrip())
            desyncs += 'desync:' in line
    print(f'  desyncs: {desyncs}')


def main():
    args = sys.argv[1:]
    if not args:
        sys.exit(__doc__)
    if args[0] == '--log':
        log_lines(args[1])
        args = args[2:]
    for path in args:
        report(path)


if __name__ == '__main__':
    main()
