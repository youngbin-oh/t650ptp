/*
 * T650Ptp - UMDF2 HID miniport exposing a Windows Precision Touchpad
 * driven by a Logitech T650 connected through a Unifying (DJ) receiver.
 *
 * Report plumbing:
 *   raw T650 finger events -> BuildPtpReport -> LatestReport ->
 *   pending IOCTL_HID_READ_REPORT requests on ManualQueue.
 *   A vendor output report (RID_VENDOR) can also inject a complete
 *   PTP input report, for bring-up/debug via user tools.
 */
#include <windows.h>
#include <wdf.h>
#include <hidport.h>
#include <hidsdi.h>
#include <initguid.h>
#include "device.h"
#include "log.h"

/* ------------------------------------------------------------------ */
/* entry points                                                        */
/* ------------------------------------------------------------------ */

BOOL WINAPI
DllMain(_In_ HINSTANCE inst, _In_ DWORD reason, _In_opt_ PVOID reserved)
{
    UNREFERENCED_PARAMETER(inst);
    UNREFERENCED_PARAMETER(reserved);
    if (reason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(inst);
    return TRUE;
}

DRIVER_INITIALIZE DriverEntry;

NTSTATUS
DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    NTSTATUS status;
    WDF_DRIVER_CONFIG config;

    WDF_DRIVER_CONFIG_INIT(&config, EvtDeviceAdd);
    status = WdfDriverCreate(DriverObject, RegistryPath,
                             WDF_NO_OBJECT_ATTRIBUTES, &config,
                             WDF_NO_HANDLE);
    T650Log(L"WdfDriverCreate status=0x%08x", status);
    return status;
}

/* ------------------------------------------------------------------ */
/* report building                                                     */
/* ------------------------------------------------------------------ */

/*
 * contacts[].Y is T650-raw (origin lower-left). Flip Y and pack into
 * the 50-byte RID_TOUCH_INPUT report:
 *   [0] id
 *   per slot (9B): [0]=flags conf|tip<<1 ; [1:4] contact id u32 le ;
 *                  [5:6] X le ; [7:8] Y le
 *   [46:47] scantime le (100us) ; [48] count ; [49] buttons
 * Stable slot assignment keeps per-finger identity across frames.
 */
