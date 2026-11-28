# Roblox Studio Darwin probe

A reproducible macOS job that records what one pinned Roblox Studio build asks
the system for while it starts up, so the behaviour can be compared with an
Android port of the same build.

Studio is Qt-based and its startup path builds a table in anonymous memory: it
reads the page size, rounds a length up to a page boundary, calls `mmap`, then
makes the result read-write with `mprotect`. The Android port fails in that
path, and the failure is invisible without knowing the values Darwin receives.
This repository makes those values visible.

## What runs

`.github/workflows/darwin-probe.yml` runs on `macos-14`, which is Apple
Silicon, and does the following:

1. Downloads `version-c5c97d45b6614310-RobloxStudioApp.zip` from
   `setup.rbxcdn.com`.
2. Re-signs the bundle inside the workspace with an ad-hoc signature and four
   entitlements: debugging, library validation off, JIT, unsigned executable
   memory. Nothing is installed and no administrator password is used.
3. Starts Studio with a small interposer library loaded, which logs every
   `mmap`, `mprotect`, `munmap` and `sysconf` call made from Studio's own
   image, with the call site address and the result.
4. Uploads the log, and a `sample` profile if Studio is still running after
   90 seconds.

A second job runs the same build under `lldb` and reads the registers at the
two call sites, which gives the page size and the mapping length directly.

## What the log means

Addresses in the log are virtual addresses in Studio's image, whose `__TEXT`
segment starts at `0x100000000`. They match the addresses in the ported
binary, so a line can be read against the disassembly directly.

The constructor this probe watches lives at `0x10270271c`. It reads the page
size at `0x102702754`, computes

    length = (pagesize + 0x7b17ff) & ~(pagesize - 1)

and calls `mmap` at `0x102702780` with flags `0x1002` (`MAP_PRIVATE |
MAP_ANON`). A page size of zero or minus one collapses the length to zero.

## Running it on a Mac you do not administer

`scripts/run-local.sh` performs the same steps on any Apple Silicon Mac, in
the user's home directory. It needs no administrator password, no system
installation, and it does not modify `/Applications`.

    ./scripts/run-local.sh path/to/version-...-RobloxStudioApp.zip

## Licence

GPL v3. See `LICENSE`.
