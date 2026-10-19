# T650Ptp — Logitech T650 as a Windows Precision Touchpad

## Current source: 1.0.0.31 cleanup; verified functional baseline: 1.0.0.30

Version 1.0.0.31 removes only the unused `HidppEngineFlushStaleFrame`
declaration/function and the `LastCompletionTick`, `VisibleContactsDown`,
and `MaxCompletionMs` fields and their assignments. Host priority, contact
processing and active latency diagnostics are unchanged. The .30 user
test below is historical evidence, not a new physical test of .31.

The affected-PC user confirmed normal operation on 2026-10-19. See
`docs/local-1.0.0.30.md` and `docs/code-scope-1.0.0.30.md` for current
implementation, verification and limits. The only functional .29 -> .30
change was `UmdfHostPriority=PriorityHigh`. Preserve the verified binary
for rollback; a future runtime change needs a new DriverVer.

The older investigation notes below are historical. In particular,
grace-held contacts, slot stealing, partial stale-frame emission, the
25 ms silence release and the stated zero HQA blob are no longer the
current implementation. The current core emits explicit releases,
assembles coherent complete frames and preserves queued transitions.

## Goal
Make a Logitech T650 (connected via Unifying receiver VID_046D&PID_C52B)
appear to Windows 11 as a native Precision Touchpad (like the ERGO/Alps
VID_044E&PID_1218 reference device), with cursor + multi-touch + gestures.

## Architecture
`driver/` = UMDF 2 HID miniport (single DLL, no separate service):
- Presents a PTP HID report descriptor (5 contacts + config + vendor TLC)
- Talks HID++ over the receiver's DJ collections in user mode
- Converts T650 raw frames (feature 0x6100, index 0x0F on this unit)
  into PTP input reports
- Vendor collection (0xFF42, RID 6) accepts injected reports for testing
  (`probe/feeder.py`)

## Key protocol facts (verified by probe/hidpp.py + capture.py)
- Receiver splits channels by report size:
  MI_02 Col01 = 7B short (RAP, id 0x10); Col02 = 20B long (FAP, 0x11);
  Col03 = 32B vlong (0x12)
- T650 at paired-device index 4, "Rechargeable Touchpad T650", HID++ 2.0
- Raw info: 2832x2364 @600dpi, maxcontacts=10, origin=lower-left (flip Y)
- Enable: FAP feat 0x0F func 0x02 param 0x05 (raw on + enhanced)
- Frame: two 7B finger records + flags; finger id = nibble of b[6],
  status = b[2]>>6, X = ((b0&0x3F)<<8)|b1, Y = ((b2&0x3F)<<8)|b3

## Files
- driver/descriptor.h  - PTP report descriptor (MS sample-derived)
- driver/device.c      - WDF entry, IOCTL dispatch, report plumbing
- driver/hidpp.c       - receiver channels, transactions, frame decode
- driver/util.c        - HID_XFER_PACKET helpers (MS vhidmini2 sample)
- driver/T650Ptp.inx   - root-enumerated HIDClass UMDF driver INF
- driver/T650Ptp.vcxproj - WindowsUserModeDriver10.0 project (x64)
- probe/hidpp.py, capture.py - validated Python protocol reference
- probe/feeder.py      - vendor-TLC injector (test cursor without T650)
- build.ps1            - mounts EWDK, msbuild, inf2cat, self-sign
- install.ps1          - trusts cert, pnputil add-driver/add-device
- uninstall.ps1        - removes device node + driver package

## Build prerequisites
- EWDK ISO at tools/ewdk.iso (auto-download; ~19.8 GB)
- OR: VS Build Tools + SDK + WDK

## Install notes (VERIFIED on this machine)
- Secure Boot ON + self-signed cert in LocalMachine Root+TrustedPublisher
  is SUFFICIENT: UMDF dll is not covered by kernel CI; package installed
  and loaded with SB on, no testsigning. -TestSigning flag kept as fallback.
