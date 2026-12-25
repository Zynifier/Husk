/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The game's web login reaches the app with its page and scheme, and the redirect (or a closed page) reaches the game. */
#include "../../src/translation-layer-next/husk-tl-jni-ue4.c"

#include <assert.h>

static char g_page[200], g_scheme[80], g_back[200] = "none";
static void game_response(void *env, void *self, void *s) { snprintf(g_back, sizeof(g_back), "%s", (const char *)s); }
static void app_shows(const char *url, const char *scheme) { snprintf(g_page, sizeof(g_page), "%s", url); snprintf(g_scheme, sizeof(g_scheme), "%s", scheme); }

const char *tl_jni_string(const jobj *o) { return (const char *)o; }
jobj *tl_jni_new_string(const char *s) { return (jobj *)strdup(s); }
void *tl_jni_env(void) { return NULL; }
tl_lib *tl_ld_find_lib(const char *name) { return (tl_lib *)1; }
void *tl_ld_sym(tl_lib *lib, const char *name) { assert(!strcmp(name, "Java_com_epicgames_ue4_GameActivity_handleAuthSessionResponse")); return game_response; }
void tl_log_line(const char *f, ...) { }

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
    puts("ue4_login: ok");
    return 0;
}
