// Keep the arena's initial forward direction. The stock free-run camera
// points at the enemy centroid and spins when the player runs through it.
#pragma once
#include "real_time_view.h"
#include <cstdlib>

namespace bunker::battle {
// How the player likes to watch: a low view like the turn-based battles'
// own, the same a little higher and further back, or the overview.
// Everything that reacts to the fight works from these and is shared.
struct CameraStyle {
    float pitch;        // down, in radians
    float aim;          // the height looked at, above the player's feet
    float base, reach;  // the distance, and what each unit to the target adds
    float least;        // never closer than this
    float wider;        // degrees added to the game's own field of view
};
// In the order of BATTLE_CAMERA_* (native/battle/battle_mods_settings.h).
enum { CinematicCamera, TacticalCamera, OriginalCamera, CameraStyles };
constexpr CameraStyle cameraStyles[CameraStyles]{
    {.297f,.62f,7.4f,.347f,6.3f,4.f},
    {.55f,.73f,7.9f,.31f,7.5f,0},
    {.183f,.55f,6.6f,.31f,5.6f,0},
};
inline const CameraStyle &cameraStyle(int which) {
    return cameraStyles[which>=0 && which<CameraStyles ? which : CinematicCamera];
}
// A change of style is a move of the camera, not a cut.
inline CameraStyle toward(const CameraStyle &from,const CameraStyle &to,float k) {
    auto mix=[k](float a,float b) { return a+(b-a)*k; };
    return {mix(from.pitch,to.pitch),mix(from.aim,to.aim),mix(from.base,to.base),
            mix(from.reach,to.reach),mix(from.least,to.least),mix(from.wider,to.wider)};
}

// The game's camera sets its field of view every frame. Should a frame keep
// ours, it is not widened again.
struct Lens {
    float game=0, ours=0;
    float read(float now) {
        if (!ours || now!=ours) game=now;
        return game;
    }
};

struct CameraRig {
    Unity u{};
    Object output{}, transform{}, forward{}, setForward{}, position{}, setPos{}, fov{}, setFov{}, dt{}, ray{};
    size_t distanceOffset = 0;
    bool prepared = false;
    unsigned wave = 0;
    Vec3 heading{}, centre{};
    float arenaBlend = 0;
    float distance = 0, tilt = 0, yaw = 0, focus = 0;
    Vec3 lastEye{}, lastLook{};
    bool posed=false;
    int lastImpact=-1, lastPerfect=-1;
    float recoil=0;
    int style=CinematicCamera;  // the player's choice, and the camera on its way there
    CameraStyle now=cameraStyles[CinematicCamera];
    Lens lens;
    float lastWider=0;
    static constexpr float ordinary = 2.2f;
    unsigned measuredWave=0;
    struct Size { Id id=0; float height=ordinary; };
    std::array<Size,maxActors> measured{};

    static float boundedHeight(float value) {
        return std::isfinite(value) ? std::clamp(value,ordinary,12.f) : ordinary;
    }
    // Remember only the measurement. Never hold an actor across Unity frames.
    template<class Find>
    float measure(unsigned number, Id id, Find actor, Object method) {
        if (!id || !method) return ordinary;
        if (measuredWave!=number) { measured={}; measuredWave=number; }
        for (auto &entry:measured) {
            if (entry.id==id) return entry.height;
            if (entry.id) continue;
            auto goal=actor(id);
            if (!goal) return ordinary;
            Unity optional=u;
            const float value=optional.value<float>(optional.call(method,goal));
            entry={id,boundedHeight(value)};
            if (u.report && std::getenv("REINCOMP_TRACE_REAL_TIME")) {
                char message[128];
                std::snprintf(message,sizeof message,"Real-time target %u height %.2f framed %.2f",
                              unsigned(id),value,entry.height);
                u.report(message);
            }
            return entry.height;
        }
        return ordinary;
    }

    // Leave headroom for a large attacker beside the lock-on. The height
    // floor keeps switching targets from repeatedly zooming in and out.
    template<class Find>
    float encounterHeight(const Display &d, Object goal, Find actor, Object method) {
        float size=goal ? measure(d.wave,d.target,[&](Id){return goal;},method) : ordinary;
        for (auto id:d.enemies) if (id && id!=d.target) {
            const float other=measure(d.wave,id,actor,method);
            if (other>=4.f) size=std::max(size,other*(id==d.threat ? 1.f : .90f));
        }
        return size;
    }
    bool init(Resolve resolve,Log log) {
        if (prepared) return !u.failed;
        prepared = true;
        if (!u.init(resolve,log)) return false;
        auto tr = u.klass("UnityEngine","Transform");
        output = u.method(u.klass("Cinemachine","CinemachineBrain"),"get_OutputCamera");
        transform = u.method(u.klass("UnityEngine","Component"),"get_transform");
        forward = u.method(tr,"get_forward");
        setForward = u.method(tr,"set_forward",1);
        position = u.method(tr,"get_position");
        setPos = u.method(tr,"set_position",1);
        fov = u.method(u.klass("UnityEngine","Camera"),"get_fieldOfView");
        setFov = u.method(u.klass("UnityEngine","Camera"),"set_fieldOfView",1);
        dt = u.method(u.klass("UnityEngine","Time"),"get_unscaledDeltaTime");
        ray = u.method(u.klass("UnityEngine","Physics"),"Raycast",6);
        distanceOffset = u.offset(u.klass("UnityEngine","RaycastHit"),"m_Distance");
        return !u.failed;
    }

