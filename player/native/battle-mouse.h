#pragma once
#include "control_bindings.h"
#include "desktop-touch.h"
#include "../../host/real_time_controls.h"

namespace bunker::desktop_touch {

// The mouse's buttons and wheel. Pod Programs' Controller page can give each of
// them an action on every screen (cb_mouse); one without an action stays the
// game's. A press belongs to the screen it began on. It is kept from the game
// until its release, and does nothing on a screen that comes up meanwhile.
struct MouseButtons {
    static constexpr unsigned left = 1u<<CB_LEFT,
                              others = 1u<<CB_RIGHT | 1u<<CB_MIDDLE | 1u<<CB_BACK | 1u<<CB_FORWARD;
    unsigned captured = 0, hidden = 0, wasHeld = 0;
    int owner[CB_MOUSE]{};

    // READ is Unity's Input.GetMouseButton or GetMouseButtonDown.
    template<class Read> static unsigned read(Read read) {
        unsigned mask = 0;
        for (int i=CB_RIGHT; i<=CB_FORWARD; ++i) if (read(i)) mask |= 1u<<i;
        return mask;
    }
    void take(unsigned inputs, int scope) {
        for (int i=0; i<CB_MOUSE; ++i) if (inputs & ~captured & 1u<<i) owner[i] = scope;
        captured |= inputs;
    }
    unsigned of(int scope) const {
        unsigned mask = 0;
        for (int i=0; i<CB_MOUSE; ++i) if (owner[i]==scope) mask |= 1u<<i;
        return mask;
    }
    // The inputs that act on SCOPE now, as bits in control_bindings.h's order.
    unsigned sample(bool live, int scope, bool inside, unsigned down, unsigned held, unsigned used) {
        if (live && inside) take((down | held) & ~wasHeld & used & others, scope);
        wasHeld = held;
        hidden = captured;
        captured &= held | left;
        // A down and up can arrive together. Keep that press for one poll.
        return live ? (captured | (down & hidden)) & of(scope) : 0u;
    }
    bool consumes(int button) const { return button>=CB_LEFT && button<=CB_FORWARD && hidden>>button & 1; }
};

// The same with the left button and the technique buttons of a real-time
// battle, and the wheel. Both players translate a left click into a touch.
// Decide who owns it on the first sample, including Windows taps queued between
// Unity frames. Keep consuming a captured press through release even if the wave
// ends.
struct BattleMouse {
    static constexpr unsigned left = MouseButtons::left, wheelUp = 1u<<CB_WHEEL_UP, wheelDown = 1u<<CB_WHEEL_DOWN;
    MouseButtons buttons;
    unsigned techniques = 0;
    bool technique = false;
    bool wheelTaken = false;
    float turned = 0;
    int notches = 0;
    bool notched = false;

    // WHEEL is in notches, and is used up where it has an action. BAR is the
    // running battle's.
    unsigned sample(bool live, int scope, Contact &pointer, Point at, int w, int h, unsigned down, unsigned held,
                    float &wheel, unsigned used, const battle::QuickBar *bar=nullptr) {
        const auto p = pointer.touch.position;
        // Unity pixels start at the bottom left. Leave the party bar,
        // enemy panels on the left and the system controls clickable.
        const bool field = p.x>=w*.19f && p.x<w && p.y>=h*.31f && p.y<h*.86f;
        if (live && scope==CB_REALTIME && pointer.visible && pointer.touch.phase==Began) {
            const unsigned special=bar?bar->hit(p.x,p.y,w,h):0;
            if (special) techniques |= special;
            else if (field) buttons.take(used & left, scope);
        }
        unsigned pressed = buttons.sample(live, scope, at.x>=0 && at.x<w && at.y>=0 && at.y<h, down, held, used);
        technique = techniques;
        if (technique || buttons.hidden & left) pointer.visible = false;
        if (!pointer.held) { buttons.captured &= ~left; pressed &= ~left; techniques = 0; }
        return pressed | turn(live, wheel, used);
    }
    bool consumes(int button) const { return buttons.consumes(button) || (button==CB_LEFT && technique); }
private:
    // One press for each notch, with a poll between two of them. A free
    // spinning wheel stops soon after the hand does.
    unsigned turn(bool live, float &wheel, unsigned used) {
        wheelTaken = live && used & (wheel>0 ? wheelUp : wheel<0 ? wheelDown : wheelUp|wheelDown);
        if (!wheelTaken) { turned = 0; notches = 0; notched = false; return 0; }
        if (wheel*turned<0 || wheel*float(notches)<0) { turned = 0; notches = 0; }
        turned += wheel;
        wheel = 0;
        const int whole = int(turned);
        turned -= float(whole);
        notches += whole;
        notches = notches>3 ? 3 : notches<-3 ? -3 : notches;
        if (notched || !notches) { notched = false; return 0; }
        notched = true;
        if (notches>0) { --notches; return wheelUp; }
        ++notches;
        return wheelDown;
    }
};

// The controller ring normally generates a Unity tap. Only capture presses
// that start on a technique. Keep ordinary taps and the confirm shortcut intact.
struct BattleRing {
    bool captured=false, ready=false;

    void sample(battle::Controls *controls, bool live, Contact &ring, int w, int h) {
        live=live && controls && !controls->state.cleared && !controls->pending.cancel;
        if (live && ring.visible && ring.touch.phase==Began) {
            const auto p=ring.touch.position;
            const auto key=controls->state.bar.hit(p.x,p.y,w,h);
            if (key) {
                captured=true;
                if (ready) controls->pending.techniques|=key;
            }
        }
        if (captured) ring.visible=false;
        if (!ring.held) captured=false;
        ready=live && !ring.held;
    }
};
} // namespace bunker::desktop_touch