- Root devnode: SetupDiCreateDeviceInfo needs the instance name "T650Ptp"
  (NOT "root\T650Ptp" -> ERROR_INVALID_HWID) + DICD_GENERATE_ID, then
  SetDeviceRegistryProperty HARDWAREID "root\T650Ptp", SetSelectedDevice,
  DIF_REGISTERDEVICE, UpdateDriverForPlugAndPlayDevices.
- LocalService CAN open the receiver's vendor collections (verified).
  MI_00 keyboard and MI_01/col01 collections deny access (err 5) — expected,
  unused. DJ channels live on MI_02 col01/02/03.
- Device paths are lowercase: match vid/pid case-insensitively (StrStrIW).
- Sleeping T650 needs ping timeout ~2.5s (1.2s too short -> init loop).
- Multiple Unifying receivers: DJ channels are grouped per receiver by the
  mi_02 instance string (ReceiverKeyFromPath, between 2nd/3rd '#' in the
  device path). FindTouchpad scans ALL receivers; the one answering ping
  with FEAT_TOUCHPAD_RAW becomes ActiveReceiver and all transactions are
  scoped to it. First-receiver-wins was the v1.0.0.16 bug.
- Vendor status report (RID 9, 64B) exposes the active receiver key as
  UTF-16 at offset 16 -> install.ps1 maps it via the mi_02 devnode's
  parent USB composite to disable ONLY that dongle's MI_01 cooked
  interface. Never disable MI_01 of other receivers.
- install.ps1 must not create a second ROOT\T650PTP node - duplicates
  each bind a driver instance that races on the receiver channels.
  Always check for an existing node first; extras are removed.
- Rebinding a node to a new build: UpdateDriverForPlugAndPlayDevices
  (INSTALLFLAG_FORCE) + pnputil /restart-device is NOT enough -
  wudfhost keeps the old dll mapped. Verify the loaded module hash
  against dist\T650Ptp.dll; if stale, disable node -> Stop-Process the
  wudfhost carrying our dll -> enable node -> re-verify.
- CRITICAL: rebuilding with the SAME DriverVer produces a byte-identical
  INF -> Windows dedupes the package onto the EXISTING DriverStore
  folder and the new dll silently never reaches the device. ALWAYS bump
  <TimeStamp> in the vcxproj before rebuild+install. Verified failure:
  two different 1.0.0.19 binaries, only the first ever loaded.
- Interfaces this installer disables are recorded in
  C:\ProgramData\T650Ptp\cooked-disabled.txt; a later install restores
  recorded interfaces that are no longer the active receiver's
  (receiver re-pairing auto-heals), and uninstall restores the set.
- Log: driver keeps driver.log open (_wfsopen _SH_DENYNO so readers
  aren't blocked), rotates at 8MB into driver.log.old both at init and
  during a session. Per-call fopen/fclose was a real stall source on a
  machine where the log had reached 370MB (write -> stall -> flicker ->
  more transitions -> more writes feedback loop).
- Idle rescan noise: after 3 consecutive failed attaches QuietScans
  suppresses per-channel/per-ping logs (a sleeping pad rescans every
  3s for hours otherwise). Attach success re-enables logging.

## Issue #1 code defects fixed in v1.0.0.24 (from independent reviews)
- ChannelReader must keep exactly ONE read in flight per channel.
  WAIT_TIMEOUT previously looped back to ResetEvent+ReadFile over a
  still-pending overlapped - completions race, packets get lost
  (raw gaps -> false releases). Timeout now just re-waits; stop cancels
  and drains via GetOverlappedResult before exit.
- BuildPtpReport slot statics (slotOwner/slotHold/slotCid/seenTick)
  are reached by BOTH the reader frame callback and ReportWatchdog -
  now serialized under ctx->ReportLock, which also guards the fifo.
- FIFO grew to 64 entries; overflow drops the OLDEST report (contacts
  absent later are released anyway, so an old frame can never wedge a
  contact the way a lost fresh release could). State fields always
  describe the newest built report.
- Watchdog release gate uses VisibleContactsDown = tips actually
  DELIVERED to Windows (set in DrainManualQueue), not what we built -
  a dropped release still gets synthesized into all-up later.
- Slot steal: when the frame's finger-id set changes (e.g. {1,2,3} ->
  {1,2,4}), a new fid reuses the oldest grace-held slot whose owner
  vanished instead of adding a slot - prevents a phantom extra contact
  for the whole grace window (observed cnt=5 out of a 3-finger mix).
