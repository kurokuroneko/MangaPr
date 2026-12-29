#requires -Version 7
# Stage only tracked inputs and the libraries imported by the new executable.
param([string]$MsysRoot = 'C:\msys64')
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
if ((Get-Location).Path -ne $PSScriptRoot) { throw 'Run from the MangaPr repository root' }
$prefix = Join-Path $MsysRoot 'clang64'
$work = New-Item -ItemType Directory -Path "build/portable-$([guid]::NewGuid().ToString('N'))"
$stage = New-Item -ItemType Directory -Path "$work/stage"
Copy-Item build/bin/mangapr.exe $stage
& ./copy-runtime.ps1 -Bin $stage.FullName -LibraryDirs "$prefix/bin"
$versionLine = & "$stage/mangapr.exe" --version
if ($versionLine -notmatch '^MangaPr ([0-9A-Za-z.-]+) \(C\+\+20\)$') { throw 'Unexpected version' }
$tag = "v$($Matches[1])"
if ($env:GITHUB_REF_TYPE -eq 'tag' -and $env:GITHUB_REF_NAME -cne $tag) {
    throw "Executable $tag differs from release tag $env:GITHUB_REF_NAME"
}
$name = "MangaPr-$tag-windows-x64"
Copy-Item LICENSE, README.md, ROADMAP.md, CHANGELOG.md, native/schema.json, native/response.schema.json $stage
$native = New-Item -ItemType Directory -Path "$stage/native"
Copy-Item native/schema.json, native/response.schema.json, native/project.schema.json, native/gang-project.schema.json $native
Copy-Item docs $stage -Recurse
# Extract the standalone request root without changing JSON types or $ref bases.
$schemaDoc = [System.Text.Json.JsonDocument]::Parse([string](Get-Content native/schema.json -Raw))
try {
    [IO.File]::WriteAllText("$stage/request.schema.json",
        $schemaDoc.RootElement.GetProperty('request_schema').GetRawText())
} finally { $schemaDoc.Dispose() }
$newExamples = New-Item -ItemType Directory -Path "$stage/examples"
Copy-Item examples/color-check.pdf, examples/gang-books.json, examples/gang-stocks.json, examples/plan.json, examples/print-rules.json, examples/specials.json, examples/stocks.json, examples/printer.json, examples/calibration.json $newExamples
Copy-Item examples/contract $newExamples -Recurse
$clients = New-Item -ItemType Directory -Path "$newExamples/clients"
Copy-Item examples/clients/*.cs, examples/clients/*.csproj, examples/clients/*.cpp, examples/clients/*.rs, examples/clients/*.mts $clients

# Resolve split packages using the installed pacman manifests, including header-only JSON.
$required = @{'clang64/include/nlohmann/json.hpp' = $true}
foreach ($dll in Get-ChildItem $stage -Filter '*.dll') {
    $required["clang64/bin/$($dll.Name)"] = $true
}
$notices = New-Item -ItemType Directory -Path "$stage/licenses"
$source = "https://github.com/kurokuroneko/MangaPr/tree/$tag"
$manifest = @("MangaPr CLI $tag (AGPL-3.0-only)  $source", '',
    'MSYS2 CLANG64 dependencies (unmodified). Source archives include build recipes.', '')
foreach ($pkg in Get-ChildItem "$MsysRoot/var/lib/pacman/local" -Directory -Filter 'mingw-w64-clang-x86_64-*') {
    $files = Get-Content -LiteralPath "$pkg/files"
    $owned = @($files.Where({ $required.ContainsKey($_) }))
    if (!$owned.Count) { continue }
    $desc = (Get-Content "$pkg/desc" -Raw) -replace "\r", ''
    $fields = @{}
    foreach ($item in ($desc.Trim() -split "\n\n")) {
        $key, $value = $item -split "\n", 2
        $fields[$key] = $value
    }
    $base = $fields['%BASE%']
    $version = $fields['%VERSION%'] -replace '^\d+:', ''
    if (!$base -or !$version) { throw "Missing source metadata for $pkg" }
    $licenses = @($files -match '^clang64/share/licenses/.+[^/]$')
    if (!$licenses.Count) { throw "Missing licenses for $pkg" }
    foreach ($path in $licenses) {
        $target = Join-Path $notices ($path -replace '^clang64/share/licenses/', '')
        New-Item -ItemType Directory -Force -Path (Split-Path $target) | Out-Null
        Copy-Item -LiteralPath "$MsysRoot/$path" -Destination $target
    }
    $manifest += @("$($pkg.Name)  $($fields['%LICENSE%'])", ($owned -join ', '),
        "https://repo.msys2.org/mingw/sources/$base-$version.src.tar.zst", '')
    foreach ($path in $owned) { $required.Remove($path) }
}
if ($required.Count) { throw "Unidentified dependencies: $($required.Keys -join ', ')" }
$manifest | Set-Content "$stage/THIRD-PARTY.txt" -Encoding utf8NoBOM
Rename-Item $stage.FullName $name
$dist = New-Item -ItemType Directory -Force -Path dist
$zip = "$dist/$name.zip"
[IO.Compression.ZipFile]::CreateFromDirectory("$work/$name", "$work/$name.zip", 'Optimal', $true)

# Run the same integration tests on the unpacked ZIP with no toolchain on PATH.
$check = "$work/verify"
[IO.Compression.ZipFile]::ExtractToDirectory("$work/$name.zip", $check)
$oldPath = $env:PATH
Push-Location $check
try {
    $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
    & "$prefix/bin/cmake.exe" "-DEXE=$check/$name/mangapr.exe" "-DROOT=$check/$name" -P "$PSScriptRoot/tests/cli.cmake"
    if ($LASTEXITCODE) { throw 'Portable ZIP failed integration tests' }
} finally {
    $env:PATH = $oldPath
    Pop-Location
}
Copy-Item "$work/$name.zip" $zip -Force
$hash = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLowerInvariant()
"$hash  $name.zip" | Set-Content "$zip.sha256" -Encoding ascii
if ($work.Parent.FullName -eq (Resolve-Path ./build).Path -and $work.Name -match '^portable-[0-9a-f]{32}$') {
    Remove-Item -LiteralPath $work.FullName -Recurse -Force
}
Write-Host "Verified $zip ($hash)"
