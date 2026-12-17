# Cross-app notification timing probe

This Windows x64 experiment registers two short-lived sparse MSIX packages. A sender posts six ordinary test notifications with the system's current banner and sound settings. Only the receiver declares `userNotificationListener`. It subscribes to `NotificationChanged`, checks the sender's app ID before reading the test title, and matches removals by notification ID. It does not enumerate notification history or query the Windows notification database.

## Run locally

Use an interactive, non-elevated PowerShell 7 session with the x64 MSVC developer environment, the Windows SDK (MakeAppx and SignTool), Appx and PKI cmdlets. From the repository root run

```powershell
./tools/tests/notification-probe/run.ps1
```

The script refuses to replace existing test packages. It creates a non-exportable, two-hour code signing certificate and deletes the private key after signing. Review the UAC request before approving the temporary addition of the public certificate to the machine's Trusted People store. The helper removes this certificate when signaled or after 120 seconds. The script unregisters the two packages on exit. After a forced interruption, check for Vitro.NotificationProbe and Vitro.NotificationSender and the exact printed thumbprint before any manual cleanup. Build artifacts stay under the ignored `native/build/notification-probe/` directory.

If Windows requests notification access, grant it only for the test if desired. The test stops if access is denied. No Vitro installation or Windows notification preferences are changed by this script.

## Read the output

The first sample precedes a burst of five with a 150 ms interval. The sender then removes its own test notifications individually. Times use MSVC's steady clock across both processes.

| Column | Measurement |
| --- | --- |
| arrival_ms | From calling Show to entering the Added callback |
| content_ready_ms | From calling Show to matching the synthetic title in the receiver |
| removal_ms | From calling Remove to entering the matching Removed callback |

A missing or invalid timestamp is reported as -1. Missing arrivals or removals fail the run. The program does not measure Windows banner presentation, Dock drawing, badge updates or user clicks. A short run cannot characterize tail latency under load.

## Test the production listener

After a Release installer build, run `./tools/tests/notification-probe/listener.ps1` from the same developer PowerShell. Use an isolated user without an existing Vitro notification package. The test temporarily registers the installer identity against a disposable test host compiled with the production listener and core manifest. It checks that temporary certificate trust has ended before starting the host. One synthetic toast must reach the host window, then be removed by ID. The test unregisters the package in its cleanup step. It does not launch the installed desktop shell.
