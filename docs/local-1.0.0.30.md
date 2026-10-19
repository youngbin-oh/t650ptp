# Verified build 1.0.0.30 / release v1.0.5

On 2026-10-19 the affected-PC user confirmed that cursor stutter and unintended gestures disappeared with this build, including continuous T650 movement while pressing Win+Tab and three-finger upward swipes.

The functional change from diagnostic build 1.0.0.29 is:

```ini
[T650Ptp.NT.Wdf]
UmdfHostPriority=PriorityHigh
```

The previous host ran at Normal process priority with base/thread priority 8. After installing 1.0.0.30 the actual mapped host ran at High priority with base/thread priority 13. This is the documented UMDF option for touch/input drivers that are sensitive to response time, available since UMDF 2.15. It also moves the device to the corresponding priority pool. No realtime priority is used.

Reference: https://learn.microsoft.com/en-us/windows-hardware/drivers/wdf/specifying-wdf-directives-in-inf-files#umdfhostpriority

## Evidence and limits

- In build .29, raw packets and coordinates continued while READ_REPORT demand paused. The marked normal run contained a 125ms one-finger read gap and up to 421ms transition-report age. Exiting three input-related applications did not resolve the issue.
- Changing Windows touchpad sensitivity from 2 to 0 did not help. It was restored to 2 before the successful .30 test.
- With .30, the marked Win+Tab phase averaged 99.3% system CPU load. There were no logged read-demand gaps of at least 50ms, completion intervals of at least 50ms, queue-stall samples, or transport timeouts in the 49.5-second test.
- Queue entry age alone is insufficient evidence: coalescing replaces a motion entry with newer data. Read-demand gaps and user observations were also compared.
- Some raw empty frames occurred in the Win+Tab phase; these are not classified as ghost releases without independent physical-action evidence. The user reported no remaining malfunction during this test.
- Release v1.0.5 packages this same locally test-signed DLL, INF, catalog and public certificate without rebuilding or re-signing them. A long-term or reboot regression test has not been claimed.
- The directive also changes UMDF pool placement. The experiment does not distinguish CPU thread priority from pool isolation, or establish that the old v1.0.4 code with only this directive would pass.

Installed package: oem53.inf, DriverVer 1.0.0.30.

Verified mapped DLL SHA-256:

```text
C6155EF2D4B38BE335FA3779C77057E685E5C95B78801EE8E05817A06A48DD53
```

## Source and checks

This checkout also contains the preceding .28/.29 contact-lifecycle rewrite, coherent raw-frame assembler, ordered transition-preserving queue, overlapped I/O lifetime fixes, asynchronous logging, and latency instrumentation. Those changes alone did not resolve the physical test. They remain in the tested .30 package.

See [code scope and removable diagnostics](code-scope-1.0.0.30.md) for the distinction between runtime correctness changes, test tools, and cleanup candidates. No claim is made that every earlier change was necessary to fix this PC's symptom.

`test-build.cmd` runs the pure C tests, optionally replays a local capture, and builds through the mounted EWDK. `package-local.ps1` signs the DLL, generates/signs its catalog, and verifies the catalog. Never reuse an already installed DriverVer for a changed binary.

Checks passed for this build: contact lifetime and ID replacement, simultaneous release/new-contact report limits, queue ordering and pressure, raw-frame boundaries, replay of 3,836 captured packets (3,626 complete frames, zero discarded frames, maximum three tip-down contacts), EWDK build/catalog validation, and mapped-DLL hash verification.

For this PC, the T650 receiver's cooked MI_01 interface remains disabled while the separate mouse receiver's MI_01 remains enabled. The installer identifies the receiver from the active driver's vendor status; it must not disable unrelated receivers.
