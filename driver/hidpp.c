/*
 * HID++/DJ protocol engine for Logitech Unifying receivers (PID C52B).
 * Win32 usermode; runs inside the UMDF driver host process.
 *
 * The receiver splits the HID++ transport across collections by size:
 *   ff00/usage 1 -> 7B  short (RAP) reports, id 0x10
 *   ff00/usage 2 -> 20B long  (FAP) reports, id 0x11
 *   ff00/usage 4 -> 32B vlong       reports, id 0x12 (optional)
 */
#define WIN32_NO_STATUS
#include <windows.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#include <setupapi.h>
#include <shlwapi.h>
#include <hidsdi.h>
#include <hidpi.h>
#include "hidpp.h"
#include "log.h"

#define DJ_VID        0x046D
#define DJ_PID        0xC52B
#define DJ_USAGE_PAGE 0xFF00
#define MAX_CHANNELS  8
#define MAX_RECEIVERS 4

typedef enum { CH_NONE = 0, CH_SHORT, CH_LONG, CH_VLONG } CH_KIND;

typedef struct _DJ_CHANNEL {
    HANDLE     H;
    OVERLAPPED OvR;    /* read  */
    OVERLAPPED OvW;    /* write */
    UCHAR      Buf[64];
    DWORD      ReportLen;
    CH_KIND    Kind;
    DWORD      Index;
    UCHAR      Receiver;  /* index into ReceiverKey[] - which physical dongle */
} DJ_CHANNEL, *PDJ_CHANNEL;

typedef struct _READER_ARG {
    struct _HIDPP_ENGINE *Engine;
    PDJ_CHANNEL           Channel;
} READER_ARG;

struct _HIDPP_ENGINE {
    HIDPP_FRAME_CALLBACK *FrameCb;
    HIDPP_STATE_CALLBACK *StateCb;
    PVOID Context;

    HANDLE StopEvent;
    HANDLE ReinitEvent;
    HANDLE Worker;
    HANDLE Readers[MAX_CHANNELS];
    READER_ARG ReaderArgs[MAX_CHANNELS];

    DJ_CHANNEL Channels[MAX_CHANNELS];
    ULONG ChannelCount;
    WCHAR  ReceiverKey[MAX_RECEIVERS][160];
    ULONG  ReceiverCount;
    int    ActiveReceiver;   /* receiver index the T650 is paired to, -1 none */
    int    PendingRx;        /* receiver a Transact reply is expected on */

    /* synchronous command machinery (init-time only) */
    CRITICAL_SECTION CmdLock;
    HANDLE CmdEvent;
    UCHAR  ExpectKey[3];
    UCHAR  Response[64];
    DWORD  ResponseLen;
    int    ResponseErr;      /* -1 none, 0 ok, >0 hidpp error code */
    BOOLEAN HavePending;

    /* touchpad state */
    UCHAR  DevIndex;
    UCHAR  RawFeatureIndex;
    HIDPP_RAW_INFO RawInfo;
    volatile LONG Streaming;
    volatile LONG ReadersStopping; /* suppress reinit on shutdown deaths */

    /* contact accumulation (indexed by finger id 1..15) */
    PTP_RAW_ASSEMBLER Assembler;
    UCHAR LastButton;
    DWORD LastRawTick;
    DWORD LastEmitCount;    /* contacts in the last emitted frame */
    CRITICAL_SECTION FrameLock;
    int    QuietScans;       /* suppress per-ping scan logs after N fails */
};

#define LOG(...) T650Log(__VA_ARGS__)

/* ------------------------------------------------------------------ */
/* receiver enumeration                                                */
/* ------------------------------------------------------------------ */

static DWORD
ReportLenFor(CH_KIND k)
{
    switch (k) {
    case CH_SHORT: return 7;
    case CH_LONG:  return 20;
    case CH_VLONG: return 32;
    }
    return 0;
}

static CH_KIND
ClassifyChannel(HANDLE h)
{
    PHIDP_PREPARSED_DATA pp = NULL;
    HIDP_CAPS caps;
    CH_KIND k = CH_NONE;

    if (!HidD_GetPreparsedData(h, &pp))
        return CH_NONE;
    if (HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS) {
        if (caps.UsagePage != DJ_USAGE_PAGE) {
            k = CH_NONE;
        } else if (caps.OutputReportByteLength == 7) {
            k = CH_SHORT;
        } else if (caps.OutputReportByteLength == 20) {
            k = CH_LONG;
        } else if (caps.OutputReportByteLength >= 32) {
            k = CH_VLONG;
        }
    }
    HidD_FreePreparsedData(pp);
    return k;
}

