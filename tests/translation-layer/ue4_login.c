/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The game's web login reaches the app with its page and scheme, and the redirect (or a closed page) reaches the game. So do the battery, what a controller is, typed text
 * and the screen's margins. */
#include "../../src/translation-layer-next/husk-tl-jni-ue4.c"

#include <assert.h>

static char g_page[200], g_scheme[80], g_back[200] = "none";
static void game_response(void *env, void *self, void *s) { snprintf(g_back, sizeof(g_back), "%s", (const char *)s); }
static void app_shows(const char *url, const char *scheme) { snprintf(g_page, sizeof(g_page), "%s", url); snprintf(g_scheme, sizeof(g_scheme), "%s", scheme); }

const char *tl_jni_string(const jobj *o) { return (const char *)o; }
jobj *tl_jni_new_string(const char *s) { return (jobj *)strdup(s); }
void *tl_jni_env(void) { return NULL; }
tl_lib *tl_ld_find_lib(const char *name) { return (tl_lib *)1; }
static char g_typed[80]; static int g_ok = -1, g_asked; static float g_margin[4]; static int g_told;
static void game_text(void *env, void *self, int ok, void *s) { g_ok = ok; snprintf(g_typed, sizeof(g_typed), "%s", (const char *)s); }
static void game_margins(void *env, void *self, int portrait, float l, float t, float r, float b) { assert(!portrait); g_told++; g_margin[0] = l; g_margin[1] = t; g_margin[2] = r; g_margin[3] = b; }
static void app_asks(const char *label, const char *text, int type) { g_asked = text ? 1 : 0; if (text) assert(!strcmp(label, "SEARCH") && !strcmp(text, "old") && type == 7); }
void *tl_ld_sym(tl_lib *lib, const char *name)
{
    if (strstr(name, "nativeVirtualKeyboardResult")) return game_text;
    if (strstr(name, "nativeSetSafezoneInfo")) return game_margins;
    assert(!strcmp(name, "Java_com_epicgames_ue4_GameActivity_handleAuthSessionResponse")); return game_response;
}
void tl_log_line(const char *f, ...) { }
static int g_status, g_level = 0, g_known = -1; static void (*g_changed)(int);
static void game_battery(void *env, void *cls, int status, int level, int temperature) { g_status = status; g_level = level; }
void *tl_jni_native(const char *cls, const char *name, const char *sig) { assert(!strcmp(cls, BATTERY) && !strcmp(name, "dispatchEvent")); return game_battery; }
int tl_battery(void (*changed)(int)) { g_changed = changed; return g_known; }
/* one controller, device 41, and the last object's fields */
static int g_dev; static struct { char name[20]; jvalue v; } g_f[6]; static int g_nf;
jobj *tl_jni_new_object(tl_jclass *c) { g_nf = 0; return (jobj *)g_f; }
tl_jclass *tl_jni_class(const char *n) { return NULL; }
jobj *tl_jni_class_object(const char *n) { return NULL; }
void tl_jni_set_field(jobj *o, const char *n, const char *sig, jvalue v) { snprintf(g_f[g_nf].name, 20, "%s", n); g_f[g_nf++].v = v; }
jvalue tl_jni_call(jobj *o, const char *n, const char *sig, const jvalue *a)
{
    if (!strcmp(n, "getDevice")) return vl(a[0].i == 41 ? &g_dev : NULL);
    assert(o == (jobj *)&g_dev);
    return !strcmp(n, "getName") ? vl("pad") : !strcmp(n, "getDescriptor") ? vl("d") : vi(!strcmp(n, "getControllerNumber") ? 1 : 7);
}
bool tl_pad_connected(int slot) { return slot == 2; }
static jvalue field(const char *n) { for (int i = 0; i < g_nf; i++) if (!strcmp(g_f[i].name, n)) return g_f[i].v; assert(!"no such field"); return vi(0); }

int main(void)
{
    snprintf(U.pkg, sizeof(U.pkg), "com.example.game");
    jvalue a = vl("https://example.test/login?x=1"); tl_jcall c = { 0 }; c.args = &a;
    husk_ue4_set_auth_handler(app_shows);
    GA_startAuth(&c);
    assert(!strcmp(g_page, "https://example.test/login?x=1") && !strcmp(g_scheme, "com.example.game") && !strcmp(g_back, "none"));
    husk_ue4_auth_response("com.example.game://back?code=1"); assert(!strcmp(g_back, "com.example.game://back?code=1"));
    husk_ue4_auth_response(NULL); assert(!g_back[0]);
    a = vl("file:///etc/passwd"); g_page[0] = 0; strcpy(g_back, "none"); GA_startAuth(&c); assert(!g_page[0] && !g_back[0]);   /* web pages only */
    BR_start(&c); assert(g_level == 100 && g_status == 5);      /* not known yet: never the 0 that games take for a dying phone */
    g_changed(42 | 3 << 8); assert(g_level == 42 && g_status == 3);
    g_changed(9 | 3 << 8); assert(g_level == 9);
    snprintf(U.pkg, sizeof(U.pkg), "com.epicgames.fortnite"); g_changed(9 | 3 << 8); assert(g_level == 16);      /* never its low-power mode */
    snprintf(U.pkg, sizeof(U.pkg), "com.example.game");
    a = vi(41); GA_inputDeviceInfo(&c); assert(c.ret.l && field("deviceId").i == 41 && field("controllerId").i == 1 && field("vendorId").i == 7 && !strcmp(field("name").l, "pad"));
    a = vi(1); GA_inputDeviceInfo(&c); assert(c.ret.l && field("controllerId").i == -1 && !strcmp(field("name").l, "Unknown"));      /* the touch screen: an answer all the same */
    GA_gamepad(&c); assert(c.ret.z);                            /* whichever number it has */
    jvalue k[3] = { vi(7), vl("SEARCH"), vl("old") }; c.args = k;
    GA_showKeyboard(&c); assert(!g_ok);                         /* nobody to type: the game is told so, and does not wait */
    husk_ue4_set_text_handler(app_asks); GA_showKeyboard(&c); assert(g_asked);
    husk_ue4_text_result("gold"); assert(g_ok == 1 && !strcmp(g_typed, "gold"));
    husk_ue4_text_result(NULL); assert(!g_ok);
    GA_hideKeyboard(&c); assert(!g_asked);
    husk_ue4_set_safe_area(.1f, 0, .1f, .05f); assert(!g_told); /* kept until the engine is there */
    tl_ue4_apply_safe_area(); assert(g_told == 1 && g_margin[0] == .1f && g_margin[1] == 0 && g_margin[3] == .05f);
    husk_ue4_set_safe_area(.2f, 0, 0, 0); assert(g_told == 2 && g_margin[0] == .2f);
    puts("ue4_login: ok");
    return 0;
}
