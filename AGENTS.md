# Agent instructions

This fork (ali80/TrafficMonitor) is used only by its owner. Keep work moving: don't stop to ask about routine git steps.

## Git workflow
- Merge finished work into `master` and push to `origin` without asking. No pull requests.
- Before merging, the GitHub Actions build must pass for all five editions. Then delete the merged branch, locally and on `origin`.
- Still ask first before tagging a release (`v*` tags publish a release), closing the owner's running TrafficMonitor, or anything that needs a UAC/admin prompt.

## Building
- The development machine can't build locally: Visual Studio has no MFC for the v143 toolset there.
- Push the branch to `origin` and use the GitHub Actions build (`.github/workflows/main.yml`, runs on `windows-2022`; `windows-latest` lacks MFC for v143).
- Download artifacts with `gh run download <run-id> --repo ali80/TrafficMonitor -n <edition>` to smoke-test.
- The full edition runs elevated (manifest RequireAdministrator), so running it locally needs a UAC prompt. The Lite edition doesn't.

## Releases
- `VERSION` in `TrafficMonitor/stdafx.h` and the version in `TrafficMonitor/TrafficMonitor.rc` must match the tag (`v` + VERSION). CI refuses to release otherwise.
- `update.xml` is signed in CI with the `UPDATE_SIGNING_KEY` secret. See `docs/release-signing.md`.

## Owner's installed copy
- Full x64 edition in `C:\tools\TrafficMonitor` (portable mode: settings and history live in that folder), started at sign-in by the scheduled task `\TrafficMonitor\Autorun for ali`.
- It holds the single-instance lock (the Lite edition uses the same one). A test build won't start while it runs.
- To test next to it, change the mutex name `TrafficMonitor-1419J3XLKL1w8OZc` inside a scratch copy of the Lite exe. Such a copy keeps its settings in `%APPDATA%\TrafficMonitor` when it runs from a temp folder. Set `show_task_bar_wnd = false` there first: two docked taskbar windows draw over each other on the owner's taskbar. Stop the copy when done.

## Tests
- `tests\run.cmd` builds and runs every `tests\*Tests.cpp` (standard library only, no MFC). It works on the development machine and in CI; a release needs it to pass.
- Code without MFC (for example `AppNetMonitor.cpp`) can be compiled locally with `cl` too.
