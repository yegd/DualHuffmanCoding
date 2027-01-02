#!/usr/bin/env python3
# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT
"""Plot the checked-in 16 MiB prob80 comparisons."""
import json
import argparse
from pathlib import Path
from html import escape

ROOT = Path(__file__).resolve().parents[1]
IMAGES = ROOT / "docs/images"
PLATFORMS = [
    ("Intel 225H · GCC", "prob80-gcc.json"),
    ("Intel 225H · MSVC", "prob80-msvc.json"),
    ("Kunpeng 920 · GCC", "prob80-kunpeng.json"),
]


def render(metric, lang, intel_dir):
    zh = lang == "zh"
    rows = []
    for name, file in PLATFORMS:
        folder = ROOT / "docs/benchmarks" if file == "prob80-kunpeng.json" else intel_dir
        d = json.loads((folder / file).read_text(encoding="utf8"))
        rows.append((name, [d["summary"][c][metric + "_MiB_s"]["median"] for c in ("dhc", "fse")]))
    maximum = max(max(v) for _, v in rows) * 1.16
    title = {("encode", True): "prob80 压缩吞吐量", ("decode", True): "prob80 解压吞吐量",
             ("encode", False): "prob80 encode throughput", ("decode", False): "prob80 decode throughput"}[metric, zh]
    svg = [
        '<svg xmlns="http://www.w3.org/2000/svg" width="980" height="405" viewBox="0 0 980 405" role="img" aria-labelledby="title">',
        f'<title id="title">{escape(title)}</title>',
        '<style>text{font-family:Segoe UI,Arial,Microsoft YaHei,Noto Sans CJK SC,sans-serif;fill:#183345}</style>',
        '<rect width="980" height="405" rx="16" fill="#f5f8fa"/>',
        f'<text x="28" y="37" font-size="24" font-weight="700">{escape(title)}</text>',
        f'<text x="28" y="62" font-size="14">16 MiB · 128 KiB · MiB/s · {"15 轮中位数" if zh else "15-run median"}</text>',
        '<rect x="28" y="79" width="16" height="12" rx="2" fill="#087f8c"/><text x="51" y="90" font-size="14">DHC</text>',
        '<rect x="112" y="79" width="16" height="12" rx="2" fill="#65758b"/><text x="135" y="90" font-size="14">FSE 0.9.0</text>',
    ]
    for i, (name, values) in enumerate(rows):
        y = 118 + i * 88
        svg.append(f'<text x="28" y="{y+22}" font-size="15" font-weight="600">{escape(name)}</text>')
        for j, value in enumerate(values):
            length = 590 * value / maximum
            by = y + j * 25
            color = ("#087f8c", "#65758b")[j]
            svg.append(f'<rect x="250" y="{by}" width="{length:.2f}" height="19" rx="3" fill="{color}"/>')
            svg.append(f'<text x="{257+length:.1f}" y="{by+15}" font-size="14">{value:,.1f}</text>')
        svg.append(f'<path d="M28 {y+64} H950" stroke="#d4dfe5"/>')
    svg.append(f'<text x="28" y="394" font-size="13">{"含建表 · 不含文件 I/O" if zh else "Table construction included · file I/O excluded"}</text></svg>')
    return "\n".join(svg) + "\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--intel-dir", type=Path, default=ROOT / "docs/benchmarks")
    parser.add_argument("--out", type=Path, default=IMAGES,
                        help="Use a separate output directory to export all bilingual charts")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    metrics = ("decode",) if args.out.resolve() == IMAGES / "cdf4c2e" else ("encode", "decode")
    for metric in metrics:
        for lang in ("en", "zh"):
            path = args.out / f"prob80-{metric}-{lang}.svg"
            path.write_bytes(render(metric, lang, args.intel_dir).encode("utf-8"))