VOID
BuildPtpReport(_In_ PDEVICE_CONTEXT ctx,
               _In_reads_opt_(Count) PHIDPP_RAW_FINGER contacts,
               _In_ UCHAR Count, _In_ UCHAR Button)
{
    UCHAR buf[PTP_INPUT_REPORT_LEN];
    static UCHAR  slotOwner[PTP_MAX_CONTACTS];  /* finger id per slot, 0=free */
    static UCHAR  slotHold[PTP_MAX_CONTACTS];   /* releasable flag for a vanished fid */
    static USHORT slotX[PTP_MAX_CONTACTS], slotY[PTP_MAX_CONTACTS];
    static ULONG  slotCid[PTP_MAX_CONTACTS];    /* reported Contact Identifier */
    static ULONG  nextCid = 1;                  /* fresh id per new contact */
    static DWORD  slotSeenTick[PTP_MAX_CONTACTS]; /* GetTickCount of last frame containing the fid */
    UCHAR seen[PTP_MAX_CONTACTS] = {0};
    UCHAR i, active = 0, out = 0;
    int s;
    USHORT scanTime;
    DWORD now = GetTickCount();

#define SLOT_HOLD_FRAMES 1
#define SLOT_GRACE_MS    80   /* absent <80ms = flicker, not a lift */

    /* slot assignment, emission and fifo share ReportLock: the reader
     * callback and the release watchdog both reach the static slot
     * state and an unlocked read/modify there produced phantom and
     * dropped contacts on some machines */
    EnterCriticalSection(&ctx->ReportLock);

    /* assign/keep a stable slot per finger id */
    for (i = 0; i < Count; i++) {
        UCHAR fid = contacts[i].FingerId;
        int steal = -1;
        DWORD stealElapsed = 0;
        for (s = 0; s < PTP_MAX_CONTACTS; s++)
            if (slotOwner[s] == fid)
                break;
        if (s >= PTP_MAX_CONTACTS) {
            /* the frame's id set changed: prefer stealing the oldest
             * grace-held slot whose owner vanished over opening a fresh
             * slot, or a held ghost and a new slot report one extra
             * contact for the whole grace window (observed phantom 5th
             * contact out of a 3-finger gesture) */
            int t;
            for (s = 0; s < PTP_MAX_CONTACTS; s++) {
                UCHAR o = slotOwner[s];
                int gone = 1;
                if (!o) continue;
                for (t = 0; t < Count; t++)
                    if (contacts[t].FingerId == o) { gone = 0; break; }
                if (gone && slotHold[s] > 0 &&
                    now - slotSeenTick[s] < SLOT_GRACE_MS &&
                    (steal < 0 || now - slotSeenTick[s] > stealElapsed)) {
                    steal = s; stealElapsed = now - slotSeenTick[s];
                }
            }
            if (steal >= 0) {
                s = steal;
                slotOwner[s] = fid;    /* keep slotCid: continuity */
            } else {
                for (s = 0; s < PTP_MAX_CONTACTS; s++)
                    if (!slotOwner[s]) {
                        slotOwner[s] = fid;
                        /* never reuse a Contact Identifier across separate
                         * touches - Windows merges a re-down of the same id
                         * into the previous contact (cursor jumps, the tap
                         * is not counted), so issue a fresh id each time */
                        slotCid[s] = nextCid++;
                        if (nextCid > 0x00FFFFFF) nextCid = 1;
                        break;
                    }
            }
        }
        if (s < PTP_MAX_CONTACTS) {
            seen[s] = 1;
            slotHold[s] = SLOT_HOLD_FRAMES;
            slotSeenTick[s] = now;
        }
    }

    /* Release is time-based: the pad sporadically emits fingerless or
     * all-invalid packets mid-drag (cursor jumps/gesture resets if those
     * release the contacts), AND trickles empty packets for hundreds of
     * ms after a real lift (a hold counter drained per packet delays the
     * release and kills tap detection). A slot absent for less than
     * SLOT_GRACE_MS keeps reporting tip-down at its last coords; only
     * sustained absence counts as a lift. This single gate covers
     * Count==0 trickle frames, mid-drag flicker, and watchdog-synthesized
     * empty frames after RF gaps alike. */

    memset(buf, 0, sizeof(buf));
    buf[0] = RID_TOUCH_INPUT;

    /* Compact layout: live contacts always fill positions 0..n-1, each
     * keeping its owner-slot Contact Identifier. Released contacts are
     * emitted once as tip=0 records AND counted in ContactCount for that
     * frame - the documented release pattern makes the "up" edge visible
     * inside reported data instead of contacts silently vanishing. */
    {
        for (s = 0; s < PTP_MAX_CONTACTS && out < PTP_MAX_CONTACTS; s++) {
            UCHAR *p;
            UCHAR fid = slotOwner[s];
            if (!fid) continue;

            if (seen[s]) {
                for (i = 0; i < Count; i++) {
                    if (contacts[i].FingerId == fid) {
                        USHORT x = contacts[i].X;
                        USHORT y = (USHORT)(T650_Y_LOGICAL_MAX - contacts[i].Y);
                        if (x > T650_X_LOGICAL_MAX) x = T650_X_LOGICAL_MAX;
                        if (y > T650_Y_LOGICAL_MAX) y = T650_Y_LOGICAL_MAX;
                        p = buf + 1 + out * PTP_CONTACT_LEN;
                        p[0] = 0x03;                    /* conf+tip */
                        *(ULONG *)(p + 1) = slotCid[s];
                        p[5] = (UCHAR)(x & 0xFF);
                        p[6] = (UCHAR)(x >> 8);
                        p[7] = (UCHAR)(y & 0xFF);
                        p[8] = (UCHAR)(y >> 8);
                        slotX[s] = x; slotY[s] = y;
                        out++; active++;
                        break;
                    }
                }
            } else {
                /* absent this frame */
                if (slotHold[s] > 0 && now - slotSeenTick[s] < SLOT_GRACE_MS) {
                    /* grace window: keep it down at last coords so the
                     * id survives and gestures do not reset */
                    p = buf + 1 + out * PTP_CONTACT_LEN;
                    p[0] = 0x03;
                    *(ULONG *)(p + 1) = slotCid[s];
                    p[5] = (UCHAR)(slotX[s] & 0xFF);
                    p[6] = (UCHAR)(slotX[s] >> 8);
                    p[7] = (UCHAR)(slotY[s] & 0xFF);
                    p[8] = (UCHAR)(slotY[s] >> 8);
                    out++; active++;
                } else {
                    slotHold[s] = 0;   /* sustained absence = real lift */
                }
            }
        }
        /* one-shot release records for slots that just expired */
        for (s = 0; s < PTP_MAX_CONTACTS && out < PTP_MAX_CONTACTS; s++) {
            UCHAR *p;
            if (!slotOwner[s] || seen[s] || slotHold[s] > 0) continue;
            p = buf + 1 + out * PTP_CONTACT_LEN;
            p[0] = 0x01;                     /* conf=1, tip=0: released id */
            *(ULONG *)(p + 1) = slotCid[s];
            p[5] = (UCHAR)(slotX[s] & 0xFF);
            p[6] = (UCHAR)(slotX[s] >> 8);
            p[7] = (UCHAR)(slotY[s] & 0xFF);
            p[8] = (UCHAR)(slotY[s] >> 8);
            slotOwner[s] = 0;
            out++;
        }
    }

    {
        LARGE_INTEGER qpc;
        QueryPerformanceCounter(&qpc);
        if (ctx->PerfFreq.QuadPart == 0)
            QueryPerformanceFrequency(&ctx->PerfFreq);
        if (ctx->PerfFreq.QuadPart)
            scanTime = (USHORT)((qpc.QuadPart * 10000 /
                                 ctx->PerfFreq.QuadPart) & 0xFFFF);
        else
            scanTime = 0;
    }
    buf[1 + PTP_MAX_CONTACTS * PTP_CONTACT_LEN] = (UCHAR)(scanTime & 0xFF);
    buf[1 + PTP_MAX_CONTACTS * PTP_CONTACT_LEN + 1] = (UCHAR)(scanTime >> 8);
    buf[1 + PTP_MAX_CONTACTS * PTP_CONTACT_LEN + 2] = out;
    buf[1 + PTP_MAX_CONTACTS * PTP_CONTACT_LEN + 3] = Button;

    /* enqueue - state always reflects the newest built report.
     * On overflow drop the OLDEST queued report: contacts absent from
     * a later frame are released anyway, so losing an old frame cannot
     * wedge a stuck contact the way losing a fresh release can. */
    memcpy(ctx->LatestReport, buf, sizeof(buf));
    ctx->HaveLatest = TRUE;
    ctx->LastFrameTick = GetTickCount();
    ctx->ContactsDown = (active > 0);
    ctx->LastButton = Button;
    if (ctx->FifoCount == PTP_FIFO_SIZE) {
        static ULONG drops;
        if (++drops % 64 == 1)
            T650Log(L"fifo overflow - dropping oldest (%lu total)", drops);
        ctx->FifoHead = (UCHAR)((ctx->FifoHead + 1) & PTP_FIFO_MASK);
        ctx->FifoCount--;
    }
    memcpy(ctx->ReportFifo[(ctx->FifoHead + ctx->FifoCount) & PTP_FIFO_MASK],
           buf, sizeof(buf));
    ctx->FifoCount++;

    /* log only state transitions (down/up/count/button) - quiet enough
     * to keep on always, enough to replay what Windows received */
    {
        static UCHAR lastTips, lastCnt, lastBtn;
        static ULONG  motion;
        UCHAR tips = 0;
        int t;
        for (t = 0; t < PTP_MAX_CONTACTS; t++)
            if (buf[1 + t * PTP_CONTACT_LEN] & 0x02) tips |= (1 << t);
        if (tips != lastTips || active != lastCnt || Button != lastBtn) {
            T650Log(L"tx cnt=%u tips=%02x btn=%u | s0=(%u,%u) s1=(%u,%u)",
                    active, tips, Button,
                    (USHORT)(buf[6] | (buf[7] << 8)),
                    (USHORT)(buf[8] | (buf[9] << 8)),
                    (USHORT)(buf[15] | (buf[16] << 8)),
                    (USHORT)(buf[17] | (buf[18] << 8)));
            lastTips = tips; lastCnt = active; lastBtn = Button;
            motion = 0;
        } else if ((++motion % 200) == 1 && tips) {
            T650Log(L"tx motion cnt=%u tips=%02x", active, tips);
        }
    }
    LeaveCriticalSection(&ctx->ReportLock);
}

