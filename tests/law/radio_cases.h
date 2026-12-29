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
    int token=radio_snapshot()[PH_DUTY_OFFER];
    assert(token && strstr(duty_radio_line(0,1),"Bank alarm"));
    int n=duty_radio_count();
    radio_snapshot();
    assert(n==duty_radio_count() && !mod_duty_command(&frame,PH_DUTY_DECLINE,token+1));
    assert(!duty_radio_command(&frame,v,DUTY_RADIO_REQUEST));
    assert(!duty_radio_command(&frame,v,DUTY_RADIO_BUSY));
    assert(mod_duty_command(&frame,PH_DUTY_DECLINE,token));
    radio_snapshot();
    assert(strstr(duty_radio_line(0,1),"declined"));
    assert(simulated_callout.serial==1001 && !simulated_callout.accepted);
    assert(!duty_radio_command(&frame,v,DUTY_RADIO_REQUEST));
    simulated_callout=(PeoCalloutInfo){.serial=1002,.id=CO_ACCIDENT,.stage=2,.site=1,.noticed=1};
    assert(duty_radio_command(&frame,v,DUTY_RADIO_REQUEST));
    int next=radio_snapshot()[PH_DUTY_OFFER];
    assert(next && next!=token && !mod_duty_command(&frame,PH_DUTY_ACCEPT,token));
    assert(mod_duty_command(&frame,PH_DUTY_ACCEPT,next));
    radio_snapshot();
    assert(v[PH_DUTY_EVENT_ACTIVE]==next && strstr(duty_radio_line(0,1),"Assigned"));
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

    PeoPedSnap *suspect = report_case(3);
    duty_start();
    radio_snapshot();
    assert(duty_radio_command(&frame,v,DUTY_RADIO_BUSY));
    frame.now_ms+=25000;
    radio_snapshot();
    assert(v[PH_DUTY_COUNT] && !v[PH_DUTY_OFFER]);
    assert(duty_radio_command(&frame,v,DUTY_RADIO_REQUEST));
    token=radio_snapshot()[PH_DUTY_OFFER];
    assert(token && !simulated_callout.id && token==v[PH_DUTY_AT(0,DUTY_TOKEN)]);
    assert(mod_duty_command(&frame,PH_DUTY_ACCEPT,token));
    radio_snapshot();
    assert(v[PH_DUTY_SELECTED]==token && reports==1 && dispatches[2]==1);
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
