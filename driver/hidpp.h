/*
 * HID++ (Unifying/DJ) engine for the T650 PTP driver.
 * Runs inside the UMDF host process; talks to the receiver's vendor
 * collections with plain Win32 HID/CreateFile/ReadFile/WriteFile.
 */
#pragma once

#include <windows.h>

#define HIDPP_RID_SHORT 0x10   /* 7B  */
#define HIDPP_RID_LONG  0x11   /* 20B */
#define HIDPP_RID_VLONG 0x12   /* 32B */
#define HIDPP_SW_ID     0x01

#define HIDPP_SHORT_LEN 7
#define HIDPP_LONG_LEN  20

#define FEAT_ROOT          0x0000
#define FEAT_DEVNAME       0x0005
#define FEAT_TOUCHPAD_RAW  0x6100

#define FN_GET_FEATURE_IDX 0x00
#define FN_RAW_GET_INFO    0x00
#define FN_RAW_SET_STATE   0x02   /* funcindex 2 -> byte 0x2x */
#define EVT_RAW_XY         0x00

typedef struct _HIDPP_RAW_FINGER {
    UCHAR  ContactType;    /* 0 = finger */
    UCHAR  ContactStatus;  /* nonzero = touching */
    USHORT X, Y;
    UCHAR  Z, Area;
    UCHAR  FingerId;
} HIDPP_RAW_FINGER, *PHIDPP_RAW_FINGER;

typedef struct _HIDPP_RAW_FRAME {
    USHORT Timestamp;
    HIDPP_RAW_FINGER Fingers[2];
    UCHAR  Spurious;
    UCHAR  EndOfFrame;
    UCHAR  FingerCount;
    UCHAR  Button;
} HIDPP_RAW_FRAME, *PHIDPP_RAW_FRAME;

typedef struct _HIDPP_RAW_INFO {
    USHORT XSize, YSize;
    UCHAR  ZRange, AreaRange, TimestampUnit;
    UCHAR  MaxContacts;
    UCHAR  Origin;
    USHORT ResDpi;
} HIDPP_RAW_INFO, *PHIDPP_RAW_INFO;

typedef struct _HIDPP_ENGINE *PHIDPP_ENGINE;

/*
 * Callback invoked (on reader thread) with a complete touch frame:
 * contacts[] are active contacts (ContactStatus != 0), count = active count.
 */
typedef VOID (HIDPP_FRAME_CALLBACK)(
    _In_ PVOID Context,
    _In_reads_(Count) PHIDPP_RAW_FINGER Contacts,
    _In_ UCHAR Count,
    _In_ UCHAR Button);

/* state-change callback: Connected 1/0 */
typedef VOID (HIDPP_STATE_CALLBACK)(_In_ PVOID Context, _In_ BOOLEAN Connected);

NTSTATUS HidppEngineCreate(
    _Out_ PHIDPP_ENGINE *Engine,
    _In_ HIDPP_FRAME_CALLBACK *FrameCb,
    _In_ HIDPP_STATE_CALLBACK *StateCb,
    _In_opt_ PVOID Context);

VOID HidppEngineDestroy(_In_ PHIDPP_ENGINE Engine);

/* pump/reconnect; Start() launches worker which keeps the link alive */
VOID HidppEngineStart(_In_ PHIDPP_ENGINE Engine);
VOID HidppEngineStop(_In_ PHIDPP_ENGINE Engine);

/* writes the active receiver's instance key (e.g. "7&2641d9f8&1") into
 * Out as a NUL-terminated WCHAR string; FALSE if not attached yet. */
BOOLEAN HidppEngineActiveReceiverKey(
    _In_ PHIDPP_ENGINE Engine, _Out_writes_(OutLen) WCHAR *Out,
    _In_ DWORD OutLen);

/* flush a pending multi-packet frame whose eof was lost (>staleMs old);
 * returns TRUE if a frame was emitted */
BOOLEAN HidppEngineFlushStaleFrame(
    _In_ PHIDPP_ENGINE Engine, _In_ DWORD StaleMs);