/* copy bytes into a request's output buffer (METHOD_NEITHER+Copy safe) */
static NTSTATUS
RequestCopyFromBuffer(_In_ WDFREQUEST Request, _In_ PVOID SourceBuffer,
                      _In_ size_t NumBytesToCopyFrom)
{
    NTSTATUS  status;
    WDFMEMORY memory;
    size_t    outputBufferLength;

    status = WdfRequestRetrieveOutputMemory(Request, &memory);
    if (!NT_SUCCESS(status))
        return status;
    WdfMemoryGetBuffer(memory, &outputBufferLength);
    if (outputBufferLength < NumBytesToCopyFrom)
        return STATUS_INVALID_BUFFER_SIZE;
    status = WdfMemoryCopyFromBuffer(memory, 0, SourceBuffer,
                                     NumBytesToCopyFrom);
    if (NT_SUCCESS(status))
        WdfRequestSetInformation(Request, NumBytesToCopyFrom);
    return status;
}

/* pop queued reports into pending READ_REPORTs, oldest first */
static VOID
DrainManualQueue(_In_ PDEVICE_CONTEXT ctx)
{
    NTSTATUS status;
    WDFREQUEST req;
    static ULONG drained;

    for (;;) {
        EnterCriticalSection(&ctx->ReportLock);
        if (ctx->FifoCount == 0) {
            LeaveCriticalSection(&ctx->ReportLock);
            return;  /* leave reads pending until next frame */
        }
        status = WdfIoQueueRetrieveNextRequest(ctx->ManualQueue, &req);
        if (!NT_SUCCESS(status) || req == NULL) {
            LeaveCriticalSection(&ctx->ReportLock);
            return;  /* no pending read; fifo keeps the reports */
        }
        status = RequestCopyFromBuffer(
            req, ctx->ReportFifo[ctx->FifoHead], PTP_INPUT_REPORT_LEN);
        /* track what Windows actually received: the release watchdog
         * must gate on the delivered tip state, not on what we last
         * built - a dropped release otherwise leaves a contact stuck */
        {
            UCHAR *rep = ctx->ReportFifo[ctx->FifoHead];
            UCHAR tips = 0;
            int t;
            for (t = 0; t < PTP_MAX_CONTACTS; t++)
                if (rep[1 + t * PTP_CONTACT_LEN] & 0x02) tips = 1;
            InterlockedExchange(&ctx->VisibleContactsDown, tips);
        }
        ctx->FifoHead = (UCHAR)((ctx->FifoHead + 1) & PTP_FIFO_MASK);
        ctx->FifoCount--;
        LeaveCriticalSection(&ctx->ReportLock);

        if (NT_SUCCESS(status) && (++drained % 400) == 1)
            T650Log(L"report delivered #%lu", drained);
        WdfRequestComplete(req, status);
    }
}

