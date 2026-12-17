// SPDX-License-Identifier: Apache-2.0
/* Orbit is an original articulated walking chassis. The local axes are the
 * same as the car: X forward, Y up and Z across the axles. */
#include "app_private.h"
#include <math.h>

enum {
    BLACK = 0x0F1822, GUN = 0x354454, STEEL = 0x8397AC, SILVER = 0xCFDFE9,
    RUBBER = 0x1A212C, GLASS = 0x0D2232, ICE = 0x75F6FF, COPPER = 0xFF9738
};

typedef mesh_frame_t frame_t;

static vec3_t add(vec3_t p, vec3_t q) { return (vec3_t){p.x+q.x, p.y+q.y, p.z+q.z}; }
static vec3_t sub(vec3_t p, vec3_t q) { return (vec3_t){p.x-q.x, p.y-q.y, p.z-q.z}; }
static vec3_t mul(vec3_t p, float a) { return (vec3_t){a*p.x, a*p.y, a*p.z}; }
static float dot(vec3_t v) { return v.x*v.x + v.y*v.y + v.z*v.z; }
static vec3_t unit(vec3_t d) { return mul(d, 1.f / sqrtf(fmaxf(1.e-9f, dot(d)))); }
static vec3_t cross(vec3_t p, vec3_t q)
{
    return (vec3_t){p.y*q.z-p.z*q.y, p.z*q.x-p.x*q.z, p.x*q.y-p.y*q.x};
}
static vec3_t at(frame_t f, float x, float y, float z)
{
    return add(add(f.o, mul(f.x,x)), add(mul(f.y,y),mul(f.z,z)));
}
static frame_t link_frame(vec3_t a, vec3_t b, vec3_t axle)
{
    vec3_t y = unit(sub(a,b)), x = unit(cross(y,axle));
    return (frame_t){mul(add(a,b),.5f),x,y,cross(x,y)};
}
static frame_t facing(vec3_t o, float angle)
{
    float c = cosf(angle), s = sinf(angle);
    return (frame_t){o,{c,0,-s},{0,1,0},{s,0,c}};
}
static float ramp(float x)
{
    x = fminf(1.f, fmaxf(0.f, x));
    return x*x*(3.f-2.f*x);
}

/* Two octagonal rings form a tapered shell with clipped corners. */
static void shell(mesh_t *m, frame_t f, float x, float y, float z,
                  float depth, float height, float width, float taper, uint32_t paint)
{
    const float d = depth*.5f, w = width*.5f, h = height*.5f;
    float cut = .36f * fminf(w,d);
    const float xs[8] = {d,d,d-cut,-d+cut,-d,-d,-d+cut,d-cut};
    const float zs[8] = {-w+cut,w-cut,w,w,w-cut,-w+cut,-w,-w};
    vec3_t lo[8], hi[8];
    f.o = at(f,x,y,z);
    for (int i = 0; i < 8; ++i) {
        lo[i] = at(f, xs[i]*taper, -h, zs[i]*taper);
        hi[7-i] = at(f, xs[i], h, zs[i]);
    }
    unsigned finish = paint == BLACK || paint == RUBBER ? 0 : MESH_GLOSS;
    mesh_face(m,lo,8,paint,finish);
    mesh_face(m,hi,8,paint,finish);
    for (int i = 0; i < 8; ++i) {
        int j = (i+1)&7;
        mesh_face(m,(vec3_t[]){lo[i],hi[7-i],hi[7-j],lo[j]},4,paint,finish);
    }
}

/* Trapezoidal inlays run across the front of the faceplate and grille. */
static void strip(mesh_t *m, frame_t f, float x, float y, float z,
                  float slope, float height, float width, uint32_t rgb)
{
    float w = width*.5f, h = height*.5f;
    mesh_face(m,(vec3_t[]){at(f,x,y-h-slope,z-w*.84f), at(f,x,y+h-slope,z-w),
                          at(f,x,y+h+slope,z+w), at(f,x,y-h+slope,z+w*.84f)},4,rgb,MESH_UNLIT);
}

