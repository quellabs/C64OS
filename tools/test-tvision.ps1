# Tests Turbo Vision (src/tvision) on the PC with MinGW GCC, with a fake
# platform in place of SIXTYFOUR OS's (src/tvision/sixtyfour.c): scripted
# keys and mouse, and a screen the tests look at. build.ps1 runs this after
# building; it can also run on its own:
#
#     .\tools\test-tvision.ps1
#
# Exits with 1 if a test fails.
$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot -Parent
$src   = Join-Path $root 'src'
$tests = Join-Path $root 'tests\tvision'
$out   = Join-Path $root 'build\test-tvision'
New-Item -ItemType Directory -Force $out | Out-Null

$winlibs = "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.*\mingw64\bin"
$gcc = (Get-Command 'x86_64-w64-mingw32-gcc' -ErrorAction SilentlyContinue).Source
if (-not $gcc) { $gcc = (Get-ChildItem "$winlibs\x86_64-w64-mingw32-gcc.exe" | Select-Object -First 1).FullName }

# All of it but the SIXTYFOUR OS platform and drives (sixtyfour.c,
# sixtyfs.c), with the colour table from src/gfx; the C library stands in
# for lib.c.
$sources = @(Get-ChildItem (Join-Path $src 'tvision') -Filter *.c |
    Where-Object { $_.Name -notin @('sixtyfour.c', 'sixtyfs.c') } |
    ForEach-Object { $_.FullName }) +
    @(Join-Path $src 'gfx' | Join-Path -ChildPath 'colors.c')
$testSources = Get-ChildItem $tests -Filter *.c | ForEach-Object { $_.FullName }
$exe = Join-Path $out 'tvision-tests.exe'
& $gcc -std=c11 -O2 -Wall -Wextra -Werror -I $src -I $tests -o $exe @testSources @sources
if ($LASTEXITCODE -ne 0) { throw 'compiling the Turbo Vision tests failed' }

& $exe
if ($LASTEXITCODE -ne 0) { exit 1 }
