# SPDX-License-Identifier: MIT
"""Recompute speed tables and standalone SVGs, using only the Python standard library."""
from collections import defaultdict
import csv
from pathlib import Path
from statistics import median
from xml.sax.saxutils import escape

HERE = Path(__file__).resolve().parent
MACHINES = {'gcc': 'Intel · GCC', 'ms': 'Intel · MSVC', 'arm': 'Kunpeng 920 · GCC'}
CASES = {'prob80': 'Proba80', 'silesia': 'Silesia'}
COLORS = ['#95A9BF', '#087E7C', '#D88936']
INK, MUTED = '#132E48', '#47617A'


def summarize():
    data = defaultdict(lambda: [0] * 4)
    with (HERE / 'raw.csv').open(encoding='utf-8') as source:
        for row in csv.DictReader(source):
            rep = int(row['round'])
            if not rep:
                continue
            case = 'prob80' if row['file'] == 'prob80' else 'silesia'
            for codec in ('dhc', 'fse'):
                tag = codec + '_' + row['build']
                key = (case, int(row['log2']), row['platform'], tag, row['series'], rep)
                acc = data[key]
                for i, field in enumerate(('input', codec+'_bytes', codec+'_encode_ns', codec+'_decode_ns')):
                    acc[i] += int(row[field])
    table = {}
    for case in CASES:
        for log in (17, 12):
            for cc in MACHINES:
                for op, col in [('encode', 2), ('decode', 3)]:
                    rates, sizes = [], []
                    for tag in ('dhc_base', 'dhc_next', 'fse_next', 'fse_base'):
                        runs = [data[case, log, cc, tag, s, i] for s in ('result', 'repeat') for i in range(1, 10)]
                        assert all(x[0] == (16777216 if case == 'prob80' else 211938580) for x in runs)
                        assert len(set(x[1] for x in runs)) == 1
                        rates.append([x[0] * 1e9 / (2**20 * x[col]) for x in runs])
                        sizes.append(runs[0][1])
                    diffs = [(b/a-1)*100 for a, b in zip(*rates[:2])]
                    ref = [(n/b-1)*100 for n, b in zip(*rates[2:])]
                    table[case, log, cc, op] = [
                        *map(median, rates[:3]), median(diffs), sum(x > 0 for x in diffs),
                        median(diffs[:9]), median(diffs[9:]), median(ref), *sizes[:3]]
    with (HERE / 'speed.csv').open('w', encoding='utf-8', newline='') as target:
        writer = csv.writer(target, lineterminator='\n')
        writer.writerow(('corpus log2 platform op base_MiBs next_MiBs fse_MiBs paired_pct wins '
                         'forward_pct reverse_pct fse_control_pct base_bytes next_bytes fse_bytes').split())
        for key, values in table.items():
            writer.writerow([*key, *[round(x, 4) for x in values]])
    return table


def draw(table, case):
    svg = ['<svg xmlns="http://www.w3.org/2000/svg" width="1150" height="780" viewBox="0 0 1150 780">',
           '<title>'+CASES[case]+' · Median block throughput (MiB/s)</title>',
           '<rect width="1150" height="780" fill="#F5F8FB" rx="18"/>',
           '<g font-family="Segoe UI,Arial,sans-serif" style="font-variant-numeric:tabular-nums">']

    def label(x, y, text, size=15, color=INK, weight=400, anchor='start'):
        svg.append(f'<text x="{x}" y="{y}" fill="{color}" font-size="{size}" font-weight="{weight}" '
                   f'text-anchor="{anchor}">{escape(text)}</text>')

    def rect(x, y, w, h, color, radius=2):
        svg.append(f'<rect x="{x}" y="{y}" width="{w:.1f}" height="{h}" rx="{radius}" fill="{color}"/>')

    label(32, 48, CASES[case]+'   /   Block throughput', 29, INK, 700)
    meta = '16 MiB' if case == 'prob80' else '12 files · 211,938,580 bytes'
    label(34, 77, meta+'    ·    MiB/s    ·    18 paired runs', 16, MUTED)
    for x, name, color in zip((676, 880, 1033), ('DHC  01d57548', 'DHC  new', 'FSE'), COLORS):
        rect(x, 44, 17, 17, color, 4)
        label(x+25, 58, name, 17, INK, 600)
    for k, log in enumerate((17, 12)):
        top = 102 + k*316
        rect(20, top, 1110, 304, '#FFFFFF', 14)
        label(40, top+35, '128 KiB   /   B = 14' if log == 17 else '4 KiB   /   B = 10', 18, INK, 700)
        for col, op in enumerate(('encode', 'decode')):
            x = 224 + col*450
            label(x, top+35, op.capitalize(), 18, INK, 600)
            label(x+420, top+35, 'vs base', 14, MUTED, 500, 'end')
            maximum = max(max(table[case, log, m, op][:3]) for m in MACHINES)
            for j, (m, name) in enumerate(MACHINES.items()):
                y = top + 57 + j*82
                row = table[case, log, m, op]
                if col == 0:
                    label(40, y+32, name, 16, MUTED, 600)
                for i, value in enumerate(row[:3]):
                    w = value / maximum * 266
                    rect(x, y+i*21, w, 13, COLORS[i])
                    label(x+w+7, y+i*21+12, f'{value:,.1f}', 15, INK, 600 if i == 1 else 400)
                label(x+420, y+33, f'{row[3]:+.2f}%', 16, '#07746B' if row[3] >= 0 else '#A84E2C', 600, 'end')
                if j < 2:
                    rect(x, y+67, 420, 1, '#E6EDF4', 0)
    label(32, 757, 'Each panel has its own zero-based scale. Changes use the median of paired ratios. File I/O and CRC32C excluded.', 15, MUTED)
    svg.append('</g></svg>')
    (HERE / (case+'.svg')).write_text('\n'.join(svg)+'\n', encoding='utf-8')


if __name__ == '__main__':
    results = summarize()
    for dataset in CASES:
        draw(results, dataset)
