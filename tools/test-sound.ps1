# Tests the kernel's sound code (src/drivers/sound: MIDI and WAV files) on the
# PC with MinGW GCC. build.ps1 runs this after building; it can also run on
# its own:
#
#     .\tools\test-sound.ps1
#
# Exits with 1 if a test fails.
$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot -Parent
$src   = Join-Path $root 'src'
$sound = Join-Path $src 'drivers\sound'
$tests = Join-Path $root 'tests\sound'
$out   = Join-Path $root 'build\test-sound'
New-Item -ItemType Directory -Force $out | Out-Null

$winlibs = "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.*\mingw64\bin"
$gcc = (Get-Command 'x86_64-w64-mingw32-gcc' -ErrorAction SilentlyContinue).Source
if (-not $gcc) { $gcc = (Get-ChildItem "$winlibs\x86_64-w64-mingw32-gcc.exe" | Select-Object -First 1).FullName }

# All but the mixer itself, which needs the KERNAL.
$sources = @('synth.c', 'patches.c', 'tracks.c', 'midifile.c', 'wave.c') | ForEach-Object { Join-Path $sound $_ }
$exe = Join-Path $out 'sound-tests.exe'
& $gcc -std=c11 -O2 -Wall -Wextra -Werror -I $src -o $exe (Join-Path $tests 'test_sound.c') @sources
if ($LASTEXITCODE -ne 0) { throw 'compiling the sound tests failed' }

& $exe
if ($LASTEXITCODE -ne 0) { exit 1 }
