/* Private scene checks. Observations never allocate a case, assign a crime
 * or move an actor. All distance tests use the current frame. */
#pragma once

static void inspection_notice(const char *cn, const char *en) {
    peo_hud_try_notice(peo_language_chinese() ? cn : en);
}

static int inspection_active(const PeoFrameCtx *ctx) {
    return scene.inspect.attending && ctx->player_on_duty;
}

/* Dispatch retires its area marker when it opens the individual case.
 * Keep one small objective on the actual person or vehicle to inspect. */
enum { GUIDE_CAR = 1, GUIDE_SUBJECT };
static void inspection_hint(const PeoFrameCtx *ctx, PeoVec3 pos, int role) {
    Inspection *s = &scene.inspect;
    float range = peo_dist(ctx->player_pos,pos);
    if (!(range <= 140.f)) return;
    s->guiding = 1;
    if (!s->pin_tried || ctx->now_ms - s->pin_ms >= (s->pin ? 750U : 3000U)) {
        s->pin_ms = ctx->now_ms;
        s->pin_tried = 1;
        if (s->pin && !peo_blip_exists(s->pin)) s->pin = 0;
        if (!s->pin) {
            int32_t pin = peo_blip_add_radius(PEO_BLIP_STYLE_RADIUS,pos,4.f);
            if (pin > 0 && peo_blip_exists(pin)) {
                peo_blip_add_modifier(pin,PEO_BLIP_MOD_YELLOW);
                s->pin = pin;
                s->pin_pos = pos;
            }
        } else if (peo_dist_sq(s->pin_pos,pos) > 1.f) {
            peo_blip_set_coords(s->pin,pos);
            s->pin_pos = pos;
        }
    }
    if (s->prompted == role && ctx->now_ms - s->notice_ms < 8000U) return;
    int en = !peo_language_chinese();
    const char *who = role == GUIDE_CAR ? (en ? "Car" : "事故车") :
                                         (en ? "Subject" : "待查当事人");
    const char *hint;
    if (role == GUIDE_CAR)
        hint = en ? "Face car on foot within 5 m for 1.5 s" : "步行至5米内面向车身1.5秒";
    else if (s->finding)
        hint = en ? "Check the suspect's belongings" : "检查嫌疑人随身物品";
    else
        hint = en ? "Approach, stop and check ID" : "靠近后拦停并查验证件";
    static char line[144];
    peo_snprintf(line,sizeof(line),en ? "%s  %s %d m  %s" : "%s  %s%d米  %s",
                 who,duty_bearing_text[duty_direction(ctx->player_pos,pos)][en],(int)(range+.5f),hint);
    if (peo_hud_try_notice(line)) {
        s->prompted = (uint8_t)role;
        s->notice_ms = ctx->now_ms;
    }
}

static int in_view(const PeoFrameCtx *ctx, PeoEntityRef r, PeoVec3 pos, float metres) {
    return peo_dist_sq(ctx->player_pos, pos) <= metres * metres &&
           peo_ent_on_screen(r) && peo_ent_has_los(ctx->player_ref, r);
}

/* One uninterrupted inspection at a time. A long frame gap (pause, loading,
 * missing sample) must not count as time spent looking at a car. */
static int examine(const PeoFrameCtx *ctx, int index, uint32_t duration) {
    Inspection *s = &scene.inspect;
    if (index < 0 || peo_ped_is_in_any_vehicle(ctx->player_ref) ||
        !(peo_ent_speed(ctx->player_ref) < 1.8f)) {
        s->checking = 0;
        return 0;
    }
    if (s->checking != index + 1 || ctx->now_ms - s->sample_ms > 850U) {
        s->checking = (uint8_t)(index + 1);
        s->since = ctx->now_ms;
    }
    s->sample_ms = ctx->now_ms;
    if (ctx->now_ms - s->since < duration) return 0;
    s->checking = 0;
    return 1;
}

static int both_visible(const PeoFrameCtx *ctx, const PeoPedSnap **p) {
    return ctx->player_on_duty && in_view(ctx, p[0]->ref, p[0]->pos, 32.f) &&
           in_view(ctx, p[1]->ref, p[1]->pos, 32.f);
}

/* Only a direct sighting of both contact and separation can support a
 * field check. Neither a task, a bystander nor a later visit gives evidence. */
static void inspect_exchange(const PeoFrameCtx *ctx, const PeoPedSnap **p) {
    Inspection *s = &scene.inspect;
    if (s->separated || !s->contact_seen || !p[1] || p[0]->in_vehicle || p[1]->in_vehicle ||
        scene.actors[1].handed || ctx->now_ms - scene.actors[0].order_ms > 12000U ||
        peo_dist_sq(s->contact, p[0]->pos) < 9.f ||
        peo_dist_sq(p[0]->pos, p[1]->pos) < 12.25f) return;
    s->separated = 1;
    s->finding = both_visible(ctx,p);
    if (s->finding && inspection_active(ctx))
        inspection_notice("已目击接触后离开，可核查随身物品",
                          "Contact and departure observed. Check belongings.");
}