    static Vec3 add(Vec3 a,Vec3 b,float factor=1) {
        return {a.x+factor*b.x,a.y+factor*b.y,a.z+factor*b.z};
    }
    static float length(Vec3 p) { return std::sqrt(p.x*p.x+p.y*p.y+p.z*p.z); }
    static bool valid(Vec3 p) {
        return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
    }
    // Default-level geometry only. Ignore effects, trigger volumes and
    // moving combatants so an attack cannot push the camera into the floor.
    float clear(Vec3 origin,Vec3 direction,float maximum) {
        alignas(16) uint8_t hit[128]{};
        int mask=1,ignore=1;
        if (!u.value<bool>(u.call(ray,nullptr,{&origin,&direction,hit,&maximum,&mask,&ignore}))) return maximum;
        if (distanceOffset<16 || distanceOffset>sizeof hit+12) return maximum;
        const float at = Unity::read<float>(hit,distanceOffset-16); // unboxed RaycastHit
        return std::clamp(at-.42f,1.f,maximum);
    }
    static Vec3 orbit(Vec3 axis,float pitch) {
        float h=-std::cos(pitch);
        return {h*axis.x,std::sin(pitch),h*axis.z};
    }

    // A near fighter's feet need clearance from the portrait bar. Fit
    // the upper body of the far fighter below the action strip as well.
    float framing(Vec3 actor,Vec3 axis,float pitch,float tanHalfFov,float aspect,
                  float size=ordinary) const {
        const float forward=(actor.x-centre.x)*axis.x+(actor.z-centre.z)*axis.z;
        const float side=(actor.x-centre.x)*axis.z-(actor.z-centre.z)*axis.x;
        const float s=std::sin(pitch), c=std::cos(pitch);
        const float foot=actor.y-centre.y, head=foot+size;
        const float low=-(forward*s+foot*c)/(.58f*tanHalfFov) - (forward*c-foot*s);
        const float high=(forward*s+head*c)/(.64f*tanHalfFov) - (forward*c-head*s);
        const float across=(std::abs(side)+size*.25f)/(.8f*tanHalfFov*aspect) - (forward*c-head*s);
        return std::max({low,high,across});
    }

    static float ease(float t) {
        t=std::clamp(t,0.f,1.f);
        return t*t*(3.f-2.f*t);
    }

    struct Frame { Vec3 axis; float pitch,range; };