static void wheel(mesh_t *m, frame_t f, int side, float radius, uint32_t hub)
{
    /* A tire with an alloy lip, five spokes and a contrasting axle cap. */
    frame_t a = f;
    a.z = mul(f.z, side * radius);
    a.x = mul(f.x, side * radius);
    a.y = mul(f.y, radius);
    vec3_t ring[10];
    for (int i = 0; i < 10; ++i) {
        float t = i * .62831853f;
        ring[i] = add(mul(a.x,cosf(t)),mul(a.y,sinf(t)));
    }
    const float r[] = {1,1,.86f,.70f,.62f,.27f};
    const float z[] = {-.35f,.20f,.31f,.31f,.34f,.34f};
    for (int i = 0; i < 10; ++i) {
        vec3_t p = ring[i], q = ring[(i+1)%10];
        for (int j = 0; j < 5; ++j) {
            vec3_t b = add(f.o,mul(a.z,z[j])), c = add(f.o,mul(a.z,z[j+1]));
            uint32_t rgb = j == 3 || (j == 4 && (i&1)) ? STEEL : j == 4 ? BLACK : RUBBER;
            mesh_face(m,(vec3_t[]){add(b,mul(p,r[j])),add(b,mul(q,r[j])),
                                  add(c,mul(q,r[j+1])),add(c,mul(p,r[j+1]))},4,rgb,MESH_GLOSS);
        }
    }
    vec3_t cap[10];
    for (int i = 0; i < 10; ++i) cap[i] = add(add(f.o,mul(a.z,.34f)),mul(ring[i],.27f));
    mesh_face(m,cap,10,hub,MESH_TWOSIDED);
}

static void jaw(mesh_t *m, frame_t head, uint32_t led, float talk)
{
    /* Keep the crest after the lips so tie-breaking and AA stay identical. */
    float opening = .016f + .086f*talk;
    shell(m,head,.209f,-.174f-.074f*talk,0,.175f,.09f,.317f,.78f,STEEL);
    strip(m,head,.302f,-.101f-.5f*opening,0,0,opening,.217f,BLACK);
    if (talk > .14f)
        strip(m,head,.304f,-.092f-opening,0,0,.014f,.135f,led);
    shell(m,head,.028f,.222f,0,.412f,.095f,.083f,1.f,SILVER);
}

static void redraw_jaw(mesh_t *m, frame_t head, uint32_t led, const void *state)
{
    const supercar_app_t *app = state;
    jaw(m,head,led,app->car.mouth);
}

static void helmet(mesh_t *m, frame_t head, uint32_t paint, uint32_t led, const car_state_t *car)
{
    shell(m,head,0,0,0,.47f,.44f,.575f,.81f,paint);
    shell(m,head,0,.244f,0,.35f,.053f,.395f,1.30f,paint);
    shell(m,head,.17f,-.105f,0,.235f,.22f,.406f,.72f,SILVER);
    shell(m,head,.216f,.032f,0,.147f,.231f,.544f,.91f,BLACK);
    shell(m,head,.208f,.168f,0,.164f,.075f,.58f,.93f,paint);
    for (int s=-1; s<=1; s+=2) {
        shell(m,head,-.018f,.008f,s*.284f,.208f,.276f,.093f,.86f,GUN);
        shell(m,head,-.018f,.025f,s*.331f,.17f,.161f,.04f,.90f,COPPER);
        strip(m,head,.292f,.033f,s*.107f,.018f*s,.068f,.139f,led);
        strip(m,head,.295f,.043f,s*.107f,.018f*s,.022f,.106f,0xFFFFFF);
    }
    if (car->attention == 1.f && car->motion.move == ORBIT_IDLE && !car->motion.wide)
        mesh_save_prefix(m, head, led, redraw_jaw);
    jaw(m,head,led,car->mouth);
}

static void torso(mesh_t *m, frame_t f, uint32_t paint, uint32_t led, bool track)
{
    shell(m,f,0,.037f,0,.355f,.36f,.458f,.85f,GUN);
    for (int i=0; i<3; i++) shell(m,f,.056f,.018f+.086f*i,0,.36f,.052f,.405f,1.f,STEEL);
    shell(m,f,0,.449f,0,.54f,.518f,.956f,.676f,paint);
    shell(m,f,-.284f,.453f,0,.235f,.565f,.624f,.86f,BLACK);
    shell(m,f,.21f,.44f,0,.229f,.277f,.88f,.86f,GLASS);
    shell(m,f,.195f,.63f,0,.301f,.139f,1.02f,.93f,paint);
    shell(m,f,.24f,.301f,0,.19f,.061f,.642f,.86f,STEEL);
    for (int s=-1; s<=1; s+=2) {
        strip(m,f,.329f,.503f,.246f*s,.027f*s,.058f,.202f,led);
        strip(m,f,.331f,.511f,.246f*s,.027f*s,.018f,.18f,0xFFFFFF);
        if (track) strip(m,f,.35f,.632f,s*.079f,0,.121f,.062f,BLACK);
        shell(m,f,-.390f,.441f,s*.165f,.048f,.385f,.146f,.86f,STEEL);
        shell(m,f,-.416f,.5f,s*.161f,.042f,.142f,.085f,.86f,COPPER);
    }
    for (int k=0; k<3; ++k) strip(m,f,.333f,.351f+.044f*k,0,0,.013f,.32f,STEEL);
    strip(m,f,.334f,.497f,0,0,.074f,.093f,COPPER);
    if (track) shell(m,f,-.373f,.788f,0,.174f,.066f,1.19f,.9f,BLACK);
}

