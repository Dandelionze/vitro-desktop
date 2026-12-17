# Security Policy

Vitro Desktop hides and restores the Windows taskbar, captures the screen for its glass effect and hosts tray icon messages, so security and privacy issues matter even at the prototype stage.

## Reporting a vulnerability

Please use GitHub's **private vulnerability reporting** (Security → Report a vulnerability) instead of a public issue. Include the Windows build, steps to reproduce and the impact you observed. Use synthetic examples and remove personal data from evidence. Never attach a real account database, vault export or sign-in information.

## Scope

- Unintended disclosure of AI Account Book or password vault data.
- Screen content leaving the GPU or being written to disk without the user's action.
- Ways for another process to drive Vitro Desktop's named pipes or tray bridge.
- Situations where the Windows taskbar is left hidden or unusable.
- File queries sent to a disabled search provider or sensitive queries and result paths in logs.
