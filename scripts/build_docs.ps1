# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT

# Stage input in a temporary directory for Windows Doxygen builds with limited Unicode support.
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$stage = Join-Path ([IO.Path]::GetTempPath()) ("dhc-docs-" + [guid]::NewGuid().ToString("N"))
$null = New-Item -ItemType Directory -Path $stage
try {
    $null = New-Item -ItemType Directory -Path "$stage/include", "$stage/build/docs"
    Get-ChildItem -LiteralPath "$root/include" -Filter '*.h' -File | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination "$stage/include"
    }
    Copy-Item -LiteralPath "$root/docs/Doxyfile" -Destination $stage
    Push-Location -LiteralPath $stage
    try {
        doxygen Doxyfile
        if ($LASTEXITCODE -ne 0) { throw "Doxygen failed ($LASTEXITCODE)" }
    } finally {
        Pop-Location
    }
    $null = New-Item -ItemType Directory -Path "$root/build/docs" -Force
    Copy-Item -LiteralPath "$stage/build/docs/html" -Destination "$root/build/docs" -Recurse -Force
    Write-Output "$root/build/docs/html/files.html"
} finally {
    $resolved = (Resolve-Path -LiteralPath $stage).Path
    if ($resolved -eq [IO.Path]::GetFullPath($stage) -and (Split-Path -Leaf $resolved) -match '^dhc-docs-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
