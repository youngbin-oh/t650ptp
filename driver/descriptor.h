/*
 * Windows Precision Touchpad HID report descriptor for the virtual T650.
 * Layout follows a verified-working virtual PTP implementation byte-for-byte.
 *
 * TLC1 Touch Pad (0x0D/0x05):
 *   RID 5 input : 5 x [flags(Conf|Tip) u8 | ContactID u32 | X u16 | Y u16]
 *                 + ScanTime u16 + ContactCount u8 + Button u8  (50B total)
 *   RID 7 feature: ContactCountMaximum u8 + ButtonType u8
 *   RID 8 feature: PTPHQA cert blob (256B, vendor usage 0xC5)
 * TLC2 Configuration (0x0D/0x0E):
 *   RID 4 feature: Input Mode (0x52)
 *   RID 6 feature: Surface Switch(0x57) + Button Switch(0x58)
 * TLC3 Vendor control (0xFF42/0x01):
 *   RID 9 output(63B) + feature(63B): sideband control / frame injection
 *
 * T650 geometry: x_size=2832, y_size=2364 @ 600dpi
 *   raw origin lower-left; reports carry flipped Y = y_size - rawY
 */

#define T650_X_LOGICAL_MAX   2832
#define T650_Y_LOGICAL_MAX   2364

#define RID_TOUCH_INPUT   0x05
#define RID_INPUTMODE     0x04
#define RID_SWITCHES      0x06
#define RID_MAXCOUNT      0x07
#define RID_PTPHQA        0x08
#define RID_VENDOR        0x09

#define PTP_MAX_CONTACTS  5
#define PTP_CONTACT_LEN   9            /* flags1 + id4 + x2 + y2 */
#define PTP_INPUT_REPORT_LEN  (1 + PTP_MAX_CONTACTS*PTP_CONTACT_LEN + 2 + 1 + 1) /* 50 */

#define FINGER_COLLECTION                                                      \
    0x05, 0x0D,                    /*     USAGE_PAGE (Digitizers)           */ \
    0x09, 0x22,                    /*     USAGE (Finger)                    */ \
    0xA1, 0x02,                    /*     COLLECTION (Logical)              */ \
    0x09, 0x47,                    /*       USAGE (Confidence)              */ \
    0x09, 0x42,                    /*       USAGE (Tip Switch)              */ \
    0x15, 0x00,                    /*       LOGICAL_MINIMUM (0)             */ \
    0x25, 0x01,                    /*       LOGICAL_MAXIMUM (1)             */ \
    0x75, 0x01,                    /*       REPORT_SIZE (1)                 */ \
    0x95, 0x02,                    /*       REPORT_COUNT (2)                */ \
    0x81, 0x02,                    /*       INPUT (Data,Var,Abs)            */ \
    0x75, 0x01,                    /*       REPORT_SIZE (1)                 */ \
    0x95, 0x06,                    /*       REPORT_COUNT (6)                */ \
    0x81, 0x03,                    /*       INPUT (Cnst,Var,Abs)            */ \
    0x09, 0x51,                    /*       USAGE (Contact Identifier)      */ \
    0x27, 0xFF, 0xFF, 0xFF, 0xFF,  /*       LOGICAL_MAXIMUM (0xFFFFFFFF)    */ \
    0x75, 0x20,                    /*       REPORT_SIZE (32)                */ \
    0x95, 0x01,                    /*       REPORT_COUNT (1)                */ \
    0x81, 0x02,                    /*       INPUT (Data,Var,Abs)            */ \
    0x05, 0x01,                    /*       USAGE_PAGE (Generic Desktop)    */ \
    0x16, 0x00, 0x00,              /*       LOGICAL_MINIMUM (0)             */ \
    0x26, 0x30, 0x0B,              /*       LOGICAL_MAXIMUM (2832)          */ \
    0x36, 0x00, 0x00,              /*       PHYSICAL_MINIMUM (0)            */ \
    0x46, 0xB0, 0x04,              /*       PHYSICAL_MAXIMUM (1200 = 12cm)  */ \
    0x55, 0x0E,                    /*       UNIT_EXPONENT (-2)              */ \
    0x65, 0x11,                    /*       UNIT (SI Linear, cm)            */ \
    0x75, 0x10,                    /*       REPORT_SIZE (16)                */ \
    0x95, 0x01,                    /*       REPORT_COUNT (1)                */ \
    0x09, 0x30,                    /*       USAGE (X)                       */ \
    0x81, 0x02,                    /*       INPUT (Data,Var,Abs)            */ \
    0x26, 0x3C, 0x09,              /*       LOGICAL_MAXIMUM (2364)          */ \
    0x46, 0xE8, 0x03,              /*       PHYSICAL_MAXIMUM (1000 = 10cm)  */ \
    0x09, 0x31,                    /*       USAGE (Y)                       */ \
    0x81, 0x02,                    /*       INPUT (Data,Var,Abs)            */ \
    0xC0                           /*     END_COLLECTION                    */

