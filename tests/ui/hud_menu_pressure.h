#pragma once

static void test_menu_pressure(void) {
    pending(90U);
    for (unsigned j=0;j<DUTY_SHEETS;++j)
        dispatch_sheets[j]=(HudAtlasSlot){.ready=1,.submitted=1,.dict_key=23+j,.tex_hash=29+j};
    DutyDisplay d={.open=1,.index=4,.start=3,.count=3,.total=8,.title="警员执勤",
        .row={{"请求增援","",0,""},{"肇事逃逸","东北 246 m",0,""},{"接受派单","",0,""}}};
    for (int mdt=0;mdt<2;++mdt) {
        d.open=1+mdt;
        d.mdt=(DutyMdtView){.open=mdt,.tab=MDT_CASES,.action="选择案件"};
        mod_hud_gfx_panel(&d);
        unsigned full=dispatch_draw.menu.count, focus=dispatch_draw.focus.count;
        assert(focus>10 && focus<full);
        uint32_t start=UINT32_MAX-300U;
        for (unsigned i=0;i<60;++i) {
            mod_hud_gfx_panel(&d);
            unsigned left=full-(i%2==0), initial=left;
            draws=0;
            memset(sprite_queue,0,sizeof(sprite_queue));
            dispatch_draw.visible=dispatch_paint_menu(&left,start+i*16U);
            assert(mod_hud_gfx_panel_visible() && draws==focus && left==initial-focus);
        }
        unsigned left=focus-1;
        draws=0;
        dispatch_draw.visible=dispatch_paint_menu(&left,start+960U);
        assert(!mod_hud_gfx_panel_visible() && !draws && left==focus-1);
        left=full;
        dispatch_draw.visible=dispatch_paint_menu(&left,start+1600U);
        assert(mod_hud_gfx_panel_visible() && draws==full && !left);
        d.index=3;
        mod_hud_gfx_panel(&d);
        assert(!mod_hud_gfx_panel_visible());
        d.index=7;
        mod_hud_gfx_panel(&d);
        left=400;
        assert(!dispatch_paint_menu(&left,start+1700U) && left==400);
        d.index=4;
        mod_hud_gfx_panel(NULL);
    }
    /* The operation is in the subtitle on a confirmation page. */
    d=(DutyDisplay){.open=3,.count=2,.total=2,.index=1,.title="确认操作",
        .subtitle="请求增援 / 肇事逃逸",.row={{"取消","",0,""},{"确认执行","",0,""}}};
    mod_hud_gfx_panel(&d);
    const char *label=d.subtitle;
    unsigned i=1;
    while (*label) {
        unsigned glyph=dispatch_glyph(&label);
        if (glyph) assert(dispatch_draw.focus.quads[i++].glyph==glyph);
    }
    unsigned left=dispatch_draw.focus.count;
    draws=0;
    assert(left && dispatch_paint_menu(&left,100U) && !left);
    memset(d.subtitle,'W',sizeof(d.subtitle)-1);
    mod_hud_gfx_panel(&d);
    left=dispatch_draw.menu.count-1;
    draws=0;
    assert(!dispatch_paint_menu(&left,110U) && !draws);
    d=(DutyDisplay){.open=2,.mdt={.open=1,.title="暂无记录"}};
    mod_hud_gfx_panel(&d);
    left=dispatch_draw.menu.count;
    assert(dispatch_paint_menu(&left,120U) && !left);
    mod_hud_gfx_panel(NULL);
    draws=0;
    puts("PASS duty and MDT keep one actionable row across fluctuating budgets, clock wrap and selection changes");
}
