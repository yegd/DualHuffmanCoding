#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Regenerate the bilingual 128 KiB figures from the adjacent measurements."""
from html import escape
import json
from pathlib import Path
from statistics import median

HERE = Path(__file__).resolve().parent
OUT = HERE.parents[1] / "images" / HERE.name
CODECS = ("dhc", "fse")
INK, MUTED, TEAL, SLATE = "#142f40", "#496677", "#087f80", "#63768e"


def read(platform, sample):
    return json.loads((HERE / f"{platform}-{sample}-17.json").read_bytes())


def values(data, metric, name=None):
    if name is None:
        key = metric + "_MiB_s"
        return [data["summary"][c]["output_percent"] if metric == "size"
                else data["summary"][c][key]["median"] for c in CODECS]
    n = data["files"][name]["size"]
    pair = []
    for codec in CODECS:
        rows = [next(r for r in run[codec] if r["file"] == name)
                for run in data["rounds"][data["warmups"]:]]
        pair.append(100 * rows[0]["bytes"] / n if metric == "size" else
                    median(n / 2**20 * 1e9 / r[metric + "_ns"] for r in rows))
    return pair


def render(sample, metric, zh):
    data = [read(platform, sample) for platform in ("intel", "kunpeng")]
    if any(d["block_bytes"] != 131072 or d["runs"] != 18 for d in data):
        raise ValueError("Expected the published 128 KiB measurements")
    cpus = ["Intel 225H · MSVC", "鲲鹏 920 · GCC" if zh else "Kunpeng 920 · GCC"]
    prob = sample == "prob80"
    size = metric == "size"
    if prob:
        title = "prob80 · 编码与解码" if zh else "prob80 · Encode and decode"
        headings = ["编码", "解码"] if zh else ["Encode", "Decode"]
        labels = cpus
        grid = [[values(d, op) for op in ("encode", "decode")] for d in data]
        scales = [900, 6000]
        left, pitch, width, step = 224, 427, 315, 86
    else:
        title = "Silesia · " + {"encode": ("编码速度", "Encode throughput"),
                               "decode": ("解码速度", "Decode throughput"),
                               "size": ("压缩块占原文比例", "Block output as a share of input")}[metric][0 if zh else 1]
        names = sorted(data[0]["files"], key=lambda n: values(data[0], "size", n)[0])
        labels = names + ["全语料" if zh else "Corpus"]
        headings = ["两平台输出大小相同" if zh else "Identical sizes on both platforms"] if size else cpus
        grid = [[values(d, metric, n) for d in (data[:1] if size else data)] for n in names + [None]]
        scales = {"size": [100], "encode": [900, 900], "decode": [3000, 3000]}[metric]
        left, pitch, width, step = 150, 468, 810 if size else 355, 52
    top = 142
    h = top + step * len(labels) + 14
    svg = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="1080" height="{h}" viewBox="0 0 1080 {h}" role="img" aria-labelledby="title desc">',
        f'<title id="title">{escape(title)}</title>',
        '<desc id="desc">DHC and FSE 0.9.0 · 128 KiB · Intel Core Ultra 5 225H and Kunpeng 920.</desc>',
        '<style>text{font-family:"Segoe UI",Arial,"Microsoft YaHei","Noto Sans CJK SC",sans-serif;font-variant-numeric:tabular-nums}</style>',
        f'<rect width="1080" height="{h}" rx="18" fill="#f2f7f9"/>',
    ]

    def label(x, y, text, font=17, color=INK, weight=500, align="start"):
        svg.append(f'<text x="{x}" y="{y}" font-size="{font}" font-weight="{weight}" fill="{color}" text-anchor="{align}">{escape(text)}</text>')

    label(28, 41, title, 27, INK, 700)
    subtitle = ("越小越好" if zh else "Lower is better") if size else (
        f'{data[0]["runs"]} 轮中位数 · 包含建表' if zh else f'Median of {data[0]["runs"]} runs · Includes table construction')
    label(28, 70, ("16 MiB · " if prob else "") + "128 KiB · " + subtitle, 16, MUTED)
    for x, color, codec in ((788, TEAL, "DHC"), (902, SLATE, "FSE 0.9.0")):
        svg.append(f'<rect x="{x}" y="28" width="22" height="15" rx="3" fill="{color}"/>')
        label(x + 30, 42, codec, 18, INK, 600)
    svg.append('<path d="M28 88 H1052" stroke="#c6d8e1"/>')
    for col, heading in enumerate(headings):
        x = left + pitch * col
        label(x, 117, heading, 18, INK, 650)
        label(x + width + 75, 117, "0–100%" if size else f"0–{scales[col]:,} MiB/s", 15, MUTED, 500, "end")
    for i, (name, row) in enumerate(zip(labels, grid)):
        y = top + i * step
        total = not prob and i == len(labels) - 1
        if total or i % 2 == 0:
            fill = "#d7ebe9" if total else "#e7eff3"
            svg.append(f'<rect x="16" y="{y-10}" width="1048" height="{step-2}" rx="6" fill="{fill}"/>')
        label(28, y + step // 2 - 4, name, 18 if prob else 17, INK, 700 if total else 600)
        for col, pair in enumerate(row):
            x = left + pitch * col
            for k, value in enumerate(pair):
                if not 0 <= value <= scales[col]:
                    raise ValueError(f"Adjust axis for {metric} {name}")
                length = value * width / scales[col]
                by = y + (30 if prob else 19) * k
                color = (TEAL, SLATE)[k]
                svg.append(f'<rect x="{x}" y="{by}" width="{length:.2f}" height="{22 if prob else 14}" rx="3" fill="{color}"/>')
                text = f"{value:.3f}%" if size else f"{value:,.1f}"
                label(round(x + length + 7, 1), by + (18 if prob else 13), text,
                      18 if prob else 15, INK, 700 if total else 500)
    return "\n".join(svg + ["</svg>", ""])


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True, parents=True)
    for lang in ("en", "zh"):
        for name, metric in (("prob80", "both"), ("silesia", "decode"),
                             ("silesia", "encode"), ("silesia", "size")):
            prefix = name if name == "prob80" else f"{name}-{metric}"
            (OUT / f"{prefix}-{lang}.svg").write_bytes(render(name, metric, lang == "zh").encode())
