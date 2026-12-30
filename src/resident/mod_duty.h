/* 玩家班次、派单及现场操作入口。 */
#pragma once
#include "game_api.h"
#include "duty_document_types.h"

void mod_duty_reset(const PeoFrameCtx *ctx);
void mod_duty_update(PeoFrameCtx *ctx);
void mod_duty_publish(const PeoFrameCtx *ctx, PeoPhoneState *out);
int  mod_duty_command(PeoFrameCtx *ctx, int field, int value);
int mod_duty_role(void);
int mod_duty_busy(void);
int mod_duty_switching(void);
uint32_t mod_duty_officer_seq(void);
PeoEntityRef mod_duty_subject(void);
struct PeoDutyCase;
int mod_duty_radio_subject(const PeoPedSnap *p, const struct PeoDutyCase *c);
int mod_duty_document(const PeoFrameCtx *ctx, int token, DutyDocumentView *out);

enum DutyBackupKind {
    DUTY_BACKUP_POLICE, DUTY_BACKUP_SWAT, DUTY_BACKUP_CHASE, DUTY_BACKUP_LANE,
    DUTY_BACKUP_EMS, DUTY_BACKUP_TOW, DUTY_BACKUP_CANCEL, DUTY_BACKUP_COUNT
};
enum DutyBackupStatus {
    DUTY_BACKUP_UNAVAILABLE, DUTY_BACKUP_READY, DUTY_BACKUP_EN_ROUTE,
    DUTY_BACKUP_ON_SCENE, DUTY_BACKUP_COOLDOWN
};
/* Requests are bound to the displayed main case (0 for local assistance). */
int mod_duty_backup(PeoFrameCtx *ctx, int kind, int token);
int mod_duty_backup_status(const PeoFrameCtx *ctx, int kind);