/*
 * Receiver identity = the device instance segment of the path, minus the
 * per-collection "&NNNN" suffix:
 *   \\?\HID#VID_046D&PID_C52B&MI_02&Col01#7&2641d9f8&1&0000#{guid}
 *                                        ^-- "7&2641d9f8&1"
 * All ColNN collections of one physical dongle share that prefix; a second
 * dongle gets a different instance id. Returns "" on parse failure.
 */
static VOID
ReceiverKeyFromPath(_In_ PCWSTR Path, _Out_writes_(OutLen) WCHAR *Out,
                    _In_ DWORD OutLen)
{
    const WCHAR *seg, *end;
    WCHAR tmp[160];
    WCHAR *amp;
    DWORD n;

    Out[0] = 0;
    seg = wcschr(Path, L'#');
    if (!seg) return;
    seg = wcschr(seg + 1, L'#');
    if (!seg) return;
    seg++;
    end = wcschr(seg, L'#');
    if (!end) return;
    n = (DWORD)(end - seg);
    if (!n || n >= (DWORD)(sizeof(tmp) / sizeof(tmp[0]))) return;
    memcpy(tmp, seg, n * sizeof(WCHAR));
    tmp[n] = 0;
    amp = wcsrchr(tmp, L'&');      /* strip trailing &NNNN col index */
    if (amp) *amp = 0;
    lstrcpynW(Out, tmp, OutLen);
}

static NTSTATUS
OpenReceivers(PHIDPP_ENGINE e)
{
    HDEVINFO devs;
    GUID hidGuid;
    SP_DEVICE_INTERFACE_DATA ifData;
    DWORD idx;

    e->ChannelCount = 0;
    e->ReceiverCount = 0;
    e->ActiveReceiver = -1;
    HidD_GetHidGuid(&hidGuid);
    devs = SetupDiGetClassDevsW(&hidGuid, NULL, NULL,
                                DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devs == INVALID_HANDLE_VALUE)
        return STATUS_UNSUCCESSFUL;

    for (idx = 0; ; idx++) {
        PSP_DEVICE_INTERFACE_DETAIL_DATA_W detail;
        DWORD need = 0;
        HANDLE h;
        CH_KIND k;

        ifData.cbSize = sizeof(ifData);
        if (!SetupDiEnumDeviceInterfaces(devs, NULL, &hidGuid, idx, &ifData))
            break;
        SetupDiGetDeviceInterfaceDetailW(devs, &ifData, NULL, 0, &need, NULL);
        detail = (PSP_DEVICE_INTERFACE_DETAIL_DATA_W)LocalAlloc(LMEM_FIXED, need);
        if (!detail)
            continue;
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(devs, &ifData, detail, need, NULL, NULL)) {
            LocalFree(detail);
            continue;
        }
        if (StrStrIW(detail->DevicePath, L"vid_046d&pid_c52b") == NULL) {
            LocalFree(detail);
            continue;
        }
        h = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                        OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            /* err 5 on mi_00/mi_01 collections is routine; quiet it once
             * scans keep failing so idle rescan loops don't spam the log */
            if (!e->QuietScans)
                LOG(L"DJ open fail %u %ls", GetLastError(), detail->DevicePath);
            LocalFree(detail);
            continue;
        }
        k = ClassifyChannel(h);
        if (k != CH_NONE && e->ChannelCount < MAX_CHANNELS) {
            WCHAR key[160];
            ULONG rx;
            PDJ_CHANNEL c;
            ReceiverKeyFromPath(detail->DevicePath, key, 160);
            for (rx = 0; rx < e->ReceiverCount; rx++)
                if (wcscmp(key, e->ReceiverKey[rx]) == 0)
                    break;
            if (rx == e->ReceiverCount) {
                if (rx >= MAX_RECEIVERS) { CloseHandle(h); LocalFree(detail); continue; }
                lstrcpynW(e->ReceiverKey[rx], key, 160);
                e->ReceiverCount++;
            }
            c = &e->Channels[e->ChannelCount];
            c->H = h;
            c->Kind = k;
            c->ReportLen = ReportLenFor(k);
            c->Index = e->ChannelCount;
            c->Receiver = (UCHAR)rx;
            c->OvR.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
            c->OvW.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
            e->ChannelCount++;
            if (!e->QuietScans)
                LOG(L"DJ channel rx=%lu kind=%d %ls", rx, k, detail->DevicePath);
        } else {
            CloseHandle(h);
        }
        LocalFree(detail);
    }
    SetupDiDestroyDeviceInfoList(devs);
    return e->ChannelCount ? STATUS_SUCCESS : STATUS_NOT_FOUND;
}