    // Choreography follows battle time, including double speed. Smooth the
    // camera on render time so a cancelled cast eases back between ticks.
    Frame compose(const Display &d,Vec3 me,Vec3 target,float degrees,float aspect,float seconds,bool start,
                  float targetHeight=ordinary) {
        const float size=boundedHeight(targetHeight), extra=size-ordinary;
        now=start ? cameraStyle(style) : toward(now,cameraStyle(style),1.f-std::exp(-seconds*5.f));
        if (!std::isfinite(aspect) || aspect<=0) aspect=16.f/9;
        const bool ultimate=d.shot==SkillShot::Ultimate, second=d.shot==SkillShot::Second;
        const float age=d.shotAge;
        const float duration=ultimate ? 84.f : 54.f;
        const float travel=ease(age/duration);
        const float pullback=ultimate ? 22.f : 18.f;
        float intensity=d.shot==SkillShot::None ? 0.f :
            ease(age/(ultimate ? 10.f : 7.f))*ease((duration-age)/pullback);
        // Reopen the frame on contact, even for a short or interrupted cast.
        if (d.contactAt>=0) intensity*=.24f;
        if (d.cleared && d.finalWave) intensity=0;
        // Return control of the frame as an enemy closes in or the player
        // dashes. Never rotate the stored arena heading itself.
        if (d.warning>=0 && !d.guarded)
            intensity*=.25f+.75f*ease(float(d.warning)/invulnerable);
        if (d.dashLeft) intensity=0;
        const float sweep=ultimate ? .34f+.58f*travel :
                          second ? -.56f+.34f*travel : .24f+.32f*travel;
        const float blend=1-std::exp(-seconds*13.f);
        if (start) { focus=yaw=recoil=0; lastImpact=lastPerfect=-1; }
        if (d.contactAt>=0 && d.contactAt!=lastImpact && d.impactAge<=2) {
            lastImpact=d.contactAt;
            // A break kicks harder than any single blow.
            recoil=d.impactStrength>2 ? .19f : .048f*d.impactStrength;
        }
        // A perfect dodge or an assist switch pulls the camera in for a beat.
        if (d.perfect && d.perfectAt!=lastPerfect) {
            lastPerfect=d.perfectAt;
            recoil=std::max(recoil,.11f);
        }
        recoil*=std::exp(-seconds*14.f);
        yaw+=(sweep*intensity-yaw)*blend;
        // Ease the entire push, including the pullback, so an interrupted
        // cast can't jump to the opening close-up for one frame.
        focus+=((ultimate ? 1.f : .65f)*intensity*(1.f-.65f*travel)-focus)*blend;
        const float s=std::sin(yaw), c=std::cos(yaw);
        Vec3 axis{heading.x*c+heading.z*s,0,heading.z*c-heading.x*s};
        Vec3 delta=add(target,me,-1);
        const float spacing=length(delta);
        const float ahead=delta.x*axis.x+delta.z*axis.z;
        // Start close to the caster, then open up to show the impact.
        const float weight=std::clamp(.43f-ahead*.017f,.30f,.54f)*(1.f-.74f*focus);
        Vec3 aim=add(me,delta,weight);
        // Aim between the player's feet and the enemy's crown. A skill
        // close-up follows its caster, then opens back out onto the pair.
        aim.y=me.y+now.aim+(1.06f-now.aim)*focus+.50f*extra*(1-focus);
        // A distant lock-on can legitimately put the player over five
        // units from the centre. Never snap to the aim point on that basis.
        const float lag=length(add(aim,centre,-1));
        const float rate=10.f+5.f*focus+std::clamp((lag-1.f)*3.f,0.f,9.f);
        const float track=start || lag>18.f ? 1.f : 1.f-std::exp(-seconds*rate);
        centre=add(centre,add(aim,centre,-1),track);
        const float zoom=std::clamp(44.f/std::clamp(degrees,30.f,78.f),.80f,1.24f);
        const float tangent=std::tan(std::clamp(degrees+now.wider,30.f,78.f)*.0087266463f);
        // A close-up is the same shot in every style. A low camera gives up
        // less of its angle to a giant.
        const float pitch=now.pitch+std::clamp(-ahead*.042f,0.f,.18f)-(now.pitch-.12f)*focus
                          -std::min(.24f,extra*.05f)*(now.pitch/.55f)*(1-focus);
        const float wide=(now.base+spacing*now.reach)*zoom;
        const float pair=std::max(wide,framing(target,axis,pitch,tangent,aspect,size));
        const float range=std::max(pair+(4.4f*zoom-pair)*focus,
                                   framing(me,axis,pitch,tangent,aspect));
        return {axis,pitch,std::clamp(range,now.least-(now.least-4.3f)*focus,14.8f+2.8f*extra)};
    }

    float handoff(bool start,bool cleared,float seconds) {
        if (start) arenaBlend=0;
        arenaBlend=std::clamp(arenaBlend + seconds*(cleared ? -3.f : 2.5f),0.f,1.f);
        return ease(arenaBlend);
    }

