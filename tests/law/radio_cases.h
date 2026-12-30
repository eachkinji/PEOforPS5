/* Real duty, LAW, radio and board. Only the physical callout scene is mocked. */
#include "duty_radio_panel.h"

static int32_t *radio_snapshot(void) {
    mod_callouts_publish(&frame,&page.tel.phone);
    int32_t *v=duty_model();
    duty_radio_sync(&frame,v);
    return v;
}

static void duty_radio_cases(void) {
    reset();
    int32_t *v=radio_snapshot();
    assert(!duty_radio_count() && !duty_radio_command(&frame,v,DUTY_RADIO_COPY));
    duty_start();
    page.cfg.callout_mask=15;
    radio_snapshot();
    assert(duty_radio_count()==1 && strstr(duty_radio_line(0,1),"On duty"));
    assert(duty_radio_command(&frame,v,DUTY_RADIO_BUSY) && duty_board_held());
    frame.now_ms+=60000;
    radio_snapshot();
    assert(!v[PH_DUTY_OFFER] && duty_radio_count()==2);
    assert(duty_radio_command(&frame,v,DUTY_RADIO_STATUS));
    assert(strstr(duty_radio_line(0,1),"Busy"));
    assert(!duty_radio_command(&frame,v,DUTY_RADIO_REQUEST) && !simulated_callout.id);
    simulated_callout=(PeoCalloutInfo){.serial=1001,.id=CO_BANK_ALERT,.stage=2,.site=1,.noticed=1};
    assert(duty_radio_command(&frame,v,DUTY_RADIO_REQUEST));
    assert(!duty_board_held());
    /* 免接单直派：现场大案立即可被调度直接激活，不再等待手动接单确认 */
    int token=radio_snapshot()[PH_DUTY_EVENT_ACTIVE];
    assert(token && !v[PH_DUTY_OFFER] && simulated_callout.accepted &&
           strstr(duty_radio_line(0,1),"Assigned"));
    int n=duty_radio_count();
    radio_snapshot();
    assert(n==duty_radio_count() && !mod_duty_command(&frame,PH_DUTY_LEAVE,token+1));
    assert(!duty_radio_command(&frame,v,DUTY_RADIO_REQUEST));
    assert(!duty_radio_command(&frame,v,DUTY_RADIO_BUSY));
    assert(mod_duty_command(&frame,PH_DUTY_LEAVE,token));
    radio_snapshot();
    assert(strstr(duty_radio_line(0,1),"Interrupted"));
    assert(simulated_callout.serial==1001 && !simulated_callout.accepted);
    assert(!duty_radio_command(&frame,v,DUTY_RADIO_REQUEST));
    simulated_callout=(PeoCalloutInfo){.serial=1002,.id=CO_ACCIDENT,.stage=2,.site=1,.noticed=1};
    assert(duty_radio_command(&frame,v,DUTY_RADIO_REQUEST));
    int next=radio_snapshot()[PH_DUTY_EVENT_ACTIVE];
    assert(next && next!=token && simulated_callout.accepted &&
           strstr(duty_radio_line(0,1),"Assigned"));
    assert(!duty_radio_command(&frame,v,DUTY_RADIO_REQUEST));
    assert(duty_radio_command(&frame,v,DUTY_RADIO_COPY) && strstr(duty_radio_line(0,0),"10-4"));
    duty_radio_support(DUTY_BACKUP_CHASE,1);
    assert(strstr(duty_radio_line(0,1),"Pursuit"));
    duty_radio_support(DUTY_BACKUP_CANCEL,1);
    assert(strstr(duty_radio_line(0,1),"Code 4"));
    simulated_callout.resolved=1;
    radio_snapshot();
    assert(!v[PH_DUTY_EVENT_ACTIVE] && strstr(duty_radio_line(0,1),"Secure"));
    duty_career_taken();
    duty_career_review(1,1,1);
    duty_career_taken();
    duty_career_review(2,2,1);
    radio_snapshot();
    assert(strstr(duty_radio_line(0,1),"Handover") && strstr(duty_radio_line(1,1),"Booked"));
    for (int i=0; i<20; ++i) assert(duty_radio_command(&frame,v,DUTY_RADIO_STATUS));
    assert(duty_radio_count()==RADIO_LOG_SIZE && !*duty_radio_line(-1,0) &&
           !*duty_radio_line(RADIO_LOG_SIZE,1));
    assert(duty_radio_command(&frame,v,DUTY_RADIO_BUSY));
    assert(duty_radio_command(&frame,v,DUTY_RADIO_AVAILABLE) && !duty_board_held());
    ++frame.player_ref.hi;
    assert(!duty_radio_command(&frame,v,DUTY_RADIO_BUSY));
    mod_duty_update(&frame);
    radio_snapshot();
    assert(!duty_radio_count() && !duty_board_held());

    /* 先上岗并切至 10-6 忙碌态，再报案绑定以验证解除忙碌后由调度免接单直派真实案件 */
    reset();
    peo_law_frame_begin(&frame);
    duty_start();
    radio_snapshot();
    assert(duty_radio_command(&frame,v,DUTY_RADIO_BUSY));
    PeoPedSnap *suspect = entities[2].p;
    assert(peo_law_submit(&frame, suspect->ref, suspect->pos, PEO_CRIME_ASSAULT_ARMED, 3, 1) == PEO_LAW_DISPATCH_REQUESTED);
    wanted(2, 3, 702);
    peo_law_frame_begin(&frame);
    frame.now_ms+=25000;
    peo_law_frame_begin(&frame);
    radio_snapshot();
    assert(v[PH_DUTY_COUNT] && !v[PH_DUTY_SELECTED] && !v[PH_DUTY_OFFER]);
    assert(duty_radio_command(&frame,v,DUTY_RADIO_REQUEST));
    token=radio_snapshot()[PH_DUTY_SELECTED];
    assert(token && !simulated_callout.id && token==v[PH_DUTY_AT(0,DUTY_TOKEN)] &&
           reports==1 && dispatches[2]==1);
    PeoDutyCase confirmed;
    assert(peo_law_duty_case(suspect,&confirmed));
    assert(mod_duty_radio_subject(suspect,&confirmed));
    ++confirmed.reported_ms;
    assert(!mod_duty_radio_subject(suspect,&confirmed));
    --confirmed.reported_ms;
    ++confirmed.incident;
    assert(!mod_duty_radio_subject(suspect,&confirmed));
    puts("PASS duty radio availability, existing incidents, real case priority, replies and bounded transcript");
}
