# Builds build/esp/EFI/BOOT/BOOTX64.EFI (the default UEFI boot path on removable media).
#   src/*.asm -> NASM (win64 COFF objects)
#   src/*.c   -> MinGW-w64 GCC, freestanding
#   link      -> PE32+ with subsystem 10 (EFI application), entry efi_main
#
# -Analyze: also run the static analysers (cppcheck, and GCC's -fanalyzer on
# every C file); any finding stops the build.
param([switch]$Analyze)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$src  = Join-Path $root 'src'
$obj  = Join-Path $root 'build\obj'
$out  = Join-Path $root 'build\esp\EFI\BOOT'
New-Item -ItemType Directory -Force $obj, $out | Out-Null

function Find-Tool($name, $fallbackGlob) {
    $cmd = Get-Command $name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $hit = Get-ChildItem $fallbackGlob -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($hit) { return $hit.FullName }
    throw "$name not found"
}

# The 64-bit cross-compiler name avoids picking up an old 32-bit gcc.exe from PATH.
$winlibs = "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.*\mingw64\bin"
$gcc  = Find-Tool 'x86_64-w64-mingw32-gcc' "$winlibs\x86_64-w64-mingw32-gcc.exe"
$nasm = Find-Tool 'nasm' 'C:\Program Files\NASM\nasm.exe'

$cflags = @(
    '-std=c11', '-O2', '-Wall', '-Wextra',
    '-ffreestanding',           # no hosted C library
    '-fno-stack-protector',     # no __stack_chk_* runtime
    '-mno-stack-arg-probe',     # no ___chkstk_ms calls for large stack frames
    '-mno-red-zone',            # safe for future interrupt handlers
    '-fno-asynchronous-unwind-tables',
    '-I', $src                  # includes are written from src/: "drivers/timer.h"
)

function Invoke-Tool($exe, $toolArgs) {
    & $exe @toolArgs
    if ($LASTEXITCODE -ne 0) { throw "$(Split-Path $exe -Leaf) failed ($LASTEXITCODE)" }
}

if ($Analyze) {
    $cppcheck = Find-Tool 'cppcheck' "$winlibs\cppcheck.exe"
    Write-Host 'Running cppcheck...'
    Invoke-Tool $cppcheck @(
        '--enable=warning,style,performance,portability',
        '--std=c11', '--platform=win64', '--check-level=exhaustive',
        '--inline-suppr', '--quiet', '--error-exitcode=1',
        # Structs that mirror hardware layouts (IDT, UEFI tables, ...) have fields
        # only the CPU or firmware reads; this check reports all of them.
        '--suppress=unusedStructMember',
        '-I', $src, $src
    )
    Write-Host 'Running GCC -fanalyzer while compiling...'
    $cflags += @('-fanalyzer', '-Werror')
}

# Object files mirror the source tree (build/obj/drivers/timer.c.o), so files
# with the same name in different directories don't collide.
function Get-ObjectPath($file) {
    $rel = $file.FullName.Substring($src.Length + 1)
    $o   = Join-Path $obj ($rel + '.o')
    New-Item -ItemType Directory -Force (Split-Path $o) | Out-Null
    return $o
}

$objects = @()
foreach ($f in Get-ChildItem $src -Recurse -Filter *.asm) {
    $o = Get-ObjectPath $f
    Invoke-Tool $nasm @('-f', 'win64', $f.FullName, '-o', $o)
    $objects += $o
}
foreach ($f in Get-ChildItem $src -Recurse -Filter *.c) {
    $o = Get-ObjectPath $f
    Invoke-Tool $gcc ($cflags + @('-c', $f.FullName, '-o', $o))
    $objects += $o
}

$efi = Join-Path $out 'BOOTX64.EFI'
Invoke-Tool $gcc (@('-nostdlib', '-Wl,--subsystem,10', '-e', 'efi_main', '-o', $efi) + $objects + @('-lgcc'))
Write-Host "Built $efi ($((Get-Item $efi).Length) bytes)"