static void guide_foot(const PeoFrameCtx *ctx, const PeoPedSnap **p) {
    if (!inspection_active(ctx)) return;
    /* Once LAW or the field officer takes custody, their UI owns tracking. */
    if (!scene.actors[0].handed && !p[0]->in_vehicle)
        inspection_hint(ctx,p[0]->pos,GUIDE_SUBJECT);
}

static int crash_done(void) {
    return scene.inspect.checked == (1U << scene.count) - 1U;
}

/* Each mark belongs to one original, halted car. A driver being a participant
 * doesn't imply responsibility for a crash. Never clear engine damage flags. */
static void inspect_crash(const PeoFrameCtx *ctx) {
    Inspection *s = &scene.inspect;
    if (crash_done()) return;
    int target = -1;
    float nearest = 26.f, range = 19601.f;
    PeoVec3 hint = {0};
    for (int i = 0; i < scene.count; ++i) {
        const Actor *a = &scene.actors[i];
        if ((s->checked & (1U<<i)) || a->step < 2 || !same_car(ctx,a) ||
            !(peo_ent_speed(a->car) < 0.8f)) continue;
        PeoVec3 position = peo_ent_coords(a->car);
        float d = peo_dist_sq(ctx->player_pos,position);
        if (d < range) { range = d; hint = position; }
        if (d < nearest && in_view(ctx,a->car,position,5.f)) {
            target = i;
            nearest = d;
        }
    }
    if (!examine(ctx,target,1500U)) {
        if (range <= 19600.f) inspection_hint(ctx,hint,GUIDE_CAR);
        return;
    }
    s->checked |= (uint8_t)(1U<<target);
    s->prompted = 0;
    int damage = 0;
    PeoEntityRef car = scene.actors[target].car;
    for (int i = 0; i < scene.count; ++i) {
        if (i == target || !same_car(ctx, &scene.actors[i])) continue;
        PeoEntityRef other = scene.actors[i].car;
        if (peo_ent_damaged_by(car,other) || peo_ent_damaged_by(other,car)) damage = 1;
    }
    if (crash_done()) {
        inspection_notice("车辆核查完成，退至路边等待车辆驶离", "Cars checked. Stand clear while traffic departs.");
    } else {
        inspection_notice(damage ? "已记录车辆间碰撞痕迹，检查下一辆车" :
                                   "未见明确碰撞痕迹，检查下一辆车",
                          damage ? "Vehicle contact recorded. Check the next car." :
                                   "No confirmed contact. Check the next car.");
    }
}

/* Road-node heading alone can run either way on a two-way road. Use another
 * moving driver on the same strip to orient the tangent; no case on a U-turn
 * into a different lane. The reference driver never receives any task. */
static int measure_flow(const PeoFrameCtx *ctx, const Actor *a, PeoVec3 origin) {
    Inspection *s = &scene.inspect;
    PeoVec3 node;
    float heading;
    if (!peo_path_closest_veh_node(origin,&node,&heading) ||
        !(heading >= -6.284f && heading <= 6.284f && peo_dist_sq(node,origin) <= 225.f))
        return 0;
    float x,y;
    peo_sincosf_rad(heading,&x,&y);
    x = -x;
    int probes = 0;
    for (int i=0; i<ctx->ped_count && probes<6; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->in_vehicle || p->is_dead || p->is_cop || p->wanted_level ||
            protected_ref(ctx,p->ref) || peo_ref_equal(a->ref,p->ref)) continue;
        float dx=p->pos.x-origin.x, dy=p->pos.y-origin.y, dz=p->pos.z-origin.z;
        float across=dx*y-dy*x, along=dx*x+dy*y;
        if (!(dz*dz < 6.25f && across*across <= 3.24f && along*along >= 49.f &&
              along*along <= 2025.f)) continue;
        ++probes;
        if (!peo_ped_snapshot_current(p)) continue;
        PeoEntityRef v = peo_ped_get_vehicle(p->ref);
        if (!peo_ref_valid(v) || peo_ref_equal(v,a->car) || !peo_ent_exists(v) ||
            !peo_ref_equal(p->ref,peo_veh_ped_in_seat(v,-1)) || !(peo_ent_speed(v) >= 3.f))
            continue;
        float h=peo_ent_heading(v), sx,cy;
        if (!(h>=-6.284f && h<=6.284f)) continue;
        peo_sincosf_rad(h,&sx,&cy);
        float dot = -sx*x+cy*y;
        if (dot*dot < .90f) continue;
        s->lane_x = dot < 0 ? -x : x;
        s->lane_y = dot < 0 ? -y : y;
        s->contact = s->last_position = origin;
        s->sample_ms = ctx->now_ms;
        s->flow = 1;
        return 1;
    }
    return 0;
}

