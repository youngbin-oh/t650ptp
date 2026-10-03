/*++

Copyright (C) Microsoft Corporation, All Rights Reserved.

Module Name:

    util.c

Abstract:

    HID minidriver IOCTL uses HID_XFER_PACKET which contains an embedded
    pointer.  UMDF cannot marshal embedded pointers, so mshidumdf.sys
    converts the IRPs into IOCTL_UMDF_HID_Xxxx requests where the report
    buffer and report id are passed as separate buffers.  These helpers
    reassemble the packet view.

Environment:

    Windows Driver Framework (WDF)

    (Adapted from Microsoft vhidmini2 UMDF sample.)

--*/

#include <windows.h>
#include <wdf.h>
#include <hidport.h>
#include "device.h"

NTSTATUS
RequestGetHidXferPacket_ToReadFromDevice(
    _In_  WDFREQUEST        Request,
    _Out_ HID_XFER_PACKET  *Packet
    )
{
    /* Report Buffer: output buffer ; Report Id: input buffer */
    NTSTATUS   status;
    WDFMEMORY  inputMemory;
    WDFMEMORY  outputMemory;
    size_t     inputBufferLength;
    size_t     outputBufferLength;
    PVOID      inputBuffer;
    PVOID      outputBuffer;

    status = WdfRequestRetrieveInputMemory(Request, &inputMemory);
    if (!NT_SUCCESS(status))
        return status;
    inputBuffer = WdfMemoryGetBuffer(inputMemory, &inputBufferLength);

    if (inputBufferLength < sizeof(UCHAR))
        return STATUS_INVALID_BUFFER_SIZE;

    Packet->reportId = *(PUCHAR)inputBuffer;

    status = WdfRequestRetrieveOutputMemory(Request, &outputMemory);
    if (!NT_SUCCESS(status))
        return status;
    outputBuffer = WdfMemoryGetBuffer(outputMemory, &outputBufferLength);

    Packet->reportBuffer    = (PUCHAR)outputBuffer;
    Packet->reportBufferLen = (ULONG)outputBufferLength;
    return status;
}

NTSTATUS
RequestGetHidXferPacket_ToWriteToDevice(
    _In_  WDFREQUEST        Request,
    _Out_ HID_XFER_PACKET  *Packet
    )
{
    /* Report Buffer: input buffer ; Report Id: output buffer length */
    NTSTATUS   status;
    WDFMEMORY  inputMemory;
    WDFMEMORY  outputMemory;
    size_t     inputBufferLength;
    size_t     outputBufferLength;
    PVOID      inputBuffer;

    status = WdfRequestRetrieveOutputMemory(Request, &outputMemory);
    if (!NT_SUCCESS(status))
        return status;
    WdfMemoryGetBuffer(outputMemory, &outputBufferLength);
    Packet->reportId = (UCHAR)outputBufferLength;

    status = WdfRequestRetrieveInputMemory(Request, &inputMemory);
    if (!NT_SUCCESS(status))
        return status;
    inputBuffer = WdfMemoryGetBuffer(inputMemory, &inputBufferLength);

    Packet->reportBuffer    = (PUCHAR)inputBuffer;
    Packet->reportBufferLen = (ULONG)inputBufferLength;
    return status;
}
