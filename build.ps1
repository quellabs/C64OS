# Builds the boot images into build/esp (the root of the boot volume), with
# clang and LLVM's linkers:
#   EFI/BOOT/BOOTX64.EFI  loader: src/boot + src/lib, a UEFI application
#                         (PE32+, subsystem 10, with base relocations),
#                         entry efi_main, linked by lld-link
#   KERNAL                kernel: src/kernel, src/fs, src/drivers, src/arch, src/lib,
#                         src/gfx's pixels.c and font8x8.c, an ELF executable
#                         linked at KERNEL_VIRT_BASE, entry kernel_entry
#   EXTENSIONS/NAME.KXT   an extension: each folder of src/kxt, with lib.c,
#                         a position-independent ELF image (ET_DYN), entry
#                         its tag (kxt_tag)
#   BASIC                 BASIC's "ROM": src/basic, an ELF executable
# and the programs into build/programs (NAME.PRG, ELF executables).
# src/shared holds headers shared between them (boot_info.h, kxt.h).
#
#   powershell -ExecutionPolicy Bypass -File .\build.ps1 [-Quick]
#
# -Quick only compiles and links: no static analysis and no tests, for
# trying a change quickly. Build without it before committing.
#
# Static analysis runs before every full build, and any finding stops it:
#   1. tools/check-style.py  code style rules from CLAUDE.md (e.g. braces)
#   2. clang-format          layout as in .clang-format (tools/format.ps1 fixes
#                            it)
#   3. cppcheck              bugs and suspicious code
#   4. jscpd                 copied code: any clone not in .jscpd-baseline.json
#                            (settings in .jscpd.json); skipped with a warning
#                            if not installed
#   5. clang --analyze       path-sensitive bug finding (tools/analyze.py)
# Compiler warnings are errors too (-Werror).
param(
    [switch]$Quick
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$src  = Join-Path $root 'src'
$obj  = Join-Path $root 'build\obj'
$esp  = Join-Path $root 'build\esp'

# Must match KERNEL_VIRT_BASE in src/shared/boot_info.h.
$kernelBase = '0xFFFFFFFF80000000'

function Find-Tool($name, $fallbackGlob) {
    $cmd = Get-Command $name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $hit = Get-ChildItem $fallbackGlob -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($hit) { return $hit.FullName }
    throw "$name not found"
}

# LLVM: clang compiles everything, ld.lld links the ELF images and lld-link
# the loader, which UEFI wants as a PE32+ file.
$llvm        = 'C:\Program Files\LLVM\bin'
$clang       = Find-Tool 'clang' "$llvm\clang.exe"
$lld         = Find-Tool 'ld.lld' "$llvm\ld.lld.exe"
$lldLink     = Find-Tool 'lld-link' "$llvm\lld-link.exe"
$clangFormat = Find-Tool 'clang-format' "$llvm\clang-format.exe"
$nasm        = Find-Tool 'nasm' 'C:\Program Files\NASM\nasm.exe'
$winlibs     = "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.*\mingw64\bin"
$python      = Find-Tool 'python' 'C:\Python3*\python.exe'

$cflags = @(
    '-std=c11', '-O2', '-Wall', '-Wextra',
    '-ffreestanding',           # no hosted C library
    '-fno-stack-protector',     # no __stack_chk_* runtime
    '-mno-red-zone',            # interrupts arrive on the kernel's stack
    '-fno-asynchronous-unwind-tables',
    '-I', $src,                 # includes are written from src/: "drivers/timer.h"
    '-Werror'                   # any warning stops the build
)
$elf = '--target=x86_64-unknown-none-elf'

# How each kind of image is built: the target, the code model and the object
# format NASM writes. The KERNAL lies in the top 2 GB of the address space
# (-mcmodel=kernel); extensions are moved to wherever there is room, so their
# code works at any address (-fpie); BASIC lies in the low 2 GB; programs
# lie above 4 GB, out of reach of 32-bit addresses, so their code addresses
# relative to itself (-fpie), though it is linked at one place.
# Shared code (lib.c, src/gfx) is compiled once for each kind that uses it.
$kinds = @{
    loader = @{ cflags = @('--target=x86_64-unknown-windows-gnu', '-mno-stack-arg-probe'); asm = 'win64' }
    kernel = @{ cflags = @($elf, '-fno-pic', '-mcmodel=kernel'); asm = 'elf64' }
    kxt    = @{ cflags = @($elf, '-fpie', '-fvisibility=hidden'); asm = 'elf64' }
    user   = @{ cflags = @($elf, '-fno-pic'); asm = 'elf64' }
    prg    = @{ cflags = @($elf, '-fpie', '-fvisibility=hidden'); asm = 'elf64' }
}

# How ld.lld lays out every ELF image: each segment starts on a page of its
# own (in the file too), so it can be mapped with its own rights, and there
# is no read-only-after-relocation part to protect.
$elfLayout = @(
    '-nostdlib', '--build-id=none', '-z', 'max-page-size=4096',
    '-z', 'separate-loadable-segments', '-z', 'norelro'
)

function Invoke-Tool($exe, $toolArgs) {
    & $exe @toolArgs
    if ($LASTEXITCODE -ne 0) { throw "$(Split-Path $exe -Leaf) failed ($LASTEXITCODE)" }
}

# -Quick skips every check before compiling.
if (-not $Quick) {
    Write-Host 'Checking code style...'
    Invoke-Tool $python @('-I', (Join-Path $root 'tools\check-style.py'), $src)

    Write-Host 'Checking layout...'
    $sources = Get-ChildItem $src -Recurse -Include '*.c', '*.h'
    & $clangFormat --dry-run -Werror --style=file @($sources.FullName)
    if ($LASTEXITCODE -ne 0) { throw 'layout differs from .clang-format: run tools\format.ps1' }

    $cppcheck = Find-Tool 'cppcheck' "$winlibs\cppcheck.exe"
    Write-Host 'Running cppcheck...'
    Invoke-Tool $cppcheck @(
        '--enable=warning,style,performance,portability',
        '--std=c11', '--platform=unix64', '--check-level=exhaustive',
        '--inline-suppr', '--quiet', '--error-exitcode=1',
        # Structs that mirror hardware layouts (IDT, UEFI tables, ...) have fields
        # only the CPU or firmware reads; this check reports all of them.
        '--suppress=unusedStructMember',
        # A callback's parameters are fixed by the function-pointer type it is
        # stored in (BASIC's visitor hooks): one that only reads a node cannot
        # take a const one.
        '--suppress=constParameterCallback',
        '-I', $src, $src
    )

    # Copied code: the clones that were there when the baseline was made are
    # accepted, any new one stops the build. To accept one on purpose, run
    # 'jscpd --update-baseline' from the root.
    $jscpd = Get-Command 'jscpd' -ErrorAction SilentlyContinue
    if ($jscpd) {
        Write-Host 'Looking for copied code...'
        Push-Location $root
        try {
            & $jscpd.Source --config (Join-Path $root '.jscpd.json') | Out-Null
            if ($LASTEXITCODE -ne 0) { throw 'copied code found: run jscpd from the root to see where' }
        } finally {
            Pop-Location
        }
    } else {
        Write-Warning 'jscpd not found: copied code not checked (npm install -g jscpd)'
    }

    # The analyser follows paths through each function: a NULL that reaches
    # a dereference, a value read before it is set. The loader is analysed
    # as ELF too: what it finds does not depend on the target.
    Write-Host 'Running the clang analyser...'
    Invoke-Tool $python (@('-I', (Join-Path $root 'tools\analyze.py'), $clang, $src, $elf, '-std=c11',
        '-ffreestanding', '-I', $src))
}

if ($Quick) {
    Write-Host 'Compiling (quick: no checks, no tests)...'
} else {
    Write-Host 'Compiling...'
}

# Compiles every .asm/.c file under the given src/ subdirectories for one
# kind of image ($kinds), once even if several images use them, and returns
# the object paths. Objects mirror the source tree under the kind
# (build/obj/kernel/drivers/timer.c.o), so equal names don't collide.
$compiled = @{}
function Build-Objects([string]$kind, [string[]]$dirs) {
    $objects = @()
    foreach ($dir in $dirs) {
        foreach ($f in Get-ChildItem (Join-Path $src $dir) -Recurse -Include *.asm, *.c) {
            $o = Join-Path $obj (Join-Path $kind ($f.FullName.Substring($src.Length + 1) + '.o'))
            if (-not $compiled.ContainsKey($o)) {
                New-Item -ItemType Directory -Force (Split-Path $o) | Out-Null
                if ($f.Extension -eq '.asm') {
                    Invoke-Tool $nasm @('-f', $kinds[$kind].asm, $f.FullName, '-o', $o)
                } else {
                    Invoke-Tool $clang ($cflags + $kinds[$kind].cflags + @('-c', $f.FullName, '-o', $o))
                }
                $compiled[$o] = $true
            }
            $objects += $o
        }
    }
    return $objects
}

# Links an ELF image with ld.lld, laid out as $elfLayout says.
function Link-Elf($path, $objects, $ldflags) {
    New-Item -ItemType Directory -Force (Split-Path $path) | Out-Null
    Invoke-Tool $lld (@('-o', $path) + $elfLayout + $ldflags + $objects)
    Write-Host "Built $path ($((Get-Item $path).Length) bytes)"
}

# The loader keeps its base relocations (/dynamicbase): the firmware loads
# it wherever it finds room, and without them any absolute address in it (a
# table of pointers) would still point at the link address.
$loaderPath = Join-Path $esp 'EFI\BOOT\BOOTX64.EFI'
$loader     = Build-Objects 'loader' @('boot', 'lib')
New-Item -ItemType Directory -Force (Split-Path $loaderPath) | Out-Null
Invoke-Tool $lldLink (@('/nologo', '/nodefaultlib', '/machine:x64', '/subsystem:efi_application',
    '/entry:efi_main', '/dynamicbase', "/out:$loaderPath") + $loader)
Write-Host "Built $loaderPath ($((Get-Item $loaderPath).Length) bytes)"

# Of src/gfx the KERNAL takes only the pixel formats (pixels.c) and the font
# (font8x8.c), for its video driver: drawing is for BASIC and programs
# (docs/kernel-boundary.md).
$pixels = @(Build-Objects 'kernel' @('gfx') | Where-Object { $_ -like '*\pixels.c.o' -or $_ -like '*\font8x8.c.o' })
$kernel = @(Build-Objects 'kernel' @('kernel', 'fs', 'drivers', 'arch', 'lib')) + $pixels
Link-Elf (Join-Path $esp 'KERNAL') $kernel @('-e', 'kernel_entry', "--image-base=$kernelBase")

# Extensions: every folder in src/kxt becomes \EXTENSIONS\NAME.KXT on the boot
# volume (docs/extensions.md): a position-independent image without imports,
# linked with lib.c, whose entry point is its tag, kxt_tag (src/shared/kxt.h).
# The kernel moves it into the extension area (KXT_BASE in
# src/kernel/extensions.h) through its relocations, which are all
# R_X86_64_RELATIVE: -z text refuses any in the code.
$libKxt = @(Build-Objects 'kxt' @('lib') | Where-Object { $_ -like '*\lib.c.o' })
foreach ($dir in Get-ChildItem (Join-Path $src 'kxt') -Directory) {
    $objects = Build-Objects 'kxt' @("kxt\$($dir.Name)")
    Link-Elf (Join-Path $esp "EXTENSIONS\$($dir.Name.ToUpper()).KXT") (@($objects) + $libKxt) @(
        '-e', 'kxt_tag', '-pie', '--no-dynamic-linker', '-z', 'text')
}

# Programs: every folder in src/programs becomes build/programs/NAME.PRG,
# linked at 4 GiB (MEMMAP_PROGRAM_BASE in src/kernel/memmap.h)
# with the SDK's start-up code, lib.c, the drawing library (src/gfx) and
# Turbo Vision (src/tvision). Turbo Vision is linked as a library
# (--start-lib): a program gets only the parts it uses, none if it uses none.
# run.ps1 puts them on drive A.
$programBase = '0x100000000'
$programs    = Join-Path $root 'build\programs'
$startup     = Build-Objects 'prg' @('sdk')
$libUser     = @(Build-Objects 'prg' @('lib') | Where-Object { $_ -like '*\lib.c.o' }) + @(Build-Objects 'prg' @('gfx'))
$libTvision  = @('--start-lib') + @(Build-Objects 'prg' @('tvision')) + @('--end-lib')
foreach ($dir in Get-ChildItem (Join-Path $src 'programs') -Directory) {
    $objects = Build-Objects 'prg' @("programs\$($dir.Name)")
    Link-Elf (Join-Path $programs "$($dir.Name.ToUpper()).PRG") (@($startup) + @($objects) + @($libUser) + $libTvision) @(
        '-e', '_start', "--image-base=$programBase")
}

# BASIC: src/basic becomes BASIC's "ROM", \BASIC next to the KERNAL,
# linked like a program but at MEMMAP_ROM_BASE (src/kernel/memmap.h); the
# loader reads it and the kernel runs it. Its host-side tests (tests/basic)
# run after it is built.
$romBase      = '0x02000000'
$basicObjects = Build-Objects 'user' @('basic')
Link-Elf (Join-Path $esp 'BASIC') (@($startup) + @($basicObjects) + @($libUser)) @(
    '-e', '_start', "--image-base=$romBase")

# The host-side tests; -Quick stops before them.
if ($Quick) {
    Write-Host 'Quick build: checks and tests skipped. Run build.ps1 without -Quick before committing.'
    return
}

# Turbo Vision on the PC, with a fake screen and scripted keys
# (tools/test-tvision.ps1).
Write-Host 'Running Turbo Vision tests...'
& (Join-Path $root 'tools\test-tvision.ps1')
if ($LASTEXITCODE -ne 0) { throw 'Turbo Vision tests failed' }
Write-Host 'Running BASIC tests...'
& (Join-Path $root 'tools\test-basic.ps1')
if ($LASTEXITCODE -ne 0) { throw 'BASIC tests failed' }

# memcpy and the other lib.c functions, on the PC (tools/test-lib.ps1).
Write-Host 'Running lib tests...'
& (Join-Path $root 'tools\test-lib.ps1')
if ($LASTEXITCODE -ne 0) { throw 'lib tests failed' }

# The sound code, on the PC (tools/test-sound.ps1).
Write-Host 'Running sound tests...'
& (Join-Path $root 'tools\test-sound.ps1')
if ($LASTEXITCODE -ne 0) { throw 'sound tests failed' }

# USB mice's report descriptors, on the PC (tools/test-usb.ps1).
Write-Host 'Running USB tests...'
& (Join-Path $root 'tools\test-usb.ps1')
if ($LASTEXITCODE -ne 0) { throw 'USB tests failed' }

# The FAT32 code, on disk images on the PC (tools/test-fs.ps1).
Write-Host 'Running filesystem tests...'
& (Join-Path $root 'tools\test-fs.ps1')
if ($LASTEXITCODE -ne 0) { throw 'filesystem tests failed' }
