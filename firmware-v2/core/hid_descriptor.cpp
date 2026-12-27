// HID report descriptors. Layouts must match the structs in hid_ffb.h; the
// host tests parse these bytes and compare every report size with its struct.
#include "hid_ffb.h"

namespace srp {

// clang-format off
#define U8(x)   uint8_t(x)
#define U16(x)  uint8_t((x) & 0xFF), uint8_t(((x) >> 8) & 0xFF)
#define U32(x)  U16((x) & 0xFFFF), U16(((x) >> 16) & 0xFFFF)

#define USAGE_PAGE(x)       0x05, U8(x)
#define USAGE_PAGE16(x)     0x06, U16(x)
#define USAGE(x)            0x09, U8(x)
#define USAGE_ORDINAL(n)    0x0B, U16(n), U16(0x000A)
#define USAGE_MIN(x)        0x19, U8(x)
#define USAGE_MAX(x)        0x29, U8(x)
#define LOGICAL(lo, hi)     0x17, U32(lo), 0x27, U32(hi)
#define PHYSICAL(lo, hi)    0x37, U32(lo), 0x47, U32(hi)
#define UNIT(u, exp)        0x66, U16(u), 0x55, U8(exp)
#define SIZE(bits, count)   0x75, U8(bits), 0x95, U8(count)
#define REPORT(id)          0x85, U8(id)
#define COLLECTION_APP      0xA1, 0x01
#define COLLECTION_LOGICAL  0xA1, 0x02
#define END                 0xC0
#define INPUT_VAR           0x81, 0x02
#define INPUT_NULL          0x81, 0x42
#define INPUT_CONST         0x81, 0x03
#define OUTPUT_VAR          0x91, 0x02
#define OUTPUT_ARRAY        0x91, 0x00
#define OUTPUT_CONST        0x91, 0x03
#define FEATURE_VAR         0xB1, 0x02
#define FEATURE_ARRAY       0xB1, 0x00
#define FEATURE_CONST       0xB1, 0x03

#define PAGE_DESKTOP 0x01
#define PAGE_BUTTON  0x09
#define PAGE_PID     0x0F

#define SECONDS_EXP(exp)    UNIT(0x1003, exp)
#define NO_UNIT             UNIT(0, 0)

#define BLOCK_INDEX(kind) \
  USAGE(0x22), LOGICAL(1, MAX_EFFECTS), PHYSICAL(1, MAX_EFFECTS), SIZE(8, 1), kind

#define EFFECT_TYPES \
  USAGE(0x26), USAGE(0x27), USAGE(0x30), USAGE(0x31), USAGE(0x32), USAGE(0x33), \
  USAGE(0x34), USAGE(0x40), USAGE(0x41), USAGE(0x42), USAGE(0x43)

const uint8_t GAME_REPORT_DESCRIPTOR[] = {
  USAGE_PAGE(PAGE_DESKTOP), USAGE(0x04), COLLECTION_APP,

    // ---- Joystick -----------------------------------------------------------
    REPORT(RID_JOYSTICK),
    USAGE(0x30), LOGICAL(-32767, 32767), PHYSICAL(-32767, 32767), SIZE(16, 1), INPUT_VAR,
    USAGE(0x31), USAGE(0x32), USAGE(0x33), USAGE(0x36),
    LOGICAL(0, 65535), PHYSICAL(0, 65535), SIZE(16, 4), INPUT_VAR,
    USAGE_PAGE(PAGE_BUTTON), USAGE_MIN(1), USAGE_MAX(32),
    LOGICAL(0, 1), PHYSICAL(0, 1), SIZE(1, 32), INPUT_VAR,
    USAGE_PAGE(PAGE_DESKTOP), USAGE(0x39),
    LOGICAL(1, 8), PHYSICAL(0, 315), UNIT(0x14, 0), SIZE(4, 1), INPUT_NULL,
    NO_UNIT, SIZE(4, 1), INPUT_CONST,

    USAGE_PAGE(PAGE_PID),
    // ---- PID state ----------------------------------------------------------
    USAGE(0x92), COLLECTION_LOGICAL,
      REPORT(RID_PID_STATE),
      USAGE(0x9F),                      // device paused
      USAGE(0xA0),                      // actuators enabled
      USAGE(0xA4),                      // safety switch
      USAGE(0xA5),                      // actuator override switch
      USAGE(0xA6),                      // actuator power
      LOGICAL(0, 1), PHYSICAL(0, 1), SIZE(1, 5), INPUT_VAR,
      SIZE(3, 1), INPUT_CONST,
      USAGE(0x94),                      // effect playing
      LOGICAL(0, 1), PHYSICAL(0, 1), SIZE(1, 1), INPUT_VAR,
      USAGE(0x22), LOGICAL(0, MAX_EFFECTS), PHYSICAL(0, MAX_EFFECTS), SIZE(7, 1), INPUT_VAR,
    END,

    // ---- Set effect -----------------------------------------------------------
    USAGE(0x21), COLLECTION_LOGICAL,
      REPORT(RID_SET_EFFECT),
      BLOCK_INDEX(OUTPUT_VAR),
      USAGE(0x25), COLLECTION_LOGICAL,
        EFFECT_TYPES,
        LOGICAL(1, 11), PHYSICAL(1, 11), SIZE(8, 1), OUTPUT_ARRAY,
      END,
      USAGE(0x50), USAGE(0x54), USAGE(0x51), USAGE(0xA7),  // duration, repeat, sample, delay
      LOGICAL(0, 32767), PHYSICAL(0, 32767), SECONDS_EXP(0xFD), SIZE(16, 4), OUTPUT_VAR,
      NO_UNIT,
      USAGE(0x52), LOGICAL(0, 255), PHYSICAL(0, 10000), SIZE(8, 1), OUTPUT_VAR,  // gain
      USAGE(0x53), LOGICAL(1, 32), PHYSICAL(1, 32), SIZE(8, 1), OUTPUT_VAR,      // trigger
      USAGE(0x55), COLLECTION_LOGICAL,                                          // axes enable
        USAGE_PAGE(PAGE_DESKTOP), USAGE(0x30),
        LOGICAL(0, 1), PHYSICAL(0, 1), SIZE(1, 1), OUTPUT_VAR,
      END,
      USAGE_PAGE(PAGE_PID),
      USAGE(0x56), SIZE(1, 1), OUTPUT_VAR,                                      // direction enable
      SIZE(6, 1), OUTPUT_CONST,
      USAGE(0x57), COLLECTION_LOGICAL,                                          // direction
        USAGE_ORDINAL(1),
        LOGICAL(0, 36000), PHYSICAL(0, 36000), UNIT(0x14, 0xFE), SIZE(16, 1), OUTPUT_VAR,
        NO_UNIT,
      END,
      USAGE_PAGE(PAGE_PID),
    END,

    // ---- Set envelope -----------------------------------------------------------
    USAGE(0x5A), COLLECTION_LOGICAL,
      REPORT(RID_SET_ENVELOPE),
      BLOCK_INDEX(OUTPUT_VAR),
      USAGE(0x5B), USAGE(0x5D),         // attack level, fade level
      LOGICAL(0, 10000), PHYSICAL(0, 10000), SIZE(16, 2), OUTPUT_VAR,
      USAGE(0x5C), USAGE(0x5E),         // attack time, fade time
      LOGICAL(0, 32767), PHYSICAL(0, 32767), SECONDS_EXP(0xFD), SIZE(32, 2), OUTPUT_VAR,
      NO_UNIT,
    END,

    // ---- Set condition ------------------------------------------------------------
    USAGE(0x5F), COLLECTION_LOGICAL,
      REPORT(RID_SET_CONDITION),
      BLOCK_INDEX(OUTPUT_VAR),
      USAGE(0x23), LOGICAL(0, 1), PHYSICAL(0, 1), SIZE(4, 1), OUTPUT_VAR,       // block offset
      USAGE(0x58), COLLECTION_LOGICAL,                                          // type specific
        USAGE_ORDINAL(1), LOGICAL(0, 1), PHYSICAL(0, 1), SIZE(2, 1), OUTPUT_VAR,
      END,
      SIZE(2, 1), OUTPUT_CONST,
      USAGE(0x60), USAGE(0x61), USAGE(0x62),  // centre, positive and negative coefficient
      LOGICAL(-10000, 10000), PHYSICAL(-10000, 10000), SIZE(16, 3), OUTPUT_VAR,
      USAGE(0x63), USAGE(0x64), USAGE(0x65),  // positive and negative saturation, dead band
      LOGICAL(0, 10000), PHYSICAL(0, 10000), SIZE(16, 3), OUTPUT_VAR,
    END,

    // ---- Set periodic ---------------------------------------------------------------
    USAGE(0x6E), COLLECTION_LOGICAL,
      REPORT(RID_SET_PERIODIC),
      BLOCK_INDEX(OUTPUT_VAR),
      USAGE(0x70), LOGICAL(0, 10000), PHYSICAL(0, 10000), SIZE(16, 1), OUTPUT_VAR,
      USAGE(0x6F), LOGICAL(-10000, 10000), PHYSICAL(-10000, 10000), SIZE(16, 1), OUTPUT_VAR,
      USAGE(0x71), LOGICAL(0, 36000), PHYSICAL(0, 36000), UNIT(0x14, 0xFE), SIZE(16, 1), OUTPUT_VAR,
      USAGE(0x72), LOGICAL(0, 32767), PHYSICAL(0, 32767), SECONDS_EXP(0xFD), SIZE(32, 1), OUTPUT_VAR,
      NO_UNIT,
    END,

    // ---- Set constant force -------------------------------------------------------------
    USAGE(0x73), COLLECTION_LOGICAL,
      REPORT(RID_SET_CONSTANT),
      BLOCK_INDEX(OUTPUT_VAR),
      USAGE(0x70), LOGICAL(-10000, 10000), PHYSICAL(-10000, 10000), SIZE(16, 1), OUTPUT_VAR,
    END,

    // ---- Set ramp force -------------------------------------------------------------------
    USAGE(0x74), COLLECTION_LOGICAL,
      REPORT(RID_SET_RAMP),
      BLOCK_INDEX(OUTPUT_VAR),
      USAGE(0x75), USAGE(0x76),
      LOGICAL(-10000, 10000), PHYSICAL(-10000, 10000), SIZE(16, 2), OUTPUT_VAR,
    END,

    // ---- Effect operation -------------------------------------------------------------------
    USAGE(0x77), COLLECTION_LOGICAL,
      REPORT(RID_EFFECT_OPERATION),
      BLOCK_INDEX(OUTPUT_VAR),
      USAGE(0x78), COLLECTION_LOGICAL,
        USAGE(0x79), USAGE(0x7A), USAGE(0x7B),  // start, start solo, stop
        LOGICAL(1, 3), PHYSICAL(1, 3), SIZE(8, 1), OUTPUT_ARRAY,
      END,
      USAGE(0x7C), LOGICAL(0, 255), PHYSICAL(0, 255), SIZE(8, 1), OUTPUT_VAR,   // loop count
    END,

    // ---- Block free ----------------------------------------------------------------------------
    USAGE(0x90), COLLECTION_LOGICAL,
      REPORT(RID_BLOCK_FREE),
      BLOCK_INDEX(OUTPUT_VAR),
    END,

    // ---- Device control --------------------------------------------------------------------------
    USAGE(0x95), COLLECTION_LOGICAL,
      REPORT(RID_DEVICE_CONTROL),
      USAGE(0x96), COLLECTION_LOGICAL,
        USAGE(0x97), USAGE(0x98), USAGE(0x99), USAGE(0x9A), USAGE(0x9B), USAGE(0x9C),
        LOGICAL(1, 6), PHYSICAL(1, 6), SIZE(8, 1), OUTPUT_ARRAY,
      END,
    END,

    // ---- Device gain -------------------------------------------------------------------------------
    USAGE(0x7D), COLLECTION_LOGICAL,
      REPORT(RID_DEVICE_GAIN),
      USAGE(0x7E), LOGICAL(0, 255), PHYSICAL(0, 10000), SIZE(8, 1), OUTPUT_VAR,
    END,

    // ---- Create new effect (feature) ------------------------------------------------------------------
    USAGE(0xAB), COLLECTION_LOGICAL,
      REPORT(RID_CREATE_EFFECT),
      USAGE(0x25), COLLECTION_LOGICAL,
        EFFECT_TYPES,
        LOGICAL(1, 11), PHYSICAL(1, 11), SIZE(8, 1), FEATURE_ARRAY,
      END,
      USAGE_PAGE(PAGE_DESKTOP), USAGE(0x3B),    // byte count
      LOGICAL(0, 511), PHYSICAL(0, 511), SIZE(10, 1), FEATURE_VAR,
      SIZE(6, 1), FEATURE_CONST,
      USAGE_PAGE(PAGE_PID),
    END,

    // ---- Block load (feature) ----------------------------------------------------------------------------
    USAGE(0x89), COLLECTION_LOGICAL,
      REPORT(RID_BLOCK_LOAD),
      USAGE(0x22), LOGICAL(0, MAX_EFFECTS), PHYSICAL(0, MAX_EFFECTS), SIZE(8, 1), FEATURE_VAR,
      USAGE(0x8B), COLLECTION_LOGICAL,
        USAGE(0x8C), USAGE(0x8D), USAGE(0x8E),  // success, full, error
        LOGICAL(1, 3), PHYSICAL(1, 3), SIZE(8, 1), FEATURE_ARRAY,
      END,
      USAGE(0xAC), LOGICAL(0, 65535), PHYSICAL(0, 65535), SIZE(16, 1), FEATURE_VAR,
    END,

    // ---- Pool (feature) --------------------------------------------------------------------------------------
    USAGE(0x7F), COLLECTION_LOGICAL,
      REPORT(RID_POOL),
      USAGE(0x80), LOGICAL(0, 65535), PHYSICAL(0, 65535), SIZE(16, 1), FEATURE_VAR,
      USAGE(0x83), LOGICAL(0, 255), PHYSICAL(0, 255), SIZE(8, 1), FEATURE_VAR,
      USAGE(0xA9), USAGE(0xAA), LOGICAL(0, 1), PHYSICAL(0, 1), SIZE(1, 2), FEATURE_VAR,
      SIZE(6, 1), FEATURE_CONST,
    END,
  END,
};
const uint16_t GAME_REPORT_DESCRIPTOR_SIZE = sizeof(GAME_REPORT_DESCRIPTOR);

const uint8_t CONFIG_REPORT_DESCRIPTOR[] = {
  USAGE_PAGE16(CONFIG_USAGE_PAGE), USAGE(CONFIG_USAGE), COLLECTION_APP,
    0x15, 0x00, 0x26, U16(255),
    SIZE(8, FRAME_SIZE),
    USAGE(0x02), INPUT_VAR,
    USAGE(0x03), OUTPUT_VAR,
  END,
};
const uint16_t CONFIG_REPORT_DESCRIPTOR_SIZE = sizeof(CONFIG_REPORT_DESCRIPTOR);
// clang-format on

}  // namespace srp
