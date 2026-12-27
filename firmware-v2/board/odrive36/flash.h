// Settings in the last two 128K sectors, written in turn as a log of 2K slots.
// A sector is only erased when the other one holds the newest settings, so
// losing power at any moment leaves a valid copy.
#pragma once
#include "params.h"
namespace flash {
void prepare();                       // at start-up, before USB: erase ahead if space is short
bool load(srp::Params& params);
bool store(const srp::Params& params);  // power stage must be off; up to 2 s if it has to erase
}  // namespace flash
