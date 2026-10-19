#pragma once

#include <windows.h>
#include <wdf.h>
#include <hidport.h>
#include "hidpp.h"
#include "descriptor.h"

#define T650_VID 0x1209   /* pid.codes community VID; avoids any VID_046D
                           * vendor-specific handling in the input stack */
#define T650_PID 0xC650   /* private PID; avoids colliding with real C52B */
#define T650_REV 0x0100

#define PTP_FIFO_SIZE 64              /* ~1.2s of 55fps reports */
#define PTP_FIFO_MASK (PTP_FIFO_SIZE - 1)

typedef struct _DEVICE_CONTEXT {
    PHIDPP_ENGINE Engine;
    WDFQUEUE      ManualQueue;
    CRITICAL_SECTION ReportLock;    /* guards slot state + fifo + fields */
    UCHAR         LatestReport[PTP_INPUT_REPORT_LEN]; /* last emitted, for GET_INPUT_REPORT */
    BOOLEAN       HaveLatest;
    PTP_CONTACT_STATE Contacts;
    PTP_QUEUE     Reports;
    BOOLEAN       DrainActive;
    UCHAR         DeliveredReport[PTP_INPUT_REPORT_LEN];
    ULONG         DeliveredCount;
    ULONG         FrameCount;
    DWORD         MaxQueueAge;
    ULONG         ReadRequests;
    DWORD         LastReadTick;
    NTSTATUS      LastRetrieveStatus;
    BOOLEAN       CompletionActive;
    DWORD         CompletionStartTick;
    DWORD         LastCompletionTick;
    DWORD         MaxCompletionMs;
    DWORD         LastStallLogTick;
    UCHAR         InputMode;      /* 0=mouse, 3=PTP default */
    UCHAR         SwitchState;    /* surface|button switches, default 3 */
    volatile LONG Connected;
    volatile LONG Streaming;
    volatile LONG ContactsDown;   /* last emitted report had contacts */
    volatile LONG VisibleContactsDown; /* last DELIVERED report had contacts */
    volatile LONG WatchdogRun;
    DWORD         LastFrameTick;
    UCHAR         LastButton;
    HANDLE        Watchdog;
    HANDLE        WatchdogStop;
    LARGE_INTEGER PerfFreq;
} DEVICE_CONTEXT, *PDEVICE_CONTEXT;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DEVICE_CONTEXT, GetDeviceContext)

EVT_WDF_DRIVER_DEVICE_ADD   EvtDeviceAdd;
EVT_WDF_OBJECT_CONTEXT_CLEANUP EvtDeviceCleanup;
EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL EvtIoDeviceControl;
EVT_WDF_DEVICE_D0_ENTRY     EvtDeviceD0Entry;
EVT_WDF_DEVICE_D0_EXIT      EvtDeviceD0Exit;
EVT_WDF_IO_QUEUE_IO_STOP    EvtIoStop;

VOID BuildPtpReport(_In_ PDEVICE_CONTEXT ctx,
                    _In_reads_opt_(Count) PHIDPP_RAW_FINGER c,
                    _In_ UCHAR Count, _In_ UCHAR Button);

/* UMDF helpers for IOCTL_UMDF_HID_* (from MS vhidmini2 sample) */
NTSTATUS RequestGetHidXferPacket_ToReadFromDevice(
    _In_ WDFREQUEST Request, _Out_ HID_XFER_PACKET *Packet);
NTSTATUS RequestGetHidXferPacket_ToWriteToDevice(
    _In_ WDFREQUEST Request, _Out_ HID_XFER_PACKET *Packet);
