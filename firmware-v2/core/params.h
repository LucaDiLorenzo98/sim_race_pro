// Settings store: typed values, limits, serialisation for flash.
#pragma once
#include "protocol.h"

namespace srp {

// One enumerator per row of params.def, e.g. P_steer_range_deg.
enum ParamIndex : uint16_t {
#define PF(id, grp, name, lo, hi, def) P_##grp##_##name,
#define PI(id, grp, name, lo, hi, def) P_##grp##_##name,
#define PC(id, grp, name, lo, hi, def) P_##grp##_##name,
#include "params.def"
#undef PF
#undef PI
#undef PC
  PARAM_COUNT
};

struct ParamDef {
  uint16_t id;
  ParamType type;
  bool read_only;
  ParamValue min, max, def;
  const char* name;
};
extern const ParamDef PARAM_TABLE[PARAM_COUNT];

constexpr uint16_t PEDAL_STRIDE = P_brake_raw_min - P_throttle_raw_min;
constexpr int AXIS_COUNT = 4;
constexpr int LED_COUNT = 12;
constexpr int PAGE_COUNT = 4;

// Flash image: header followed by {id, value} records. Records with ids this
// firmware does not know are skipped, missing ones keep their default, so
// settings survive firmware updates in both directions.
struct ParamImage {
  uint32_t magic;
  uint32_t sequence;
  uint32_t count;
  uint32_t crc;  // over the records
  struct Record { uint32_t id; ParamValue value; } records[PARAM_COUNT];
};
constexpr uint32_t PARAM_MAGIC = 0x32505253;  // "SRP2"
uint32_t crc32(const void* data, size_t len);

class Params {
 public:
  Params() { set_defaults(false); }

  float f(int index) const { return values_[index].f; }
  int32_t i(int index) const { return values_[index].i; }

  static int find(uint16_t id);         // exact match, -1 if none
  static int lower_bound(uint16_t id);  // first row with id >= the given one

  // Checks a value without storing it.
  static Status check(int index, ParamValue value, bool allow_read_only = false);

  // Stores without a read-only check; the caller has validated or clamps itself.
  void put(int index, ParamValue value) { values_[index] = value; dirty_ = true; }
  void put_f(int index, float value);   // clamped to the limits
  void put_i(int index, int32_t value);

  void set_defaults(bool keep_calibration);

  ParamValue raw(int index) const { return values_[index]; }
  bool dirty() const { return dirty_; }
  void mark_saved() { dirty_ = false; }

  void write_image(ParamImage& out, uint32_t sequence) const;
  // False if the image is damaged; the present values are then left alone.
  bool read_image(const ParamImage& in);
  static bool image_valid(const ParamImage& in);

 private:
  ParamValue values_[PARAM_COUNT];
  bool dirty_ = false;
};

}  // namespace srp
