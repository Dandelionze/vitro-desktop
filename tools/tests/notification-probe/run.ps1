# Run in an x64 MSVC developer PowerShell. No private key is exported.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../../..").Path
$build = Join-Path $root "native/build/notification-probe/$([guid]::NewGuid().ToString('N'))"
$apps = @('Probe', 'Sender')
foreach ($app in $apps) {
    if (Get-AppxPackage -Name "Vitro.Notification$app") { throw "Refusing to replace existing $app package" }
    New-Item -ItemType Directory -Path "$build/$app/package" -Force | Out-Null
    Copy-Item -LiteralPath "$root/assets/vitro-256.png" -Destination "$build/$app/package/Logo.png"
    $manifest = Get-Content "$PSScriptRoot/AppxManifest.xml" -Raw
    $binary = Get-Content "$PSScriptRoot/Probe.manifest" -Raw
    if ($app -eq 'Sender') {
        $manifest = $manifest.Replace('Vitro.NotificationProbe','Vitro.NotificationSender').Replace('Id="Probe"','Id="Sender"').Replace('Probe.exe','Sender.exe').Replace('DisplayName="Vitro Notification Probe"','DisplayName="Vitro Notification Sender"').Replace('<uap3:Capability Name="userNotificationListener" />','')
        $binary = $binary.Replace('Vitro.NotificationProbe','Vitro.NotificationSender').Replace('applicationId="Probe"','applicationId="Sender"')
    }
    $manifest | Set-Content "$build/$app/package/AppxManifest.xml" -Encoding utf8
    $binary | Set-Content "$build/$app/$app.manifest" -Encoding utf8
}
Push-Location $build
try {
    cl.exe /nologo /std:c++20 /EHsc /utf-8 /O2 /c "$PSScriptRoot/probe.cpp"
    if ($LASTEXITCODE) { throw 'Compilation failed' }
    foreach ($app in $apps) {
        link.exe /nologo probe.obj windowsapp.lib "/OUT:$app/$app.exe" /MANIFEST:EMBED "/MANIFESTINPUT:$app/$app.manifest"
        if ($LASTEXITCODE) { throw 'Link failed' }
        MakeAppx.exe pack /o /d "$app/package" /nv /p "$app.msix" | Out-Null
        if ($LASTEXITCODE) { throw 'Packaging failed' }
    }
    $cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=Vitro Notification Probe' -KeyExportPolicy NonExportable -HashAlgorithm SHA256 -NotAfter (Get-Date).AddHours(2) -CertStoreLocation Cert:\CurrentUser\My -TextExtension @('2.5.29.19={text}CA=false')
    $thumb = $cert.Thumbprint
    try {
        SignTool.exe sign /fd SHA256 /sha1 $thumb Probe.msix Sender.msix
        if ($LASTEXITCODE) { throw 'Package signing failed' }
        Export-Certificate -Cert $cert -FilePath "$build/Probe.cer" | Out-Null
    } finally {
        Remove-Item -LiteralPath "Cert:\CurrentUser\My\$thumb" -DeleteKey
    }
    $store = 'Cert:\LocalMachine\TrustedPeople'
    Write-Output "Temporary signing thumbprint $thumb"
    $arguments = "-NoProfile -File `"$PSScriptRoot\trust.ps1`" -Build `"$build`" -Thumb $thumb"
    $helper = Start-Process -FilePath "$PSHOME\pwsh.exe" -ArgumentList $arguments -Verb RunAs -PassThru -WindowStyle Hidden
    try {
        $timer = [Diagnostics.Stopwatch]::StartNew()
        while (!(Test-Path "$build\ready")) {
            if ($helper.HasExited -or $timer.Elapsed.TotalSeconds -gt 20) { throw 'Temporary machine trust unavailable' }
            Start-Sleep -Milliseconds 200
        }
        foreach ($app in $apps) {
            Add-AppxPackage -Path "$build/$app.msix" -ExternalLocation "$build/$app"
            $installed = Get-AppxPackage -Name "Vitro.Notification$app"
            if (!$installed) { throw "Package registration failed for $app" }
            Write-Output "Registered $($installed.PackageFullName)"
        }
        $sender = Get-AppxPackage -Name 'Vitro.NotificationSender'
        & "$build/Probe/Probe.exe" "$($sender.PackageFamilyName)!Sender"
        $code = $LASTEXITCODE
        if ($code) { throw "Probe exited with $code" }
    } finally {
        try {
            foreach ($app in $apps) {
                $installed = Get-AppxPackage -Name "Vitro.Notification$app"
                if ($installed -and $installed.Publisher -eq $cert.Subject) {
                    Remove-AppxPackage -Package $installed.PackageFullName
                }
            }
        } finally {
            New-Item -ItemType File -Path "$build\done" | Out-Null
            if (!$helper.WaitForExit(15000) -or $helper.ExitCode -ne 0 -or (Test-Path "$store\$thumb")) {
                throw "Verify temporary trust cleanup for $thumb"
            }
            Write-Output 'Temporary trust removed'
        }
    }
} finally {
    Pop-Location
}