static VOID
CloseReceivers(PHIDPP_ENGINE e)
{
    ULONG i;
    for (i = 0; i < e->ChannelCount; i++) {
        PDJ_CHANNEL c = &e->Channels[i];
        if (c->H) {
            CancelIoEx(c->H, NULL);   /* cancels I/O from all threads */
            CloseHandle(c->H);
            c->H = NULL;
        }
        if (c->OvR.hEvent) {
            CloseHandle(c->OvR.hEvent);
            c->OvR.hEvent = NULL;
        }
        if (c->OvW.hEvent) {
            CloseHandle(c->OvW.hEvent);
            c->OvW.hEvent = NULL;
        }
    }
    e->ChannelCount = 0;
}

/* rx >= 0 selects one receiver's channel; rx < 0 = any receiver */
static PDJ_CHANNEL
ChannelFor(PHIDPP_ENGINE e, UCHAR reportId, int rx)
{
    CH_KIND want = (reportId == HIDPP_RID_SHORT) ? CH_SHORT
                 : (reportId == HIDPP_RID_LONG) ? CH_LONG : CH_VLONG;
    ULONG i;
    for (i = 0; i < e->ChannelCount; i++)
        if (e->Channels[i].Kind == want &&
            (rx < 0 || e->Channels[i].Receiver == (UCHAR)rx))
            return &e->Channels[i];
    return NULL;
}

/* ------------------------------------------------------------------ */
/* transactions (init path, low rate)                                  */
/* ------------------------------------------------------------------ */

/*
 * Send one report; reader threads complete e->Response when a matching
 * reply arrives. Returns bytes copied to Resp (without report id), or
 * negative on timeout/transport err, or -(hidpp errcode).
 */
static int
Transact(PHIDPP_ENGINE e, int rx, const UCHAR *buf, DWORD len,
         UCHAR *Resp, DWORD RespLen, DWORD timeoutMs)
{
    PDJ_CHANNEL ch = ChannelFor(e, buf[0], rx);
    HANDLE wait[2];
    DWORD wr;
    int ret;

    if (!ch || !ch->H)
        return -1;

    EnterCriticalSection(&e->CmdLock);
    e->ExpectKey[0] = buf[1];
    e->ExpectKey[1] = buf[2];
    e->ExpectKey[2] = buf[3];
    e->PendingRx = rx;
    e->ResponseErr = -1;
    e->HavePending = TRUE;
    ResetEvent(e->CmdEvent);
    LeaveCriticalSection(&e->CmdLock);

    ResetEvent(ch->OvW.hEvent);
    if (!WriteFile(ch->H, buf, len, NULL, &ch->OvW)) {
        DWORD err = GetLastError();
        if (err != ERROR_IO_PENDING) {
            e->HavePending = FALSE;
            return -2;
        }
        wait[0] = ch->OvW.hEvent;
        wait[1] = e->StopEvent;
        if (WaitForMultipleObjects(2, wait, FALSE, timeoutMs) != WAIT_OBJECT_0 ||
            !GetOverlappedResult(ch->H, &ch->OvW, &wr, FALSE)) {
            CancelIoEx(ch->H, &ch->OvW);
            GetOverlappedResult(ch->H, &ch->OvW, &wr, TRUE);
            EnterCriticalSection(&e->CmdLock);
            e->HavePending = FALSE;
            LeaveCriticalSection(&e->CmdLock);
            return -2;
        }
    }

    wait[0] = e->CmdEvent;
    wait[1] = e->StopEvent;
    {
        DWORD w = WaitForMultipleObjects(2, wait, FALSE, timeoutMs);
        EnterCriticalSection(&e->CmdLock);
        if (w != WAIT_OBJECT_0) {
            ret = -3;
        } else if (e->ResponseErr > 0) {
            ret = -e->ResponseErr;
        } else {
            DWORD n = min(e->ResponseLen, RespLen);
            memcpy(Resp, e->Response, n);
            ret = (int)n;
        }
        e->HavePending = FALSE;
        LeaveCriticalSection(&e->CmdLock);
    }
    return ret;
}

