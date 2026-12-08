# Builds the boot images into build/esp (the root of the boot volume):
#   EFI/BOOT/BOOTX64.EFI  loader: src/boot + src/lib, a UEFI application
#                         (PE32+, subsystem 10, with base relocations),
#                         entry efi_main
#   KERNAL                kernel: src/kernel, src/fs, src/drivers, src/arch, src/lib,
#                         src/gfx's pixels.c and font8x8.c,
#                         PE32+ linked at KERNEL_VIRT_BASE, entry kernel_entry
#   EXTENSIONS/NAME.KXT      an extension: each folder of src/kxt, with lib.c,
#                         PE32+ with base relocations, entry its tag (kxt_tag)
# src/shared holds headers shared between them (boot_info.h, kxt.h).
#
#   powershell -ExecutionPolicy Bypass -File .\build.ps1 [-Quick]
#
# -Quick only compiles and links: no static analysis, no -fanalyzer and no
# tests, for trying a change quickly. Build without it before committing.
#
# Static analysis runs before every full build, and any finding stops it:
#   1. tools/check-style.py  code style rules from CLAUDE.md (e.g. braces)
#   2. clang-format          layout as in .clang-format (tools/format.ps1 fixes
#                            it); skipped with a warning if not installed
#   3. cppcheck              bugs and suspicious code
#   4. jscpd                 copied code: any clone not in .jscpd-baseline.json
#                            (settings in .jscpd.json); skipped with a warning
#                            if not installed
#   5. clang, ELF target     calling conventions: every function stored in a
#                            KXT_CALL or ASM_CALL pointer carries the mark
#                            (docs/extensions.md); skipped with a warning
#                            if clang is not installed
#   6. GCC -fanalyzer        path-sensitive bug finding, while compiling;
#                            compiler warnings are errors too (-Werror)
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

# The 64-bit cross-compiler name avoids picking up an old 32-bit gcc.exe from PATH.
$winlibs = "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.*\mingw64\bin"
$gcc  = Find-Tool 'x86_64-w64-mingw32-gcc' "$winlibs\x86_64-w64-mingw32-gcc.exe"
$nasm = Find-Tool 'nasm' 'C:\Program Files\NASM\nasm.exe'
$cppcheck = Find-Tool 'cppcheck' "$winlibs\cppcheck.exe"
$python   = Find-Tool 'python' 'C:\Python3*\python.exe'

$cflags = @(
    '-std=c11', '-O2', '-Wall', '-Wextra',
    '-ffreestanding',           # no hosted C library
    '-fno-stack-protector',     # no __stack_chk_* runtime
    '-mno-stack-arg-probe',     # no ___chkstk_ms calls for large stack frames
    '-mno-red-zone',            # safe for future interrupt handlers
    '-fno-asynchronous-unwind-tables',
    '-I', $src,                 # includes are written from src/: "drivers/timer.h"
    '-fanalyzer',               # static analysis while compiling
    '-Werror'                   # any warning or analyser finding stops the build
)
if ($Quick) {
    $cflags = $cflags | Where-Object { $_ -ne '-fanalyzer' }
}

function Invoke-Tool($exe, $toolArgs) {
    & $exe @toolArgs
    if ($LASTEXITCODE -ne 0) { throw "$(Split-Path $exe -Leaf) failed ($LASTEXITCODE)" }
}

