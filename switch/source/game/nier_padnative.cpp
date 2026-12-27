// nier_padnative.cpp -- see nier_padnative.h. The shared game side (desktop-focus.h,
// desktop-move.h, desktop-skip.h) reaches IL2CPP through a resolver, as on Linux and the phones;
// here the resolver is libil2cpp's export table.
#define PAD_FOCUS_LOG "sdmc:/switch/nier_nx/pad-focus.log"
#include "pad-native-game.h"

#include "nier_padnative.h"

extern "C" {
#ifdef NIER_BUNKER_PAD
#include "controller_actions.h"
#endif
int debugPrintf(char *text, ...);
unsigned port_frame_count(void);
}

namespace {

constexpr unsigned kStartFrame = 90;    // the game's code is loaded well before this many frames
constexpr unsigned kScreenEvery = 10;   // frames between looks at which screen shows
// What the controller code costs with nothing pressed, measured in the emulator on the field: Bunker's
// looks at the screen (twelve a second, each walking the scene) 4.5-5.5 ms a frame, and the field's
// focus question (ten times a second it tests five points of the screen for a menu over the walk)
// 2.4 ms a frame, of a frame of about 33 ms. A file named no-pad-rest in the game folder asks both
// every frame as before, to compare.
constexpr uint64_t kRestMs = 500;       // nothing held or pushed for this long: Bunker is not asked what shows
constexpr uint64_t kRestFocusMs = 400;  // at rest on the field, the focus is asked this often

using pad_native_game::P;

// Whether any live, enabled component of the class is there (and, with `shown`, has that flag set).
bool anyActive(const char *ns, const char *name, const char *shown) {
    using namespace pad_native_game;
    static auto find = reinterpret_cast<P (*)(P)>(registry.at("UnityEngine.Object::FindObjectsOfType"));
    P cls = desktop_skip::type(ns, name);
    P items = cls && find ? find(il2cpp_type_get_object(il2cpp_class_get_type(cls))) : nullptr;
    const int n = items ? int(invoke("il2cpp_array_length", items)) : 0;
    for (int i = 0; i < n; ++i) {
        P item = nullptr;
        std::memcpy(&item, static_cast<const char *>(items) + il2cpp_array_object_header_size() + size_t(i) * sizeof(P), sizeof item);
        bool on = false;
        if (!item || !desktop_skip::value(desktop_skip::get(item, "get_isActiveAndEnabled"), on) || !on) continue;
        if (!shown) return true;
        P field = il2cpp_class_get_field_from_name(desktop_skip::classOf(item), shown);
        bool flag = false;
        if (field) invoke("il2cpp_field_get_value", item, field, &flag);
        if (flag) return true;
    }
    return false;
}

// What Bunker's controller core calls the screen (controller_actions.c, look_screen): a battle
// while its menu presenter is up, menus while the footer bar is in, else the field.
int lookScreen() {
    if (anyActive("Dark.View.HeadUpDisplay", "BattleSystemMenuPresenter", nullptr)) return pad_native::Battle;
    if (anyActive("Dark.View.HeadUpDisplay.Footer", "FooterAction", "_isIn")) return pad_native::Menus;
    return pad_native::Field;
}

}  // namespace

#ifdef NIER_BUNKER_PAD
namespace {
// A press, once: a button held while the game side was not ready is not a new press.
struct Press {
    bool was = true;
    bool operator()(bool held) { const bool now = held && !was; was = held; return now; }
};
void *coreSymbol(const char *name) { return nier_il2cpp_symbol(name); }
}  // namespace
#endif

