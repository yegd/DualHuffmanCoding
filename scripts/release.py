#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build and verify local DHC source and SDK archives. Never tag or publish."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = sys.platform == "win32"


def run(*args, cwd=ROOT):
    subprocess.run(args, cwd=cwd, check=True)


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT, text=True).strip()


def build(source, dest, *options):
    generator = ["-A", "x64"] if WINDOWS else ["-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release"]
    run("cmake", "-S", source, "-B", dest, *generator, *options)
    run("cmake", "--build", dest, "--config", "Release", "--parallel")
    run("ctest", "--test-dir", dest, "-C", "Release", "--no-tests=error",
        "--output-on-failure", "--timeout", "120")


def unpack(archive, parent):
    parent.mkdir()
    run("cmake", "-E", "tar", "xf", archive, cwd=parent)
    root, = parent.iterdir()
    return root


def verify_sdk(src, sdk, work, version):
    docs = sdk / "share/doc/dhc"
    # The absolute object names in an MSVC archive can contain a user name.
    markers = (work.name.encode("ascii"), work.name.encode("utf-16-le"))
    for path in sdk.rglob("*"):
        if path.is_file():
            data = path.read_bytes().lower()
            if any(marker in data for marker in markers):
                raise ValueError(f"Build path leaked into SDK: {path.relative_to(sdk)}")
    for name in ("LICENSE", "THIRD_PARTY_NOTICES.md", "third_party/zstd/LICENSE",
                 "third_party/zstd/LICENSE.FSE"):
        if (docs / name).read_bytes() != (src / name).read_bytes():
            raise ValueError(f"Incorrect license or notice in SDK: {name}")
    if (src / "third_party/FiniteStateEntropy/LICENSE").read_bytes() != (
            docs / "third_party/zstd/LICENSE.FSE").read_bytes():
        raise ValueError("The SDK and the bundled FSE sources have different license texts")
    runtime = (src / "third_party/mingw/COPYING.winpthreads").read_text(encoding="utf-8")
    if "Lockless Inc." not in runtime or "by Lucent Technologies" not in runtime:
        raise ValueError("Missing winpthreads or MinGW-w64 CRT notices")
    notices = (docs / "THIRD_PARTY_NOTICES.md").read_text(encoding="utf-8")
    mem = src / "third_party/zstd/mem.h"
    if hashlib.sha256(mem.read_bytes()).hexdigest() not in notices:
        raise ValueError("Stale checksum for mem.h")
    # Adapted portions still carry upstream notices after removing the full headers.
    for path in (mem, src / "src/lib/common/dhc_util.h", src / "src/lib/core/dhc_bitstream.h",
                 src / "src/lib/core/dhc_decode_engine.c"):
        credits = [line.strip(" *") for line in path.read_text(encoding="utf-8").splitlines()
                   if "Copyright (c)" in line]
        if not credits or any(credit not in notices for credit in credits):
            raise ValueError(f"Missing copyright for {path.name}")
    for link in re.findall(r"\]\(([^)]+)\)", notices):
        if not link.startswith("https://") and not (docs / link).is_file():
            raise ValueError(f"Broken local license link in SDK: {link}")
    for name in ("dhc.h", "dhc_block.h", "dhc_block_model.h"):
        if (sdk / "include" / name).read_bytes() != (src / "include" / name).read_bytes():
            raise ValueError(f"Incorrect public header in SDK: {name}")
    cli = sdk / "bin" / ("dhc.exe" if WINDOWS else "dhc")
    actual = subprocess.check_output([cli, "--version"], text=True).strip()
    if actual != f"DHC {version} (format v0)":
        raise ValueError(f"CLI version mismatch: {actual}")
    run(cli, "selftest", cwd=work)
    # Check both the standalone C examples shipped to users and the C++ consumer.
    build(docs / "examples", work / "examples", f"-Ddhc_DIR={sdk / 'lib/cmake/dhc'}")
    build(src / "tests/consumer", work / "consumer", f"-DDHC_TEST_PREFIX={sdk}",
          "-DDHC_EXPECT_BLOCK_LOG2=17")


