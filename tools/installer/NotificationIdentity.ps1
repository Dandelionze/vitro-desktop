# Register as the installing user. Only the temporary trust helper needs elevation.
param(
    [Parameter(Mandatory)][ValidateSet('Enable','Remove')][string]$Action,
    [Parameter(Mandatory)][string]$InstallDir,
    [ValidatePattern('^[A-F0-9]{64}$')][string]$CertificateHash,
    [ValidatePattern('^[A-F0-9]{64}$')][string]$PackageHash
)
$ErrorActionPreference = 'Stop'
# Setup may inherit PowerShell 7 module paths. Load inbox modules from Windows PowerShell only.
$env:PSModulePath = "$PSHOME\Modules"
Import-Module "$PSHOME\Modules\Microsoft.PowerShell.Security\Microsoft.PowerShell.Security.psd1" -ErrorAction Stop
$name = 'Vitro.Desktop.Notifications'
$publisher = 'CN=Vitro Desktop Notifications'
# Inno's Windows PowerShell session may not expose the Get-FileHash function.
function Get-IdentityFileHash([string]$Path) {
    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        return [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes($Path))).Replace('-', '')
    } finally {
        $sha.Dispose()
    }
}
function Get-VitroIdentity {
    $existing = Get-AppxPackage -Name $name
    if ($existing -and ($existing.Publisher -ne $publisher -or $existing.Name -ne $name)) {
        throw 'A different publisher owns this package'
    }
    return $existing
}
$existing = Get-VitroIdentity
if ($Action -eq 'Remove') {
    if ($existing) { Remove-AppxPackage -Package $existing.PackageFullName }
    exit 0
}

$msix = "$PSScriptRoot\Notifications.msix"
$cer = "$PSScriptRoot\Notifications.cer"
if (!(Test-Path -LiteralPath "$InstallDir\Vitro.exe" -PathType Leaf) -or
    (Get-IdentityFileHash $cer) -ne $CertificateHash -or
    (Get-IdentityFileHash $msix) -ne $PackageHash) {
    throw 'Notification package verification failed'
}
$cert = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new($cer)
if ($cert.Subject -ne $publisher -or (Get-AuthenticodeSignature -LiteralPath $msix).SignerCertificate.Thumbprint -ne $cert.Thumbprint) {
    throw 'Notification package signer mismatch'
}
$runId = [guid]::NewGuid().ToString('N')
$signal = "$PSScriptRoot\$runId.done"
$storePath = "Cert:\LocalMachine\TrustedPeople\$($cert.Thumbprint)"
$helper = $null
try {
    if (!(Test-Path -LiteralPath $storePath)) {
        $arguments = '-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "{0}\TrustNotifications.ps1" -CertificateHash {1} -RunId {2}' -f $PSScriptRoot,$CertificateHash,$runId
        $helper = Start-Process -FilePath "$PSHOME\powershell.exe" -ArgumentList $arguments -Verb RunAs -WindowStyle Hidden -PassThru
        $timer = [Diagnostics.Stopwatch]::StartNew()
        while (!(Test-Path -LiteralPath $storePath)) {
            if ($helper.HasExited -or $timer.Elapsed.TotalSeconds -gt 20) { throw 'Temporary certificate trust unavailable' }
            Start-Sleep -Milliseconds 150
        }
    }
    if ((Get-AuthenticodeSignature -LiteralPath $msix).Status -ne 'Valid') { throw 'Untrusted notification identity' }
    if ($existing) { Remove-AppxPackage -Package $existing.PackageFullName }
    # The OS owns only the identity metadata. Keep the binaries in the directory chosen in Setup.
    $systemVolume = Get-AppxVolume | Where-Object IsSystemVolume
    if (!$systemVolume) { throw 'Windows system package volume unavailable' }
    Add-AppxPackage -Path $msix -ExternalLocation $InstallDir -Volume $systemVolume
    if (!(Get-VitroIdentity)) { throw 'Missing registration' }
} finally {
    if ($helper) {
        New-Item -ItemType File -Path $signal | Out-Null
        if (!$helper.WaitForExit(15000) -or $helper.ExitCode -ne 0 -or (Test-Path -LiteralPath $storePath)) {
            throw "Check temporary trust cleanup for $($cert.Thumbprint)"
        }
        Remove-Item -LiteralPath $signal
    }
}
