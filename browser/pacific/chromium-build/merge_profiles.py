#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Merge recorded profiles into the one profile a pgo-use build reads.

  merge_profiles.py --profdata LLVM_PROFDATA --raw DIR --out OUT.profdata
                    [--weights FILE] [--stock STOCK.profdata] [--own-out FILE]

The weights file (default: profile-weights beside this script) names groups of
.profraw files and gives each a weight. Every group with a weight above 0 is
merged on its own, then all are merged with integer scales chosen so that each
group's share of the total count is its weight over the sum of weights. The
group "@stock" is the profile passed with --stock. --own-out also writes the
merge without the stock group, which is what the training runs contributed.
"""
import argparse
import fnmatch
from pathlib import Path
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
STOCK = '@stock'
# The smallest scale. 100 keeps every share within half a percent of the
# requested one. It is lowered when a counter could overflow 64 bits.
PRECISION = (100, 10, 1)
COUNTER_LIMIT = 1 << 63


def read_weights(path):
    """Return [(pattern, weight)] in file order."""
    groups = []
    for number, line in enumerate(Path(path).read_text().splitlines(), 1):
        fields = line.split('#', 1)[0].split()
        if not fields:
            continue
        if len(fields) != 2 or not fields[1].isdigit():
            raise SystemExit(f'{path}:{number}: expected "pattern weight", weight a whole number')
        if fields[0] in (pattern for pattern, _ in groups):
            raise SystemExit(f'{path}:{number}: {fields[0]} is listed twice')
        groups.append((fields[0], int(fields[1])))
    return groups


def raw_files(root):
    """Relative paths of the non-empty .profraw files below root, each real file once."""
    seen, found = set(), []
    for path in sorted(Path(root).rglob('*.profraw')):
        real = path.resolve()
        if path.is_file() and path.stat().st_size and real not in seen:
            seen.add(real)
            found.append(path.relative_to(root).as_posix())
    return found


def assign(files, groups):
    """Give each file to the first pattern it matches. Return ({pattern: [files]}, unmatched)."""
    members = {pattern: [] for pattern, _ in groups if pattern != STOCK}
    unmatched = []
    for name in files:
        for pattern in members:
            if fnmatch.fnmatchcase(name, pattern):
                members[pattern].append(name)
                break
        else:
            unmatched.append(name)
    return members, unmatched


def scales(rows):
    """rows: [(weight, total count, largest counter)]. Return one integer scale per row."""
    if any(total <= 0 for _, total, _ in rows):
        raise SystemExit('a group recorded no counts')
    want = [weight / total for weight, total, _ in rows]
    low = min(want)
    for precision in PRECISION:
        result = [max(1, round(w / low * precision)) for w in want]
        if sum(s * largest for s, (_, _, largest) in zip(result, rows)) < COUNTER_LIMIT:
            return result
    raise SystemExit('the groups differ so much in size that a counter would overflow; '
                     'check the smallest group, or give it weight 0')


class Profdata:
    def __init__(self, tool):
        self.tool = str(tool)

    def run(self, *args):
        done = subprocess.run([self.tool, *args], capture_output=True, text=True)
        if done.stderr.strip():
            sys.stderr.write(done.stderr)
        if done.returncode:
            raise SystemExit(f'llvm-profdata {args[0]} failed')
        if 'invalid profile created' in done.stdout + done.stderr:
            raise SystemExit('llvm-profdata reported an invalid profile')
        return done.stdout

    def merge(self, out, inputs):
        self.run('merge', '-o', str(out), *map(str, inputs))

    def summary(self, path):
        """Return (total count, largest counter) of a profile."""
        text = self.run('show', str(path))
        found = {key: int(value) for key, value in
                 re.findall(r'^(Total count|Maximum function count|Maximum internal block count): (\d+)$',
                            text, re.M)}
        if 'Total count' not in found:
            raise SystemExit(f'llvm-profdata show {path} printed no total count')
        return found['Total count'], max(found.get('Maximum function count', 0),
                                         found.get('Maximum internal block count', 0), 1)


def merge(profdata, raw, out, weights, stock=None, own_out=None, log=print):
    """Do the weighted merge. Return the rows written to OUT.weights.txt."""
    groups = read_weights(weights)
    raw = Path(raw)
    members, unmatched = assign(raw_files(raw), groups)
    if unmatched:
        raise SystemExit(f'{len(unmatched)} profiles match no line of {weights}, first {unmatched[0]}. '
                         'Add a line for them; weight 0 leaves them out.')
    out = Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    rows = []
    with tempfile.TemporaryDirectory(dir=out.parent, prefix='merge-') as tmp:
        for index, (pattern, weight) in enumerate(groups):
            files = [stock] if pattern == STOCK and stock else members.get(pattern, [])
            if weight == 0:
                log(f'left out: {pattern} ({len(files)} files, weight 0)')
                continue
            if pattern == STOCK and not stock:
                raise SystemExit(f'{weights} gives {STOCK} weight {weight} but no stock profile was passed')
            if not files:
                raise SystemExit(f'no profiles match {pattern}, which has weight {weight} in {weights}. '
                                 'Record them, or set the weight to 0.')
            if pattern == STOCK:
                path = Path(stock)
            else:
                path = Path(tmp) / f'group{index}.profdata'
                profdata.merge(path, [raw / name for name in files])
            total, largest = profdata.summary(path)
            rows.append({'pattern': pattern, 'weight': weight, 'files': len(files), 'path': path,
                         'total': total, 'largest': largest})
        if not rows:
            raise SystemExit(f'every group in {weights} has weight 0')
        for row, scale in zip(rows, scales([(r['weight'], r['total'], r['largest']) for r in rows])):
            row['scale'] = scale
        scaled = sum(r['scale'] * r['total'] for r in rows)
        weight_sum = sum(r['weight'] for r in rows)
        for row in rows:
            row['share'] = row['scale'] * row['total'] / scaled
            row['asked'] = row['weight'] / weight_sum

        def weighted(selection):
            return [f'--weighted-input={r["scale"]},{r["path"]}' for r in selection]

        profdata.merge(out, weighted(rows))
        own = [r for r in rows if r['pattern'] != STOCK]
        if own_out and own:
            profdata.merge(own_out, weighted(own))
        merged_total, _ = profdata.summary(out)

    lines = [f'{"group":24} {"files":>5} {"weight":>6} {"scale":>8} {"total count":>20} {"share":>7} {"asked":>7}']
    for row in rows:
        lines.append(f'{row["pattern"]:24} {row["files"]:5} {row["weight"]:6} {row["scale"]:8} '
                     f'{row["total"]:20} {row["share"]:7.2%} {row["asked"]:7.2%}')
    lines.append(f'merged total count {merged_total}, sum of scaled groups {scaled}')
    if merged_total != scaled:
        lines.append('warning: llvm-profdata dropped or saturated counts; read its messages above')
    worst = max(abs(r['share'] - r['asked']) for r in rows)
    if worst > 0.01:
        lines.append(f'warning: a share is {worst:.2%} from the requested one')
    Path(f'{out}.weights.txt').write_text('\n'.join(lines) + '\n')
    for line in lines:
        log(line)
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--profdata', required=True, help='llvm-profdata of the toolchain that built the APK')
    parser.add_argument('--raw', type=Path, required=True, help='directory holding the .profraw files')
    parser.add_argument('--out', type=Path, required=True, help='merged profile to write')
    parser.add_argument('--weights', type=Path, default=HERE / 'profile-weights')
    parser.add_argument('--stock', type=Path, help=f'profile for the {STOCK} group')
    parser.add_argument('--own-out', type=Path, help=f'also write the merge without {STOCK}')
    a = parser.parse_args()
    if not a.raw.is_dir():
        raise SystemExit(f'{a.raw} is not a directory')
    merge(Profdata(a.profdata), a.raw, a.out, a.weights, a.stock, a.own_out)


if __name__ == '__main__':
    main()
