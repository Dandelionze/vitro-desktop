# Build the optional sparse MSIX. Only the public certificate enters the installer.
param([Parameter(Mandatory)][ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$out = Join-Path $root 'dist\notification-identity'
$src = Join-Path $out 'manifest'
New-Item -Path $src -ItemType Directory -Force | Out-Null
$kits = Get-ItemPropertyValue 'HKLM:\SOFTWARE\Microsoft\Windows Kits\Installed Roots' KitsRoot10
$sdk = Get-ChildItem -Directory "$kits\bin" |
    Where-Object { $_.Name -match '^10\.0\.\d+\.\d+$' -and (Test-Path "$($_.FullName)\x64\makeappx.exe") -and (Test-Path "$($_.FullName)\x64\signtool.exe") } |
    Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
if (!$sdk) { throw 'Windows SDK x64 MakeAppx and SignTool are required.' }
$tools = Join-Path $sdk.FullName 'x64'
$manifest = [xml](Get-Content -Raw -LiteralPath "$PSScriptRoot\Notifications.appxmanifest")
$product = Get-Content -Raw -Encoding UTF8 -LiteralPath "$root/schema/product.json" | ConvertFrom-Json
if ($manifest.Package.Applications.Application.Executable -cne $product.coreExecutable) {
    throw 'Notification manifest does not match schema/product.json'
}
$manifest.Package.Identity.Version = "$Version.0"
$manifest.Save("$src\AppxManifest.xml")
Copy-Item -LiteralPath "$root\assets\vitro-256.png" -Destination "$src\Logo.png"
& "$tools\makeappx.exe" pack /o /d $src /nv /p "$out\Notifications.msix" | Out-Host
if ($LASTEXITCODE) { throw 'Cannot build notification identity' }

$cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject $manifest.Package.Identity.Publisher -HashAlgorithm SHA256 -KeyExportPolicy NonExportable -CertStoreLocation Cert:\CurrentUser\My -NotAfter (Get-Date).AddYears(1) -TextExtension @('2.5.29.19={text}CA=false')
try {
    & "$tools\signtool.exe" sign /fd SHA256 /sha1 $cert.Thumbprint "$out\Notifications.msix" | Out-Host
    if ($LASTEXITCODE) { throw 'Cannot sign notification identity' }
    Export-Certificate -Cert $cert -FilePath "$out\Notifications.cer" -Force | Out-Null
    $signer = (Get-AuthenticodeSignature "$out\Notifications.msix").SignerCertificate
    if ($signer.Thumbprint -ne $cert.Thumbprint) { throw 'Unexpected notification identity signer' }
} finally {
    Remove-Item -LiteralPath "Cert:\CurrentUser\My\$($cert.Thumbprint)" -DeleteKey
}
