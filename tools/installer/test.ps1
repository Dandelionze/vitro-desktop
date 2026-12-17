# Only run on an isolated Windows runner. Never replace an existing installation.
$ErrorActionPreference = 'Stop'
$dist = Join-Path $PSScriptRoot '..\..\dist'
$product = Get-Content -LiteralPath "$PSScriptRoot/../../schema/product.json" -Raw -Encoding UTF8 | ConvertFrom-Json
$manifest = Get-Content "$dist\Vitro\package-manifest.json" -Raw | ConvertFrom-Json
$setup = Get-Item "$dist\Vitro-$($manifest.version)-win-x64-Setup.exe"
$dir = "$env:LOCALAPPDATA\Programs\Vitro Desktop"
$key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\VitroDesktop_is1'
$link = Join-Path ([Environment]::GetFolderPath('Programs')) 'Vitro Desktop.lnk'
foreach ($file in @($setup.FullName, "$dist/Vitro/$($product.coreExecutable)", "$dist/Vitro/Settings/$($product.settingsExecutable)")) {
    $version = (Get-Item -LiteralPath $file).VersionInfo
    if ($version.CompanyName.Trim() -cne $product.company -or $version.ProductName.Trim() -cne $product.displayName) {
        throw "Unexpected product metadata in $file"
    }
}
if ((Get-AppxPackage -Name Vitro.Desktop.Notifications) -or !$env:RUNNER_TEMP -or (Test-Path $key) -or (Test-Path $dir) -or (Test-Path $link)) {
    throw 'Installer tests require a clean CI runner.'
}
function Invoke-Silent([string]$Path, [int]$ExpectedCode = 0) {
    $result = Start-Process -FilePath $Path -ArgumentList '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP-' -WindowStyle Hidden -PassThru -Wait
    if ($result.ExitCode -ne $ExpectedCode) { throw "$Path returned $($result.ExitCode), expected $ExpectedCode" }
}
Invoke-Silent $setup.FullName 1
if ((Test-Path $dir) -or (Test-Path $key)) { throw 'Silent install bypassed agreement review' }
foreach ($language in 'zh', 'en') {
    python "$PSScriptRoot/test-wizard.py" $setup.FullName $language --install
    if ($LASTEXITCODE) { throw "Interactive setup failed ($language)" }
    if (Get-AppxPackage -Name Vitro.Desktop.Notifications) { throw 'Notification identity registered without consent' }
    if ((Get-ItemPropertyValue $key DisplayVersion) -ne $manifest.version -or
        (Get-ItemPropertyValue $key Publisher) -cne $product.publisher -or
        (Get-ItemPropertyValue 'HKCU:\Software\Vitro Desktop' InstallDir) -ne $dir -or
        (New-Object -ComObject WScript.Shell).CreateShortcut($link).TargetPath -ne "$dir\Vitro.exe") {
        throw "Invalid install registration ($language)"
    }
    foreach ($document in 'user-agreement.txt', 'privacy-policy.txt', 'user-agreement.en.txt', 'privacy-policy.en.txt') {
        if ((Get-FileHash "$dir/$document").Hash -ne (Get-FileHash "$PSScriptRoot/$document").Hash) {
            throw "Agreement file mismatch: $document"
        }
    }
    foreach ($file in $manifest.files) {
        if ((Get-FileHash -LiteralPath (Join-Path $dir $file.path)).Hash -ne $file.sha256) {
            throw "Installed file mismatch: $($file.path)"
        }
    }
}
Set-Content "$dir\personal.txt" 'keep'
Invoke-Silent "$dir\unins000.exe"
if ((Test-Path $key) -or (Test-Path $link) -or (Test-Path "$dir\Vitro.exe") -or
    (Get-Content "$dir\personal.txt") -ne 'keep') { throw 'Uninstall verification failed.' }
