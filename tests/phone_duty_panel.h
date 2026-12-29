/* Integration from normalized controller edges through entry.c, duty and the
 * shared case board to the HUD. Raw hardware masking is tested in tests/ui.
 * Deliberately never run a phone poll or submit a command in this sequence. */
static void panel_press(int button) {
    ++g_frame.now_ms;
    dp_input(&page,&g_frame,button);
    assert(!!panel_view.open == !!panel_input);
    if (panel_view.open) {
        assert(panel_view.count>0 && panel_view.count<=DUTY_WINDOW);
        assert(panel_view.index>=panel_view.start && panel_view.index<panel_view.start+panel_view.count);
    }
}

static void panel_seek(int op, int arg) {
    for (int i=0; i<panel_view.total; ++i) {
        int at=panel_view.index-panel_view.start;
        assert(panel_view.open && panel_view.row[at].name[0]);
        if (dp.action[at].op==op && dp.action[at].arg==arg) {
            assert(!panel_view.row[at].disabled);
            return;
        }
        panel_press(DUTY_PANEL_DOWN);
    }
    assert(0 && "missing panel action");
}

static void panel_select(int op, int arg) {
    panel_seek(op,arg);
    panel_press(DUTY_PANEL_OK);
}

static void test_panel_instruments(void) {
    PeoPedSnap saved=g_frame.peds[0];
    assert(!g_frame.ped_count && !panel_input);
    panel_press(DUTY_PANEL_MENU);
    panel_seek(DP_PAGE,DP_MDT);
    const PatrolFixture denied[]={
        {0}, {.car=PATROL_CAR,.civilian=1}, {.car=PATROL_CAR,.passenger=1},
        {.car=PATROL_CAR,.shooting=1}, {.car=PATROL_CAR,.speed=1.f}
    };
    for (unsigned i=0;i<sizeof(denied)/sizeof(denied[0]);++i) {
        patrol=denied[i];
        panel_press(DUTY_PANEL_OK);
        assert(panel_view.open==DP_HOME && panel_input==1 && panel_view.error && !panel_view.mdt.open);
    }

    patrol=(PatrolFixture){.car=PATROL_CAR,.traffic=1};
    g_frame.ped_count=1;
    g_frame.peds[0]=(PeoPedSnap){.ref={FRONT_DRIVER,1},.ptr=npc[FRONT_DRIVER],.slot=FRONT_DRIVER,
                                 .in_vehicle=1,.pos=peo_ent_coords((PeoEntityRef){FRONT_CAR,1})};
    panel_press(DUTY_PANEL_OK);
    assert(panel_input==2 && panel_view.mdt.open && panel_view.mdt.tab==MDT_CASES);
    assert(!dp.radar_on && panel_view.radar.active && !dp.file_count);
    /* Repeated shortcuts from deep inside the terminal may not grow
     * the trail, lose the terminal trigger mode or block confirmation. */
    for (int n=0;n<14;++n) {
        dp_go(DP_FIELD);
        dp_go(DP_CHECKS);
        dp_go(DP_EVIDENCE);
        dp_go(DP_RADIO);
        dp_go(DP_FIELD);
        assert(dp.depth==2 && dp.here.page==DP_FIELD && panel_input==2);
    }
    dp_back();
    assert(dp.here.page==DP_MDT && dp.depth==1);
    /* Publish a pair in the empty list, reorder them, then withdraw the
     * selected case. Cross must never act on the other case underneath. */
    int32_t *board=page.tel.phone.value;
    board[PH_DUTY_COUNT]=2;
    board[PH_DUTY_AT(0,DUTY_TOKEN)]=151;
    board[PH_DUTY_AT(1,DUTY_TOKEN)]=152;
    board[PH_DUTY_AT(0,DUTY_STATE)]=board[PH_DUTY_AT(1,DUTY_STATE)]=DUTY_VISIBLE;
    dp_publish(&g_frame,board);
    assert(dp.selection_lost && panel_view.mdt.open);
    panel_press(DUTY_PANEL_DOWN);
    assert(!dp.selection_lost && dp.action[panel_view.index].token==152);
    board[PH_DUTY_AT(0,DUTY_TOKEN)]=152;
    board[PH_DUTY_AT(1,DUTY_TOKEN)]=151;
    dp_publish(&g_frame,board);
    assert(panel_view.index==0 && dp.action[0].token==152);
    board[PH_DUTY_COUNT]=1;
    board[PH_DUTY_AT(0,DUTY_TOKEN)]=151;
    dp_publish(&g_frame,board);
    assert(dp.selection_lost);
    panel_press(DUTY_PANEL_OK);
    assert(panel_view.mdt.open && dp.selection_lost && !board[PH_DUTY_SELECTED]);
    refresh_phone_state(&page,&g_frame);
    assert(!board[PH_DUTY_COUNT]);
    for (int i=1;i<=MDT_TABS;++i) {
        panel_press(DUTY_PANEL_RIGHT);
        assert(panel_view.mdt.open && panel_view.mdt.tab==i%MDT_TABS && !panel_view.index);
        if (i==MDT_CARS) {
            assert(panel_view.total==2 && strstr(panel_view.mdt.title,"LE-123456"));
            assert(strstr(panel_view.mdt.detail[1],"72 km/h") && strstr(panel_view.mdt.detail[2],"未核实"));
            panel_press(DUTY_PANEL_DOWN);
            assert(panel_view.index==1 && !panel_view.mdt.detail[1][0]);
        }
    }
    panel_press(DUTY_PANEL_LEFT);
    assert(panel_view.mdt.tab==MDT_SHIFT);
    panel_select(DP_PAGE,DP_REPORT);
    assert(panel_input==2 && panel_view.open==DP_REPORT);
    panel_press(DUTY_PANEL_BACK);
    assert(panel_input==2 && panel_view.mdt.tab==MDT_SHIFT);
    panel_press(DUTY_PANEL_BACK);
    assert(panel_input==1 && panel_view.open==DP_HOME && !panel_view.radar.active);

    panel_select(DP_PAGE,DP_INSTRUMENT);
    panel_select(DP_RADAR,0);
    assert(panel_view.radar.front.present && !panel_view.radar.rear.present && !panel_view.radar.locked);
    panel_select(DP_LOCK,0);
    assert(panel_view.radar.locked==1 && !panel_view.radar.lost);
    patrol.traffic=0;
    g_frame.ped_count=0;
    g_frame.peds[0]=saved;
    g_frame.now_ms+=300;
    refresh_phone_state(&page,&g_frame);
    assert(panel_view.radar.lost && !panel_view.radar.front.present && !panel_view.cases && !dp.file_count);
    panel_select(DP_RADAR,0);
    assert(!panel_view.radar.active && !dp.radar_lock);

    /* Losing the driving seat invalidates nested pages as well as the
     * terminal itself. Check both the publication and pad input paths. */
    panel_select(DP_PAGE,DP_MDT);
    assert(panel_input==2 && panel_view.mdt.open);
    patrol.speed=2.f;
    refresh_phone_state(&page,&g_frame);
    assert(!panel_input && !panel_view.open && !panel_view.radar.active);
    patrol.speed=0.f;
    panel_press(DUTY_PANEL_MENU);
    panel_select(DP_PAGE,DP_MDT);
    panel_press(DUTY_PANEL_LEFT);
    panel_select(DP_PAGE,DP_REPORT);
    patrol.car=SECOND_CAR;
    panel_press(DUTY_PANEL_OK);
    assert(!panel_input && !panel_view.open && !dp.mdt_depth);
    patrol=(PatrolFixture){0};
    refresh_phone_state(&page,&g_frame);
    puts("PASS parked police driver, MDT tabs, radar read/lock/loss and terminal safety");
}