# -Quick skips every check before compiling.
if (-not $Quick) {
    Write-Host 'Checking code style...'
    Invoke-Tool $python @('-I', (Join-Path $root 'tools\check-style.py'), $src)

    $clangFormat = Get-Command 'clang-format' -ErrorAction SilentlyContinue
    $llvmFormat  = 'C:\Program Files\LLVM\bin\clang-format.exe'
    if ($clangFormat) {
        $clangFormat = $clangFormat.Source
    } elseif (Test-Path $llvmFormat) {
        $clangFormat = $llvmFormat
    }
    if ($clangFormat) {
        Write-Host 'Checking layout...'
        $sources = Get-ChildItem $src -Recurse -Include '*.c', '*.h'
        & $clangFormat --dry-run -Werror --style=file @($sources.FullName)
        if ($LASTEXITCODE -ne 0) { throw 'layout differs from .clang-format: run tools\format.ps1' }
    } else {
        Write-Warning 'clang-format not found: layout not checked (winget install LLVM.LLVM)'
    }

    Write-Host 'Running cppcheck...'
    Invoke-Tool $cppcheck @(
        '--enable=warning,style,performance,portability',
        '--std=c11', '--platform=win64', '--check-level=exhaustive',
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

    # Calling conventions: under MinGW the KXT_CALL and ASM_CALL marks change
    # nothing, so a missing one would only show with another compiler. clang
    # reads the sources as if for an ELF target (System V by default), where
    # storing a function without the mark in a marked pointer is an error.
    $clang     = Get-Command 'clang' -ErrorAction SilentlyContinue
    $llvmClang = 'C:\Program Files\LLVM\bin\clang.exe'
    if ($clang) {
        $clang = $clang.Source
    } elseif (Test-Path $llvmClang) {
        $clang = $llvmClang
    }
    if ($clang) {
        Write-Host 'Checking calling conventions...'
        $sources = Get-ChildItem $src -Recurse -Include '*.c'
        Invoke-Tool $clang (@(
            '-target', 'x86_64-unknown-none-elf', '-std=c11', '-ffreestanding', '-fsyntax-only',
            '-I', $src, '-Wno-everything', '-Werror=incompatible-function-pointer-types'
        ) + @($sources.FullName))
    } else {
        Write-Warning 'clang not found: calling conventions not checked (winget install LLVM.LLVM)'
    }
}

if ($Quick) {
    Write-Host 'Compiling (quick: no checks, no tests)...'
} else {
    Write-Host 'Compiling (with GCC -fanalyzer)...'
}

# Compiles every .asm/.c file under the given src/ subdirectories (once, even
# if several images use them) and returns the object paths. Objects mirror the
# source tree (build/obj/drivers/timer.c.o), so equal names don't collide.
$compiled = @{}
function Build-Objects([string[]]$dirs) {
    $objects = @()
    foreach ($dir in $dirs) {
        foreach ($f in Get-ChildItem (Join-Path $src $dir) -Recurse -Include *.asm, *.c) {
            $o = Join-Path $obj ($f.FullName.Substring($src.Length + 1) + '.o')
            if (-not $compiled.ContainsKey($o)) {
                New-Item -ItemType Directory -Force (Split-Path $o) | Out-Null
                if ($f.Extension -eq '.asm') {
                    Invoke-Tool $nasm @('-f', 'win64', $f.FullName, '-o', $o)
                } else {
                    Invoke-Tool $gcc ($cflags + @('-c', $f.FullName, '-o', $o))
                }
                $compiled[$o] = $true
            }
            $objects += $o
        }
    }
    return $objects
}

# Links into build/obj first, then copies to the final name: MinGW GCC appends
# ".exe" to an output name without an extension (like KERNAL).
function Link-Image($path, $objects, $ldflags) {
    $linked = Join-Path $obj ((Split-Path $path -Leaf) + '.linked.exe')
    Invoke-Tool $gcc (@('-nostdlib', '-o', $linked) + $ldflags + $objects + @('-lgcc'))
    New-Item -ItemType Directory -Force (Split-Path $path) | Out-Null
    Copy-Item $linked $path -Force
    Write-Host "Built $path ($((Get-Item $path).Length) bytes)"
}

# The loader keeps its base relocations: the firmware loads it wherever it
# finds room, and without them any absolute address in it (a table of
# pointers) would still point at the link address. Current binutils write
# them by default; the flag keeps them if that default changes. While the
# loader has no absolute addresses, the table is empty.
$loader = Build-Objects @('boot', 'lib')
Link-Image (Join-Path $esp 'EFI\BOOT\BOOTX64.EFI') $loader @(
    '-Wl,--subsystem,10', '-e', 'efi_main', '-Wl,--enable-reloc-section')

# Of src/gfx the KERNAL takes only the pixel formats (pixels.c) and the font
# (font8x8.c), for its video driver: drawing is for BASIC and programs
# (docs/kernel-boundary.md).
$pixels = @(Build-Objects @('gfx') | Where-Object { $_ -like '*\pixels.c.o' -or $_ -like '*\font8x8.c.o' })
$kernel = @(Build-Objects @('kernel', 'fs', 'drivers', 'arch', 'lib')) + $pixels
Link-Image (Join-Path $esp 'KERNAL') $kernel @(
    '-Wl,--subsystem,native', '-e', 'kernel_entry', "-Wl,--image-base,$kernelBase")

# Extensions: every folder in src/kxt becomes \EXTENSIONS\NAME.KXT on the boot
# volume (docs/extensions.md): a PE32+ image without imports, linked with
# lib.c, whose entry point is its tag, kxt_tag (src/shared/kxt.h). It keeps
# its base relocations: the kernel moves it into the extension area (KXT_BASE
# in src/kernel/extensions.h), where it is also linked.
$kxtBase = '0xFFFFFFFFC0000000'
$libOnly = @(Build-Objects @('lib') | Where-Object { $_ -like '*\lib.c.o' })
foreach ($dir in Get-ChildItem (Join-Path $src 'kxt') -Directory) {
    $objects = Build-Objects @("kxt\$($dir.Name)")
    Link-Image (Join-Path $esp "EXTENSIONS\$($dir.Name.ToUpper()).KXT") (@($objects) + $libOnly) @(
        '-Wl,--subsystem,native', '-e', 'kxt_tag', "-Wl,--image-base,$kxtBase",
        '-Wl,--enable-reloc-section')
}

# Programs: every folder in src/programs becomes build/programs/NAME.PRG,
# linked at the program area (MEMMAP_PROGRAM_BASE in src/kernel/memmap.h)
# with the SDK's start-up code, lib.c and the drawing library (src/gfx).
# run.ps1 puts them on drive A.
$programBase = '0x04000000'
$programs    = Join-Path $root 'build\programs'
$startup     = Build-Objects @('sdk')
$libObject   = @(Build-Objects @('lib') | Where-Object { $_ -like '*\lib.c.o' }) + @(Build-Objects @('gfx'))
foreach ($dir in Get-ChildItem (Join-Path $src 'programs') -Directory) {
    $objects = Build-Objects @("programs\$($dir.Name)")
    Link-Image (Join-Path $programs "$($dir.Name.ToUpper()).PRG") (@($startup) + @($objects) + @($libObject)) @(
        '-Wl,--subsystem,native', '-e', '_start', "-Wl,--image-base,$programBase")
}

# BASIC: src/basic becomes BASIC's "ROM", \BASIC next to the KERNAL,
# linked like a program but at MEMMAP_ROM_BASE (src/kernel/memmap.h); the
# loader reads it and the kernel runs it. Its host-side tests (tests/basic)
# run after it is built.
$romBase      = '0x02000000'
$basicObjects = Build-Objects @('basic')
Link-Image (Join-Path $esp 'BASIC') (@($startup) + @($basicObjects) + @($libObject)) @(
    '-Wl,--subsystem,native', '-e', '_start', "-Wl,--image-base,$romBase")

# The host-side tests; -Quick stops before them.
if ($Quick) {
    Write-Host 'Quick build: checks and tests skipped. Run build.ps1 without -Quick before committing.'
    return
}

Write-Host 'Running BASIC tests...'
& (Join-Path $root 'tools\test-basic.ps1')
if ($LASTEXITCODE -ne 0) { throw 'BASIC tests failed' }

# memcpy and the other lib.c functions, on the PC (tools/test-lib.ps1).
Write-Host 'Running lib tests...'
& (Join-Path $root 'tools\test-lib.ps1')
if ($LASTEXITCODE -ne 0) { throw 'lib tests failed' }

# The FAT32 code, on disk images on the PC (tools/test-fs.ps1).
Write-Host 'Running filesystem tests...'
& (Join-Path $root 'tools\test-fs.ps1')
if ($LASTEXITCODE -ne 0) { throw 'filesystem tests failed' }
