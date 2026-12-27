/* Independent test scene. Rotations and native local offsets use radians. */
typedef struct SimVehicle {
    PeoCameraVehicle id;
    PeoVec3 pos, rotation;
    PeoEntityRef driver;
    float speed;
    int alive, outside, missing, retire;
} SimVehicle;
static SimVehicle cars[8];
static int ncars, scans, air_probes;
static float fov;
static int air_contact;

static SimVehicle *make_vehicle(unsigned slot, int air, float x) {
    assert(ncars < 8);
    SimVehicle *v=&cars[ncars++];
    *v=(SimVehicle){.id={.ref={slot+2500,14}, .slot=slot, .air=air,
                         .model=air ? 0x58FC7079F9A30ABAULL : 0xBF0A70C52349C98FULL},
                    .pos={x,0,air ? 70.f : .6f},.alive=1,.speed=12.5f};
    return v;
}

static SimVehicle *vehicle(PeoEntityRef ref) {
    for (int i=0;i<ncars;++i)
        if (peo_ref_equal(cars[i].id.ref,ref)) return &cars[i];
    return NULL;
}
int peo_camera_vehicles(PeoVec3 center, PeoCameraVehicle *out, int capacity) {
    assert(capacity == PEO_CAMERA_VEHICLES);
    ++scans;
    int n=0;
    for (int i=0;i<ncars;++i)
        if (cars[i].alive && !cars[i].outside) out[n++]=cars[i].id;
    return n;
}
int peo_camera_vehicle_current(const PeoCameraVehicle *id) {
    SimVehicle *v=vehicle(id->ref);
    return v && v->alive && id->slot==v->id.slot && id->model==v->id.model;
}
float peo_ent_speed(PeoEntityRef ref) { return vehicle(ref)->speed; }
PeoEntityRef peo_veh_ped_in_seat(PeoEntityRef ref,int seat) {
    return seat==-1 ? vehicle(ref)->driver : (PeoEntityRef){0};
}
int peo_ped_is_cop_fast(void *unused, PeoEntityRef ref) {return by_ref(ref)->is_cop;}

static uint32_t vehicle_joint(const char *s) {
    const char *names[]={"windscreen","seat_dside_f","seat_pside_f","searchlight_base","searchlight"};
    for (int i=0;i<5;++i) if (!strcmp(s,names[i])) return 200+i;
    return 0;
}
static PeoVec3 vehicle_point(uint32_t rva,uint64_t *a,int n) {
    SimVehicle *v=vehicle((PeoEntityRef){a[0],a[1]});
    assert(v && v->alive);
    if (rva==NAT_ENTITY_GET_ENTITY_ROTATION) {
        assert(n==3 && a[2]==2);
        return v->rotation;
    }
    PeoVec3 p;
    if (rva==NAT_ENTITY_GET_WORLD_POSITION_OF_ENTITY_BONE) {
        assert(n==3 && a[2]>=200 && a[2]<=204);
        PeoVec3 anchors[]={{0,.7f,.68f},{-.42f,0,.13f},{.42f,0,.13f},{0,2,-1},{0,2,-1}};
        p=anchors[a[2]-200];
    } else {
        assert(rva==NAT_ENTITY_GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS && n==4);
        p=(PeoVec3){peo_u2f(a[2]),peo_u2f(a[2]>>32),peo_u2f(a[3])};
        if (v->retire) v->alive=0;
    }
    float cs=cosf(v->rotation.z),sn=sinf(v->rotation.z);
    return (PeoVec3){v->pos.x+cs*p.x-sn*p.y,v->pos.y+sn*p.x+cs*p.y,v->pos.z+p.z};
}
