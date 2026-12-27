/* Crime catalogue labels shared by the two phone renderers and the HUD.
 * The indices deliberately match the game entries in crime_catalog.h. */
#pragma once
#include "crime_catalog.h"

static inline const char *vcpd_crime_name(uint16_t index, int english) {
    static const char *const names[] = {
        "Murder", "Attempted murder", "Officer killed", "Shots at police", "Assault",
        "Assault on police", "Violent assault", "Armed attack on police", "Battery", "Officer beaten",
        "Fatal assault", "Player murder", "Kidnapping", "Officer kidnapped", "Abuse of a corpse",
        "Abuse of officer remains", "Vehicular homicide", "Officer run over", "Player run over", "Animal killed",
        "Police dog killed", "Animal abuse", "Police dog injured", "Livestock killed", "Livestock injured",
        "Homicide 1", "Aggravated assault 1", "Aggravated assault 2", "Fatal injury 1",
        "Bank robbery", "Vault robbery", "Major robbery", "Aggravated robbery", "Robbery", "Minor robbery",
        "ATM robbery", "Armored truck heist", "Train robbery", "Burglary", "Police station theft",
        "Car break-in", "Cruiser break-in", "Shoplifting", "Theft", "Looting",
        "Stolen goods", "Stolen police property", "Grave robbery", "Livestock theft", "Robbery 1",
        "Robbery 2", "Robbery 3", "Heist 1", "Heist 2", "Carjacking",
        "Car theft", "Cruiser hijacking", "Cruiser theft", "Vehicle bombing", "Vehicle damage",
        "Cruiser damage", "Vehicle arson", "Cruiser arson", "Hit and run", "Police hit and run",
        "Bike hit and run", "Reckless driving", "Bike hijacking", "Bike theft", "Boat hijacking",
        "Boat theft", "Police boat hijacking", "Police boat theft", "Aircraft hijacking", "Aircraft theft",
        "Police aircraft hijack", "Police aircraft theft", "Mount hijacking", "Mount theft", "Auto theft 1",
        "Auto theft 2", "Vehicle vandalism 1", "Explosion", "Major explosion", "Explosive attack",
        "Arson", "Arson against police", "Burn injury", "Officer burned", "Illegal firearm",
        "Vandalism", "Bombing 1", "Resisting arrest", "Failure to comply", "Prison escape",
        "Trespassing", "Restricted area", "Threats", "Threats to police", "Extortion",
        "Gang disturbance", "Disorderly conduct", "Harassment", "Police harassment", "Loitering",
        "Aiding a fugitive", "Felony", "Fraud", "Excessive force", "Restricted entry 1",
        "Restricted entry 2", "Restricted entry 3", "Intimidation 1", "Disturbance 1", "Obstruction 1",
        "Traffic offense 1", "Other incident 1", "Other incident 2", "Other incident 3", "Other incident 4"
    };
    _Static_assert(sizeof(names) / sizeof(*names) == PEO_CRIME_CATALOG_COUNT, "Check all VCPD labels");
    if (index >= PEO_CRIME_CATALOG_COUNT) index = 0;
    return english ? names[index] : peo_crime_entry(index)->cn_name;
}
