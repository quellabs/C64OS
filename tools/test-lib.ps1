# Tests src/lib/lib.c (memcpy, memset, memmove, ...) on the PC with the same
# MinGW GCC. lib.c is compiled with its functions renamed (lib_memcpy, ...)
# and without GCC's built-in versions, so that the tests in tests/lib can
# compare them with the C library's. build.ps1 runs this after building; it
# can also run on its own:
#
#     .\tools\test-lib.ps1
#
# Exits with 1 if a test fails.
$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot -Parent
$src   = Join-Path $root 'src'
$tests = Join-Path $root 'tests\lib'
$out   = Join-Path $root 'build\test-lib'
New-Item -ItemType Directory -Force $out | Out-Null

$winlibs = "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.*\mingw64\bin"
$gcc = (Get-Command 'x86_64-w64-mingw32-gcc' -ErrorAction SilentlyContinue).Source
if (-not $gcc) { $gcc = (Get-ChildItem "$winlibs\x86_64-w64-mingw32-gcc.exe" | Select-Object -First 1).FullName }

# lib.c under other names, as the kernel and programs build it otherwise.
$renames = @('memset', 'memcpy', 'memmove', 'memcmp', 'strlen', 'strcmp') |
    ForEach-Object { "-D$_=lib_$_" }
$object = Join-Path $out 'lib.o'
& $gcc -std=c11 -O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin -I $src @renames `
    -c (Join-Path $src 'lib\lib.c') -o $object
if ($LASTEXITCODE -ne 0) { throw 'compiling lib.c for the tests failed' }

$exe = Join-Path $out 'lib-tests.exe'
& $gcc -std=c11 -O2 -Wall -Wextra -Werror -o $exe (Join-Path $tests 'test_lib.c') $object
if ($LASTEXITCODE -ne 0) { throw 'compiling the lib tests failed' }

& $exe
if ($LASTEXITCODE -ne 0) { exit 1 }
