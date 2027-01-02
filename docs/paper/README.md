# DHC technical report and reproduction materials

[中文说明](#中文说明) · [English report](DHC.md) · [中文报告](DHC.zh-CN.md) · [Project home](../../README.md)

This directory contains the academic-style technical report, its rendered PDFs and the small programs used to verify the mathematical examples against the current implementation.

## Files

| File | Purpose |
| --- | --- |
| [DHC.md](DHC.md) | English report with definitions, propositions, proofs and experiments |
| [DHC.zh-CN.md](DHC.zh-CN.md) | 中文报告 |
| [DHC.pdf](DHC.pdf) | English PDF rendered from `DHC.md` |
| [DHC.zh-CN.pdf](DHC.zh-CN.pdf) | 中文 PDF rendered from `DHC.zh-CN.md` |
| [verify_example.py](verify_example.py) | Exhausts the fixed 3/4–1/4 example, checks 32,768 inversions and the 23/28 stationary rate |
| [verify_trees.c](verify_trees.c) | Calls the current tree builder and checks the finite family of global and local trees described in Section 5 |
| [verify_results.py](verify_results.py) | Recalculates the reported medians, file wins, output sizes and fusion reduction from checked-in JSON |
| [render.py](render.py) and [report.css](report.css) | Reproducible HTML/MathML to PDF renderer using a Chromium-based browser |

## Reproduce the mathematical checks

Run from the repository root.

```sh
python3 docs/paper/verify_example.py

gcc -std=c11 -O2 -Wall -Wextra \
  -Iinclude -Isrc/lib -Isrc/lib/common -Isrc/lib/core -Ithird_party \
  docs/paper/verify_trees.c \
  src/lib/core/dhc_subchannel.c src/lib/core/dhc_tree.c \
  -lm -o verify_trees
./verify_trees

python3 docs/paper/verify_results.py
```

The tree checker uses the source implementation and reports the finite coverage used by the report. It is evidence about those enumerated models. It is not a proof for every possible histogram.

Expected output includes

```text
32768 inverse checks, A=3/7, B=2, rate=23/28, entropy=0.811278, gap=0.010150
8 of 8 inputs match the fused entry
global=1728 local=10092 target_at_least_75_percent=252
```

## Reproduce the performance data

The checked-in JSON files under [`docs/benchmarks/cdf4c2e/`](../benchmarks/cdf4c2e/) contain the Intel Core Ultra 5 225H Windows x64 measurements for source commit `cdf4c2e`. The archived Kunpeng 920 comparison is under [`docs/benchmarks/`](../benchmarks/), including `prob80-kunpeng.json`, `kunpeng-block17.json` and `kunpeng-block12.json`.

The Silesia input is intentionally excluded from the repository. Prepare the 12 unpacked files and verify [`tests/silesia.sha256`](../../tests/silesia.sha256) before timing. The benchmark driver commands and the treatment of warm-up rounds are documented in [`docs/BENCHMARKS.md`](../BENCHMARKS.md) and [`docs/PLATFORMS.md`](../PLATFORMS.md).

Generate the checked-in charts with

```sh
python3 benchmarks/plot_prob80.py \
  --intel-dir docs/benchmarks/cdf4c2e --out docs/images/cdf4c2e
python3 benchmarks/plot_results.py \
  --input docs/benchmarks/cdf4c2e/block17.json --out docs/images/cdf4c2e
```

These commands regenerate the English and Chinese decode charts for Figures 3 and 4. The first command keeps the archived Kunpeng row from `docs/benchmarks/prob80-kunpeng.json` and reads the Intel rows from `--intel-dir`. Change `--out` to `build/charts/cdf4c2e` to export all metrics in both languages.

## Render the PDFs

`render.py` converts the Markdown and TeX-style math directly to MathML, embeds the checked-in SVG figures and prints through Edge, Chrome or Chromium. Use `--compact` for the published PDFs. This compresses object streams with `pikepdf` and requires a PDF 1.5 or newer reader. For the browser's original output, omit both `--compact` and the `pikepdf` dependency.

```sh
python3 -m pip install markdown-it-py latex2mathml pikepdf
python3 docs/paper/render.py \
  --browser /path/to/chromium \
  --out docs/paper --compact
```

On Windows, pass the path to `msedge.exe` or `chrome.exe`. Browser and font versions can affect layout. PDF metadata can vary between runs.

## Interpretation and scope

The report separates four kinds of claims.

- Mathematical identities and the three propositions are stated with their assumptions and proofs.
- `verify_example.py`, `verify_trees.c` and `verify_results.py` are finite program checks.
- The benchmarks are measurements on named inputs and build configurations. The Kunpeng results are archived measurements and were not rerun for this update.
- Reachability of every state, absence of zero-bit cycles for every legal histogram and universal compression or speed bounds remain open questions.

The file format is in beta. Keep the matching decoder with archives that need to remain readable.

## 中文说明

本目录包含中英文技术报告、PDF、验证程序和本轮基准原始数据索引。

- [中文版报告](DHC.zh-CN.md)给出双侧前缀覆盖、霍夫曼兄弟性质、单步可逆性、稳态位率和表项合并条件。
- [英文版报告](DHC.md)内容对应。
- `verify_example.py` 会枚举 32,768 次逆映射，并复算 `23/28` 的稳态平均值。
- `verify_trees.c` 调用当前构树实现，检查 1,728 个全局模型和 10,092 棵局部树。
- `verify_results.py` 从随附 JSON 复算报告中的速率、压缩大小、逐文件领先次数和合并收益。
- 上面的绘图命令只生成报告中图 3 和图 4 的中英文版本。把输出目录改为 `--out build/charts/cdf4c2e` 可导出全部指标。
- `render.py` 使用浏览器将 Markdown 和 MathML 打印为 PDF。发布时加上 `--compact`，通过 `pikepdf` 无损压缩对象流，需用支持 PDF 1.5 或更高版本的阅读器打开。省略该选项时无需安装 `pikepdf`。

报告把数学证明、有限程序检查、实验观察和开放问题分开。鲲鹏 920 数字来自先前的 Linux AArch64/QEMU 存档，本轮没有重新登录服务器复测。Silesia 原始文件不随仓库发布，请按 `tests/silesia.sha256` 准备。

建议引用

> 叶国栋，《对偶霍夫曼编码——一种基于双侧前缀码的非对称数字系统构造方法》，DHC 技术报告，2026 年 12 月 31 日，源码提交 `cdf4c2e`。

英文引用可以使用报告首页的标题、作者、日期和源码提交号。