static void arm(mesh_t *m, frame_t chest, int s, float swing, float spread, uint32_t paint,
                bool wheels, const orbit_motion_t *motion)
{
    float w = .58f + spread*.18f;
    vec3_t shoulder = at(chest,.0f,.59f,s*w);
    vec3_t elbow = at(chest,-.04f+swing*.16f,.217f,s*(w+.112f));
    vec3_t wrist = at(chest,.12f+swing*.32f,-.132f+.09f*swing,s*(w+.115f));
    /* Positive local Z is the robot's right side, viewer's left head-on. */
    bool wave = motion->move == (s > 0 ? WAVE_RIGHT : WAVE_LEFT);
    bool raise = motion->move == (s > 0 ? RAISE_RIGHT : RAISE_LEFT) || motion->move == ARMS_UP;
    if ((wave || raise) && motion->amount > 0.f) {
        float a = motion->amount;
        float lift = .292f + (wave ? 1.20f : 1.96f)*a;
        float reach = .43f + 2.47f*a;
        float roll = wave ? .52f*a*sinf(10.f*(motion->elapsed-.7f)) : -.21f*a;
        elbow = at(chest,-.04f+.135f*a,.59f-.387f*cosf(lift),s*(w+.387f*sinf(lift)));
        vec3_t tip = at(chest,.384f*sinf(reach)*cosf(roll),-.384f*cosf(reach)*cosf(roll),
                        s*(.003f+.384f*sinf(roll)));
        wrist = add(elbow,sub(tip,chest.o));
    }
    frame_t upper = link_frame(shoulder,elbow,chest.z);
    frame_t fore = link_frame(elbow,wrist,chest.z);
    shell(m,upper,0,.015f,0,.21f,.48f,.206f,.81f,STEEL);
    shell(m,upper,0,.196f,0,.425f,.353f,.384f,.845f,paint);
    shell(m,upper,0,-.175f,0,.252f,.15f,.259f,1.f,BLACK);
    frame_t axle = upper;
    axle.o = at(upper,0,.195f,s*.194f);
    if (wheels) wheel(m,axle,s,.194f,COPPER);
    shell(m,fore,0,.005f,0,.306f,.336f,.318f,.75f,paint);
    shell(m,fore,.134f,.045f,0,.052f,.19f,.163f,.77f,GUN);
    shell(m,fore,0,-.169f,0,.26f,.056f,.264f,1.f,SILVER);
    shell(m,fore,0,-.279f,0,.266f,.183f,.243f,.9f,BLACK);
    shell(m,fore,.121f,-.258f,-s*.064f,.123f,.091f,.115f,.87f,GUN);
}

/* Solve a two-link knee from a planted sole. The shins carry the rear
 * wheels. The hips shift over the support side before each foot exchange. */
static void leg(mesh_t *m, frame_t base, vec3_t sole, int s, uint32_t paint, bool wheels)
{
    vec3_t hip = at(base,0,-.14f,s*.202f);
    frame_t shoe = base;
    shoe.o = sole;
    vec3_t ankle = at(shoe,-.043f,.156f,0);
    vec3_t axis = sub(hip,ankle);
    float bend = sqrtf(fmaxf(.001f,.531f*.531f - .25f*dot(axis)));
    vec3_t knee = add(mul(add(hip,ankle),.5f),mul(unit(cross(axis,base.z)),bend));
    frame_t upper = link_frame(hip,knee,base.z), lower = link_frame(knee,ankle,base.z);
    shell(m,upper,0,.0f,0,.211f,.538f,.221f,.9f,GUN);
    shell(m,upper,.025f,.035f,0,.265f,.333f,.314f,.81f,SILVER);
    shell(m,lower,0,.238f,0,.316f,.21f,.325f,.84f,BLACK);
    shell(m,lower,.16f,.235f,0,.076f,.165f,.241f,.67f,paint);
    shell(m,lower,0,-.039f,0,.355f,.41f,.375f,.74f,paint);
    for (int j=0;j<2;++j) shell(m,lower,.158f,.058f-j*.077f,0,.063f,.039f,.195f,.83f,STEEL);
    frame_t axle = lower;
    axle.o = at(lower,-.04f,-.065f,.176f*s);
    if (wheels) wheel(m,axle,s,.153f,STEEL);
    shell(m,shoe,.042f,.048f,0,.532f,.098f,.384f,1.06f,BLACK);
    shell(m,shoe,.042f,.143f,0,.46f,.119f,.344f,1.15f,paint);
    shell(m,shoe,.206f,.176f,0,.128f,.077f,.279f,1.12f,STEEL);
}

static vec3_t contact(float step, float radius, float floor)
{
    float a = step * .523598776f;
    return (vec3_t){radius*sinf(a),floor,-radius*cosf(a)};
}

