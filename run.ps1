# Builds, then boots the image in QEMU with OVMF (UEFI) firmware.
#
#   powershell -ExecutionPolicy Bypass -File .\run.ps1 [-NoBuild] [-Quick] [-NewDisk] [extra QEMU arguments]
#
# -NoBuild boots what was built last, without building. -Quick builds with
# build.ps1 -Quick: compiling only, no checks and no tests.
#
# build/esp is exposed to the VM as a FAT drive to boot from, so no boot image
# is needed. QEMU puts that drive on the SATA (AHCI) controller and makes it
# FAT16; SIXTYFOUR OS sees it as device 9. What is written there goes into
# build/esp through QEMU's virtual FAT, which is not made for heavy use.
#
# For SIXTYFOUR OS there is a second drive: build/disk.img, a FAT32 disk on NVMe,
# built by tools/make-disk.py from the disk/ folder and the programs that
# build.ps1 made (build/programs/*.PRG). It shows up as device 8.
# It is built only if it doesn't exist (or with -NewDisk), so changes made to
# it in the VM are kept.
#
# The graphics card is QEMU's standard VGA with 64 MiB of memory, which the
# Bochs VBE extension (BOCHSVBE.KXT) uses for real video modes (docs/display.md).
# The window scales each mode to its size (zoom-to-fit), so SCREEN 13's
# 320x200 is not a tiny window.
#
# The sound card is Intel HD Audio (HDAUDIO.KXT), heard through Windows.
#
# There is also a USB controller (xHCI) with a tablet on it, for SHOW USB.
# To type on a USB keyboard instead of PS/2, add one:
#   .\run.ps1 -device usb-kbd,bus=xhci.0
# To add a SATA disk (ports ide.1 to ide.5 are free; its FAT partitions get
# the next device numbers):
#   .\run.ps1 -drive "file=build/sata.img,if=none,id=s0,format=raw" -device "ide-hd,drive=s0,bus=ide.2"
param(
    [switch]$NoBuild,
    [switch]$Quick,
    [switch]$NewDisk,
    [Parameter(ValueFromRemainingArguments = $true)] $QemuArgs
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
if (-not $NoBuild) {
    & (Join-Path $root 'build.ps1') -Quick:$Quick
}
if (-not (Test-Path (Join-Path $root 'build\esp\EFI\BOOT\BOOTX64.EFI'))) {
    throw 'nothing built yet: run without -NoBuild first'
}

$disk = Join-Path $root 'build\disk.img'
if ($NewDisk -or -not (Test-Path $disk)) {
    & python -I (Join-Path $root 'tools\make-disk.py') $disk --label SIXTYFOUR `
        --from (Join-Path $root 'disk') --from (Join-Path $root 'build\programs')
    if ($LASTEXITCODE -ne 0) { throw 'make-disk.py failed' }
}

$qemuDir  = 'C:\Program Files\qemu'
$firmware = Join-Path $qemuDir 'share\edk2-x86_64-code.fd'
$esp      = (Join-Path $root 'build\esp') -replace '\\', '/'
$diskPath = $disk -replace '\\', '/'

& (Join-Path $qemuDir 'qemu-system-x86_64.exe') `
    -machine q35 -m 256M `
    -vga none -device "VGA,vgamem_mb=64" -display "gtk,zoom-to-fit=on" `
    -drive "if=pflash,format=raw,readonly=on,file=$firmware" `
    -drive "format=raw,file=fat:rw:$esp" `
    -drive "if=none,id=disk0,format=raw,file=$diskPath" `
    -device "nvme,serial=sixtyfour,drive=disk0" `
    -device "nec-usb-xhci,id=xhci" -device "usb-tablet,bus=xhci.0" `
    -audiodev "dsound,id=sound" -device ich9-intel-hda -device "hda-output,audiodev=sound" `
    -net none `
    @QemuArgs