/* FAP call on the long channel of receiver rx; resp = whole report. */
static int
FapCall(PHIDPP_ENGINE e, int rx, UCHAR dev, UCHAR featIdx, UCHAR func,
        const UCHAR *params, UCHAR nparams, UCHAR *resp, DWORD respLen)
{
    UCHAR buf[HIDPP_LONG_LEN] = {0};
    buf[0] = HIDPP_RID_LONG;
    buf[1] = dev;
    buf[2] = featIdx;
    buf[3] = (func << 4) | HIDPP_SW_ID;
    if (params && nparams)
        memcpy(buf + 4, params, min(nparams, (UCHAR)(HIDPP_LONG_LEN - 4)));
    return Transact(e, rx, buf, HIDPP_LONG_LEN, resp, respLen, 1500);
}

/* bilingual ping (works for RAP receivers and FAP devices) */
static int
Ping(PHIDPP_ENGINE e, int rx, UCHAR dev, UCHAR *resp, DWORD respLen)
{
    UCHAR buf[HIDPP_SHORT_LEN] =
        { HIDPP_RID_SHORT, dev, 0x00, (UCHAR)(0x10 | HIDPP_SW_ID), 0, 0, 0x5A };
    return Transact(e, rx, buf, sizeof(buf), resp, respLen, 2500);
}

/* ------------------------------------------------------------------ */
/* async dispatch: raw touch frames + DJ connect notifications         */
/* ------------------------------------------------------------------ */

static VOID
OnRawReport(PHIDPP_ENGINE e, const UCHAR *p16)
{
    PTP_FINGER list[16];
    unsigned n;
    UCHAR button;
    int result;
    DWORD now = GetTickCount();
    EnterCriticalSection(&e->FrameLock);
    if (!e->Streaming) {
        LeaveCriticalSection(&e->FrameLock);
        return;
    }
    if (e->LastEmitCount && e->LastRawTick && now - e->LastRawTick > 60)
        LOG(L"raw gap %lums previous-count=%lu", now - e->LastRawTick, e->LastEmitCount);
    e->LastRawTick = now;
    result = PtpRawPush(&e->Assembler, p16, list, &n, &button);
    if (result == 1) {
        if (n != e->LastEmitCount || button != e->LastButton)
            LOG(L"raw complete timestamp=%u count=%u button=%u discarded=%lu",
                e->Assembler.timestamp, n, button, e->Assembler.discarded);
        e->LastEmitCount = n; e->LastButton = button;
        e->FrameCb(e->Context, list, (UCHAR)n, button);
    } else if (result < 0) {
        LOG(L"raw incomplete timestamp=%u expected=%u discarded=%lu",
            e->Assembler.timestamp, e->Assembler.expected, e->Assembler.discarded);
    }
    LeaveCriticalSection(&e->FrameLock);
}

/* Partial frames must not be reinterpreted as a complete smaller set.
 * Timestamp changes retire them; transport timeout handles silence. */
BOOLEAN HidppEngineFlushStaleFrame(_In_ PHIDPP_ENGINE e, _In_ DWORD staleMs)
{
    UNREFERENCED_PARAMETER(e); UNREFERENCED_PARAMETER(staleMs);
    return FALSE;
}

static VOID
DispatchAsync(PHIDPP_ENGINE e, PDJ_CHANNEL ch, const UCHAR *r, DWORD len)
{
    static ULONG rpt;
    if (++rpt % 512 == 1)
        LOG(L"rx #%lu rid=%02x dev=%02x sub=%02x", rpt, r[0], r[1], r[2]);
    if (len < 4)
        return;
    /* once attached to one receiver, ignore traffic from other dongles -
     * another receiver's DJ events/raw reports for the same dev index
     * must not touch our pipeline */
    if (e->ActiveReceiver >= 0 && ch->Receiver != (UCHAR)e->ActiveReceiver)
        return;
    if (e->Streaming && len >= HIDPP_LONG_LEN && r[0] == HIDPP_RID_LONG && r[1] == e->DevIndex &&
        r[2] == e->RawFeatureIndex && (r[3] >> 4) == EVT_RAW_XY) {
        OnRawReport(e, r + 4);
        return;
    }
    /* DJ connection notifications arrive on the short channel. Only our
     * own device index matters - other paired devices' link flapping must
     * not restart the pipeline. A full reinit costs ~1s of dead stream,
     * so an event while raw frames are still arriving is noise (link-
     * level reconnect that kept the raw channel alive); only a dead
     * stream actually needs reinit. */
    if (r[2] == 0x41 || r[2] == 0x40 || r[2] == 0x42) {
        /* another receiver can carry a paired device at the same slot
         * index - only OUR receiver's event may reinit the pipeline */
        if (r[1] == e->DevIndex && e->DevIndex &&
            ch->Receiver == (UCHAR)e->ActiveReceiver) {
            static DWORD last;
            DWORD now = GetTickCount();
            LOG(L"DJ connection event %02x dev=%02x", r[2], r[1]);
            if (now - e->LastRawTick < 500)
                return;                       /* stream healthy */
            if (now - last > 5000) {
                last = now;
                SetEvent(e->ReinitEvent);
            }
        }
        return;
    }
}