/* ------------------------------------------------------------------ */
/* engine callbacks                                                    */
/* ------------------------------------------------------------------ */

static VOID
OnFrameCb(_In_ PVOID Context,
          _In_reads_opt_(Count) PHIDPP_RAW_FINGER Contacts,
          _In_ UCHAR Count, _In_ UCHAR Button)
{
    PDEVICE_CONTEXT ctx = (PDEVICE_CONTEXT)Context;
    static ULONG frames;
    if (Count && (frames++ % 120) == 0)
        T650Log(L"frame #%lu contacts=%u x=%u y=%u btn=%u", frames,
                Count, Contacts[0].X, Contacts[0].Y, Button);
    BuildPtpReport(ctx, Contacts, Count, Button);
    DrainManualQueue(ctx);
}

static VOID
OnStateCb(_In_ PVOID Context, _In_ BOOLEAN Connected)
{
    PDEVICE_CONTEXT ctx = (PDEVICE_CONTEXT)Context;
    InterlockedExchange(&ctx->Connected, Connected ? 1 : 0);
    InterlockedExchange(&ctx->Streaming, Connected ? 1 : 0);
}

/* The T650 stops sending packets when the last finger lifts, so the
 * final all-up report must be synthesized on stream silence, otherwise
 * Windows sees a contact stuck down forever. When the stream goes quiet
 * while contacts are down, emit empty frames until every slot is up. */
