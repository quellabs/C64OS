# Builds, then boots the image in QEMU with OVMF (UEFI) firmware.
# build/esp is exposed to the VM as a FAT drive, so no disk image is needed.
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
& (Join-Path $root 'build.ps1')

$qemuDir  = 'C:\Program Files\qemu'
$firmware = Join-Path $qemuDir 'share\edk2-x86_64-code.fd'
$esp      = (Join-Path $root 'build\esp') -replace '\\', '/'

& (Join-Path $qemuDir 'qemu-system-x86_64.exe') `
    -machine q35 -m 256M `
    -drive "if=pflash,format=raw,readonly=on,file=$firmware" `
    -drive "format=raw,file=fat:rw:$esp" `
    -net none `
    @args