static DWORD WINAPI
ChannelReader(PVOID arg)
{
    READER_ARG *ra = (READER_ARG *)arg;
    PHIDPP_ENGINE e = ra->Engine;
    PDJ_CHANNEL c = ra->Channel;
    DWORD rd;
    DWORD w;
    BOOL pending = FALSE;
    HANDLE wait[2];

    for (;;) {
        DWORD err;
        if (e->ReadersStopping || WaitForSingleObject(e->StopEvent, 0) == WAIT_OBJECT_0) {
            if (pending) {
                CancelIoEx(c->H, &c->OvR);
                GetOverlappedResult(c->H, &c->OvR, &rd, TRUE);
            }
            goto dead;
        }
        /* exactly ONE read in flight per channel: reissuing ReadFile on
         * the same OVERLAPPED/buffer while a previous one is pending is
         * explicitly forbidden - the late completion races with the new
         * read and silently drops packets (raw gaps -> false releases) */
        if (!pending) {
            ResetEvent(c->OvR.hEvent);
            if (!ReadFile(c->H, c->Buf, c->ReportLen, NULL, &c->OvR)) {
                err = GetLastError();
                if (err != ERROR_IO_PENDING) {
                    if (err == ERROR_DEVICE_NOT_CONNECTED || err == ERROR_INVALID_HANDLE) {
                        if (!e->ReadersStopping)
                            LOG(L"reader kind=%d open dead err=%lu", c->Kind, err);
                        goto dead;
                    }
                    Sleep(20);
                    continue;
                }
                pending = TRUE;
            }
        }
        wait[0] = c->OvR.hEvent;
        wait[1] = e->StopEvent;
        w = WaitForMultipleObjects(2, wait, FALSE, 3000);
        if (w == WAIT_TIMEOUT)
            continue;               /* read still in flight - keep waiting */
        if (w != WAIT_OBJECT_0) {
            /* stopping: cancel the outstanding read and drain it before
             * the channel/overlapped get reused by the next init cycle */
            CancelIoEx(c->H, &c->OvR);
            GetOverlappedResult(c->H, &c->OvR, &rd, TRUE);
            goto dead;
        }
        pending = FALSE;
        if (!GetOverlappedResult(c->H, &c->OvR, &rd, FALSE)) {
            err = GetLastError();
            /* err 995 = aborted by our own StopReaders - expected, quiet;
             * a real channel death still gets logged below */
            if (err != 995 || !e->ReadersStopping)
                LOG(L"reader kind=%d dead err=%lu", c->Kind, err);
            goto dead;
        }
        if (rd < 4)
            continue;

        EnterCriticalSection(&e->CmdLock);
        if (e->HavePending && c->Receiver == (UCHAR)e->PendingRx) {
            int match = c->Buf[1] == e->ExpectKey[0] &&
                        c->Buf[2] == e->ExpectKey[1] &&
                        c->Buf[3] == e->ExpectKey[2];
            int errMatch = rd > 5 && c->Buf[1] == e->ExpectKey[0] &&
                ((c->Buf[2] == 0x8F && c->Buf[3] == e->ExpectKey[1] &&
                  c->Buf[4] == e->ExpectKey[2]) ||
                 (c->Buf[2] == 0xFF && c->Buf[3] == e->ExpectKey[1] &&
                  c->Buf[4] == e->ExpectKey[2]));
            if (match) {
                memcpy(e->Response, c->Buf, rd);
                e->ResponseLen = rd;
                e->ResponseErr = 0;
                SetEvent(e->CmdEvent);
                LeaveCriticalSection(&e->CmdLock);
                continue;
            }
            if (errMatch) {
                memcpy(e->Response, c->Buf, rd);
                e->ResponseLen = rd;
                e->ResponseErr = c->Buf[5];
                SetEvent(e->CmdEvent);
                LeaveCriticalSection(&e->CmdLock);
                continue;
            }
        }
        LeaveCriticalSection(&e->CmdLock);
        DispatchAsync(e, c, c->Buf, rd);
    }
dead:
    /* real channel death -> ask worker to re-init everything.
     * Deaths caused by StopReaders/engine stop are normal and must
     * not re-arm ReinitEvent (self-perpetuating reinit storm). A dead
     * channel on an unused receiver is also not worth a reinit. */
    if ((c->Kind == CH_SHORT || c->Kind == CH_LONG) &&
        (e->ActiveReceiver < 0 || c->Receiver == (UCHAR)e->ActiveReceiver) &&
        !e->ReadersStopping &&
        WaitForSingleObject(e->StopEvent, 0) != WAIT_OBJECT_0) {
        LOG(L"reader kind=%d unexpected death -> reinit", c->Kind);
        SetEvent(e->ReinitEvent);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* T650 setup                                                          */
/* ------------------------------------------------------------------ */

static int
GetFeatureIndex(PHIDPP_ENGINE e, int rx, UCHAR dev, USHORT feature)
{
    UCHAR resp[64] = {0};
    UCHAR prm[2] = { (UCHAR)(feature >> 8), (UCHAR)(feature & 0xFF) };
    int n = FapCall(e, rx, dev, 0x00, FN_GET_FEATURE_IDX, prm, 2, resp, sizeof(resp));
    if (n >= 5)
        return resp[4];
    return 0;
}

static BOOL
GetRawInfo(PHIDPP_ENGINE e, int rx, UCHAR dev, UCHAR fidx)
{
    UCHAR resp[64] = {0};
    UCHAR *p;
    int n = FapCall(e, rx, dev, fidx, FN_RAW_GET_INFO, NULL, 0, resp, sizeof(resp));
    if (n < 20)
        return FALSE;
    p = resp + 4;
    e->RawInfo.XSize = (USHORT)((p[0] << 8) | p[1]);
    e->RawInfo.YSize = (USHORT)((p[2] << 8) | p[3]);
    e->RawInfo.ZRange = p[4];
    e->RawInfo.AreaRange = p[5];
    e->RawInfo.TimestampUnit = p[6];
    e->RawInfo.MaxContacts = p[7];
    e->RawInfo.Origin = p[8];
    e->RawInfo.ResDpi = (USHORT)((p[13] << 8) | p[14]);
    LOG(L"T650 raw info: %ux%u %udpi contacts=%u origin=%u",
        e->RawInfo.XSize, e->RawInfo.YSize, e->RawInfo.ResDpi,
        e->RawInfo.MaxContacts, e->RawInfo.Origin);
    return TRUE;
}

static BOOL
SetRawState(PHIDPP_ENGINE e, int rx, UCHAR dev, UCHAR fidx, BOOL on)
{
    UCHAR resp[64] = {0};
    UCHAR prm[1] = { (UCHAR)((on ? 0x01 : 0x00) | 0x04) };
    int n = FapCall(e, rx, dev, fidx, FN_RAW_SET_STATE, prm, 1, resp, sizeof(resp));
    return n >= 0;
}

/* find the T650 among paired slots on every receiver present;
 * returns device index or 0, and sets e->ActiveReceiver on success */
static UCHAR
FindTouchpad(PHIDPP_ENGINE e)
{
    UCHAR dev;
    UCHAR resp[64];
    ULONG rx;

    for (rx = 0; rx < e->ReceiverCount; rx++) {
        if (!ChannelFor(e, HIDPP_RID_SHORT, (int)rx) ||
            !ChannelFor(e, HIDPP_RID_LONG, (int)rx))
            continue;   /* receiver lacks the command channels */
        if (e->ReceiverCount > 1 && !e->QuietScans)
            LOG(L"scanning receiver %lu", rx);
        for (dev = 1; dev <= 6; dev++) {
            int p;
            memset(resp, 0, sizeof(resp));
            p = Ping(e, (int)rx, dev, resp, sizeof(resp));
            if (p <= 0) {
                if (!e->QuietScans)
                    LOG(L"ping rx%lu dev%u -> %d", rx, dev, p);
                continue;
            }
            if (!e->QuietScans)
                LOG(L"ping rx%lu dev%u ok proto=%u.%u", rx, dev, resp[4], resp[5]);
            /* resp[4..5] = protocol major/minor for FAP echo */
            {
                int fidx = GetFeatureIndex(e, (int)rx, dev, FEAT_TOUCHPAD_RAW);
                if (fidx) {
                    e->DevIndex = dev;
                    e->RawFeatureIndex = (UCHAR)fidx;
                    e->ActiveReceiver = (int)rx;
                    LOG(L"WTP device at rx%lu index %u rawfeat=%u", rx, dev, fidx);
                    return dev;
                }
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* worker thread: connection lifecycle                                 */
/* ------------------------------------------------------------------ */

static VOID
StopReaders(PHIDPP_ENGINE e)
{
    ULONG i;
    InterlockedExchange(&e->ReadersStopping, 1);
    for (i = 0; i < e->ChannelCount; i++) {
        if (e->Channels[i].H)
            CancelIoEx(e->Channels[i].H, NULL);
        if (e->Readers[i]) {
            WaitForSingleObject(e->Readers[i], INFINITE);
            CloseHandle(e->Readers[i]);
            e->Readers[i] = NULL;
        }
    }
    InterlockedExchange(&e->ReadersStopping, 0);
}

static VOID
StartReaders(PHIDPP_ENGINE e)
{
    ULONG i;
    for (i = 0; i < e->ChannelCount; i++) {
        e->ReaderArgs[i].Engine = e;
        e->ReaderArgs[i].Channel = &e->Channels[i];
        e->Readers[i] = CreateThread(NULL, 0, ChannelReader,
                                     &e->ReaderArgs[i], 0, NULL);
    }
}

static DWORD WINAPI
WorkerThread(PVOID arg)
{
    PHIDPP_ENGINE e = (PHIDPP_ENGINE)arg;
    int scanFails = 0;

    while (WaitForSingleObject(e->StopEvent, 0) != WAIT_OBJECT_0) {
        if (OpenReceivers(e) != STATUS_SUCCESS) {
            if (scanFails < 3)
                LOG(L"no DJ channels, retrying");
            scanFails++;
            WaitForSingleObject(e->StopEvent, 3000);
            continue;
        }
        StartReaders(e);

        /* after a few consecutive failed scans the per-ping detail is
         * pure noise (idle pad/unplugged receiver can last for hours) */
        e->QuietScans = (scanFails >= 3);
        e->DevIndex = FindTouchpad(e);
        if (!e->DevIndex || !GetRawInfo(e, e->ActiveReceiver, e->DevIndex, e->RawFeatureIndex)) {
            scanFails++;
            StopReaders(e);
            CloseReceivers(e);
            WaitForSingleObject(e->StopEvent, 3000);
            continue;
        }
        scanFails = 0;
        e->QuietScans = 0;

        EnterCriticalSection(&e->FrameLock);
        memset(&e->Assembler, 0, sizeof(e->Assembler));
        e->LastRawTick = 0;
        e->LastEmitCount = 0;
        LeaveCriticalSection(&e->FrameLock);
        if (!SetRawState(e, e->ActiveReceiver, e->DevIndex, e->RawFeatureIndex, TRUE)) {
            StopReaders(e);
            CloseReceivers(e);
            WaitForSingleObject(e->StopEvent, 3000);
            continue;
        }

        InterlockedExchange(&e->Streaming, 1);
        LOG(L"T650 streaming (rx=%d idx=%u)", e->ActiveReceiver, e->DevIndex);
        if (e->StateCb)
            e->StateCb(e->Context, TRUE);

        /* stay alive until stop or reinit event; the wait also wakes
         * periodically so a silently dead stream gets probed instead of
         * hanging forever: a channel handle can die without the pending
         * read ever completing (observed after a receiver interface
         * re-enumeration: engine sits quiet while every reader waits on
         * a read that never finishes and no reinit ever fires) */
        {
            HANDLE ev[2] = { e->StopEvent, e->ReinitEvent };
            ResetEvent(e->ReinitEvent); /* clear stale signals from setup */
            for (;;) {
                DWORD w = WaitForMultipleObjects(2, ev, FALSE, 30000);
                if (w != WAIT_TIMEOUT)
                    break;              /* stop or reinit */
                if (e->Streaming &&
                    GetTickCount() - e->LastRawTick > 45000) {
                    /* dead stream: an asleep pad answers a ping, a dead
                     * handle does not. Re-arm raw mode first (idempotent -
                     * heals a device that silently dropped raw reporting
                     * over a link flap), then probe the transport */
                    UCHAR resp[64];
                    int ok = SetRawState(e, e->ActiveReceiver, e->DevIndex,
                                         e->RawFeatureIndex, TRUE);
                    int p = Ping(e, e->ActiveReceiver, e->DevIndex,
                                 resp, sizeof(resp));
                    if (p < 0) {
                        Sleep(500);
                        p = Ping(e, e->ActiveReceiver, e->DevIndex,
                                 resp, sizeof(resp));
                    }
                    if (!ok || p < 0) {
                        LOG(L"silent stream, raw re-arm=%d ping=%d - dead channel -> reinit",
                            ok, p);
                        break;      /* teardown path rescans + reopens */
                    }
                    /* alive: give it another quiet window */
                    e->LastRawTick = GetTickCount();
                }
            }
            ResetEvent(e->ReinitEvent);
        }

        InterlockedExchange(&e->Streaming, 0);
        EnterCriticalSection(&e->FrameLock);
        if (e->StateCb)
            e->StateCb(e->Context, FALSE);
        LeaveCriticalSection(&e->FrameLock);
        /* try to leave pad in a clean state */
        SetRawState(e, e->ActiveReceiver, e->DevIndex, e->RawFeatureIndex, FALSE);
        StopReaders(e);
        CloseReceivers(e);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* public API                                                          */
/* ------------------------------------------------------------------ */

NTSTATUS
HidppEngineCreate(_Out_ PHIDPP_ENGINE *Engine,
                  _In_ HIDPP_FRAME_CALLBACK *FrameCb,
                  _In_ HIDPP_STATE_CALLBACK *StateCb,
                  _In_opt_ PVOID Context)
{
    PHIDPP_ENGINE e = (PHIDPP_ENGINE)LocalAlloc(LMEM_FIXED | LMEM_ZEROINIT,
                                              sizeof(*e));
    if (!e)
        return STATUS_INSUFFICIENT_RESOURCES;
    e->FrameCb = FrameCb;
    e->StateCb = StateCb;
    e->Context = Context;
    e->StopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    e->ReinitEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    e->CmdEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    InitializeCriticalSection(&e->CmdLock);
    InitializeCriticalSection(&e->FrameLock);
    *Engine = e;
    return STATUS_SUCCESS;
}

VOID
HidppEngineStart(_In_ PHIDPP_ENGINE Engine)
{
    if (Engine->Worker) return;
    ResetEvent(Engine->StopEvent);
    ResetEvent(Engine->ReinitEvent);
    Engine->Worker = CreateThread(NULL, 0, WorkerThread, Engine, 0, NULL);
}

BOOLEAN
HidppEngineActiveReceiverKey(_In_ PHIDPP_ENGINE Engine,
                             _Out_writes_(OutLen) WCHAR *Out,
                             _In_ DWORD OutLen)
{
    if (!Engine || !Out || !OutLen)
        return FALSE;
    Out[0] = 0;
    if (Engine->ActiveReceiver < 0 ||
        Engine->ActiveReceiver >= (int)Engine->ReceiverCount)
        return FALSE;
    lstrcpynW(Out, Engine->ReceiverKey[Engine->ActiveReceiver], OutLen);
    return Out[0] != 0;
}

VOID
HidppEngineStop(_In_ PHIDPP_ENGINE Engine)
{
    ULONG i;
    SetEvent(Engine->StopEvent);
    SetEvent(Engine->ReinitEvent);
    SetEvent(Engine->CmdEvent);
    /* cancel pending channel I/O so reader/worker waits wake up */
    for (i = 0; i < Engine->ChannelCount; i++)
        if (Engine->Channels[i].H)
            CancelIoEx(Engine->Channels[i].H, NULL);
    if (Engine->Worker) {
        WaitForSingleObject(Engine->Worker, INFINITE);
        CloseHandle(Engine->Worker);
        Engine->Worker = NULL;
    }
    /* worker already ran StopReaders+CloseReceivers on its exit path */
    StopReaders(Engine);
    CloseReceivers(Engine);
}

VOID
HidppEngineDestroy(_In_ PHIDPP_ENGINE Engine)
{
    if (!Engine)
        return;
    HidppEngineStop(Engine);
    StopReaders(Engine);
    DeleteCriticalSection(&Engine->CmdLock);
    DeleteCriticalSection(&Engine->FrameLock);
    if (Engine->StopEvent) CloseHandle(Engine->StopEvent);
    if (Engine->ReinitEvent) CloseHandle(Engine->ReinitEvent);
    if (Engine->CmdEvent) CloseHandle(Engine->CmdEvent);
    LocalFree(Engine);
}
