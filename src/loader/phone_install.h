#pragma once
#include <stddef.h>

typedef struct {
    const unsigned char *data;
    size_t len;
} PeoAsset;

typedef struct {
    const char *slug;
    const char *version;
    PeoAsset manifest, icon, program;
} PeoPhonePackage;

typedef enum {
    PEO_INSTALL_ERROR = -1,
    PEO_INSTALL_CURRENT = 0,
    PEO_INSTALL_NEW,
    PEO_INSTALL_UPDATED,
    PEO_INSTALL_NEWER,
    PEO_INSTALL_CONFLICT
} PeoInstallResult;

/* Install only the bundled PEO apps under root/apps. FruitBasket owns execution. */
PeoInstallResult peo_install_phone_app(const char *root, const PeoPhonePackage *app);
