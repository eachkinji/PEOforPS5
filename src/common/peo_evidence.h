/* Wire flags shared by dispatch and the field notebook. */
#pragma once

enum DutyEvidenceFact {
    DE_CASE = 1, DE_WARRANT = 2, DE_NO_LICENSE = 4, DE_STOLEN = 8,
    DE_DUI = 16, DE_DRUG_DRIVING = 32, DE_CONTRABAND = 64, DE_FLIGHT = 128,
    DE_TRAFFIC = 256, DE_DISORDER = 512, DE_WEAPON = 1024,
    DE_TAKING = 2048, DE_EXCHANGE = 4096
};

enum DutyEvidenceTest {
    DE_ID = 1, DE_LICENSE = 2, DE_PLATE = 4, DE_BREATH = 8, DE_DRUG = 16, DE_SEARCH = 32,
    DE_DRIVER = 64, DE_ARMED = 128, DE_CITABLE = 256, DE_ARRESTABLE = 512, DE_TICKETED = 1024,
    DE_UNRESOLVED = 2048
};
