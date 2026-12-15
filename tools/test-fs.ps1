# Tests the FAT32 and FAT16 code on the PC: builds a disk image with
# tools/make-disk.py, changes it with tests/fs (compiled with src/fs and the
# drive layer, with the same MinGW GCC), then checks the result with
# tools/check-fat.py, which is written apart from the FAT code. build.ps1
# runs this after building; it can also run on its own:
#
#     .\tools\test-fs.ps1          512-byte sectors and clusters: FAT32 (40 MiB
#                                  image) and FAT16 (16 MiB)
#     .\tools\test-fs.ps1 -Large   also 4 KiB sectors (a 300 MiB image, slower)
#
# Exits with 1 if a test or the check fails.
param([switch]$Large)
$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot -Parent
$src   = Join-Path $root 'src'
$tests = Join-Path $root 'tests\fs'
$out   = Join-Path $root 'build\test-fs'

$winlibs = "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.*\mingw64\bin"
$gcc = (Get-Command 'x86_64-w64-mingw32-gcc' -ErrorAction SilentlyContinue).Source
if (-not $gcc) { $gcc = (Get-ChildItem "$winlibs\x86_64-w64-mingw32-gcc.exe" | Select-Object -First 1).FullName }

# The files the images start with; tests/fs/test_fat32.c knows them. One
# has a long name, one a lower-case name (both get long-name entries).
$files = Join-Path $out 'files'
if (Test-Path $files) { Remove-Item -Recurse -Force $files }
New-Item -ItemType Directory -Force (Join-Path $files 'KEEP') | Out-Null
[IO.File]::WriteAllText((Join-Path $files 'SHORT.TXT'), "SHORT FILE`n")
[IO.File]::WriteAllText((Join-Path $files 'Long File Name.txt'), "A FILE WITH A LONG NAME`n")
[IO.File]::WriteAllText((Join-Path $files 'notes.txt'), "LOWER CASE NAME`n")
[IO.File]::WriteAllText((Join-Path $files 'KEEP\INNER.TXT'), "INSIDE KEEP`n")

$sources = @((Get-ChildItem $tests -Filter *.c).FullName) +
           @((Join-Path $src 'fs\fat32.c'), (Join-Path $src 'fs\fat32_write.c'),
             (Join-Path $src 'drivers\drives.c'))
$exe = Join-Path $out 'fs-tests.exe'
& $gcc -std=c11 -O2 -Wall -Wextra -Werror -I $src -I $tests -o $exe @sources
if ($LASTEXITCODE -ne 0) { throw 'compiling the filesystem tests failed' }

# Runs the tests on a new image: name, size, sector and cluster size, and
# FAT type (32 or 16). Small clusters, so that files and directories span
# several.
function Test-Image($name, $size, $sector, $cluster, $fat) {
    $before   = Join-Path $out "$name-before.img"
    $after    = Join-Path $out "$name-after.img"
    $expected = Join-Path $out "$name-expected.txt"
    & python -I (Join-Path $root 'tools\make-disk.py') $before --from $files --size $size `
        --sector $sector --cluster $cluster --fat $fat --table none --label FSTEST | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'make-disk.py failed' }

    & $exe $before $after $expected $sector
    if ($LASTEXITCODE -ne 0) { exit 1 }
    & python -I (Join-Path $root 'tools\check-fat.py') $after --expect $expected
    if ($LASTEXITCODE -ne 0) { exit 1 }
}

Test-Image 'small' '40M' 512 512 32
Test-Image 'fat16' '16M' 512 512 16
if ($Large) { Test-Image 'large' '300M' 4096 4096 32 }
