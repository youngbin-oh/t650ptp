# Cleanup build 1.0.0.31

This build follows the user's request to remove four unused items from the
working 1.0.0.30 driver:

- `HidppEngineFlushStaleFrame`: no-op function and stale header declaration,
  with no callers.
- `LastCompletionTick`: field and write, with no readers.
- `VisibleContactsDown`: field and write, with no readers in the current
  implementation. The active watchdog uses `ContactsDown` / `LastButton`.
- `MaxCompletionMs`: unexposed maximum-duration accumulator and field.

The remaining source changes identify the package as 1.0.0.31 in DriverVer,
the startup log and vendor status. The changed internal context layout is
compiled consistently for all driver translation units; the HID descriptor
and external report layout are unchanged.

The contact core, raw frame assembly, queue ordering, I/O lifetime, transport
timeout and `UmdfHostPriority=PriorityHigh` remain unchanged from .30.

## Remaining input-latency diagnostics

The 50 ms read-gap/completion log and the bounded asynchronous file logger
remain enabled. These are custom investigation facilities, not required
Precision Touchpad input functionality. A log line is not independently a
measurement of physical input-to-cursor latency.

Windows provides standard WPP/ETW tracing and IFR. IFR can keep recent
messages in a memory circular buffer throughout the driver's lifetime,
without a separate capture session. The present text-file logger is not an
IFR implementation. The user's request did not remove or redesign logging.

References:
- https://learn.microsoft.com/en-us/windows-hardware/drivers/wdf/using-wpp-software-tracing-in-kmdf-and-umdf-2-drivers
- https://learn.microsoft.com/en-us/windows-hardware/drivers/devtest/using-wpp-recorder

## Verification

Completed checks: removal of all four identifiers from driver sources,
unchanged contact core / priority INF / HID descriptor / logger, existing
C tests for contact lifetime and queue/frame boundaries, replay of 3,836
packets (3,626 complete frames, zero discarded, maximum three tip-down
contacts), EWDK Release x64 build and signed DLL/catalog verification.

See the release notes for installation verification. The earlier successful
physical one-finger / Win+Tab / three-finger test applies to .30. No new
physical or long-term user test of .31 is claimed.
