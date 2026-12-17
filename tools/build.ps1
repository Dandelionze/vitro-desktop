<#
.SYNOPSIS
  Builds Vitro Desktop and creates the Windows installer.

.DESCRIPTION
  native (CMake, MSVC) -> settings (dotnet publish, self-contained WinUI 3) -> dist.
  Layout:
    dist/Vitro/Vitro.exe
    dist/Vitro/Settings/Fonts/ (MiSans, D40; the core reads it from there)
    dist/Vitro/Settings/Vitro.Settings.exe (+ runtime)
  Release writes dist/Vitro-<version>-win-x64-Setup.exe. -Tests builds native tests.
  -Ninja builds the native core with Ninja (exporting compile_commands.json).
  -NoPackage builds only the native targets and skips settings publish and dist/ packaging.
#>
param(
    [string]$Configuration = "Release",
    [switch]$Development,
    [switch]$Tests,
    [switch]$Ninja,
    [switch]$NoPackage
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$dist = Join-Path $root $(if ($Development) { "dist/Development/Vitro" } else { "dist/Vitro" })
$buildDirectory = if ($Development) { 'native/build/development' } else { 'native/build/win-x64' }
$developmentFlag = if ($Development) { 'ON' } else { 'OFF' }
$testsFlag = if ($Tests) { 'ON' } else { 'OFF' }

Push-Location $root
try {
    if ($Ninja) {
        $cl = Get-Command cl.exe -ErrorAction SilentlyContinue
        if (-not ($cl -and $cl.Source -match '[\\/]x64[\\/]cl\.exe$')) {
            $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
            $vs = if (Test-Path $vswhere) { & $vswhere -latest -products * -property installationPath 2>$null } else { $null }
            $vcvars = if ($vs) { Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat' } else { $null }
            if (-not $vcvars -or -not (Test-Path $vcvars)) {
                throw 'build: x64 cl.exe not on PATH and Visual Studio vcvars64.bat not found'
            }
            $envLines = & cmd /c "`"$vcvars`" >nul && set"
            if ($LASTEXITCODE) { throw "build: vcvars64.bat failed (exit $LASTEXITCODE)" }
            foreach ($line in $envLines) {
                if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2]) }
            }
            $cl = Get-Command cl.exe -ErrorAction SilentlyContinue
            if (-not ($cl -and $cl.Source -match '[\\/]x64[\\/]cl\.exe$')) {
                throw 'build: x64 cl.exe not found after loading vcvars64.bat'
            }
        }
    }
    $cachePath = Join-Path $buildDirectory 'CMakeCache.txt'
    if (Test-Path -LiteralPath $cachePath -PathType Leaf) {
        $genLine = Select-String -LiteralPath $cachePath -Pattern '^CMAKE_GENERATOR:INTERNAL=(.+)$' | Select-Object -First 1
        $cachedGen = if ($genLine) { $genLine.Matches[0].Groups[1].Value.Trim() } else { '' }
        if ($cachedGen -and (($Ninja -and $cachedGen -ne 'Ninja') -or (-not $Ninja -and $cachedGen -notlike 'Visual Studio *'))) {
            Write-Host "Cleaning $buildDirectory (generator changed: $cachedGen)"
            Remove-Item -LiteralPath $buildDirectory -Recurse -Force
        }
    }
    if ($Ninja) {
        cmake --preset win-x64-ninja -S native -B $buildDirectory "-DCMAKE_BUILD_TYPE=$Configuration" `
            "-DVITRO_DEVELOPMENT=$developmentFlag" "-DVITRO_BUILD_TESTS=$testsFlag"
        if ($LASTEXITCODE) { throw "cmake configure failed" }
        cmake --build $buildDirectory
        if ($LASTEXITCODE) { throw "native build failed" }
    } else {
        cmake --preset win-x64 -S native -B $buildDirectory `
            "-DVITRO_DEVELOPMENT=$developmentFlag" "-DVITRO_BUILD_TESTS=$testsFlag"
        if ($LASTEXITCODE) { throw "cmake configure failed" }
        cmake --build $buildDirectory --config $Configuration
        if ($LASTEXITCODE) { throw "native build failed" }
    }

    if ($NoPackage) {
        Write-Host "native build ready: $buildDirectory"
        return
    }

    if (Test-Path $dist) {
        # A running Vitro (or its settings window) locks files: stop before deleting anything.
        $full = (Resolve-Path $dist).Path
        $expected = [IO.Path]::GetFullPath((Join-Path $root $(if ($Development) { 'dist/Development/Vitro' } else { 'dist/Vitro' })))
        if (![string]::Equals($full, $expected, [StringComparison]::OrdinalIgnoreCase)) { throw 'Unexpected distribution path' }
        $busy = @(Get-Process -ErrorAction SilentlyContinue |
            Where-Object { $_.Path -and $_.Path.StartsWith($full + '\', [StringComparison]::OrdinalIgnoreCase) })
        if ($busy) { throw "dist/Vitro is in use by $(($busy | ForEach-Object { "$($_.Name) ($($_.Id))" }) -join ', '); close it first" }
        Remove-Item -Recurse -Force $dist
    }
    New-Item -ItemType Directory -Force $dist | Out-Null
    Copy-Item (Join-Path $root "locales") $dist -Recurse
    $developmentBuild = $Development.IsPresent.ToString().ToLowerInvariant()
    dotnet publish settings/Vitro.Settings/Vitro.Settings.csproj -c $Configuration -p:VitroDevelopment=$developmentBuild -o (Join-Path $dist "Settings")
    if ($LASTEXITCODE) { throw "settings publish failed" }

    $product = Get-Content -LiteralPath (Join-Path $root 'schema/product.json') -Raw -Encoding UTF8 | ConvertFrom-Json
    $exeRoot = if ($Ninja) { $buildDirectory } else { "$buildDirectory/$Configuration" }
    $exe = Join-Path $exeRoot $product.coreExecutable
    if (!(Test-Path -LiteralPath (Join-Path "$dist/Settings" $product.settingsExecutable))) {
        throw 'Unexpected settings executable. Regenerate product files with tools/SchemaGen.'
    }
    Copy-Item $exe $dist
    if ($Development) {
        Set-Content -LiteralPath (Join-Path $dist 'development.txt') -Value 'Development distribution: does not register or change Windows startup.'
    }
    Copy-Item (Join-Path $PSScriptRoot "Uninstall.ps1") $dist
    Copy-Item LICENSE $dist
    Copy-Item ACKNOWLEDGMENTS.md $dist
    $version = (Select-String -Path native/CMakeLists.txt -Pattern 'VERSION (\d+\.\d+\.\d+)').Matches[0].Groups[1].Value
    $distFull = [IO.Path]::GetFullPath($dist).TrimEnd('\')
    $manifestEntries = [System.Collections.Generic.List[object]]::new()
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try {
        $relPaths = [System.Collections.Generic.List[string]]::new()
        foreach ($file in @(Get-ChildItem -LiteralPath $distFull -Recurse -File -Force)) {
            $rel = $file.FullName.Substring($distFull.Length + 1).Replace('/', '\')
            if ($rel -ieq 'package-manifest.json' -or $rel -ieq 'development.txt') { continue }
            $relPaths.Add($rel)
        }
        $relPaths.Sort([StringComparer]::OrdinalIgnoreCase)
        foreach ($rel in $relPaths) {
            $stream = [IO.File]::OpenRead((Join-Path $distFull $rel))
            try {
                $hash = [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-', '').ToLowerInvariant()
            } finally {
                $stream.Dispose()
            }
            $manifestEntries.Add([ordered]@{ path = $rel; sha256 = $hash })
        }
    } finally {
        $sha.Dispose()
    }
    $manifestJson = ([ordered]@{ schema = 1; version = $version; files = $manifestEntries } | ConvertTo-Json -Depth 4) -replace "`r`n", "`n"
    [IO.File]::WriteAllText((Join-Path $distFull 'package-manifest.json'), $manifestJson + "`n", (New-Object System.Text.UTF8Encoding $false))

    if (!$Development -and $Configuration -eq 'Release') {
        & (Join-Path $PSScriptRoot 'installer/build.ps1') -Version $version
    }
    Write-Host "dist ready: $dist"
}
finally {
    Pop-Location
}