def package(work, out, revision, tag):
    label = tag or f"dev-{revision[:12]}"
    name = f"dhc-{label}"
    assets = work / "assets"
    assets.mkdir()
    source = assets / f"{name}-source.tar.gz"
    run("git", "archive", "--format=tar.gz", f"--prefix={name}/", "-o", source, revision)
    src = unpack(source, work / "sources")
    for script in ("docs/paper/verify_example.py", "docs/paper/verify_results.py",
                   "docs/benchmarks/6b4f9c9/verify.py"):
        run(sys.executable, script, cwd=src)

    lib = work / "library"
    # CMake's file API gives the actual compiler, independent of shell aliases.
    query = lib / ".cmake/api/v1/query"
    query.mkdir(parents=True)
    (query / "toolchains-v1").touch()
    flags = []
    if WINDOWS:
        flags.append('-DCMAKE_C_FLAGS_RELEASE:STRING=/O2 /Ob2 /DNDEBUG '
                     f'/experimental:deterministic "/pathmap:{work}=dhc"')
    build(src, lib, *flags, "-DDHC_BUILD_EXAMPLES=ON", "-DCMAKE_INSTALL_LIBDIR=lib",
          "-DCMAKE_INSTALL_DOCDIR=share/doc/dhc", "-DCMAKE_POSITION_INDEPENDENT_CODE=ON",
          "-DDHC_ENABLE_X86_OPT=OFF", "-DDHC_ENABLE_MSVC_BMI2=OFF")
    cache = (lib / "CMakeCache.txt").read_text(encoding="utf-8")
    version = re.search(r"^CMAKE_PROJECT_VERSION:STATIC=([0-9.]+)$", cache, re.M)[1]
    if tag and tag != f"v{version}":
        raise ValueError(f"{tag} does not match the public header version {version}")
    reply, = (query.parent / "reply").glob("toolchains-v1-*.json")
    tools = json.loads(reply.read_text(encoding="utf-8"))["toolchains"]
    compiler = next(t["compiler"] for t in tools if t["language"] == "C")
    machine = "x64" if WINDOWS else platform.machine()
    system = f"{platform.system().lower()}-{machine}-{compiler['id'].lower()}"
    sdk_name = f"{name}-{system}"
    stage = work / "install" / sdk_name
    run("cmake", "--install", lib, "--config", "Release", "--prefix", stage)
    shutil.copyfile(src / "docs/SDK.md", stage / "README.md")
    info = (f"DHC {version} ({label})\nCommit {revision}\nTarget {system}\n"
            f"Compiler {compiler['id']} {compiler['version']}\n"
            f"Format v0, default 128 KiB blocks\n")
    if not WINDOWS:
        libc, libc_version = platform.libc_ver()
        if libc:
            info += f"Build host {libc} {libc_version}\n"
    (stage / "BUILD.txt").write_bytes(info.encode("utf-8"))
    archive = Path(shutil.make_archive(str(assets / sdk_name), "zip" if WINDOWS else "gztar",
                                       root_dir=stage.parent, base_dir=stage.name))
    sdk = unpack(archive, work / "relocated SDK")
    verify_sdk(src, sdk, work, version)
    sums = "".join(f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n"
                   for p in (source, archive))
    (assets / "SHA256SUMS").write_bytes(sums.encode("ascii"))
    if git("rev-parse", "HEAD") != revision:
        raise ValueError("HEAD changed during packaging")
    shutil.copytree(assets, out)
    print(info, sums, f"Verified archives in {out}", sep="\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True, help="A new output directory")
    parser.add_argument("--tag", help="Existing vMAJOR.MINOR.PATCH tag at HEAD, omit for a preview")
    args = parser.parse_args()
    if args.out.exists():
        parser.error("--out must be a new directory")
    if not WINDOWS and sys.platform != "linux":
        parser.error("SDK packaging currently supports Windows and Linux")
    if git("status", "--porcelain", "--untracked-files=normal"):
        parser.error("Use a clean checkout. Only committed files can be packaged.")
    revision = git("rev-parse", "HEAD")
    if args.tag is not None:
        if not re.fullmatch(r"v[0-9]+\.[0-9]+\.[0-9]+", args.tag) or args.tag == "v0.0.0":
            parser.error("Expected a release tag other than the development version v0.0.0")
        if args.tag not in git("tag", "--points-at", revision).splitlines():
            parser.error("The requested tag is missing or does not point to HEAD")
    with tempfile.TemporaryDirectory(prefix="dhc-") as tmp:
        # Windows runners can set TEMP using an 8.3 alias. MSVC records the
        # expanded object paths, so use that spelling for both CMake and /pathmap.
        work = Path(tmp).resolve()
        if WINDOWS:
            # Give MSBuild scratch files their own directory, separate from outputs.
            scratch = work / "temp"
            scratch.mkdir()
            os.environ.update(TEMP=str(scratch), TMP=str(scratch))
        package(work, args.out.resolve(), revision, args.tag)


if __name__ == "__main__":
    main()