static void test_standalone_panel(void) {
    const int32_t *v=page.tel.phone.value;
    int peds=g_frame.ped_count, mobile=handset;
    uint32_t mailbox=page.cmd_seq;
    page.cfg.fruitbasket_enabled=page.cfg.vcpd_phone_app_enabled=0;
    handset=-1;
    g_frame.player_pos=(PeoVec3){-1258.06f,-1411.74f,5.77f};
    g_frame.ped_count=0;
    backup_ms=0;
    panel_press(DUTY_PANEL_RADIO);
    assert(!panel_input);
    panel_press(DUTY_PANEL_MENU);
    assert(panel_view.open==DP_HOME && !panel_view.active && v[PH_DUTY_REASON]==DUTY_OK);
    assert(!remote_action(&page,&g_frame,PEO_CMD_PHONE,PH_DUTY_SET,v[PH_DUTY_KEY]));
    panel_seek(DP_CHOOSE,PH_DUTY_AGENCY);
    int agency=(v[PH_DUTY_AGENCY]+1)%3;
    panel_press(DUTY_PANEL_RIGHT);
    assert(v[PH_DUTY_AGENCY]==agency);
    panel_seek(DP_CHOOSE,PH_DUTY_UNIFORM);
    int uniform=(v[PH_DUTY_UNIFORM]+1)%3;
    panel_press(DUTY_PANEL_RIGHT);
    assert(v[PH_DUTY_UNIFORM]==uniform);
    assert(panel_view.shift.active && panel_view.shift.agency==agency && panel_view.shift.uniform==uniform);
    int plans=mock_plan_calls;
    panel_seek(DP_PLAN,0);
    assert(panel_view.shift.automatic);
    panel_press(DUTY_PANEL_RIGHT);
    assert(!panel_view.shift.automatic && !panel_view.shift.riot);
    panel_press(DUTY_PANEL_RIGHT);
    assert(panel_view.shift.riot && !panel_view.shift.automatic && mock_plan_calls==plans);
    panel_seek(DP_COMMAND,PH_DUTY_SET);
    panel_visible=0;
    panel_press(DUTY_PANEL_OK);
    assert(!g_frame.player_on_duty && mock_plan_calls==plans);
    panel_visible=1;
    panel_press(DUTY_PANEL_OK);
    assert(!panel_input && panel_view.active && v[PH_DUTY_ACTIVE] && g_frame.player_on_duty);
    assert(simulated_agency==agency && simulated_uniform==uniform);
    assert(!strcmp(panel_view.clock,"17:09") && !strcmp(panel_view.code,"10-8"));
    assert(!panel_view.shift.active && mock_plan_calls==plans+1 && mock_car_plan==DUTY_CAR_RIOT);
    assert(v[PH_DUTY_CAR]==DUTY_UNIT_NONE);
    test_panel_instruments();

    panel_press(DUTY_PANEL_RADIO);
    assert(!panel_input); /* No in-world shortcuts, including while on duty. */
    panel_press(DUTY_PANEL_MENU);
    panel_select(DP_PAGE,DP_UNIT);
    panel_select(DP_COMMAND,PH_DUTY_GARAGE);
    assert(v[PH_DUTY_CAR]==DUTY_UNIT_PENDING);
    panel_select(DP_COMMAND,PH_DUTY_GARAGE);
    assert(v[PH_DUTY_CAR]==DUTY_UNIT_NONE);
    panel_press(DUTY_PANEL_BACK);
    panel_press(DUTY_PANEL_RADIO);
    assert(panel_view.open==DP_RADIO);
    panel_press(DUTY_PANEL_BACKUP);
    assert(panel_view.open==DP_BACKUP);
    panel_press(DUTY_PANEL_BACK);
    assert(panel_view.open==DP_HOME);
    panel_press(DUTY_PANEL_RADIO);
    panel_select(DP_AIR,DUTY_RADIO_BUSY);
    assert(panel_view.busy && !strcmp(panel_view.code,"10-6"));
    assert(panel_view.radio_count && panel_view.radio_life && panel_view.radio[0][0]);
    panel_select(DP_AIR,DUTY_RADIO_AVAILABLE);
    assert(!panel_view.busy);
    panel_seek(DP_CHOOSE,PH_SCANNER);
    panel_press(DUTY_PANEL_LEFT);
    assert(panel_scanner==2 && !v[PH_DUTY_RADIO]);
    panel_press(DUTY_PANEL_RIGHT);
    assert(!panel_scanner);
    panel_select(DP_PAGE,DP_GUIDE);
    assert(panel_view.open==DP_GUIDE && panel_view.total==CO_COUNT-1);
    panel_press(DUTY_PANEL_RIGHT);
    assert(panel_view.index==DUTY_WINDOW && panel_view.start>0);
    for (int i=1;i<CO_COUNT;++i) {
        assert(dp.action[panel_view.index-panel_view.start].op==DP_INFO);
        int id=panel_view.index+1;
        if (id==CO_BAG_SNATCH || id==CO_DEALING)
            assert(strstr(panel_view.help,"黄圈嫌疑人") && strstr(panel_view.help,"查证"));
        if (id==CO_ACCIDENT) assert(strstr(panel_view.help,"自动结束"));
        panel_press(DUTY_PANEL_OK);
        assert(panel_view.open==DP_GUIDE && !simulated_callout.id && !panel_view.offer);
        panel_press(DUTY_PANEL_DOWN);
    }
    panel_press(DUTY_PANEL_BACK);
    assert(panel_view.open==DP_RADIO);
    panel_select(DP_AIR,DUTY_RADIO_REQUEST);
    assert(panel_view.open==DP_RADIO && panel_view.error && strstr(panel_view.notice,"无可用警情"));
    assert(!panel_view.offer && !simulated_callout.id);
    /* Dispatch an existing event. A busy officer cannot receive it until
     * they explicitly ask the board for available work. */
    panel_select(DP_AIR,DUTY_RADIO_BUSY);
    simulated_callout=(PeoCalloutInfo){.id=CO_BANK_ALERT,.stage=2,.site=1,.noticed=1,.serial=123,
                                      .point={-1240.f,-1400.f,5.f}};
    refresh_phone_state(&page,&g_frame);
    assert(!panel_view.offer);
    panel_select(DP_AIR,DUTY_RADIO_REQUEST);
    int declined=panel_view.offer;
    assert(declined && !panel_input && !simulated_callout.accepted && !pin_live[2]);
    assert(strstr(panel_view.title_hud,"银行") && panel_view.progress==100);
    panel_press(DUTY_PANEL_MENU);
    assert(panel_view.open==DP_CASES && dp.action[0].arg==PH_DUTY_ACCEPT);
    panel_press(DUTY_PANEL_BACK);
    assert(panel_view.open==DP_HOME);
    panel_press(DUTY_PANEL_CLOSE);
    panel_press(DUTY_PANEL_MENU);
    panel_press(DUTY_PANEL_DOWN);
    assert(dp.action[1].arg==PH_DUTY_DECLINE);
    panel_press(DUTY_PANEL_OK);
    assert(!panel_view.offer && simulated_callout.serial==123 && !simulated_callout.accepted);
    refresh_phone_state(&page,&g_frame);
    assert(!panel_view.offer && simulated_callout.id==CO_BANK_ALERT && !v[PH_DUTY_SELECTED]);
    panel_press(DUTY_PANEL_MENU);
    panel_press(DUTY_PANEL_RADIO);
    panel_select(DP_PAGE,DP_MESSAGES);
    assert(panel_view.open==DP_MESSAGES && strstr(panel_view.row[0].name,"拒绝"));
    panel_press(DUTY_PANEL_BACK);
    assert(panel_view.open==DP_RADIO);

    simulated_callout=(PeoCalloutInfo){0}; /* Independent scene cleared by the game. */
    g_frame.ped_count=peds;
    g_frame.player_pos=(PeoVec3){0};
    refresh_phone_state(&page,&g_frame);
    assert(v[PH_DUTY_COUNT]==2);
    panel_select(DP_AIR,DUTY_RADIO_REQUEST);
    int token=panel_view.offer;
    assert(token && token!=declined && !panel_input && strstr(panel_view.title_hud,"枪击"));
    g_frame.now_ms+=3000;
    refresh_phone_state(&page,&g_frame);
    assert(panel_view.progress==85 && v[PH_DUTY_SECONDS]==17);
    panel_press(DUTY_PANEL_MENU);
    assert(panel_view.open==DP_CASES && dp.action[0].arg==PH_DUTY_ACCEPT);
    panel_press(DUTY_PANEL_OK);
    assert(!panel_input && !panel_view.offer && v[PH_DUTY_SELECTED]==token);
    assert(!strcmp(panel_view.code,"10-32") && !mod_duty_command(&g_frame,PH_DUTY_ACCEPT,declined));
    panel_press(DUTY_PANEL_MENU);
    panel_press(DUTY_PANEL_BACKUP);
    assert(panel_view.open==DP_BACKUP && panel_view.total==DUTY_BACKUP_COUNT);
    panel_select(DP_AID,DUTY_BACKUP_POLICE);
    assert(!panel_input && backup_ms && v[PH_DUTY_SELECTED]==token);
    panel_press(DUTY_PANEL_MENU);
    panel_select(DP_PAGE,DP_FIELD);
    panel_select(DP_COMMAND,PH_DUTY_STOP);
    assert(v[PH_DUTY_FIELD]==DUTY_F_STOPPED && !strcmp(panel_view.code,"10-50"));
    panel_select(DP_PAGE,DP_CHECKS);
    assert(!panel_view.document_open && !dp.file_count);
    int evidence=v[PH_DUTY_EVIDENCE];
    panel_select(DP_COMMAND,PH_DUTY_ID);
    assert((v[PH_DUTY_TESTS]&DE_ID) && v[PH_DUTY_EVIDENCE]==evidence);
    assert(panel_view.document_open && panel_view.document.token==token && panel_view.document.tests==DE_ID);
    assert(panel_view.document.number==731925 && !panel_view.document.plate && dp.file_count==1);
    panel_select(DP_PAGE,DP_EVIDENCE);
    assert(panel_view.open==DP_EVIDENCE && panel_view.document_open && dp.file_count==1);
    panel_press(DUTY_PANEL_CLOSE);
    assert(!panel_input && v[PH_DUTY_SELECTED]==token);

    /* A refreshed incident must invalidate the end-assignment confirmation. */
    panel_press(DUTY_PANEL_MENU);
    panel_press(DUTY_PANEL_RADIO);
    panel_select(DP_COMMAND,PH_DUTY_LEAVE);
    assert(panel_view.open==DP_CONFIRM && v[PH_DUTY_SELECTED]==token);
    ++gun_report_ms;
    refresh_phone_state(&page,&g_frame);
    panel_select(DP_COMMAND,PH_DUTY_LEAVE);
    assert(panel_view.error && g_frame.player_on_duty && !v[PH_DUTY_SELECTED]);
    panel_press(DUTY_PANEL_CLOSE);
    assert(!panel_view.document.active && dp.file_count==1);
    patrol=(PatrolFixture){.car=PATROL_CAR};
    panel_press(DUTY_PANEL_MENU);
    if (panel_view.open==DP_CASES) panel_press(DUTY_PANEL_BACK);
    panel_select(DP_PAGE,DP_MDT);
    panel_press(DUTY_PANEL_RIGHT);
    assert(panel_view.mdt.tab==MDT_RECORDS && panel_view.total==1 && !strcmp(panel_view.mdt.title,"LD-731925"));
    panel_press(DUTY_PANEL_OK);
    assert(panel_view.mdt.open && !v[PH_DUTY_SELECTED] && !panel_view.document_open);
    panel_press(DUTY_PANEL_CLOSE);
    patrol=(PatrolFixture){0};
    panel_press(DUTY_PANEL_MENU);
    panel_select(DP_COMMAND,PH_DUTY_SET);
    assert(panel_view.open==DP_CONFIRM && g_frame.player_on_duty);
    panel_select(DP_COMMAND,PH_DUTY_SET);
    assert(!g_frame.player_on_duty && !panel_input && !panel_view.active && !duty_radio_count());
    assert(!dp.file_count && !dp.files[0].number && !panel_view.document.active && !panel_view.radar.active);
    assert(handset==-1 && !calls && !canceled && !mod_interact_is_calling() && page.cmd_seq==mailbox);
    page.cfg.fruitbasket_enabled=page.cfg.vcpd_phone_app_enabled=1;
    handset=mobile;
    refresh_phone_state(&page,&g_frame);
    puts("PASS phone disabled: sign-in, HUD, paging, radio, decline, accept, backup, stop, stale confirmation, sign-out");
}
