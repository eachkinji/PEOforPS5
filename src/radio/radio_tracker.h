// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "rage_tracker.h"
#include "radio_db.h"
#include "peo_radio.h"

namespace subs {
// A null reader means a replay with the output routes already present.
void collect_audio(RadioDb *db, WaveObs *obs, uint32_t n, RageReader *reader,
                   const PeoRadioSettings& cfg, PeoRadioBatch& out);
}