static int against_flow(const Actor *a) {
    const Inspection *s = &scene.inspect;
    float h = peo_ent_heading(a->car), sx,cy;
    if (!s->flow || !(h>=-6.284f && h<=6.284f)) return 0;
    peo_sincosf_rad(h,&sx,&cy);
    return -sx*s->lane_x + cy*s->lane_y < -0.90f;
}

static void inspect_direction(const PeoFrameCtx *ctx, const Actor *a, PeoVec3 pos) {
    Inspection *s = &scene.inspect;
    s->violation = 0;
    if (s->expired || !driving(ctx,a)) return;
    if (!s->flow) {
        measure_flow(ctx,a,pos);
        return;
    }
    uint32_t dt = ctx->now_ms - s->sample_ms;
    float dx = pos.x - s->last_position.x, dy = pos.y - s->last_position.y;
    float reverse = -(dx*s->lane_x + dy*s->lane_y);
    float lateral = (pos.x-s->contact.x)*s->lane_y - (pos.y-s->contact.y)*s->lane_x;
    s->sample_ms = ctx->now_ms;
    s->last_position = pos;
    if (!(lateral*lateral < 3.24f && peo_dist_sq(pos,s->contact) < 4900.f)) {
        s->expired = 1;
        return;
    }
    if (dt > 850U || !against_flow(a) ||
        !(reverse >= .75f && reverse <= .045f*dt && peo_ent_speed(a->car) >= 3.f)) {
        s->reverse_distance = 0;
        s->direct = s->consecutive = 0;
        s->observed_ms = 0;
        return;
    }
    if (s->consecutive < 3) ++s->consecutive;
    if (ctx->player_on_duty && in_view(ctx,a->car,pos,65.f)) {
        if (s->direct < 3) ++s->direct;
    } else s->direct = 0;
    s->reverse_distance += reverse;
    s->observed_ms += dt;
    if (s->consecutive >= 3 && s->observed_ms >= 750U && s->reverse_distance >= 9.f) {
        s->violation = 1;
        s->violation_ms = ctx->now_ms;
        if (!s->finding && s->direct >= 3) {
            s->finding = 1;
            if (inspection_active(ctx))
                inspection_notice("已目击车辆持续逆向行驶，核对车牌和驾驶人", "Wrong-way travel observed. Check the plate and driver.");
        }
    }
}

/* A requested driving speed says nothing about actual traffic. Require
 * three consecutive fast, plausible horizontal movements by the same driver.
 * In a race both original cars must keep pace in the same direction. */
static void inspect_speed(const PeoFrameCtx *ctx, const PeoPedSnap **p) {
    Inspection *s = &scene.inspect;
    int n = scene.id == CO_RACING ? 2 : 1;
    uint32_t dt = ctx->now_ms - s->sample_ms;
    int continuous = s->flow && dt >= STEP_MS && dt <= 850U;
    float dx[2], dy[2], dist[2];
    s->violation = 0;
    for (int i=0; i<n; ++i) {
        const Actor *a = &scene.actors[i];
        /* Reporting the first racer transfers his task ownership. It does
         * not erase the other driver's independently observed movement. */
        if (!p[i] || !p[i]->in_vehicle || !driving(ctx,a)) {
            s->flow = s->direct = s->consecutive = 0;
            return;
        }
        PeoVec3 *prev = i ? &s->other_position : &s->last_position;
        dx[i] = p[i]->pos.x - prev->x;
        dy[i] = p[i]->pos.y - prev->y;
        dist[i] = dx[i]*dx[i] + dy[i]*dy[i];
        *prev = p[i]->pos;
        float minimum = .020f * dt, maximum = .060f * dt;
        if (!(dist[i] >= minimum*minimum && dist[i] <= maximum*maximum &&
              peo_ent_speed(a->car) >= 25.f)) continuous = 0;
    }
    s->sample_ms = ctx->now_ms;
    s->flow = 1;
    if (continuous && n == 2) {
        float dot = dx[0]*dx[1] + dy[0]*dy[1];
        continuous = dot > 0.f && dot*dot >= .75f*dist[0]*dist[1] &&
                     peo_dist_sq(p[0]->pos,p[1]->pos) <= 60.f*60.f;
    }
    if (!continuous) { s->direct = s->consecutive = 0; return; }
    if (ctx->player_on_duty && in_view(ctx,scene.actors[0].car,p[0]->pos,65.f) &&
        (n==1 || in_view(ctx,scene.actors[1].car,p[1]->pos,65.f))) {
        if (s->direct < 3) ++s->direct;
    } else s->direct=0;
    if (s->consecutive < 3) ++s->consecutive;
    if (s->consecutive == 3) {
        s->violation = 1;
        s->violation_ms = ctx->now_ms;
        if (s->direct == 3 && (scene.id == CO_TRAFFIC || scene.id == CO_RECKLESS ||
            scene.id == CO_RACING || scene.id == CO_ROADRAGE)) s->finding = 1;
    }
}
