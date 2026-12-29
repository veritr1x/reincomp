// Included after Bunker's Unity filter in the generated desktop header.
// Both input adapters sample Input.inputString exactly once per game frame.
// Leave canvas updates to HeaderButtons.Update, outside the input callbacks.
static int desktop_filter_dirty;

static void desktop_filter_erase(char *query) {
    size_t n=strlen(query);
    if (!n) return;
    do { --n; } while (n && ((unsigned char)query[n]&0xc0)==0x80);
    query[n]=0;
}

static void desktop_filter_edit(char *query, size_t capacity, const uint16_t *text, int count) {
    for (int i=0;i<count;i++) {
        unsigned c=text[i];
        if (c=='\b') {
            desktop_filter_erase(query);
            continue;
        }
        // One line in the saved filter. Enter and Escape keep their dialog actions.
        if (c<32 || (c>=127 && c<160)) continue;
        if (c>=0xd800 && c<=0xdfff) {
            if (c>=0xdc00 || i+1==count || text[i+1]<0xdc00 || text[i+1]>0xdfff) continue;
            c=0x10000+((c-0xd800)<<10)+(text[++i]-0xdc00);
        }
        size_t n=strlen(query);
        int bytes=c<0x80 ? 1 : c<0x800 ? 2 : c<0x10000 ? 3 : 4;
        if (n+bytes>=capacity) continue;
        for (int j=bytes-1;j>0;j--) {
            query[n+j]=(char)(0x80|(c&63));
            c>>=6;
        }
        query[n]=(char)(c | (bytes==1 ? 0 : bytes==2 ? 0xc0 : bytes==3 ? 0xe0 : 0xf0));
        query[n+bytes]=0;
    }
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int DesktopFilterInput(void *(*read_text)(void)) {
    if (!panel.dialog || panel.keyboard || !filter_object(panel.dialog)) return 0;
    void *s=read_text ? read_text() : NULL;
    int count=s ? il2cpp.string_length(s) : 0;
    if (count>0) {
        char query[sizeof panel.draft.query];
        memcpy(query,panel.draft.query,sizeof query);
        desktop_filter_edit(query,sizeof query,il2cpp.string_chars(s),count);
        if (strcmp(query,panel.draft.query)) {
            memcpy(panel.draft.query,query,sizeof query);
            if (panel.page==LIST) panel.offset=0;
            desktop_filter_dirty=1;
        }
    }
    return 1;
}

static void desktop_filter_refresh(void) {
    if (!desktop_filter_dirty) return;
    desktop_filter_dirty=0;
    if (filter_active(filter_object(panel.dialog))) filter_render();
}