- DJ connection events (0x40/41/42) additionally require
  ch->Receiver == ActiveReceiver - another receiver's paired device at
  the same slot index must not reinit our pipeline.

## Known risks / open questions
- Real-finger frames unverified (no physical touch during bring-up).
  Watch driver.log "frame #" lines while touching.
- wudfhost runs as LocalService; receiver access verified.
- T650 raw reports carry 2 finger records per packet; frames may need
  reassembly across packets (EndOfFrame flag, finger_count in byte 15).
- PTP certification blob (RID_PTPHQA) is returned as zeros; functional
  PTP works without it, HLK certification would not.
- Linux hid-logitech-hidpp.c was used as protocol reference only (GPL);
  this driver is a fresh implementation.

## WORKING STATE (v1.0.0.13, 2026-10-03)
All verified on the physical T650: 1-finger move/tap/double-tap/
double-tap-drag/continuous drag, 2-finger scroll + right-click tap,
3/4-finger taps + swipes (Task View etc.), physical clickpad button.

Key lessons from the tap/drag saga:
- Descriptor contact layout MUST be 9B records
  (flags u8 | ContactID u32 | X u16 | Y u16) - packed conf|tip|id bytes
  parse legally but Windows' gesture engine drops them silently.
- Logical/physical ranges must match real geometry (2832x2364 @600dpi)
  or the pointer scale is ~12x too small.
- Windows merges a re-down of the SAME Contact Identifier into the old
  contact -> cursor jumps, taps never count. Always issue a FRESH
  Contact Identifier per new physical touch (nextCid++).
- T650 trickles empty frames after the last lift; each one used to
  drain a hold slot -> releases arrived 300-500ms late -> taps died.
  Release is now purely TIME-based: a slot absent <SLOT_GRACE_MS (80ms)
  keeps reporting tip-down at last coords; sustained absence emits one
  tip=0 record then frees the slot.
- Multi-contact frames span several packets and only emit on their eof
  packet. A lost eof used to stall the emit path -> 25ms silence ->
  watchdog all-up -> release+re-down = cursor flicker, worse with more
  contacts ("worse after gestures"). Fix: partial sets older than
  FRAME_STALE_MS (15ms) flush as their own frame - checked at the top of
  OnRawReport AND from the watchdog via HidppEngineFlushStaleFrame under
  FrameLock. Log line: "eof lost - flushed stale frame".
- DJ connection events (0x40/41/42) on our dev index used to force a
  full ~1s reinit even when the raw stream was alive. Now gated on
  stream health: ignored when raw frames arrived <500ms ago; the 5s
  debounce remains for genuinely dead streams.
- Idle rescan loop was filling the log (~370MB): expected reader deaths
  (err 995 from StopReaders) and per-ping scan detail are now suppressed
  - QuietScans after 3 consecutive failed scans, resets on attach.
- ContactCount includes the one-shot tip=0 release records for that
  frame (documented release edge), then contacts drop out next frame.
- Release watchdog: 15ms poll / 25ms silence -> synthetic all-up.
- Detecting synthesized clicks: WH_MOUSE_LL and fast GetAsyncKeyState
  polling are unreliable; deliver to a real window and watch
  WM_LBUTTONDOWN/UP/DBLCLK.
- Two taps <~200ms apart can be swallowed by Windows' click synthesis;
  natural double-taps (~250ms+) work.
- Injection path (RID_VENDOR report 0x01) pushes raw PTP input reports
  straight into the FIFO - bypasses BuildPtpReport contact tracking.

PTPHQA blob is the fakebob/Apple reference blob (functional, not a real
cert). Package is locally test-signed, not Microsoft-attested.
