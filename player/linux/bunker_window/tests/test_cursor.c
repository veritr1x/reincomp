// Run on a private X server. Exercise the same GTK and X11 code the helper
// uses, including unloading the pointer when the setting is cleared.
#include "../game.c"
#include <X11/extensions/Xfixes.h>
#include <assert.h>

static gboolean blank(void) {
    XFixesCursorImage *image = XFixesGetCursorImage(g.x);
    gboolean empty = TRUE;
    for (int i = 0; i < image->width * image->height; ++i) empty = empty && !(image->pixels[i] & 0xffffffffUL);
    XFree(image);
    return empty;
}

static void wait_for(int ms) {
    const gint64 until = g_get_monotonic_time() + ms * 1000;
    while (g_get_monotonic_time() < until) {
        while (gtk_events_pending()) gtk_main_iteration();
        g_usleep(5000);
    }
}

// The controller puts the pointer away, over the game and over a page that keeps choosing its own; the mouse brings it back.
static void controller_rest(void) {
    GtkWidget *over = gtk_window_new(GTK_WINDOW_POPUP);
    gtk_widget_realize(over);
    GdkWindow *page = gtk_widget_get_window(over);
    GdkCursor *link = gdk_cursor_new_from_name(gdk_display_get_default(), "pointer");
    GdkCursor *text = gdk_cursor_new_from_name(gdk_display_get_default(), "text");
    gdk_window_set_cursor(page, link);
    View view = {.widget = over};
    g.pane = &view;
    assert(!blank());
    game_line("pointer away");
    assert(blank() && gdk_window_get_cursor(page) == rest.blank);
    gdk_window_set_cursor(page, text);
    assert(gdk_window_get_cursor(page) == rest.blank);
    XUndefineCursor(g.x, g.window);  // Unity's own pointer
    game_line("pointer away");
    wait_for(120);
    assert(rest.away && blank());
    XWarpPointer(g.x, None, None, 0, 0, 0, 0, 1, 0);
    XSync(g.x, False);
    wait_for(120);
    assert(!rest.away && !rest.watch && !blank() && gdk_window_get_cursor(page) == text);
    game_line("pointer away");
    assert(blank());
    pointer_back();
    assert(!blank());
    g.pane = NULL;
    gtk_widget_destroy(over);
}

int main(int argc, char **argv) {
    gtk_init(&argc, &argv);
    char *dir = g_dir_make_tmp("cursor-test-XXXXXX", NULL);
    assert(dir && game_start(dir, "", "", NULL, NULL));
    char *pods = g_build_filename(dir, "pods", NULL);
    char *path = g_build_filename(pods, "controller.conf", NULL);
    assert(!g_mkdir_with_parents(pods, 0700));
    FILE *file = fopen(path, "wb");
    assert(file);
    fputs("ring_fade=hidden\npointer=custom,48,12,24,", file);
    for (int i=0; i<POINTER_SIDE*POINTER_SIDE; ++i) fputs("ff800080", file);
    assert(!fclose(file));
    g.window = XCreateSimpleWindow(g.x, g.root, 10, 10, 300, 300, 0, 0, 0);
    XMapRaised(g.x, g.window);
    XWarpPointer(g.x, None, g.window, 0, 0, 0, 0, 50, 50);
    XFixesCursorImage *before = XFixesGetCursorImage(g.x);
    game_line("cursor 1 local hidden");
    assert(g.cursor && g.hide_ring);
    XFixesCursorImage *image = XFixesGetCursorImage(g.x);
    int factor = gdk_window_get_scale_factor(gdk_get_default_root_window());
    assert(image->width == 48*factor && image->height == 48*factor);
    assert(image->xhot == 6*factor && image->yhot == 12*factor);
    unsigned long center = image->pixels[(image->width * image->height + image->width)/2];
    assert((center & 0xffffffffUL) == 0x80804000UL);
    controller_rest();
    XFixesCursorImage *own = XFixesGetCursorImage(g.x);
    assert(own->cursor_serial == image->cursor_serial);
    XFree(own);
    game_line("cursor 2 remote auto");
    assert(!g.cursor && !g.hide_ring);
    XFixesCursorImage *after = XFixesGetCursorImage(g.x);
    assert(after->width != image->width || after->xhot != image->xhot);
    XFree(before);
    XFree(image);
    XFree(after);
    XDestroyWindow(g.x, g.window);
    unlink(path);
    rmdir(pods);
    rmdir(dir);
    g_free(path);
    g_free(pods);
    g_free(dir);
    puts("X11 cursor pixels, hotspot, system restore and the controller's rest passed");
}