void robot_model(mesh_t *m, const car_state_t *car)
{
    static const uint32_t colors[] = {0x31849A,0xFF4333,0xFFB718};
    uint32_t paint = colors[car->variant];
    float t = car->transform;
    float rise = ramp((t-.16f)/.72f), deploy = ramp((t-.24f)/.54f);
    float floor = -.632f - .66f*rise;
    float stride = car->walk / .56f;
    int k = (int)stride;
    float u = stride - k, swing = sinf(3.14159265f*u);
    float walk = ramp(car->walk/.51f)*ramp((t-.76f)/.24f);
    float direction = -stride * .523598776f;
    float heading = remainderf(direction,6.2831853f)*walk;
    const orbit_motion_t *motion = &car->motion;
    float attention = ramp(car->attention > motion->facing ? car->attention : motion->facing);
    if (attention > 0.f) {
        mesh_cam_t cam;
        mesh_camera(m,&cam);
        float toward = -1.570796327f - atan2f(cam.sy,cam.cy);
        heading += remainderf(toward-heading,6.2831853f)*attention;
        walk *= 1.f-attention;
    }
    vec3_t center = contact(stride,.535f,0);
    vec3_t pos = {center.x*walk, -.21f*(1.f-rise) + .039f*walk*swing,
                  center.z*walk};
    frame_t base = facing(pos,heading);
    int kick = motion->move == KICK_LEFT ? -1 : motion->move == KICK_RIGHT ? 1 : 0;
    if (kick) base.o = at(base,0,-.034f*motion->amount,-kick*.155f*motion->amount);
    float phase = cosf(stride*3.14159265f) * walk;
    base.o = at(base,0,0,.048f*walk*sinf(stride*3.14159265f));
    vec3_t feet[2];
    mesh_pick_group(m,CAR_BODY);
    shell(m,base,0,-.117f,0,.371f,.229f,.677f,.8f,BLACK);
    shell(m,base,.166f,-.088f,0,.096f,.121f,.402f,.9f,paint);
    for (int i=0; i<2; ++i) {
        int s = i ? 1 : -1;
        bool lifting = (k&1) == i;
        float step = lifting ? k-1.f+2.f*ramp(u) : k;
        vec3_t foot = contact(step,.535f-.252f*s,floor);
        float split = .254f + .293f*(1.f-deploy);
        feet[i] = (vec3_t){foot.x*walk, floor + (lifting ? .178f*swing*swing*walk : 0.f),
                          s*split*(1.f-walk)+foot.z*walk};
        vec3_t stance = at(base,0,0,s*.254f);
        feet[i].x += (stance.x-feet[i].x)*attention;
        feet[i].z += (stance.z-feet[i].z)*attention;
        if (kick && motion->amount > 0.f) {
            float a = motion->amount;
            /* Keep the support foot planted, tuck the knee before extending. */
            float extension = ramp((motion->elapsed-.73f)/.30f) * ramp((1.86f-motion->elapsed)/.33f);
            feet[i] = at(base,s==kick ? a*(.14f+.59f*extension) : 0.f,
                         floor-base.o.y+(s==kick ? a*(.32f+.12f*extension) : 0.f),
                         s*.254f+kick*.155f*a);
        }
        leg(m,base,feet[i],s,paint,t>=ROBOT_WHEEL_TRANSFER);
    }
    frame_t chest = facing(base.o,heading+.115f*phase);
    chest.o.y -= (1.f-rise)*.255f;
    bool speaking = car->voice == 6 || car->voice == 11;
    uint32_t led = car->voice == 4 ? 0x71FFB5 : speaking ? 0xFFBF52 : ICE;
    torso(m,chest,paint,led,car->variant == CAR_TRACK);
    for (int s=-1;s<=1;s+=2) arm(m,chest,s,-s*phase,1.f-deploy,paint,t>=ROBOT_WHEEL_TRANSFER,motion);
    float lift = ramp((t-.54f)/.36f);
    if (lift > .01f) {
        vec3_t neck = at(chest,.055f,.395f+.604f*lift,0);
        float yaw = heading-.14f*walk;
        if (motion->move == TURN_LEFT) yaw += .96f*motion->amount;
        if (motion->move == TURN_RIGHT) yaw -= .96f*motion->amount;
        if (motion->move == SHAKE_HEAD) yaw += .77f*motion->amount*sinf(9.f*motion->elapsed);
        frame_t head = facing(neck,yaw);
        if (motion->move == NOD) {
            float pitch = motion->amount*(.23f*sinf(9.f*motion->elapsed)-.15f);
            head.x = add(mul(head.x,cosf(pitch)),mul(head.y,sinf(pitch)));
            head.y = cross(head.z,head.x);
        }
        helmet(m,head,paint,led,car);
    }
    mesh_foot_shadows(m,feet,floor);
}
