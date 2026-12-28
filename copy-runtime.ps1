# Copy the MSYS2 runtime libraries for local use outside a CLANG64 shell.
param(
    [string]$Bin = "$PSScriptRoot\build\bin",
    [string[]]$LibraryDirs = @('C:\msys64\clang64\bin')
)
$ErrorActionPreference = 'Stop'
$oldPath = $env:PATH
try {
    $env:PATH = ($LibraryDirs -join ';') + ';' + $oldPath
    $seen = @{}
    function Copy-MangaPrLibraries([string]$Binary) {
        $imports = & llvm-readobj --coff-imports $Binary
        if ($LASTEXITCODE) { throw "Cannot read imports of $Binary" }
        foreach ($line in $imports) {
            if ($line -notmatch '^  Name: ([\w.+-]+\.dll)$') { continue }
            $dll = $Matches[1]
            if ($seen[$dll]) { continue }
            $seen[$dll] = $true
            foreach ($dir in $LibraryDirs) {
                $src = Join-Path $dir $dll
                if (Test-Path -LiteralPath $src -PathType Leaf) {
                    Copy-Item -LiteralPath $src -Destination $Bin -Force
                    Copy-MangaPrLibraries $src
                    break
                }
            }
        }
    }
    $exe = Join-Path $Bin 'mangapr.exe'
    Copy-MangaPrLibraries $exe
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    & $exe --version
    if ($LASTEXITCODE) { throw 'Runtime verification failed. Check LibraryDirs.' }
} finally {
    $env:PATH = $oldPath
}
