#include "params.h"

#include <cmath>

#include "util.h"

namespace srp {

namespace {
constexpr ParamValue vf(float x) { return ParamValue(x); }
constexpr ParamValue vi(int32_t x) { return ParamValue(x); }
}  // namespace

constexpr ParamDef PARAM_TABLE[PARAM_COUNT] = {
#define PF(id, grp, name, lo, hi, def) \
  {id, ParamType::Float, false, vf(lo), vf(hi), vf(def), #grp "." #name},
#define PI(id, grp, name, lo, hi, def) \
  {id, ParamType::Int, false, vi(lo), vi(hi), vi(def), #grp "." #name},
#define PC(id, grp, name, lo, hi, def) \
  {id, ParamType::Float, true, vf(lo), vf(hi), vf(def), #grp "." #name},
#include "params.def"
#undef PF
#undef PI
#undef PC
};

constexpr bool table_ok() {
  for (int n = 0; n < PARAM_COUNT; ++n) {
    if (n > 0 && PARAM_TABLE[n].id <= PARAM_TABLE[n - 1].id) return false;
    size_t len = 0;
    while (PARAM_TABLE[n].name[len]) ++len;
    if (len >= sizeof(ParamInfoReply::name)) return false;
  }
  return true;
}
static_assert(table_ok(), "params.def: ids must increase and names must fit the reply");
static_assert(P_handbrake_raw_min == P_throttle_raw_min + 3 * PEDAL_STRIDE);

uint32_t crc32(const void* data, size_t len) {
  const auto* p = static_cast<const uint8_t*>(data);
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t n = 0; n < len; ++n) {
    crc ^= p[n];
    for (int b = 0; b < 8; ++b) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

int Params::lower_bound(uint16_t id) {
  int lo = 0, hi = PARAM_COUNT;
  while (lo < hi) {
    const int mid = (lo + hi) / 2;
    if (PARAM_TABLE[mid].id < id) lo = mid + 1; else hi = mid;
  }
  return lo;
}

int Params::find(uint16_t id) {
  const int n = lower_bound(id);
  return (n < PARAM_COUNT && PARAM_TABLE[n].id == id) ? n : -1;
}

Status Params::check(int index, ParamValue value, bool allow_read_only) {
  const ParamDef& d = PARAM_TABLE[index];
  if (d.read_only && !allow_read_only) return Status::ReadOnly;
  if (d.type == ParamType::Float) {
    // Written so that NaN fails.
    if (!(value.f >= d.min.f && value.f <= d.max.f)) return Status::OutOfRange;
  } else if (value.i < d.min.i || value.i > d.max.i) {
    return Status::OutOfRange;
  }
  return Status::Ok;
}

void Params::put_f(int index, float value) {
  const ParamDef& d = PARAM_TABLE[index];
  put(index, vf(clampf(value, d.min.f, d.max.f)));
}

void Params::put_i(int index, int32_t value) {
  const ParamDef& d = PARAM_TABLE[index];
  put(index, vi(iclamp(value, d.min.i, d.max.i)));
}

void Params::set_defaults(bool keep_calibration) {
  for (int n = 0; n < PARAM_COUNT; ++n) {
    if (keep_calibration && PARAM_TABLE[n].read_only) continue;
    values_[n] = PARAM_TABLE[n].def;
  }
  dirty_ = true;
}

void Params::write_image(ParamImage& out, uint32_t sequence) const {
  out.magic = PARAM_MAGIC;
  out.sequence = sequence;
  out.count = PARAM_COUNT;
  for (int n = 0; n < PARAM_COUNT; ++n) out.records[n] = {PARAM_TABLE[n].id, values_[n]};
  out.crc = crc32(out.records, sizeof(out.records));
}

bool Params::image_valid(const ParamImage& in) {
  // An image from a newer firmware may hold more records than we know; 250 is
  // the most that fits the 2 KiB slot used by the flash driver.
  return in.magic == PARAM_MAGIC && in.count > 0 && in.count <= 250 &&
         crc32(in.records, in.count * sizeof(ParamImage::Record)) == in.crc;
}

bool Params::read_image(const ParamImage& in) {
  if (!image_valid(in)) return false;
  set_defaults(false);
  const auto* record = in.records;
  for (uint32_t n = 0; n < in.count; ++n) {
    const int index = find(static_cast<uint16_t>(record[n].id));
    if (index >= 0 && check(index, record[n].value, true) == Status::Ok)
      values_[index] = record[n].value;
  }
  dirty_ = false;
  return true;
}

}  // namespace srp
