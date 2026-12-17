# Elevated helper. Trust only the short-lived public signing certificate for this run.
param(
    [Parameter(Mandatory)][string] $Build,
    [Parameter(Mandatory)][ValidatePattern('^[A-F0-9]{40}$')][string] $Thumb
)
$ErrorActionPreference = 'Stop'
$store = 'Cert:\LocalMachine\TrustedPeople'
$path = "$store\$Thumb"
$cert = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new("$Build\Probe.cer")
if ($cert.Thumbprint -ne $Thumb -or $cert.Subject -ne 'CN=Vitro Notification Probe' -or
    $cert.HasPrivateKey -or $cert.NotAfter -gt (Get-Date).AddHours(2) -or (Test-Path $path)) {
    throw 'Unexpected certificate or existing trust'
}
$people = [System.Security.Cryptography.X509Certificates.X509Store]::new('TrustedPeople','LocalMachine')
try {
    $people.Open('ReadWrite')
    $people.Add($cert)
    try {
        New-Item -ItemType File -Path "$Build\ready" | Out-Null
        $timer = [Diagnostics.Stopwatch]::StartNew()
        while ($timer.Elapsed.TotalSeconds -lt 120 -and !(Test-Path "$Build\done")) {
            Start-Sleep -Milliseconds 250
        }
    } finally {
        $people.Remove($cert)
    }
} finally {
    $people.Close()
}
if (Test-Path $path) { throw "Failed to remove temporary trust $Thumb" }