static const UCHAR G_PtpReportDescriptor[] = {
    /* ---- TLC1: Touch Pad ---- */
    0x05, 0x0D,                    /* USAGE_PAGE (Digitizers)               */
    0x09, 0x05,                    /* USAGE (Touch Pad)                     */
    0xA1, 0x01,                    /* COLLECTION (Application)              */
    0x85, RID_TOUCH_INPUT,         /*   REPORT_ID (5)                       */
    FINGER_COLLECTION,
    FINGER_COLLECTION,
    FINGER_COLLECTION,
    FINGER_COLLECTION,
    FINGER_COLLECTION,
    /*   scan time (100us units) */
    0x05, 0x0D,                    /*   USAGE_PAGE (Digitizers)             */
    0x55, 0x0C,                    /*   UNIT_EXPONENT (-4)                  */
    0x66, 0x01, 0x10,              /*   UNIT (Seconds)                      */
    0x47, 0xFF, 0xFF, 0x00, 0x00,  /*   PHYSICAL_MAXIMUM (65535)            */
    0x27, 0xFF, 0xFF, 0x00, 0x00,  /*   LOGICAL_MAXIMUM (65535)             */
    0x75, 0x10,                    /*   REPORT_SIZE (16)                    */
    0x95, 0x01,                    /*   REPORT_COUNT (1)                    */
    0x09, 0x56,                    /*   USAGE (Scan Time)                   */
    0x81, 0x02,                    /*   INPUT (Data,Var,Abs)                */
    /*   contact count */
    0x09, 0x54,                    /*   USAGE (Contact Count)               */
    0x25, 0x7F,                    /*   LOGICAL_MAXIMUM (127)               */
    0x75, 0x08,                    /*   REPORT_SIZE (8)                     */
    0x95, 0x01,                    /*   REPORT_COUNT (1)                    */
    0x81, 0x02,                    /*   INPUT (Data,Var,Abs)                */
    /*   button 1 (integrated click) */
    0x05, 0x09,                    /*   USAGE_PAGE (Button)                 */
    0x09, 0x01,                    /*   USAGE (Button 1)                    */
    0x25, 0x01,                    /*   LOGICAL_MAXIMUM (1)                 */
    0x75, 0x01,                    /*   REPORT_SIZE (1)                     */
    0x95, 0x01,                    /*   REPORT_COUNT (1)                    */
    0x81, 0x02,                    /*   INPUT (Data,Var,Abs)                */
    0x75, 0x01,                    /*   REPORT_SIZE (1)                     */
    0x95, 0x07,                    /*   REPORT_COUNT (7)                    */
    0x81, 0x03,                    /*   INPUT (Cnst,Var,Abs)                */
    /*   max-count + pad-type feature (8-bit fields) */
    0x05, 0x0D,                    /*   USAGE_PAGE (Digitizers)             */
    0x85, RID_MAXCOUNT,            /*   REPORT_ID (7)                       */
    0x09, 0x55,                    /*   USAGE (Contact Count Maximum)       */
    0x09, 0x59,                    /*   USAGE (Pad Type)                    */
    0x15, 0x00,                    /*   LOGICAL_MINIMUM (0)                 */
    0x26, 0xFF, 0x00,              /*   LOGICAL_MAXIMUM (255)               */
    0x75, 0x08,                    /*   REPORT_SIZE (8)                     */
    0x95, 0x02,                    /*   REPORT_COUNT (2)                    */
    0xB1, 0x02,                    /*   FEATURE (Data,Var,Abs)              */
    /*   PTPHQA certification blob */
    0x06, 0x00, 0xFF,              /*   USAGE_PAGE (Vendor Defined)         */
    0x85, RID_PTPHQA,              /*   REPORT_ID (8)                       */
    0x09, 0xC5,                    /*   USAGE (Vendor Usage 0xC5)           */
    0x75, 0x08,                    /*   REPORT_SIZE (8)                     */
    0x96, 0x00, 0x01,              /*   REPORT_COUNT (256)                  */
    0xB1, 0x02,                    /*   FEATURE (Data,Var,Abs)              */
    0xC0,                          /* END_COLLECTION                        */
    /* ---- TLC2: Configuration ---- */
    0x05, 0x0D,                    /* USAGE_PAGE (Digitizers)               */
    0x09, 0x0E,                    /* USAGE (Configuration)                 */
    0xA1, 0x01,                    /* COLLECTION (Application)              */
    0x85, RID_INPUTMODE,           /*   REPORT_ID (4)                       */
    0x09, 0x22,                    /*   USAGE (Finger)                      */
    0xA1, 0x02,                    /*   COLLECTION (Logical)                */
    0x09, 0x52,                    /*     USAGE (Input Mode)                */
    0x15, 0x00,                    /*     LOGICAL_MINIMUM (0)               */
    0x25, 0x0A,                    /*     LOGICAL_MAXIMUM (10)              */
    0x75, 0x08,                    /*     REPORT_SIZE (8)                   */
    0x95, 0x01,                    /*     REPORT_COUNT (1)                  */
    0xB1, 0x02,                    /*     FEATURE (Data,Var,Abs)            */
    0xC0,                          /*   END_COLLECTION                      */
    0xA1, 0x00,                    /*   COLLECTION (Physical)               */
    0x85, RID_SWITCHES,            /*     REPORT_ID (6)                     */
    0x09, 0x57,                    /*     USAGE (Surface Switch)            */
    0x09, 0x58,                    /*     USAGE (Button Switch)             */
    0x15, 0x00,                    /*     LOGICAL_MINIMUM (0)               */
    0x25, 0x01,                    /*     LOGICAL_MAXIMUM (1)               */
    0x75, 0x01,                    /*     REPORT_SIZE (1)                   */
    0x95, 0x02,                    /*     REPORT_COUNT (2)                  */
    0xB1, 0x02,                    /*     FEATURE (Data,Var,Abs)            */
    0x75, 0x01,                    /*     REPORT_SIZE (1)                   */
    0x95, 0x06,                    /*     REPORT_COUNT (6)                  */
    0xB1, 0x03,                    /*     FEATURE (Cnst,Var,Abs)            */
    0xC0,                          /*   END_COLLECTION                      */
    0xC0,                          /* END_COLLECTION                        */
    /* ---- TLC3: Vendor control ---- */
    0x06, 0x42, 0xFF,              /* USAGE_PAGE (Vendor 0xFF42)            */
    0x09, 0x01,                    /* USAGE (1)                             */
    0xA1, 0x01,                    /* COLLECTION (Application)              */
    0x85, RID_VENDOR,              /*   REPORT_ID (9)                       */
    0x09, 0x02,                    /*   USAGE (2)                           */
    0x15, 0x00,                    /*   LOGICAL_MINIMUM (0)                 */
    0x26, 0xFF, 0x00,              /*   LOGICAL_MAXIMUM (255)               */
    0x75, 0x08,                    /*   REPORT_SIZE (8)                     */
    0x95, 0x3F,                    /*   REPORT_COUNT (63)                   */
    0x91, 0x02,                    /*   OUTPUT (Data,Var,Abs)               */
    0x09, 0x03,                    /*   USAGE (3)                           */
    0x95, 0x3F,                    /*   REPORT_COUNT (63)                   */
    0xB1, 0x02,                    /*   FEATURE (Data,Var,Abs)              */
    0xC0,                          /* END_COLLECTION                        */
};
