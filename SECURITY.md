<!--
作者：叶国栋
单位：开源软件与实时系统教育部工程研究中心
SPDX-License-Identifier: MIT
-->

# Security

Include the output of `dhc --version`, your platform, and a minimal reproduction when reporting a problem.

## Private reporting

On GitHub, use **Security → Report a vulnerability** if the repository has private reporting enabled. If this option is unavailable, open an ordinary issue asking the maintainer for a private contact channel. Do not put sensitive details, private archives or reproduction material in that public issue. Share the affected version, platform and impact once a private channel is established.

## Processing files

- CRC32C detects accidental corruption. It does not authenticate the sender or protect against intentional modification. The decoder accepts files that omit the optional CRC32C field.
- For inputs from outside your trust boundary, use an isolated working directory with limits on disk space, process memory and runtime. The current public API has no caller-configurable decompressed-size limit. The format allows up to 1 TiB of original data.
- Write only into a trusted output directory with stable parent paths. Prevent competing writes, renames and changes of working directory during a call. The Windows implementation commits using the open file handle. The POSIX implementation creates a private subdirectory and commits relative to its open descriptor. The destination path must remain under the caller's control.
- Replacement creates a new file with private access on filesystems supporting permissions. Existing ACLs, ownership and other metadata may change. Sudden termination can leave temporary data behind.
- The default [memory budget](docs/API.md#memory) permits up to 1,569 MiB per call for the largest archives. Set `DHC_MEMORY_LIMIT_MIB` to a smaller value where needed. The limit covers the heap index, I/O buffers and codec workspace. Choose `DHC_PROB_MAX_MIB` separately for CLI benchmarks. A temporary-space check can fail or become stale during concurrent writes.
- The decoder accepts up to 8,388,608 blocks. Index storage and processing time scale with the block count. Limit the number of concurrent operations. For CLI benchmarks, budget temporary disk space for all three files and restrict user-supplied sizes.
- Keep source data and backups until the archive has been independently restored and compared. Fixed tests and checksums do not establish the safety of arbitrary input.
