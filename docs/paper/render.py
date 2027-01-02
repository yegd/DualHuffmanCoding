#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Print the two Markdown reports using MathML and a local Chromium browser."""
import argparse
import base64
import re
import subprocess
import tempfile
from html import escape
from pathlib import Path
from urllib.parse import urljoin

from latex2mathml.converter import convert
from markdown_it import MarkdownIt

HERE = Path(__file__).resolve().parent
BASE = "https://github.com/yegd/DualHuffmanCoding/blob/main/docs/paper/"


def html(source):
    zh = "zh-CN" in source.name
    body = source.read_text(encoding="utf-8")
    title = body.splitlines()[0].removeprefix("# ")
    math = []

    def formula(match):
        kind = "block" if match[1] == "$$" else "inline"
        math.append(convert(match[2].strip(), display=kind))
        return f"DHCmath{len(math)-1}end"

    body = re.sub(r"(\$\$?)(.+?)\1", formula, body, flags=re.S)
    md = MarkdownIt("commonmark", {"html": False}).enable("table")
    body = md.render(body)
    body = re.sub(r"DHCmath(\d+)end", lambda m: math[int(m[1])], body)

    def figure(match):
        raw = (HERE / match[1]).read_bytes()
        data = base64.b64encode(raw).decode("ascii")
        return (f'<figure><img src="data:image/svg+xml;base64,{data}" alt="{match[2]}">'
                f'<figcaption>{match[2]}</figcaption></figure>')

    body = re.sub(r'<p><img src="([^"]+)" alt="([^"]*)" /></p>', figure, body)
    body = re.sub(r'href="([^"]+)"', lambda m: 'href="' + urljoin(BASE, m[1]).replace(
        "/blob/main/docs/benchmarks/cdf4c2e/", "/tree/main/docs/benchmarks/cdf4c2e/") + '"', body)
    body = body.replace("<h2>", "</header><h2>", 1)
    css = (HERE / "report.css").read_text(encoding="utf-8")
    lang = "zh-CN" if zh else "en"
    return (f'<!doctype html><html lang="{lang}"><meta charset="utf-8">'
            f'<title>{escape(title)}</title><style>{css}</style>'
            f'<body><header>{body}</body></html>')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--browser", required=True, help="Path to Chrome, Chromium or Edge")
    parser.add_argument("--out", type=Path, default=HERE)
    parser.add_argument("--compact", action="store_true",
                        help="Compress PDF object streams with pikepdf (PDF 1.5 or later)")
    args = parser.parse_args()
    if args.compact:
        try:
            import pikepdf
        except ImportError:
            parser.error("--compact requires pikepdf. Install it with 'python -m pip install pikepdf'.")
    args.out.mkdir(parents=True, exist_ok=True)
    for name in ("DHC", "DHC.zh-CN"):
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            page = folder / "report.html"
            page.write_text(html(HERE / f"{name}.md"), encoding="utf-8")
            pdf = folder / "report.pdf"
            subprocess.run([args.browser, "--headless", "--no-first-run", "--disable-extensions",
                            "--disable-background-networking", "--no-pdf-header-footer",
                            f"--user-data-dir={folder / 'profile'}", f"--print-to-pdf={pdf}",
                            page.as_uri()], check=True, timeout=90)
            if args.compact:
                with pikepdf.Pdf.open(pdf) as report:
                    pdf = folder / "compact.pdf"
                    report.save(pdf, object_stream_mode=pikepdf.ObjectStreamMode.generate,
                                recompress_flate=True, compress_streams=True)
            data = pdf.read_bytes()
            if not data.startswith(b"%PDF-"):
                raise RuntimeError(f"Browser failed to print {name}")
            (args.out / f"{name}.pdf").write_bytes(data)


if __name__ == "__main__":
    main()
