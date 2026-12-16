# SPDX-License-Identifier: GPL-3.0-or-later
# Additional permission under GPLv3 section 7: see LICENSE.
# Builds build\libScePad.dll, the stand-in pad library.
param([string]$GccPath)
$ErrorActionPreference = 'Stop'

function Resolve-Gcc {
    $candidates = @()
    if ($GccPath) { $candidates += $GccPath }
    if ($env:DSFIX_GCC) { $candidates += $env:DSFIX_GCC }
    $onPath = Get-Command gcc.exe -ErrorAction SilentlyContinue |
              Select-Object -First 1 -ExpandProperty Source
    if ($onPath) { $candidates += $onPath }
    if ($env:LOCALAPPDATA) {
        $winget = Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Packages'
        if (Test-Path -LiteralPath $winget) {
            Get-ChildItem -LiteralPath $winget -Directory -Filter 'BrechtSanders.WinLibs*' -ErrorAction SilentlyContinue |
                ForEach-Object { $candidates += Join-Path $_.FullName 'mingw64\bin\gcc.exe' }
        }
    }
    foreach ($c in $candidates | Select-Object -Unique) {
        if ($c -and (Test-Path -LiteralPath $c -PathType Leaf)) { return (Resolve-Path -LiteralPath $c).Path }
    }
    throw 'No MinGW-w64 GCC found. Put gcc.exe on PATH, set DSFIX_GCC, or pass -GccPath.'
}

$gcc = Resolve-Gcc
$root = $PSScriptRoot
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null
& $gcc -shared -O2 -Wall -Wextra -o (Join-Path $out 'libScePad.dll') `
    (Join-Path $root 'src\dsfix.c') (Join-Path $root 'src\thunks.S') (Join-Path $root 'src\libScePad.def') `
    -lversion -static-libgcc -s
if ($LASTEXITCODE -ne 0) { throw "build failed" }
Get-Item (Join-Path $out 'libScePad.dll') | Select-Object Name, Length
