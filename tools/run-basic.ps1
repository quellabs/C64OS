# Runs one BASIC program on the PC, on the test machine of the host-side
# tests (tests/basic/machine.h), and prints what it printed, its error if
# it had one, and what text memory holds. For trying things out:
#
#     .\tools\run-basic.ps1 PROGRAM.BAS [KEY ...]
#
# The drive holds the test machine's files and the disk's BASIC folder
# (disk/BASIC, its headers and the Turbo Vision library). Each KEY is a
# number, decimal or 0x hex, typed in turn: a character or a KEY_* code
# (src/shared/keys.h).
param(
    [Parameter(Mandatory = $true, Position = 0)][string]$Program,
    [Parameter(ValueFromRemainingArguments = $true)][string[]]$Keys
)
$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot -Parent
$src   = Join-Path $root 'src'
$tests = Join-Path $root 'tests\basic'
$out   = Join-Path $root 'build\run-basic'

$winlibs = "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.*\mingw64\bin"
$gcc = (Get-Command 'x86_64-w64-mingw32-gcc' -ErrorAction SilentlyContinue).Source
if (-not $gcc) { $gcc = (Get-ChildItem "$winlibs\x86_64-w64-mingw32-gcc.exe" | Select-Object -First 1).FullName }
$nasm = (Get-Command 'nasm' -ErrorAction SilentlyContinue).Source
if (-not $nasm) { $nasm = 'C:\Program Files\NASM\nasm.exe' }

New-Item -ItemType Directory -Force $out | Out-Null

# BASIC without its own start (main.c), the drawing library, the test
# machine and the runner; not the tests' own start (test_main.c).
$jump = Join-Path $out 'jump.obj'
& $nasm -f win64 (Join-Path $src 'basic\jump.asm') -o $jump
if ($LASTEXITCODE -ne 0) { throw 'nasm failed' }
$sources = @(Get-ChildItem (Join-Path $src 'basic') -Filter *.c -Recurse | Where-Object { $_.Name -ne 'main.c' }) +
           @(Get-ChildItem (Join-Path $src 'gfx') -Filter *.c) +
           @(Get-ChildItem $tests -Filter *.c | Where-Object { $_.Name -ne 'test_main.c' }) +
           @(Get-Item (Join-Path $tests 'runner\run.c'))

$exe = Join-Path $out 'run-basic.exe'
& $gcc -std=c11 -O2 -Wall -Wextra -I $src -I $tests -o $exe @($sources.FullName) $jump
if ($LASTEXITCODE -ne 0) { throw 'compiling the runner failed' }

& $exe (Join-Path $root 'disk') $Program @Keys
exit $LASTEXITCODE
