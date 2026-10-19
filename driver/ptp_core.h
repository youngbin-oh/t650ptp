#pragma once
#include <stdint.h>

#define CORE_CONTACTS 5
#define CORE_REPORT_LEN 50
#define CORE_QUEUE_SIZE 64

typedef struct {
    uint8_t ContactType, ContactStatus;
    uint16_t X, Y;
    uint8_t Z, Area, FingerId;
} PTP_FINGER;

typedef struct {
    uint8_t fid;
    uint32_t cid;
    uint16_t x, y;
} PTP_SLOT;

typedef struct {
    PTP_SLOT slots[CORE_CONTACTS];
    uint32_t nextCid;
    uint16_t ignored;
} PTP_CONTACT_STATE;

/* No time-based contact resurrection or extrapolation. A complete frame
 * describes the actual set. A missing ID gets an explicit final tip=0.
 * Separate physical touches always receive different Windows IDs. */
unsigned PtpUpdate(PTP_CONTACT_STATE *s, const PTP_FINGER *f, unsigned count,
                   uint8_t button, uint16_t scan,
                   uint8_t reports[2][CORE_REPORT_LEN]);
int PtpSameContacts(const uint8_t *a, const uint8_t *b);
unsigned PtpTips(const uint8_t *report);

typedef struct {
    uint8_t report[CORE_REPORT_LEN];
    uint8_t edge;
    uint32_t tick;
} PTP_QUEUE_ENTRY;
typedef struct {
    PTP_QUEUE_ENTRY entries[CORE_QUEUE_SIZE];
    unsigned head, count, highWater, coalesced, overflows;
    uint8_t previous[CORE_REPORT_LEN];
    uint8_t havePrevious;
} PTP_QUEUE;
/* Returns 0 if the queue contains only transitions and cannot accept a
 * new one. Callers must reset the stream explicitly, never drop an edge. */
int PtpQueuePush(PTP_QUEUE *q, const uint8_t *report, uint32_t tick);

typedef struct {
    PTP_FINGER fingers[16];
    uint16_t timestamp, seen;
    uint8_t expected, pending;
    uint32_t discarded, completed;
} PTP_RAW_ASSEMBLER;
/* 1 = complete coherent frame, 0 = waiting, -1 = incomplete/invalid.
 * Device timestamp is the frame boundary, not host scheduling delay. */
int PtpRawPush(PTP_RAW_ASSEMBLER *a, const uint8_t p[16],
               PTP_FINGER out[16], unsigned *count, uint8_t *button);
