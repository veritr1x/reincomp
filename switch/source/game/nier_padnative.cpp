// nier_padnative.cpp -- see nier_padnative.h. The shared game side (desktop-focus.h,
// desktop-move.h, desktop-skip.h) reaches IL2CPP through a resolver, as on Linux and the phones;
// here the resolver is libil2cpp's export table.
#define PAD_FOCUS_LOG "sdmc:/switch/nier_nx/pad-focus.log"
#include "pad-native-game.h"

#include "nier_padnative.h"

extern "C" {
int debugPrintf(char *text, ...);
unsigned port_frame_count(void);
}

namespace {

constexpr unsigned kStartFrame = 90;    // the game's code is loaded well before this many frames
constexpr unsigned kScreenEvery = 10;   // frames between looks at which screen shows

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

void nier_padnative_frame(const NierPadIn *in, NierPadOut *out) {
    *out = NierPadOut{};
    static bool ready = false;
    if (!ready) {
        if (port_frame_count() < kStartFrame || !nier_il2cpp_symbol("il2cpp_domain_get")) return;
        pad_native_game::start(nier_il2cpp_symbol);
        ready = true;
        debugPrintf((char *)"[pad] native controller on\n");
    }
    static int screen = pad_native::Field;
    static unsigned looked = 0;
    const unsigned frame = port_frame_count();
    if (frame - looked >= kScreenEvery) {
        looked = frame;
        const int now = lookScreen();
        if (now != screen) debugPrintf((char *)"[pad] screen %s\n", now == pad_native::Battle ? "battle" : now == pad_native::Menus ? "menus" : "field");
        screen = now;
    }
    pad_native::Input i;
    i.ms = pad_native_game::GetTickCount64();
    i.connected = true;
    i.screen = screen;
    i.aiming = in->aiming != 0;
    i.pointer = in->finger != 0;
    i.otherFinger = in->finger != 0;
    i.walk = in->walk != 0;
    i.buttons = in->buttons;
    i.x = in->x; i.y = in->y;
    i.ringX = in->ring_x; i.ringY = in->ring_y;
    static pad_native::Router router;
    const pad_native::Output o = router.frame(pad_native_game::game(), i);
    out->taken = o.taken;
    out->stick_taken = o.stickTaken;
    out->park = o.park;
    out->park_x = o.parkX; out->park_y = o.parkY;
    out->screen = screen;
}
