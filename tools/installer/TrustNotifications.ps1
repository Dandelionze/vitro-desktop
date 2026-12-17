# Runs elevated only for the duration of registration. Never touches trusted roots.
param(
    [Parameter(Mandatory)][ValidatePattern('^[A-F0-9]{64}$')][string]$CertificateHash,
    [Parameter(Mandatory)][ValidatePattern('^[a-f0-9]{32}$')][string]$RunId
)
$ErrorActionPreference = 'Stop'
# Setup may inherit PowerShell 7 module paths. Load inbox modules from Windows PowerShell only.
$env:PSModulePath = "$PSHOME\Modules"
Import-Module "$PSHOME\Modules\Microsoft.PowerShell.Security\Microsoft.PowerShell.Security.psd1" -ErrorAction Stop
$cert = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new("$PSScriptRoot\Notifications.cer")
$hash = [BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash($cert.RawData)).Replace('-', '')
if ($hash -ne $CertificateHash -or $cert.Subject -ne 'CN=Vitro Desktop Notifications' -or
    $cert.Issuer -ne $cert.Subject -or $cert.HasPrivateKey -or $cert.NotAfter -le (Get-Date) -or
    $cert.NotBefore -gt (Get-Date) -or $cert.Extensions['2.5.29.19'].CertificateAuthority -ne $false -or
    '1.3.6.1.5.5.7.3.3' -notin $cert.Extensions['2.5.29.37'].EnhancedKeyUsages.Value) {
    throw 'Invalid notification signing certificate'
}
$store = [System.Security.Cryptography.X509Certificates.X509Store]::new('TrustedPeople','LocalMachine')
try {
    $store.Open('ReadWrite')
    if ($store.Certificates.Contains($cert)) { exit 0 }
    $store.Add($cert)
    try {
        $timer = [Diagnostics.Stopwatch]::StartNew()
        while ($timer.Elapsed.TotalSeconds -lt 120 -and !(Test-Path -LiteralPath "$PSScriptRoot\$RunId.done")) {
            Start-Sleep -Milliseconds 200
        }
    } finally {
        $store.Remove($cert)
    }
    if ($store.Certificates.Contains($cert)) { throw 'Temporary certificate cleanup failed' }
} finally {
    $store.Close()
}
