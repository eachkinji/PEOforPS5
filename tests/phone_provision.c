/* Run only the installer's file operations, never the embedded applications. */
#include <stdio.h>
#include "phone_bundle.h"

int main(void) {
    for (size_t i = 0; i < sizeof(peo_apps) / sizeof(peo_apps[0]); ++i) {
        const PeoPhonePackage *app = &peo_apps[i];
        PeoInstallResult result = peo_install_phone_app("fruitbasket", app);
        const char *state;
        switch (result) {
        case PEO_INSTALL_NEW: state = "new"; break;
        case PEO_INSTALL_CURRENT: state = "current"; break;
        case PEO_INSTALL_UPDATED: state = "updated"; break;
        case PEO_INSTALL_NEWER: state = "newer"; break;
        case PEO_INSTALL_CONFLICT: state = "conflict"; break;
        default:
            fprintf(stderr, "Provisioning failed for %s (result %d)\n", app->slug, (int)result);
            return 1;
        }
        printf("%s %s\n", app->slug, state);
    }
    return 0;
}
