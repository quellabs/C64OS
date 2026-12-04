# Builds and runs BASIC's host-side tests: the parts of src/basic that need
# no operating system (lexer, tokens, errors), compiled as a Windows program
# with the same MinGW GCC, together with tests/basic. build.ps1 runs this
# after building; it can also run on its own:
#
#     .\tools\test-basic.ps1
#
# Exits with 1 if a test fails.
$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot -Parent
$src   = Join-Path $root 'src'
$tests = Join-Path $root 'tests\basic'
$out   = Join-Path $root 'build\test-basic'

$winlibs = "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.*\mingw64\bin"
$gcc = (Get-Command 'x86_64-w64-mingw32-gcc' -ErrorAction SilentlyContinue).Source
if (-not $gcc) { $gcc = (Get-ChildItem "$winlibs\x86_64-w64-mingw32-gcc.exe" | Select-Object -First 1).FullName }
$nasm = (Get-Command 'nasm' -ErrorAction SilentlyContinue).Source
if (-not $nasm) { $nasm = 'C:\Program Files\NASM\nasm.exe' }

New-Item -ItemType Directory -Force $out | Out-Null

# The parts under test (with the drawing library BASIC links in), and the
# tests themselves. main.c is the program's
# own start (it needs the KERNAL), so it stays out.
$jump = Join-Path $out 'jump.obj'
& $nasm -f win64 (Join-Path $src 'basic\jump.asm') -o $jump
if ($LASTEXITCODE -ne 0) { throw 'nasm failed' }
$sources = @(Get-ChildItem (Join-Path $src 'basic') -Filter *.c -Recurse | Where-Object { $_.Name -ne 'main.c' }) +
           @(Get-ChildItem (Join-Path $src 'gfx') -Filter *.c) +
           @(Get-ChildItem $tests -Filter *.c)

$exe = Join-Path $out 'basic-tests.exe'
& $gcc -std=c11 -O2 -Wall -Wextra -Werror -I $src -I $tests -o $exe @($sources.FullName) $jump
if ($LASTEXITCODE -ne 0) { throw 'compiling the BASIC tests failed' }

# The sample programs for drive A are run too, from the disk/ folder.
& $exe (Join-Path $root 'disk')
if ($LASTEXITCODE -ne 0) { exit 1 }