static DWORD WINAPI
ReportWatchdog(_In_ PVOID arg)
{
    PDEVICE_CONTEXT ctx = (PDEVICE_CONTEXT)arg;
    while (WaitForSingleObject(ctx->WatchdogStop, 15) == WAIT_TIMEOUT) {
        /* gate on the last DELIVERED tip state: if a release report
         * was ever lost before delivery, Windows still sees a contact
         * down and only this watchdog can synthesize the all-up */
        if (ctx->Streaming && ctx->VisibleContactsDown &&
            GetTickCount() - ctx->LastFrameTick > 25) {
            /* a multi-packet frame whose eof got lost keeps contacts
             * pending in the engine; deliver that partial frame first
             * so it is not mistaken for a lift */
            if (ctx->Engine && HidppEngineFlushStaleFrame(ctx->Engine, 15))
                continue;
            BuildPtpReport(ctx, NULL, 0, ctx->LastButton);
            DrainManualQueue(ctx);
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* feature/report helpers                                              */
/* ------------------------------------------------------------------ */

static VOID
FillVendorStatus(_In_ PDEVICE_CONTEXT ctx, _Out_writes_(64) UCHAR *buf)
{
    memset(buf, 0, 64);
    buf[0] = RID_VENDOR;
    buf[1] = (UCHAR)ctx->Connected;      /* 0/1 */
    buf[2] = 0x02;                       /* state: 2 = streaming-ready */
    memcpy(buf + 4, "T650PTP", 7);
    /* [16..47] = active receiver instance key (UTF-16), e.g.
     * "7&2641d9f8&1" - lets the installer find WHICH Unifying dongle
     * owns the T650 so only that one's cooked interface is disabled */
    if (ctx->Engine)
        HidppEngineActiveReceiverKey(ctx->Engine, (WCHAR *)(buf + 16), 16);
}

/* PTP HQA certification blob - required by Windows to grant the device
 * Precision Touchpad status; an all-zero blob yields a generic touchpad.
 * Same constant the community drivers carry (from a certified device). */
static const UCHAR G_PtpHqaBlob[256] = {
    0xfc, 0x28, 0xfe, 0x84, 0x40, 0xcb, 0x9a, 0x87,
    0x0d, 0xbe, 0x57, 0x3c, 0xb6, 0x70, 0x09, 0x88,
    0x07, 0x97, 0x2d, 0x2b, 0xe3, 0x38, 0x34, 0xb6,
    0x6c, 0xed, 0xb0, 0xf7, 0xe5, 0x9c, 0xf6, 0xc2,
    0x2e, 0x84, 0x1b, 0xe8, 0xb4, 0x51, 0x78, 0x43,
    0x1f, 0x28, 0x4b, 0x7c, 0x2d, 0x53, 0xaf, 0xfc,
    0x47, 0x70, 0x1b, 0x59, 0x6f, 0x74, 0x43, 0xc4,
    0xf3, 0x47, 0x18, 0x53, 0x1a, 0xa2, 0xa1, 0x71,
    0xc7, 0x95, 0x0e, 0x31, 0x55, 0x21, 0xd3, 0xb5,
    0x1e, 0xe9, 0x0c, 0xba, 0xec, 0xb8, 0x89, 0x19,
    0x3e, 0xb3, 0xaf, 0x75, 0x81, 0x9d, 0x53, 0xb9,
    0x41, 0x57, 0xf4, 0x6d, 0x39, 0x25, 0x29, 0x7c,
    0x87, 0xd9, 0xb4, 0x98, 0x45, 0x7d, 0xa7, 0x26,
    0x9c, 0x65, 0x3b, 0x85, 0x68, 0x89, 0xd7, 0x3b,
    0xbd, 0xff, 0x14, 0x67, 0xf2, 0x2b, 0xf0, 0x2a,
    0x41, 0x54, 0xf0, 0xfd, 0x2c, 0x66, 0x7c, 0xf8,
    0xc0, 0x8f, 0x33, 0x13, 0x03, 0xf1, 0xd3, 0xc1,
    0x0b, 0x89, 0xd9, 0x1b, 0x62, 0xcd, 0x51, 0xb7,
    0x80, 0xb8, 0xaf, 0x3a, 0x10, 0xc1, 0x8a, 0x5b,
    0xe8, 0x8a, 0x56, 0xf0, 0x8c, 0xaa, 0xfa, 0x35,
    0xe9, 0x42, 0xc4, 0xd8, 0x55, 0xc3, 0x38, 0xcc,
    0x2b, 0x53, 0x5c, 0x69, 0x52, 0xd5, 0xc8, 0x73,
    0x02, 0x38, 0x7c, 0x73, 0xb6, 0x41, 0xe7, 0xff,
    0x05, 0xd8, 0x2b, 0x79, 0x9a, 0xe2, 0x34, 0x60,
    0x8f, 0xa3, 0x32, 0x1f, 0x09, 0x78, 0x62, 0xbc,
    0x80, 0xe3, 0x0f, 0xbd, 0x65, 0x20, 0x08, 0x13,
    0xc1, 0xe2, 0xee, 0x53, 0x2d, 0x86, 0x7e, 0xa7,
    0x5a, 0xc5, 0xd3, 0x7d, 0x98, 0xbe, 0x31, 0x48,
    0x1f, 0xfb, 0xda, 0xaf, 0xa2, 0xa8, 0x6a, 0x89,
    0xd6, 0xbf, 0xf2, 0xd3, 0x32, 0x2a, 0x9a, 0xe4,
    0xcf, 0x17, 0xb7, 0xb8, 0xf4, 0xe1, 0x33, 0x08,
    0x24, 0x8b, 0xc4, 0x43, 0xa5, 0xe5, 0x24, 0xc2
};

static NTSTATUS
HandleGetFeature(_In_ PDEVICE_CONTEXT ctx, _In_ HID_XFER_PACKET *pkt)
{
    T650Log(L"GetFeature rid=%u buflen=%u", pkt->reportId, pkt->reportBufferLen);
    switch (pkt->reportId) {
    case RID_MAXCOUNT:
        if (pkt->reportBufferLen < 3) return STATUS_BUFFER_TOO_SMALL;
        pkt->reportBuffer[0] = RID_MAXCOUNT;
        pkt->reportBuffer[1] = (UCHAR)(PTP_MAX_CONTACTS | (0 << 4));
        pkt->reportBuffer[2] = 0;
        return STATUS_SUCCESS;
    case RID_INPUTMODE:
        if (pkt->reportBufferLen < 2) return STATUS_BUFFER_TOO_SMALL;
        pkt->reportBuffer[0] = RID_INPUTMODE;
        pkt->reportBuffer[1] = ctx->InputMode;
        return STATUS_SUCCESS;
    case RID_SWITCHES:
        if (pkt->reportBufferLen < 2) return STATUS_BUFFER_TOO_SMALL;
        pkt->reportBuffer[0] = RID_SWITCHES;
        pkt->reportBuffer[1] = ctx->SwitchState;
        return STATUS_SUCCESS;
    case RID_PTPHQA:
        memset(pkt->reportBuffer, 0, pkt->reportBufferLen);
        pkt->reportBuffer[0] = RID_PTPHQA;
        if (pkt->reportBufferLen > 1) {
            ULONG n = pkt->reportBufferLen - 1;
            if (n > sizeof(G_PtpHqaBlob)) n = sizeof(G_PtpHqaBlob);
            memcpy(pkt->reportBuffer + 1, G_PtpHqaBlob, n);
        }
        return STATUS_SUCCESS;
    case RID_VENDOR:
        if (pkt->reportBufferLen < 64) return STATUS_BUFFER_TOO_SMALL;
        FillVendorStatus(ctx, pkt->reportBuffer);
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_DEVICE_REQUEST;
}

static NTSTATUS
HandleSetFeature(_In_ PDEVICE_CONTEXT ctx, _In_ HID_XFER_PACKET *pkt)
{
    T650Log(L"SetFeature rid=%u len=%u b1=%02x", pkt->reportId,
            pkt->reportBufferLen,
            pkt->reportBufferLen > 1 ? pkt->reportBuffer[1] : 0xEE);
    switch (pkt->reportId) {
    case RID_INPUTMODE:
        if (pkt->reportBufferLen < 2) return STATUS_BUFFER_TOO_SMALL;
        ctx->InputMode = pkt->reportBuffer[1];
        return STATUS_SUCCESS;
    case RID_SWITCHES:
        if (pkt->reportBufferLen < 2) return STATUS_BUFFER_TOO_SMALL;
        ctx->SwitchState = pkt->reportBuffer[1];
        return STATUS_SUCCESS;
    case RID_PTPHQA:
        return STATUS_SUCCESS;  /* ignore */
    case RID_VENDOR:
        if (pkt->reportBufferLen >= 2 && pkt->reportBuffer[1] == 0x01 &&
            pkt->reportBufferLen >= 2 + PTP_INPUT_REPORT_LEN) {
            /* feeder injection: bytes 2..31 carry a full PTP input report */
            EnterCriticalSection(&ctx->ReportLock);
            memcpy(ctx->LatestReport, pkt->reportBuffer + 2,
                   PTP_INPUT_REPORT_LEN);
            ctx->HaveLatest = TRUE;
            if (ctx->FifoCount == PTP_FIFO_SIZE) {
                ctx->FifoHead = (UCHAR)((ctx->FifoHead + 1) & PTP_FIFO_MASK);
                ctx->FifoCount--;
            }
            memcpy(ctx->ReportFifo[(ctx->FifoHead + ctx->FifoCount) & PTP_FIFO_MASK],
                   pkt->reportBuffer + 2, PTP_INPUT_REPORT_LEN);
            ctx->FifoCount++;
            LeaveCriticalSection(&ctx->ReportLock);
            DrainManualQueue(ctx);
            return STATUS_SUCCESS;
        }
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_DEVICE_REQUEST;
}

/* ------------------------------------------------------------------ */
/* WDF callbacks                                                       */
/* ------------------------------------------------------------------ */

NTSTATUS
EvtDeviceAdd(_In_ WDFDRIVER Driver, _Inout_ PWDFDEVICE_INIT DeviceInit)
{
    NTSTATUS status;
    WDFDEVICE device;
    PDEVICE_CONTEXT ctx;
    WDF_OBJECT_ATTRIBUTES attr;
    WDF_IO_QUEUE_CONFIG qcfg, mcfg;
    WDFQUEUE defq;
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;

    UNREFERENCED_PARAMETER(Driver);

    WdfFdoInitSetFilter(DeviceInit);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDeviceD0Entry = EvtDeviceD0Entry;
    pnp.EvtDeviceD0Exit = EvtDeviceD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnp);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, DEVICE_CONTEXT);
    attr.EvtCleanupCallback = NULL;
    status = WdfDeviceCreate(&DeviceInit, &attr, &device);
    if (!NT_SUCCESS(status))
        return status;

    ctx = GetDeviceContext(device);
    ctx->InputMode = 3;
    ctx->SwitchState = 0x03;
    ctx->HaveLatest = FALSE;
    InitializeCriticalSection(&ctx->ReportLock);
    QueryPerformanceFrequency(&ctx->PerfFreq);

    /* default queue: all IOCTLs */
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qcfg,
                                           WdfIoQueueDispatchParallel);
    qcfg.EvtIoDeviceControl = EvtIoDeviceControl;
    status = WdfIoQueueCreate(device, &qcfg, WDF_NO_OBJECT_ATTRIBUTES,
                              &defq);
    if (!NT_SUCCESS(status))
        return status;

    /* manual queue: READ_REPORT requests pend until a frame arrives */
    WDF_IO_QUEUE_CONFIG_INIT(&mcfg, WdfIoQueueDispatchManual);
    mcfg.EvtIoStop = EvtIoStop;
    status = WdfIoQueueCreate(device, &mcfg, WDF_NO_OBJECT_ATTRIBUTES,
                              &ctx->ManualQueue);
    if (!NT_SUCCESS(status))
        return status;

    status = HidppEngineCreate(&ctx->Engine, OnFrameCb, OnStateCb, ctx);

    ctx->WatchdogStop = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (ctx->WatchdogStop)
        ctx->Watchdog = CreateThread(NULL, 0, ReportWatchdog, ctx, 0, NULL);
    T650Log(L"EvtDeviceAdd done status=0x%08x", status);
    return status;
}

NTSTATUS
EvtDeviceD0Entry(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE Prev)
{
    PDEVICE_CONTEXT ctx = GetDeviceContext(Device);
    UNREFERENCED_PARAMETER(Prev);
    T650Log(L"D0Entry prev=%d", Prev);
    if (ctx->WatchdogStop && !ctx->Watchdog)
        ctx->Watchdog = CreateThread(NULL, 0, ReportWatchdog, ctx, 0, NULL);
    HidppEngineStart(ctx->Engine);
    return STATUS_SUCCESS;
}

NTSTATUS
EvtDeviceD0Exit(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE Target)
{
    PDEVICE_CONTEXT ctx = GetDeviceContext(Device);
    UNREFERENCED_PARAMETER(Target);
    HidppEngineStop(ctx->Engine);
    if (ctx->WatchdogStop) {
        SetEvent(ctx->WatchdogStop);
        if (ctx->Watchdog) {
            WaitForSingleObject(ctx->Watchdog, 2000);
            CloseHandle(ctx->Watchdog);
            ctx->Watchdog = NULL;
        }
        ResetEvent(ctx->WatchdogStop);
    }
    WdfIoQueuePurge(ctx->ManualQueue, WDF_NO_EVENT_CALLBACK, NULL);
    EnterCriticalSection(&ctx->ReportLock);
    ctx->FifoHead = ctx->FifoCount = 0;
    ctx->HaveLatest = FALSE;
    LeaveCriticalSection(&ctx->ReportLock);
    return STATUS_SUCCESS;
}

VOID
EvtIoStop(_In_ WDFQUEUE Queue, _In_ WDFREQUEST Request,
          _In_ ULONG ActionFlags)
{
    UNREFERENCED_PARAMETER(Queue);
    UNREFERENCED_PARAMETER(ActionFlags);
    WdfRequestComplete(Request, STATUS_CANCELLED);
}

/* ------------------------------------------------------------------ */
/* IOCTL dispatch                                                      */
/* ------------------------------------------------------------------ */

static NTSTATUS
GetStringId(_In_ WDFREQUEST Request, _Out_ ULONG *StringId,
            _Out_ ULONG *LanguageId)
{
    /* UMDF: mshidumdf passes the string id/index via input buffer */
    NTSTATUS status;
    WDFMEMORY inputMemory;
    size_t len;
    PVOID inputBuffer;

    status = WdfRequestRetrieveInputMemory(Request, &inputMemory);
    if (!NT_SUCCESS(status))
        return status;
    inputBuffer = WdfMemoryGetBuffer(inputMemory, &len);
    if (len < sizeof(ULONG))
        return STATUS_INVALID_BUFFER_SIZE;
    *StringId = (*(PULONG)inputBuffer) & 0x0ffff;
    *LanguageId = (*(PULONG)inputBuffer) >> 16;
    return STATUS_SUCCESS;
}

static NTSTATUS
HandleGetString(_In_ WDFREQUEST Request)
{
    static const WCHAR product[] = L"T650 Precision Touchpad";
    static const WCHAR mfr[] = L"Logitech (T650Ptp)";
    ULONG id, lang;
    NTSTATUS status = GetStringId(Request, &id, &lang);
    UNREFERENCED_PARAMETER(lang);
    if (!NT_SUCCESS(status))
        return status;
    switch (id) {
    case HID_STRING_ID_IMANUFACTURER:
        return RequestCopyFromBuffer(Request, (PVOID)mfr, sizeof(mfr));
    case HID_STRING_ID_IPRODUCT:
        return RequestCopyFromBuffer(Request, (PVOID)product, sizeof(product));
    case HID_STRING_ID_ISERIALNUMBER:
        return RequestCopyFromBuffer(Request, (PVOID)L"T650-0001",
                                   sizeof(L"T650-0001"));
    }
    return STATUS_INVALID_PARAMETER;
}

VOID
EvtIoDeviceControl(_In_ WDFQUEUE Queue, _In_ WDFREQUEST Request,
                   _In_ size_t OutputBufferLength,
                   _In_ size_t InputBufferLength,
                   _In_ ULONG IoControlCode)
{
    NTSTATUS status = STATUS_SUCCESS;
    BOOLEAN completeRequest = TRUE;
    WDFDEVICE device = WdfIoQueueGetDevice(Queue);
    PDEVICE_CONTEXT ctx = GetDeviceContext(device);
    HID_XFER_PACKET pkt;

    UNREFERENCED_PARAMETER(OutputBufferLength);
    UNREFERENCED_PARAMETER(InputBufferLength);

    switch (IoControlCode) {

    case IOCTL_HID_GET_DEVICE_DESCRIPTOR: {   /* METHOD_NEITHER */
        HID_DESCRIPTOR d;
        memset(&d, 0, sizeof(d));
        d.bLength = sizeof(HID_DESCRIPTOR);
        d.bDescriptorType = HID_HID_DESCRIPTOR_TYPE;
        d.bcdHID = HID_REVISION;
        d.bCountry = 0;
        d.bNumDescriptors = 1;
        d.DescriptorList[0].bReportType = HID_REPORT_DESCRIPTOR_TYPE;
        d.DescriptorList[0].wReportLength = sizeof(G_PtpReportDescriptor);
        status = RequestCopyFromBuffer(Request, &d, sizeof(d));
        break;
    }

    case IOCTL_HID_GET_REPORT_DESCRIPTOR:    /* METHOD_NEITHER */
        status = RequestCopyFromBuffer(Request,
                                       (PVOID)G_PtpReportDescriptor,
                                       sizeof(G_PtpReportDescriptor));
        break;

    case IOCTL_HID_GET_DEVICE_ATTRIBUTES: {  /* METHOD_NEITHER */
        HID_DEVICE_ATTRIBUTES a;
        memset(&a, 0, sizeof(a));
        a.Size = sizeof(a);
        a.VendorID = T650_VID;
        a.ProductID = T650_PID;
        a.VersionNumber = T650_REV;
        status = RequestCopyFromBuffer(Request, &a, sizeof(a));
        break;
    }

    case IOCTL_HID_READ_REPORT:              /* METHOD_NEITHER */
        status = WdfRequestForwardToIoQueue(Request, ctx->ManualQueue);
        completeRequest = !NT_SUCCESS(status);
        break;

    case IOCTL_HID_WRITE_REPORT:             /* METHOD_NEITHER */
    case IOCTL_UMDF_HID_SET_OUTPUT_REPORT:
    case IOCTL_UMDF_HID_SET_FEATURE:
        status = RequestGetHidXferPacket_ToWriteToDevice(Request, &pkt);
        if (NT_SUCCESS(status))
            status = HandleSetFeature(ctx, &pkt);
        break;

    case IOCTL_UMDF_HID_GET_FEATURE:
        status = RequestGetHidXferPacket_ToReadFromDevice(Request, &pkt);
        if (NT_SUCCESS(status)) {
            status = HandleGetFeature(ctx, &pkt);
            if (NT_SUCCESS(status))
                WdfRequestSetInformation(Request, pkt.reportBufferLen);
        }
        break;

    case IOCTL_UMDF_HID_GET_INPUT_REPORT:
        status = RequestGetHidXferPacket_ToReadFromDevice(Request, &pkt);
        if (NT_SUCCESS(status)) {
            if (pkt.reportId != RID_TOUCH_INPUT) {
                status = STATUS_INVALID_PARAMETER;
            } else if (pkt.reportBufferLen < PTP_INPUT_REPORT_LEN) {
                status = STATUS_BUFFER_TOO_SMALL;
            } else {
                EnterCriticalSection(&ctx->ReportLock);
                if (ctx->HaveLatest)
                    memcpy(pkt.reportBuffer, ctx->LatestReport,
                           PTP_INPUT_REPORT_LEN);
                else
                    memset(pkt.reportBuffer, 0, PTP_INPUT_REPORT_LEN);
                pkt.reportBuffer[0] = RID_TOUCH_INPUT;
                LeaveCriticalSection(&ctx->ReportLock);
                WdfRequestSetInformation(Request, PTP_INPUT_REPORT_LEN);
            }
        }
        break;

    case IOCTL_HID_GET_STRING:               /* METHOD_NEITHER */
        status = HandleGetString(Request);
        break;

    case IOCTL_HID_GET_INDEXED_STRING: {     /* METHOD_OUT_DIRECT */
        ULONG id, lang;
        status = GetStringId(Request, &id, &lang);
        UNREFERENCED_PARAMETER(lang);
        if (NT_SUCCESS(status)) {
            static const WCHAR name[] = L"T650 Precision Touchpad";
            status = RequestCopyFromBuffer(Request, (PVOID)name, sizeof(name));
        }
        break;
    }

    default:
        T650Log(L"unhandled ioctl 0x%08x", IoControlCode);
        status = STATUS_NOT_IMPLEMENTED;
        break;
    }

    if (completeRequest)
        WdfRequestComplete(Request, status);
}
