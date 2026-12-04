# Reformats every C source in src/ in place with clang-format, following
# .clang-format (rule 5 in CLAUDE.md). build.ps1 only checks the layout;
# run this to fix what it reports.
#
#   powershell -ExecutionPolicy Bypass -File .\tools\format.ps1
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe  = Get-Command 'clang-format' -ErrorAction SilentlyContinue
if ($exe) {
    $exe = $exe.Source
} elseif (Test-Path 'C:\Program Files\LLVM\bin\clang-format.exe') {
    $exe = 'C:\Program Files\LLVM\bin\clang-format.exe'
} else {
    throw 'clang-format not found: install LLVM (winget install LLVM.LLVM)'
}
$files = Get-ChildItem (Join-Path $root 'src') -Recurse -Include '*.c', '*.h'
& $exe -i --style=file @($files.FullName)
if ($LASTEXITCODE -ne 0) { throw "clang-format failed ($LASTEXITCODE)" }
Write-Host "Formatted $($files.Count) files"
