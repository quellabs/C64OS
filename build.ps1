# Builds build/esp/EFI/BOOT/BOOTX64.EFI (the default UEFI boot path on removable media).
#   src/*.asm -> NASM (win64 COFF objects)
#   src/*.c   -> MinGW-w64 GCC, freestanding
#   link      -> PE32+ with subsystem 10 (EFI application), entry efi_main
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
$gcc  = Find-Tool 'x86_64-w64-mingw32-gcc' "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.*\mingw64\bin\x86_64-w64-mingw32-gcc.exe"
$nasm = Find-Tool 'nasm' 'C:\Program Files\NASM\nasm.exe'

$cflags = @(
    '-std=c11', '-O2', '-Wall', '-Wextra',
    '-ffreestanding',           # no hosted C library
    '-fno-stack-protector',     # no __stack_chk_* runtime
    '-mno-stack-arg-probe',     # no ___chkstk_ms calls for large stack frames
    '-mno-red-zone',            # safe for future interrupt handlers
    '-fno-asynchronous-unwind-tables'
)

function Invoke-Tool($exe, $toolArgs) {
    & $exe @toolArgs
    if ($LASTEXITCODE -ne 0) { throw "$(Split-Path $exe -Leaf) failed ($LASTEXITCODE)" }
}

$objects = @()
foreach ($f in Get-ChildItem $src -Filter *.asm) {
    $o = Join-Path $obj ($f.BaseName + '.asm.o')
    Invoke-Tool $nasm @('-f', 'win64', $f.FullName, '-o', $o)
    $objects += $o
}
foreach ($f in Get-ChildItem $src -Filter *.c) {
    $o = Join-Path $obj ($f.BaseName + '.o')
    Invoke-Tool $gcc ($cflags + @('-c', $f.FullName, '-o', $o))
    $objects += $o
}

$efi = Join-Path $out 'BOOTX64.EFI'
Invoke-Tool $gcc (@('-nostdlib', '-Wl,--subsystem,10', '-e', 'efi_main', '-o', $efi) + $objects + @('-lgcc'))
Write-Host "Built $efi ($((Get-Item $efi).Length) bytes)"
