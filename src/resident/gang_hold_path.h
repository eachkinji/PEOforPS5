/* 每名队员自己跟踪入场与绕障进度，换波时随 GangMember 保留。
 * 只向已下车、未受控且本帧尚未接敌的队员发移动任务。 */
#pragma once

#define HOLD_LEG_MS            5500U /* 直线任务 6500 ms 到期，提前续同一目的地 */
#define HOLD_STUCK_MS          2500U
#define HOLD_GUIDE_MS          5000U
#define HOLD_NO_GAIN_MS        8500U

enum HoldWalkPhase {
    HOLD_WALK_NONE, HOLD_WALK_IN, HOLD_WALK_SIDE, HOLD_WALK_GUIDE, HOLD_WALK_POST, HOLD_WALK_READY
};
static unsigned s_hold_node_budget;
static int s_hold_guide_checked;
static PeoEntityRef s_hold_guide;

static void hold_path_begin(void) {
    s_hold_node_budget = 2;
    s_hold_guide_checked = 0;
    s_hold_guide = (PeoEntityRef){0};
}

static void hold_walk_reset(GangMember *m) {
    m->walk_phase = HOLD_WALK_NONE;
    m->patrol_ms = 0;
    m->walk_retry = m->walk_detour = 0;
    m->walk_guide = (PeoEntityRef){0};
}

/* 只取刚复核过、本就在圈内的徒步队友。GO_TO_ENTITY 短暂交给游戏绕路，
 * 不跟车、不跟倒地者、不跟进入押送流程的旧引用。 */
static PeoEntityRef hold_inside_guide(const GangMember *m, PeoEntityRef required, PeoVec3 *point) {
    /* 同帧同时被挡住时只遍历一次全队找人。后续只复核选中的队友，
     * 即使本帧无人可用也不重复全队的实体与坐标查询。 */
    int discover = !peo_ref_valid(required);
    if (discover && s_hold_guide_checked) {
        if (!peo_ref_valid(s_hold_guide)) return (PeoEntityRef){0};
        required = s_hold_guide;
    }
    if (discover) s_hold_guide_checked = 1;
    float r = hold_radius_val() - 1.f;
    for (int w = -1; w < g_order.wave_num && w < GANG_MAX_WAVES; ++w) {
        if (w >= 0 && !g_order.evac[w].active) continue;
        const GangMember *team = w < 0 ? g_order.members : g_order.evac[w].members;
        for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
            const GangMember *guide = &team[i];
            if (!guide->active || !guide->dismounted || peo_ref_equal(guide->ref, m->ref) ||
                (peo_ref_valid(required) && !peo_ref_equal(required, guide->ref)) ||
                !crew_member_exists(guide)) continue;
            PeoVec3 pos = peo_ent_coords(guide->ref);
            if (!(peo_dist_sq(pos, g_order.hold_center) <= r * r) ||
                peo_ent_is_dead(guide->ref) || peo_ped_is_fatally_injured(guide->ref) ||
                peo_ped_is_in_any_vehicle(guide->ref) || peo_ref_valid(peo_ped_get_vehicle(guide->ref)) ||
                gang_member_in_custody(guide) || peo_ped_is_ragdoll(guide->ref) ||
                peo_ped_is_stunned(guide->ref) || peo_ped_was_knocked_out(guide->ref) ||
                peo_ped_is_getting_up(guide->ref) || !crew_member_exists(guide)) continue;
            *point = pos;
            if (discover) s_hold_guide = guide->ref;
            return guide->ref;
        }
    }
    return (PeoEntityRef){0};
}

/* 从来路这一侧进圈，按队形散开。到达后只作一次短距离站位，
 * 不在圆心两边反复横穿。 */
static PeoVec3 hold_entry(PeoVec3 pos, unsigned idx, int post) {
    PeoVec3 center = g_order.hold_center;
    float radius = hold_radius_val();
    float x = pos.x - center.x, y = pos.y - center.y;
    float d = peo_sqrtf(x * x + y * y);
    if (d > 0.5f) { x /= d; y /= d; }
    else { x = 1.f; y = 0.f; }
    float depth = radius * (post ? (0.36f + 0.09f * (idx / 4U)) : 0.68f);
    if (post && d < depth) depth = d;
    float offset = radius * (((idx * 5U) % 12U) / 11.f - 0.5f);
    if (post) {
        float forward = d - depth;
        if (forward > 5.f) depth = d - 5.f;
        if (offset > 4.f) offset = 4.f;
        if (offset < -4.f) offset = -4.f;
    }
    return (PeoVec3){center.x + x * depth - y * offset,
                     center.y + y * depth + x * offset, center.z};
}

/* 从墙边先退开再横移。成功侧移后继续同侧绕墙，横移本身也卡住才换边。
 * 连续失败时允许附近的同层道路节点引导绕行，限制每次调度的查询总量。 */
