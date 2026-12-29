/* Screen-space credential and checked results. This layer takes no world
 * position and cannot label people in the game. All sizes use 1920 x 1080. */
#pragma once
#include "duty_document_types.h"
#include "duty_radar_types.h"
#include "peo_evidence.h"

/* Generic portrait mark. No face, name, date or charge is fabricated. */
static void dispatch_document_seal(DispatchLayer *l) {
    const unsigned ink=0x396584;
    dispatch_quad(l,876,348,169,182,0,0xbcd5e4,255);
    dispatch_quad(l,880,352,161,174,0,0xd6e8ed,255);
    /* Symmetric silhouette, using overlapping bands for the rounded head. */
    dispatch_quad(l,942,377,37,73,0,ink,255);
    dispatch_quad(l,933,384,55,59,0,ink,255);
    dispatch_quad(l,928,393,65,41,0,ink,255);
    dispatch_quad(l,926,401,69,25,0,ink,255);
    dispatch_quad(l,943,439,35,26,0,ink,255);
    dispatch_quad(l,932,463,57,46,0,ink,255);
    dispatch_quad(l,917,469,87,40,0,ink,255);
    dispatch_quad(l,907,476,107,33,0,ink,255);
    dispatch_quad(l,902,485,117,24,0,ink,255);
}

static void dispatch_document(DispatchLayer *l,const DutyDisplay *d) {
    const DutyDocumentView *v=&d->document;
    if (!v->active || !d->active || v->token<=0) return;
    const unsigned ink=0x113656, label=0x41627c, ok=0x086250, alert=0xa12f37;
    unsigned tests=v->tests, facts=v->facts;
    int en=d->english;
    const char *pending=en ? "--" : "未查";
    char number[16], plate[16], bac[20];
    /* Keep the ID and license prefixes in sync with the field notebook. */
    if ((tests & (DE_ID|DE_LICENSE)) && v->number)
        peo_snprintf(number,sizeof(number),tests & DE_ID ? "LD-%u" : "DL-%u",v->number);
    else peo_snprintf(number,sizeof(number),"%s",en ? "NO ID" : "待核实身份");
    if ((tests & DE_PLATE) && v->plate) duty_radar_plate_text(plate,v->plate);
    else peo_snprintf(plate,sizeof(plate),"%s","---");
    if (tests & DE_BREATH) peo_snprintf(bac,sizeof(bac),"%u mg/dL",v->bac);
    else peo_snprintf(bac,sizeof(bac),"%s",pending);

    /* Credentials. The case report and a verified warrant are separate. */
    dispatch_quad(l,846,240,884,572,0,DP_DARK,145);
    dispatch_quad(l,846,229,884,333,0,0xeff6fb,255);
    dispatch_quad(l,846,229,884,82,0,0x10456b,255);
    dispatch_quad(l,846,307,884,4,0,0x61cfbf,255);
    dispatch_quad(l,877,251,8,33,0,DP_GOLD,255);
    dispatch_text(l,"LEONIDA",900,267,34,270,0,DP_SNOW);
    dispatch_text(l,en ? "SIMULATED ID" : "模拟编号",1696,268,24,285,1,DP_SNOW);
    dispatch_document_seal(l);
    dispatch_text(l,number,1090,370,47,588,0,ink);
    dispatch_quad(l,1090,412,604,2,0,0xbfd5e1,255);
    dispatch_text(l,en ? "Warrant" : "在逃核查",1090,448,26,200,0,label);
    dispatch_text(l,!(tests & DE_ID) ? pending : facts & DE_WARRANT ?
        (en ? "Active" : "在逃") : (en ? "Clear" : "无在逃记录"),
        1694,448,28,357,1,!(tests & DE_ID) ? label : facts & DE_WARRANT ? alert : ok);
    dispatch_text(l,en ? "License" : "驾驶资格",1090,504,26,152,0,label);
    if ((tests & (DE_ID|DE_LICENSE)) == (DE_ID|DE_LICENSE) && v->number) {
        peo_snprintf(number,sizeof(number),"DL-%u",v->number);
        dispatch_text(l,number,1264,504,24,196,0,ink);
    }
    dispatch_text(l,!(tests & DE_LICENSE) ? pending : facts & DE_NO_LICENSE ?
        (en ? "Suspended" : "已吊销") : (en ? "Valid" : "有效"),
        1694,504,28,218,1,!(tests & DE_LICENSE) ? label : facts & DE_NO_LICENSE ? alert : ok);

    /* Plate and field tests. An ordinary traffic finding must never light
     * the expired-registration warning. BAC is the same mg/100 mL as field. */
    int read=(tests & DE_PLATE) && v->plate;
    unsigned state=!read ? DP_MIST : facts & DE_STOLEN ? DP_RED : v->expired ? DP_GOLD : DP_MINT;
    dispatch_quad(l,846,562,884,238,0,DP_NAVY,252);
    dispatch_quad(l,875,597,373,118,0,0xe7f2ef,255);
    dispatch_quad(l,875,597,373,8,0,0x2b9577,255);
    dispatch_quad(l,894,648,8,8,0,0x85a6a0,255);
    dispatch_quad(l,1221,648,8,8,0,0x85a6a0,255);
    dispatch_text(l,plate,read ? 918 : 1017,655,54,289,0,0x0a4c40);
    dispatch_text(l,en ? "Plate" : "模拟号牌",878,755,24,151,0,DP_MIST);
    dispatch_text(l,!read ? pending : facts & DE_STOLEN ? (en ? "Stolen" : "登记失窃") :
        v->expired ? (en ? "Expired" : "登记过期") : (en ? "Clear" : "正常"),1247,755,26,212,1,state);
    dispatch_quad(l,1275,597,2,167,0,DP_MUTED,120);
    dispatch_text(l,en ? "BAC" : "酒测",1306,619,24,139,0,DP_MIST);
    dispatch_text(l,bac,1694,619,26,234,1,!(tests & DE_BREATH) ? DP_MIST : v->bac>=80 ? DP_RED : DP_MINT);
    dispatch_text(l,en ? "Drug" : "毒测",1306,680,24,139,0,DP_MIST);
    dispatch_text(l,!(tests & DE_DRUG) ? pending : v->positive ? (en ? "Positive" : "阳性") :
        (en ? "Negative" : "阴性"),1694,680,26,234,1,!(tests & DE_DRUG) ? DP_MIST : v->positive ? DP_RED : DP_MINT);
    int found=(facts & (DE_CONTRABAND|DE_WEAPON)) || (tests & DE_ARMED);
    dispatch_text(l,en ? "Search" : "搜查",1306,741,24,139,0,DP_MIST);
    dispatch_text(l,!(tests & DE_SEARCH) ? pending : found ? (en ? "Items" : "查获物品") :
        (en ? "Clear" : "未发现"),1694,741,26,234,1,!(tests & DE_SEARCH) ? DP_MIST : found ? DP_GOLD : DP_MINT);
}