void nier_padnative_frame(const NierPadIn *in, NierPadOut *out) {
    *out = NierPadOut{};
    static bool ready = false, restOff = false;
    if (!ready) {
        if (port_frame_count() < kStartFrame || !nier_il2cpp_symbol("il2cpp_domain_get")) return;
        pad_native_game::start(nier_il2cpp_symbol);
#ifdef NIER_BUNKER_PAD
        bunker_pad_prepare(coreSymbol);
        PadSettings settings;
        pad_settings_defaults(&settings);
        bunker_pad_settings(&settings);
        debugPrintf((char *)"[pad] native controller on, with the direct buttons\n");
#else
        debugPrintf((char *)"[pad] native controller on\n");
#endif
        if (FILE *off = std::fopen("sdmc:/switch/nier_nx/no-pad-rest", "rb")) {   // to compare
            std::fclose(off);
            restOff = true;
            debugPrintf((char *)"[pad] asked every frame (no-pad-rest)\n");
        }
        ready = true;
    }
    static int screen = pad_native::Field;
    int now = screen;
    // At rest: nothing held, pushed or touched for kRestMs.
    static uint64_t activeAt = 0;
    const uint64_t ms = pad_native_game::GetTickCount64();
    if (!activeAt || in->buttons || in->x != 0 || in->y != 0 || in->finger || in->aiming) activeAt = ms;
    const bool atRest = !restOff && ms - activeAt >= kRestMs;
#ifdef NIER_BUNKER_PAD
    // Bunker looks at the screen only while it is asked what shows, and for two seconds after. With the
    // controller at rest it is not asked, outside a battle (where the ring follows the selected character);
    // the first frame something is held again it looks at once, at everything, before the answer is used.
    static PadState state{};
    static bool resting = false;
    const bool rest = atRest && screen != pad_native::Battle;
    bool looked = false;
    if (!rest) {
        bunker_pad_state(&state);
        if (resting) {
            bunker_pad_frame(nullptr, 0);
            bunker_pad_state(&state);
            looked = true;
        }
    }
    resting = rest;
    now = state.screen;
#else
    static unsigned looked = 0;
    const unsigned frame = port_frame_count();
    if (frame - looked >= kScreenEvery) { looked = frame; now = lookScreen(); }
#endif
    if (now != screen) debugPrintf((char *)"[pad] screen %s\n", now == pad_native::Battle ? "battle" : now == pad_native::Menus ? "menus" : "field");
    screen = now;

    static pad_native::Router router;
    const pad_native::Game &game = pad_native_game::game();
    const unsigned routed = pad_native::A | pad_native::B | pad_native::Arrows;
    pad_native::Input i;
    i.ms = pad_native_game::GetTickCount64();
    i.connected = true;
    i.screen = screen;
    i.aiming = in->aiming != 0;
    i.pointer = in->finger != 0;
    i.otherFinger = in->finger != 0;
    i.buttons = in->buttons & routed;
    i.ringX = in->ring_x; i.ringY = in->ring_y;
    unsigned buttons = i.buttons;
    pad_native::Output o;
    // On the field the focus question finds a menu or question that paused the walk, and keeps what it
    // knows of the controls there fresh. At rest it is asked less often; a press ends the rest, and the
    // frames after one are asked each, as a move may wait for a look that takes several.
    static uint64_t focusAt = 0;
    if (screen != pad_native::Field || !atRest || ms >= focusAt) {
        focusAt = ms + kRestFocusMs;
        router.focus(game, i, buttons, o);
    }
    if (o.park) { out->park = 1; out->park_x = o.parkX; out->park_y = o.parkY; }
    float x = in->x, y = in->y;
    bool scrolling = false;
#ifdef NIER_BUNKER_PAD
    // As the Linux player's rules (build/linux_player/play_controller.h).
    out->direct = 1;
    // The pop-up over an item has no Back of its own: B closes it, and is not also the game's Back.
    static bool popoverBack = false;
    if ((buttons & pad_native::B) && !popoverBack && state.popover) bunker_pad_request(PAD_BTN_B | BUNKER_PAD_HOST_BACK);
    if ((buttons & pad_native::B) && (state.popover || popoverBack)) { popoverBack = true; buttons &= ~unsigned(pad_native::B); }
    else popoverBack = false;
    // A battle rests the ring on the selected character.
    static float parkedX = -1, parkedY = -1;
    if (screen != pad_native::Battle) parkedX = parkedY = -1;
    else if (state.park && (state.park_x != parkedX || state.park_y != parkedY)) {
        out->park = 1; out->park_x = parkedX = state.park_x; out->park_y = parkedY = state.park_y;
    }
    // With the ring at rest, A belongs to a dialog's button or to the field's prompt when the game has one.
    static bool confirming = false, lastA = false;
    const bool heldA = (buttons & pad_native::A) != 0;
    if (heldA && !lastA) {
        confirming = state.confirm && in->ring_rest;
        if (confirming) bunker_pad_request(PAD_BTN_A);
    }
    if (!heldA) confirming = false;
    lastA = heldA;
    if (confirming) buttons &= ~unsigned(pad_native::A);
    // The buttons that act straight on the screen shown; the core decides what each means there.
    static struct { unsigned held; int button; Press press; } direct[] = {
        {NIER_XI_Y, PAD_BTN_Y, {}}, {NIER_XI_X, PAD_BTN_X, {}}, {NIER_XI_L3, PAD_BTN_L3, {}},
        {NIER_XI_LB, PAD_BTN_LB, {}}, {NIER_XI_RB, PAD_BTN_RB, {}}, {NIER_XI_LT, PAD_BTN_LT, {}},
        {NIER_XI_RT, PAD_BTN_RT, {}}, {NIER_XI_R3, PAD_BTN_R3, {}}, {NIER_XI_START, PAD_BTN_MENU, {}},
    };
    for (auto &d : direct)
        if (d.press((in->buttons & d.held) != 0)) {
            bunker_pad_request(d.button);
            debugPrintf((char *)"[pad] direct button %d on screen %d\n", d.button, screen);
        }
    static Press dpadUp, dpadRight;
    if (dpadUp((buttons & pad_native::Up) != 0)) bunker_pad_request(PAD_BTN_DPAD_UP);
    if (dpadRight((buttons & pad_native::Right) != 0)) bunker_pad_request(PAD_BTN_DPAD_RIGHT);
    // Lists: in the menus the left stick and the D-pad scroll the list under the ring; they do not also move.
    if (screen == pad_native::Menus) {
        float ax = x, ay = y;
        if (buttons & pad_native::Up) ay = 1;
        if (buttons & pad_native::Down) ay = -1;
        if (buttons & pad_native::Left) ax = -1;
        if (buttons & pad_native::Right) ax = 1;
        static uint64_t last = 0;
        const float seconds = std::clamp(float(i.ms - last) / 1000.f, 0.f, .05f);
        last = i.ms;
        if (ax || ay) bunker_pad_scroll(in->ring_x, in->ring_y, ax * 1.6f * seconds, -ay * 1.6f * seconds);
        x = y = 0;
        buttons &= ~unsigned(pad_native::Arrows);
        scrolling = true;
    }
    // In a battle the D-pad switches Auto and double speed; it does not also move.
    if (screen == pad_native::Battle) buttons &= ~unsigned(pad_native::Arrows);
    i.walk = state.walking != 0;
    bunker_pad_walk(i.walk && (x || y));
#endif
    i.x = x; i.y = y;
    i.buttons = buttons;
    router.move(game, i, buttons, o);
    out->taken = (in->buttons & routed) & ~buttons;
    out->stick_taken = o.stickTaken || scrolling;
    out->screen = screen;
#ifdef NIER_BUNKER_PAD
    if (!looked) bunker_pad_frame(nullptr, 0);   // else what was asked for this frame is done the next
#endif
}