static PeoVec3 hold_around(GangMember *m, PeoVec3 pos, float distance) {
    float dx = g_order.hold_center.x - pos.x, dy = g_order.hold_center.y - pos.y;
    float len = peo_sqrtf(dx * dx + dy * dy);
    if (len > 0.5f) { dx /= len; dy /= len; }
    else { dx = 1.f; dy = 0.f; }
    float side = m->walk_lane ? -1.f : 1.f;
    float span = 5.f + (m->walk_retry < 5 ? 2.f * m->walk_retry : 10.f);
    float back = m->walk_retry < 2 ? 1.f : 3.f;
    PeoVec3 waypoint = {pos.x - dx * back - dy * span * side,
                        pos.y - dy * back + dx * span * side, pos.z};
    if (m->walk_retry >= 2 && s_hold_node_budget) {
        --s_hold_node_budget;
        PeoVec3 node;
        float heading;
        PeoVec3 probe = {waypoint.x + dx * 8.f, waypoint.y + dy * 8.f, waypoint.z};
        if (peo_path_closest_veh_node(probe, &node, &heading) &&
            peo_fabsf(node.z - pos.z) <= 2.5f && peo_dist_sq(pos, node) <= 20.f * 20.f &&
            peo_dist(node, g_order.hold_center) < distance + 1.f &&
            side * ((node.y - pos.y) * dx - (node.x - pos.x) * dy) >= 4.f) {
            /* 在靠近队员的一侧停下，避免把整队送进车道中心。 */
            float k = 1.f - 2.f / peo_dist(node, pos);
            waypoint = (PeoVec3){pos.x + k * (node.x - pos.x), pos.y + k * (node.y - pos.y), node.z};
        }
    }
    return waypoint;
}

static void hold_walk(GangMember *m, int idx, PeoVec3 pos, uint32_t now) {
    float radius = hold_radius_val();
    float distance = peo_dist(pos, g_order.hold_center);
    if (!(distance >= 0.f && distance < 32768.f)) return;
    int outside = distance > radius;
    unsigned phase = m->walk_phase;
    uint32_t age = now - m->patrol_ms;
    int fresh = phase == HOLD_WALK_NONE || (outside && phase >= HOLD_WALK_POST);
    if (fresh) {
        m->walk_retry = 0;
        m->walk_lane = (uint8_t)(idx & 1);
        m->walk_best = distance;
        m->walk_best_ms = now;
    }
    if (distance + 1.f < m->walk_best) {
        m->walk_best = distance;
        m->walk_best_ms = now;
        m->walk_retry = 0;
    }
    float remaining = peo_dist(pos, m->patrol_pt);
    if (remaining + 0.8f < m->walk_remaining) {
        m->walk_remaining = remaining;
        m->walk_progress_ms = now;
    }
    int stalled = now - m->walk_progress_ms >= HOLD_STUCK_MS;
    int arrived = remaining <= 1.5f;
    int no_gain = now - m->walk_best_ms >= HOLD_NO_GAIN_MS;
    unsigned next = HOLD_WALK_IN;
    PeoVec3 dest = m->patrol_pt;
    PeoEntityRef guide = {0};
    if (!outside) {
        if (phase == HOLD_WALK_READY) return;
        if (phase == HOLD_WALK_POST) {
            if (!arrived && !stalled && age < HOLD_LEG_MS) return;
            next = HOLD_WALK_READY;
        } else {
            dest = hold_entry(pos, (unsigned)idx, 1);
            next = peo_dist_sq(pos, dest) <= 2.25f ? HOLD_WALK_READY : HOLD_WALK_POST;
        }
    } else if (fresh || (phase == HOLD_WALK_SIDE && arrived)) {
        dest = hold_entry(pos, (unsigned)idx, 0);
    } else {
        if (phase == HOLD_WALK_GUIDE) {
            /* 跟人走的路径允许先远离圆心，不能一转弯就被直线指令覆盖。 */
            PeoVec3 check;
            if (age < HOLD_GUIDE_MS && (!stalled || peo_dist_sq(m->walk_origin, pos) > 4.f) &&
                peo_ref_valid(hold_inside_guide(m, m->walk_guide, &check))) return;
        } else if (!stalled && !(phase == HOLD_WALK_IN && no_gain)) {
            if (age < HOLD_LEG_MS) return;
            next = phase; /* 一段直线确实有进展，才续发原路。 */
        }
        if (phase == HOLD_WALK_GUIDE || stalled || (phase == HOLD_WALK_IN && no_gain)) {
            if (phase != HOLD_WALK_GUIDE && !(m->walk_retry & 1))
                guide = hold_inside_guide(m, (PeoEntityRef){0}, &dest);
            if (peo_ref_valid(guide)) {
                next = HOLD_WALK_GUIDE;
            } else {
                if (phase == HOLD_WALK_SIDE) m->walk_lane ^= 1;
                dest = hold_around(m, pos, distance);
                next = HOLD_WALK_SIDE;
            }
            if (m->walk_retry < 6) ++m->walk_retry;
            m->walk_best_ms = now;
        }
    }

    if (!crew_member_exists(m) || peo_ent_is_dead(m->ref) || gang_member_in_custody(m) ||
        !peo_task_can_issue(m->ref)) return;
    m->walk_origin = pos;
    m->walk_phase = (uint8_t)next;
    m->walk_guide = guide;
    m->walk_detour = next == HOLD_WALK_SIDE;
    m->patrol_pt = dest;
    m->walk_progress_ms = m->patrol_ms = m->last_cmd_ms = now;
    m->walk_remaining = peo_dist(pos, dest);
    if (next == HOLD_WALK_GUIDE)
        peo_task_go_to_entity(m->ref, guide, HOLD_GUIDE_MS, 1.5f, 2.5f);
    else if (next == HOLD_WALK_READY)
        peo_task_stand_still(m->ref, 3000);
    else
        peo_task_gang_run_to(m->ref, dest);
    if (peo_ctrl()->cfg.debug_log && (fresh || phase != next || next == HOLD_WALK_SIDE))
        peo_logf("[GangHold] path order=%d member=0x%X phase=%u dist=%.1f leg=%.1f retry=%u t=%u",
                 g_order.order_id, m->slot, next, (double)distance, (double)m->walk_remaining,
                 (unsigned)m->walk_retry, now);
}
