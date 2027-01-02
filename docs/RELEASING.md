# Preparing a DHC release

[中文发布检查](#中文发布检查) · [Changelog](../CHANGELOG.md) · [SDK quick start](SDK.md) · [Build options](INSTALL.md)

The [packaging tool](../scripts/release.py) builds from a clean Git commit. It creates local files only. The [workflow](../.github/workflows/ci.yml) uses read-only repository permissions. Neither creates a tag or publishes a release.

## Rehearse before choosing a version

Use a clean checkout, Git, Python 3.9+, CMake 3.20+ and C and C++ compilers. Linux uses Ninja. Windows uses the Visual Studio x64 generator with MSVC and path mapping. Use a clean toolchain environment without extra CPU flags. For each run choose a new output directory.

```sh
python3 scripts/release.py --out dist/preview
```

On Windows use `python`. Run the command from the repository root. A preview includes `dev-` and the short commit ID in its name. It can use the placeholder library version `0.0.0`. The output contains a source tarball, a native SDK (Windows ZIP or Linux tarball) and `SHA256SUMS`.

The tool unpacks the source snapshot, verifies the recorded research results, builds the default library and CLI, and runs CTest. It installs a static library, headers, examples, CMake package, CLI and license notices. It then unpacks the SDK elsewhere, checks the version and files, runs the CLI self-test, and builds and runs separate C and C++ consumers. The SDK includes `BUILD.txt` identifying the revision and toolchain. The Linux build enables position-independent code. Neither package enables machine-specific DHC optimizations.

## Review the candidate

1. Finish and review the changes intended for this release. In [the changelog](../CHANGELOG.md), record compatibility changes, limitations and the version being prepared. Check the [security guidance](../SECURITY.md) and preserve third-party notices.
2. Set the three `DHC_VERSION_*` components in [dhc.h](../include/dhc.h). Minor and patch range from 0 to 99. Keep `DHC_FORMAT_VERSION` independent. A format change needs a specification and compatibility tests. Retain the original golden fixtures.
3. Run the full workflow on the candidate commit. Check the compiler, sanitizer, cross-architecture and SDK jobs. The GCC job exchanges archives across 4 KiB, 128 KiB and 64 MiB builds and checks byte equality for the same block size across portable and optimized builds.
4. For performance changes, verify the new paths and fallback on the intended hardware. Repeat [the measurements](BENCHMARKS.md) for new performance claims, recording commit, CPU, compiler, flags, input hashes and measured rounds. Keep older figures attributed to their measured revisions.
5. After review, a version tag must have the form `vMAJOR.MINOR.PATCH` and identify the tested commit. A tag build checks it against the header. A checkout of that tag can also run `python3 scripts/release.py --tag vX.Y.Z --out dist/candidate` with the actual tag substituted. The script rejects `v0.0.0`, mismatches and existing output directories.

## Verify the files before publication

A manual workflow run or a push of a version tag retains the two platform artifacts for 14 days. Download and unpack the outer workflow artifacts separately. Verify each directory before selecting files.

```sh
cd dist/preview
sha256sum -c SHA256SUMS
```

```powershell
Set-Location dist/preview
Get-Content SHA256SUMS | ForEach-Object {
    $expected, $file = $_ -split '  ', 2
    if ((Get-FileHash -Algorithm SHA256 -LiteralPath $file).Hash -ne $expected) {
        throw "Checksum mismatch for $file"
    }
}
```

Check the workflow result and commit ID on both platforms. Select one source tarball and each platform SDK. Generate a single checksum list from the exact three files selected. In the release notes, include version, commit, tested platforms, CPU requirements, archive compatibility and known limitations. Only publish after reviewing the actual tagged assets. Keep development previews separate.

## 中文发布检查

1. 先用干净的 Git 工作树运行 `python scripts/release.py --out dist/preview`。目录须为新目录。Windows 使用 Visual Studio x64，Linux 使用 Ninja。需要 Git、Python 3.9 以上、CMake 3.20 以上及 C 和 C++ 编译器。开发版文件名包含提交号。
2. 完成功能合入后，更新[变更记录](../CHANGELOG.md)及 [dhc.h](../include/dhc.h) 的三个库版本宏。次版本和修订号各占两位十进制数。文件格式版本单独维护。请保留旧版样本和配套解码器。
3. 核对候选提交的全部 CI 结果，包括跨块长互解、大小端、检测器和两个平台的 SDK。涉及加速路径时，在实际目标硬件上验证回退路径和性能。历史报告保留原始版本和测量条件。
4. 定版后，标签 `vX.Y.Z` 应对应已验证的同一提交和头文件版本。打包脚本拒绝 `v0.0.0`。手动运行工作流或推送版本标签时，Actions 会保存两个平台的产物 14 天。脚本与工作流均不会创建标签或发布 Release。
5. 分别解开两份 Actions 外层压缩包，用上面的命令核对每份 `SHA256SUMS`。检查 SDK 内的 `BUILD.txt`，选定一份源码包和两份 SDK 后，按最终文件重新汇总校验清单。发布说明应写明版本、提交、平台要求、兼容性及已知限制。
