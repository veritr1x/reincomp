// Drive the staged HUD against the battle prefab's RectTransform layout.
#include <assert.h>
#include "battle_mods_ui.c"

typedef struct {
    void *header[2], *native;
    float x, y, width;
    uint8_t visible;
} Control;

static int moves;
static void *invoke(Method *method, void *object, void **args, void **exception) {
    (void)exception;
    Control *control = object;
    static struct { void *header[2]; float x, y; } vector;
    static struct { void *header[2]; uint8_t value; } flag;
    if (method == m_go_tr) return control;
    if (method == m_active_self) {
        flag.value = control->visible;
        return &flag;
    }
    if (method == m_anchored_get || method == m_size) {
        vector.x = method == m_size ? control->width : control->x;
        vector.y = control->y;
        return &vector;
    }
    assert(method == m_anchored && object == button_object);
    control->x = ((float *)args[0])[0];
    control->y = ((float *)args[0])[1];
    ++moves;
    return NULL;
}

int main(void) {
    Method methods[5];
    m_go_tr = methods;
    m_active_self = methods + 1;
    m_anchored_get = methods + 2;
    m_size = methods + 3;
    m_anchored = methods + 4;
    il2cpp.runtime_invoke = invoke;
    Control speed = {.native=&speed, .x=338, .y=-21, .width=100};
    Control mods = {.native=&mods, .width=100};
    Control orbit = {.native=&orbit, .x=113, .width=310};
    speed_object = &speed;
    button_object = &mods;
    spacing = 20;

    // Subjugation has no repeat group. Ordinary battles keep it hidden.
    place();
    assert(mods.x == 218 && mods.y == -21);
    orbit_object = &orbit;
    place();
    assert(moves == 1);

    // Auto Round and Eco share one wider group to the left of fast-forward.
    orbit.visible = 1;
    place();
    assert(mods.x + mods.width / 2 + spacing == orbit.x - orbit.width / 2);
    orbit.width += 40;
    place();
    assert(mods.x + mods.width / 2 + spacing == orbit.x - orbit.width / 2);
    orbit.visible = 0;
    place();
    assert(mods.x == 218);
}
