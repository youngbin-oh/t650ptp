# Code scope in the verified 1.0.0.30 package

This document describes the v1.0.5 / .30 baseline. The four inactive
remnants identified below were removed in .31; active latency diagnostics
were retained. See [the cleanup record](cleanup-1.0.0.31.md).

The observed .29 -> .30 improvement isolates one functional configuration change: `UmdfHostPriority=PriorityHigh`. It does not prove that all other changes are necessary, nor that reverting them is safe. The source and release retain the exact driver code used in the successful test.

| Category | Current implementation | What the evidence supports |
| --- | --- | --- |
| Decisive configuration change | High-priority UMDF host / corresponding device pool | The only functional change from failing .29 to successful .30. The test does not separately isolate priority from pool placement. |
| Contact and frame handling | Complete timestamp-coherent frames, fresh IDs per contact lifetime, explicit tip-up, at most five records per report | These replace previous logic and have focused C regression tests. They did not by themselves eliminate the affected PC's symptoms. They are not optional no-op additions. |
| Input ordering and I/O lifetime | Single queue drainer, transition-preserving queue with adjacent-motion coalescing, cancellation completion before buffer reuse, joined reader shutdown | These address concrete ordering/lifetime hazards independent of host scheduling. Reverting them has not been physically tested. |
| Runtime diagnostics | Read-gap/completion/queue timing, vendor status counters, bounded asynchronous log writer | Not required to interpret finger coordinates. Candidates for a reduced-diagnostics build, which would need its own build/version and regression verification. Keep file writes off the input threads if logging remains. |
| Inactive remnants | `HidppEngineFlushStaleFrame` is a no-op with no callers; `LastCompletionTick` and `VisibleContactsDown` are written but not read; `MaxCompletionMs` is accumulated but not exposed | Confirmed cleanup candidates from source references. Their presence is not evidence of a remaining symptom. They were left unchanged to preserve the successfully tested binary. |
| External development tools | `probe/`, `tests/`, local build/install verification helpers | Not compiled into T650Ptp.dll and not run or installed by the release installer. Excluded from the install ZIP. EWDK is also only a build dependency. |

The earlier long contact-hold, recently released-ID resurrection and velocity-extrapolation experiments are absent from the current contact core. The 250 ms transport-silence watchdog is a distinct fail-safe: it releases contacts after a stalled stream and does not invent moving coordinates. Complete empty frames release contacts immediately.

A minimal old-driver-plus-priority build has not been tested. Source review cannot replace that comparison or the physical one-finger / Win+Tab / three-finger test. The release therefore preserves the known-good package rather than claiming an untested simplification is equivalent.
