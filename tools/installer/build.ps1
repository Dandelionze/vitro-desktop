param([Parameter(Mandatory)][ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version)
$ErrorActionPreference = 'Stop'
$compiler = (Get-Command ISCC.exe -ErrorAction SilentlyContinue).Source
foreach ($hive in @('HKCU:\Software', 'HKLM:\Software\WOW6432Node', 'HKLM:\Software')) {
    if ($compiler) { break }
    $key = "$hive\Microsoft\Windows\CurrentVersion\Uninstall\Inno Setup 6_is1"
    $dir = Get-ItemPropertyValue $key InstallLocation -ErrorAction SilentlyContinue
    if ($dir -and (Test-Path "$dir\ISCC.exe")) { $compiler = "$dir\ISCC.exe" }
}
if (!$compiler) { throw 'Install Inno Setup 6 with winget install -e --id JRSoftware.InnoSetup' }
& "$PSScriptRoot\build-notifications.ps1" -Version $Version
$identity = "$PSScriptRoot\..\..\dist\notification-identity"
$certificateHash = (Get-FileHash "$identity\Notifications.cer").Hash
$packageHash = (Get-FileHash "$identity\Notifications.msix").Hash
& $compiler /Qp "/DAppVersion=$Version" "/DCertificateHash=$certificateHash" "/DPackageHash=$packageHash" "$PSScriptRoot\vitro.iss"
if ($LASTEXITCODE) { throw "ISCC failed ($LASTEXITCODE)" }
$setup = Get-Item "$PSScriptRoot\..\..\dist\Vitro-$Version-win-x64-Setup.exe"
if ($setup.Length -gt 120MB) { throw 'Installer exceeds 120 MB.' }
Write-Host "Installer: $($setup.FullName) SHA256 $((Get-FileHash $setup.FullName).Hash)"
