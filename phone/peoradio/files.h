#pragma once

#ifdef PEO_RADIO_DESKTOP
#define PEO_PHONE_DIR "."
#define PEO_RADIO_DIR "."
#endif

#include "peo_radio.h"
#include "peo_phone_wire.h"

/* Only read the existing model for the phone's language. Radio has no v14
 * app index or command mailbox, and owns its settings independently. */
static inline int radio_phone_english(void) {
    PeoPhoneModel m;
    return phone_read_file(PEO_PHONE_MODEL, &m, sizeof(m)) &&
           m.magic == PEO_PHONE_MAGIC && m.version == PEO_PHONE_VERSION && m.session &&
           phone_fresh(PEO_PHONE_NOW_US(), m.published_us, PEO_PHONE_LIVE_US) &&
           m.state.value[PH_ENGLISH] == 1;
}
