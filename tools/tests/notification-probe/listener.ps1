# Run in x64 developer PowerShell after building the installer identity.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
$dir = "$root\native\build\notification-smoke"
$package = "$root\dist\notification-identity"
$installer = "$root\tools\installer"
$name = 'Vitro.Desktop.Notifications'
if (Get-AppxPackage -Name $name) { throw 'Existing notification package. Use a clean test user.' }
New-Item -ItemType Directory -Path $dir -Force | Out-Null
Copy-Item "$installer\NotificationIdentity.ps1","$installer\TrustNotifications.ps1","$package\Notifications.cer","$package\Notifications.msix" -Destination $dir
Push-Location $dir
try {
    $core = "$root\native\core"
    cl.exe /nologo /std:c++20 /utf-8 /EHsc /O2 /DNOMINMAX "/I$core" "$PSScriptRoot\listener.cpp" "$core\shell\notification_listener.cpp" /Fe:Vitro.exe /link windowsapp.lib user32.lib shell32.lib /MANIFEST:EMBED "/MANIFESTINPUT:$core\core.manifest"
    if ($LASTEXITCODE) { throw 'Smoke test build failed' }
    $ps = "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe"
    $cert = (Get-FileHash Notifications.cer).Hash
    $msix = (Get-FileHash Notifications.msix).Hash
    try {
        & $ps -NoProfile -NonInteractive -ExecutionPolicy Bypass -File .\NotificationIdentity.ps1 -Action Enable -InstallDir $dir -CertificateHash $cert -PackageHash $msix
        if ($LASTEXITCODE) { throw 'Identity registration failed' }
        .\Vitro.exe
        if ($LASTEXITCODE) { throw "Listener smoke failed ($LASTEXITCODE)" }
    } finally {
        & $ps -NoProfile -NonInteractive -ExecutionPolicy Bypass -File .\NotificationIdentity.ps1 -Action Remove -InstallDir $dir
        if ($LASTEXITCODE -or (Get-AppxPackage -Name $name)) { throw 'Registration cleanup failed' }
    }
} finally {
    Pop-Location
}
