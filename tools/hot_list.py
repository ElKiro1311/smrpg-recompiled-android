#!/usr/bin/env python3
"""tools/hot_list.py <fnprof.txt>... [-o tools/hot_functions.txt] [--min-entries N]: the hot functions list for the
on-device build.

Each input is a build/fnprof.txt of a play session of the PC version (LARECOMP_FNPROF=<from>:<to>, runtime/fnprof.c:
"<address> <entries>" lines). Hot: every function entered at least --min-entries times (2) in some session - one
entered only once in every session is a scene's or the game's setup, where -O0 code costs a moment of loading and not a
frame, and the big ones among those take minutes to compile at -O1 on a phone. The output has their name addresses
(f_<address> in the generated C: the same on the PC and on Android, where GUEST_SHIFT moves only where the game is
loaded), one per line, sorted; runtime/gamebuild.c keeps those at -O1 when it builds on a phone and compiles the other
big functions with optnone. Only addresses: nothing of the game's code.
"""
import argparse
import os
import sys

MAIN, SDK, END = 0x7000000000, 0x7005000000, 0x7100000000  # (rt.h MAIN_BASE / SDK_BASE with no GUEST_SHIFT)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('profiles', nargs='+')
    ap.add_argument('-o', '--out', default=os.path.join(os.path.dirname(__file__), 'hot_functions.txt'))
    ap.add_argument('--min-entries', type=int, default=2)
    args = ap.parse_args()
    hot, per = set(), []
    for path in args.profiles:
        seen = set()
        with open(path) as f:
            for line in f:
                parts = line.split()
                if len(parts) < 2:
                    continue
                a = int(parts[0], 16)
                if not MAIN <= a < END:  # (an address outside the game's modules: the PC's GUEST_SHIFT is 0)
                    sys.exit(f'{path}: {parts[0]} is not a game address: was it made by the PC version?')
                if int(parts[1]) >= args.min_entries:
                    seen.add(a)
        per.append((os.path.basename(path), len(seen), len(seen - hot)))
        hot |= seen
    with open(args.out, 'w', newline='\n') as o:
        o.write('# Hot game functions for the on-device build (runtime/gamebuild.c): these at -O1, the other big ones with\n'
                '# optnone. Made by tools/hot_list.py from runtime/fnprof.c counts of play sessions of the PC version: every\n'
                f'# function entered at least {args.min_entries} times in one of them. Name addresses (f_<address>), one per\n'
                '# line. Addresses only, no game code.\n')
        for a in sorted(hot):
            o.write(f'{a:x}\n')
    for name, n, new in per:
        print(f'{name}: {n} functions, {new} new')
    nm = sum(1 for a in hot if a < SDK)
    print(f'{args.out}: {len(hot)} hot functions ({nm} main, {len(hot) - nm} sdk)')


if __name__ == '__main__':
    main()