    // Bridge only consecutive waves in the same area. Drop the cached
    // world pose on a cut, a different camera or a distant spawn.
    // Between waves the party walks on to the next stage: ease from the
    // last arena pose onto the game's own camera, which follows them,
    // instead of holding the old pose until the party is out of shot.
    bool bridge(Object brain,const View &view) {
        if (!posed || !brain || u.failed || view.u.failed) return false;
        auto cam=u.call(output,brain);
        if (!cam || cam!=u.call(view.main)) return false;
        auto root=u.call(transform,cam);
        if (!root) return false;
        const auto pos=u.value<Vec3>(u.call(position,root));
        const auto look=u.value<Vec3>(u.call(forward,root));
        if (!valid(pos) || !valid(look) || length(add(pos,lastEye,-1))>12.f) return false;
        const float seconds=std::clamp(u.value<float>(u.call(dt)),.001f,.08f);
        follow(pos,look,seconds);
        u.set(setPos,root,lastEye);
        u.set(setForward,root,lastLook);
        widen(cam,lens.read(u.value<float>(u.call(fov,cam))),lastWider*=std::exp(-seconds*4.f));
        return !u.failed;
    }
    void widen(Object cam,float game,float more) {
        lens.ours=0;
        if (std::abs(more)<.01f || !std::isfinite(game) || game<=1) return;
        lens.ours=std::min(game+more,100.f);
        u.set(setFov,cam,lens.ours);
    }
    // One step of the bridge: most of the way to the game's camera within
    // a second, never a jump.
    void follow(Vec3 eye,Vec3 look,float seconds) {
        const float k=1-std::exp(-seconds*4.f);
        lastEye=add(lastEye,add(eye,lastEye,-1),k);
        auto mixed=add(lastLook,add(look,lastLook,-1),k);
        const float norm=length(mixed);
        if (norm>.1f) lastLook=add({},mixed,1.f/norm);
    }
    bool late(Object brain,const Display &d,const View &view) {
        if (!brain || !d.player || !view.prepared || view.u.failed || u.failed) return false;
        auto cam = u.call(output,brain);
        if (!cam || cam!=u.call(view.main)) return false;
        auto map = u.call(view.actorMap);
        if (!map) return false;
        auto actor = [&](Id id) -> Object {
            auto a = id ? u.call(view.lookup,map,{&id}) : nullptr;
            auto ctrl = a ? u.call(view.controller,nullptr,{a}) : nullptr;
            return Unity::read<Object>(ctrl,16) ? ctrl : nullptr;
        };
        auto player = actor(d.player);
        auto goal = actor(d.target);
        if (!player) return false;
        Vec3 me = u.value<Vec3>(u.call(view.actorPos,player));
        Vec3 target = goal ? u.value<Vec3>(u.call(view.actorPos,goal)) : me;
        Object root = u.call(transform,cam);
        if (!root || !valid(me) || !valid(target)) return false;
        const bool continuing=posed && wave && wave+1==d.wave && length(add(me,centre,-1))<12.f;
        const bool start = !wave || (wave!=d.wave && !continuing);
        if (continuing) { wave=d.wave; lastImpact=lastPerfect=-1; recoil=0; }
        if (start) {
            auto axis = u.value<Vec3>(u.call(forward,root));
            axis.y=0;
            if (length(axis)<.2f || !valid(axis)) return false;
            heading=add({},axis,1.f/length(axis));
            measuredWave=0;
            wave=d.wave;
            if (u.report) u.report("Real-time battles: arena camera active");
        }
        const float seconds=std::clamp(u.value<float>(u.call(dt)),.001f,.08f);
        const float aspect=view.v.h ? float(view.v.w)/view.v.h : 16.f/9.f;
        const float game=lens.read(u.value<float>(u.call(fov,cam)));
        const auto frame=compose(d,me,target,game,aspect,seconds,start,
                                 encounterHeight(d,goal,actor,view.actorHeight));
        float desired=frame.pitch;
        const float range=start ? frame.range :
            distance+(frame.range-distance)*(1-std::exp(-seconds*(6.f+6.f*focus)));
        for (int i=0;i<4;++i) {
            if (clear(centre,orbit(frame.axis,desired),frame.range)>.88f*frame.range) break;
            desired=std::min(1.32f,desired+.19f);
        }
        tilt=start ? desired : tilt+(desired-tilt)*(1-std::exp(-seconds*(desired>tilt?14.f:4.f+10.f*focus)));
        auto direction=orbit(frame.axis,tilt);
        float room=clear(centre,direction,range);
        if (room<.56f*range && desired>tilt) {
            // Rise above a pillar without first clipping through a fighter.
            tilt=desired;
            direction=orbit(frame.axis,tilt);
            room=clear(centre,direction,range);
        }
        distance=room;
        if (!std::isfinite(distance) || !valid(direction) || !valid(centre) || u.failed) return false;
        const float weight=handoff(start,d.cleared && !d.transitioning,seconds);
        if (weight<=0) return true;
        Vec3 eye=add(centre,direction,std::max(.9f,distance-recoil));
        eye.y+=recoil*.36f;
        Vec3 look=add({},direction,-1.f);
        if (weight<1.f && position) {
            const auto nativeEye=u.value<Vec3>(u.call(position,root));
            const auto nativeLook=u.value<Vec3>(u.call(forward,root));
            if (valid(nativeEye) && valid(nativeLook) && length(add(nativeEye,eye,-1))<18.f) {
                eye=add(nativeEye,add(eye,nativeEye,-1),weight);
                auto mixed=add(nativeLook,add(look,nativeLook,-1),weight);
                const float norm=length(mixed);
                if (norm>.1f) look=add({},mixed,1.f/norm);
            }
        }
        u.set(setPos,root,eye);
        u.set(setForward,root,look);
        widen(cam,game,lastWider=now.wider*weight);
        lastEye=eye;
        lastLook=look;
        posed=!u.failed;
        return !u.failed;
    }
};
} // namespace bunker::battle
