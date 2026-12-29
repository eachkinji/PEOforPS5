#pragma once
#include "peo_phone.h"

/* All calls run on the host loop thread. The caller owns /data/peo. */
void peo_phone_load_career(PeoDutyCareer *out);
void peo_phone_files_init(void);
void peo_phone_files_poll(int (*send)(int field, int value, void *opaque),
                          int (*snapshot)(PeoPhoneState *state, void *opaque), void *opaque);
void peo_phone_files_stop(void);
