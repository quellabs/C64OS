# Builds, then boots the image in QEMU with OVMF (UEFI) firmware.
#
#   powershell -ExecutionPolicy Bypass -File .\run.ps1 [-NewDisk] [extra QEMU arguments]
#
# build/esp is exposed to the VM as a FAT drive to boot from, so no boot image
# is needed. QEMU puts that drive on the SATA (AHCI) controller, which SIXTYFOUR OS
# has no driver for yet, so SIXTYFOUR OS itself doesn't see it.
#
# For SIXTYFOUR OS there is a second drive: build/disk.img, a FAT32 disk on NVMe,
# built by tools/make-disk.py from the disk/ folder and the programs that
# build.ps1 made (build/programs/*.PRG). It shows up as drive A.
# It is built only if it doesn't exist (or with -NewDisk), so changes made to
# it in the VM are kept.
#
# There is also a USB controller (xHCI) with a tablet on it, for SHOW USB.
# To type on a USB keyboard instead of PS/2, add one:
#   .\run.ps1 -device usb-kbd,bus=xhci.0
param(
    [switch]$NewDisk,
    [Parameter(ValueFromRemainingArguments = $true)] $QemuArgs
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
& (Join-Path $root 'build.ps1')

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
    -drive "if=pflash,format=raw,readonly=on,file=$firmware" `
    -drive "format=raw,file=fat:rw:$esp" `
    -drive "if=none,id=disk0,format=raw,file=$diskPath" `
    -device "nvme,serial=sixtyfour,drive=disk0" `
    -device "nec-usb-xhci,id=xhci" -device "usb-tablet,bus=xhci.0" `
    -net none `
    @QemuArgs
