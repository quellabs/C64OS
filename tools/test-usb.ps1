# Tests how USBMOUSE.KXT reads what USB mice say (src/kxt/usbmouse/hid.c) on
# the PC with MinGW GCC. build.ps1 runs this after building; it can also run on
# its own:
#
#     .\tools\test-usb.ps1
#
# Exits with 1 if a test fails.
$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot -Parent
$src   = Join-Path $root 'src'
$tests = Join-Path $root 'tests\usb'
$out   = Join-Path $root 'build\test-usb'
New-Item -ItemType Directory -Force $out | Out-Null

$winlibs = "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.*\mingw64\bin"
$gcc = (Get-Command 'x86_64-w64-mingw32-gcc' -ErrorAction SilentlyContinue).Source
if (-not $gcc) { $gcc = (Get-ChildItem "$winlibs\x86_64-w64-mingw32-gcc.exe" | Select-Object -First 1).FullName }

$exe = Join-Path $out 'usb-tests.exe'
& $gcc -std=c11 -O2 -Wall -Wextra -Werror -I $src -o $exe (Join-Path $tests 'test_hid.c') `
    (Join-Path $src 'kxt\usbmouse\hid.c')
if ($LASTEXITCODE -ne 0) { throw 'compiling the USB tests failed' }

& $exe
if ($LASTEXITCODE -ne 0) { exit 1 }
