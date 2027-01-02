#!/usr/bin/env python3
# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT
"""Render bilingual Silesia charts from the checked-in block measurements."""
import argparse
import json
import math
from html import escape
from pathlib import Path
from statistics import median

ROOT = Path(__file__).resolve().parents[1]
IMAGES = ROOT / "docs/images"
COLORS = ("#087f8c", "#65758b")
METRICS = ("size", "encode", "decode")
PUBLISHED = {
    (IMAGES, "silesia"): {"en": METRICS},
    (IMAGES, "kunpeng"): {"en": ("encode", "decode"), "zh": METRICS},
    (IMAGES / "cdf4c2e", "silesia"): {"en": ("decode",), "zh": ("decode",)},
}


def render(data, metric, lang):
    zh = lang == "zh"
    titles = {
        "size": ("Silesia 压缩后占比", "Silesia compressed size"),
        "encode": ("Silesia 压缩吞吐量", "Silesia encode throughput"),
        "decode": ("Silesia 解压吞吐量", "Silesia decode throughput"),
    }
    title = titles[metric][0 if zh else 1]
    cpu = data["cpu"]
    block = f'{data["block_bytes"] // 1024} KiB'
    runs = data["runs"]
    unit = "%" if metric == "size" else "MiB/s"
    lower = ("越低越好" if zh else "Lower is better") if metric == "size" else ("越高越好" if zh else "Higher is better")
    names = sorted(data["files"], key=lambda n: next(r["bytes"] for r in data["rounds"][-1]["dhc"] if r["file"] == n) / data["files"][n]["size"])
    rows = []
    for name in names:
        size = data["files"][name]["size"]
        values = []
        for codec in ("dhc", "fse"):
            samples = [next(r for r in run[codec] if r["file"] == name) for run in data["rounds"][data["warmups"]:]]
            if metric == "size":
                value = samples[0]["bytes"] / size * 100
            else:
                value = median(size / 2**20 * 1e9 / r[metric + "_ns"] for r in samples)
            values.append(value)
        rows.append((name, values))
    total = []
    for codec in ("dhc", "fse"):
        summary = data["summary"][codec]
        total.append(summary["output_percent"] if metric == "size" else summary[metric + "_MiB_s"]["median"])
    rows.append(("合计" if zh else "Corpus", total))
    largest = max(max(v) for _, v in rows)
    step = 20 if metric == "size" else 10 ** math.floor(math.log10(largest))
    if metric != "size" and largest / step < 3:
        step /= 2
    ceiling = math.ceil(largest / step) * step
    left, width, top, rowh = 150, 690, 125, 52
    height = top + len(rows) * rowh + 47
    svg = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="1040" height="{height}" viewBox="0 0 1040 {height}" role="img" aria-labelledby="title desc">',
        f'<title id="title">{escape(title)}</title>',
        f'<desc id="desc">DHC and FSE, {unit}, {escape(block)} blocks, {escape(cpu)}.</desc>',
        '<style>text{font-family:Segoe UI,Arial,Microsoft YaHei,Noto Sans CJK SC,sans-serif;fill:#183345} .small{font-size:13px;fill:#536b7c}</style>',
        f'<rect width="1040" height="{height}" rx="16" fill="#f5f8fa"/>',
        f'<text x="30" y="37" font-size="24" font-weight="700">{escape(title)}</text>',
        f'<text x="30" y="62" class="small">{escape(block)} · {escape(cpu)} · {escape(lower)} · {unit}</text>',
        f'<rect x="30" y="79" width="16" height="12" rx="2" fill="{COLORS[0]}"/><text x="53" y="90" font-size="14">DHC</text>',
        f'<rect x="115" y="79" width="16" height="12" rx="2" fill="{COLORS[1]}"/><text x="138" y="90" font-size="14">FSE 0.9.0</text>',
    ]
    for tick in range(round(ceiling / step) + 1):
        val = tick * step
        x = left + width * val / ceiling
        svg.append(f'<path d="M{x:.1f} {top-13} V{top+len(rows)*rowh-5}" stroke="#d4dfe5" stroke-dasharray="3 4"/>')
        svg.append(f'<text x="{x:.1f}" y="{top-18}" text-anchor="middle" class="small">{val:g}</text>')
    for i, (name, values) in enumerate(rows):
        y = top + i * rowh
        if i == len(rows) - 1:
            svg.append(f'<rect x="16" y="{y-4}" width="1008" height="48" rx="5" fill="#e3edf1"/>')
        svg.append(f'<text x="{left-14}" y="{y+22}" text-anchor="end" font-size="15" font-weight="{700 if i == len(rows)-1 else 500}">{escape(name)}</text>')
        for j, value in enumerate(values):
            length = width * value / ceiling
            by = y + j * 19
            label = f"{value:.2f}%" if metric == "size" else f"{value:,.1f}"
            svg.append(f'<rect x="{left}" y="{by}" width="{length:.2f}" height="15" rx="3" fill="{COLORS[j]}"/>')
            svg.append(f'<text x="{left+length+7:.1f}" y="{by+12}" font-size="13">{label}</text>')
    svg.append(f'<text x="30" y="{height-15}" class="small">{str(runs) + " 轮中位数 · 含建表 · 不含文件 I/O" if zh else "Median of " + str(runs) + " runs · table construction included · file I/O excluded"}</text></svg>')
    return "\n".join(svg) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", type=Path, default=ROOT / "docs/benchmarks/block17.json")
    parser.add_argument("--out", type=Path, default=IMAGES,
                        help="Use a separate output directory to export all bilingual charts")
    parser.add_argument("--prefix", default="silesia", help="Output filename prefix")
    args = parser.parse_args()
    data = json.loads(args.input.read_text(encoding="utf8"))
    args.out.mkdir(parents=True, exist_ok=True)
    charts = PUBLISHED.get((args.out.resolve(), args.prefix), {"en": METRICS, "zh": METRICS})
    for lang, metrics in charts.items():
        for metric in metrics:
            path = args.out / f"{args.prefix}-{metric}-{lang}.svg"
            path.write_bytes(render(data, metric, lang).encode("utf-8"))


if __name__ == "__main__":
    main()
