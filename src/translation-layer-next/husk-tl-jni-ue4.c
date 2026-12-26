/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The Java side of an Unreal Engine 4 game, implemented in C: the methods of com.epicgames.ue4.GameActivity that the engine calls through JNI
 * (AndroidThunkJava_*), for the facts it asks for at start-up. A method with no implementation here logs once and returns zero, which is
 * what most of them (notifications, purchases, Google sign-in) want.
 */
#define _DARWIN_C_SOURCE
#include "husk-tl-jni.h"

#include <CFNetwork/CFNetwork.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "husk-tl-bionic.h"

static jvalue vl(void *p) { jvalue v; v.j = 0; v.l = p; return v; }
static jvalue vi(int i) { jvalue v; v.j = 0; v.i = i; return v; }
static jvalue vj(int64_t j) { jvalue v; v.j = j; return v; }
static jvalue vz(int z) { jvalue v; v.j = 0; v.z = z != 0; return v; }
static jvalue vf(float f) { jvalue v; v.j = 0; v.f = f; return v; }
static const char *S(const jobj *o) { const char *s = tl_jni_string(o); return s ? s : ""; }

#define CLS "com/epicgames/ue4/GameActivity"

static struct { char pkg[160], data[512], ext[700], apk[1024]; jobj *activity; } U;

/*
 * <meta-data> of the manifest, which the engine reads through GetMetaData*: the project's settings as the packager recorded them.
 * These are ARK's, and only the fallback: the game's own manifest is read first (tl_hle_manifest_meta).
 */
static const struct { const char *key, *value; } k_meta[] = {
    { "com.epicgames.ue4.GameActivity.EngineVersion", "4.26.2" }, { "com.epicgames.ue4.GameActivity.EngineBranch", "++UE4+Release-4.26" },
    { "com.epicgames.ue4.GameActivity.ProjectVersion", "1.0.0.0" }, { "com.epicgames.ue4.GameActivity.DepthBufferPreference", "24" },
    { "com.epicgames.ue4.GameActivity.bPackageDataInsideApk", "false" }, { "com.epicgames.ue4.GameActivity.bVerifyOBBOnStartUp", "false" },
    { "com.epicgames.ue4.GameActivity.bShouldHideUI", "true" }, { "com.epicgames.ue4.GameActivity.ProjectName", "ShooterGame" },
    { "com.epicgames.ue4.GameActivity.AppType", "" }, { "com.epicgames.ue4.GameActivity.bHasOBBFiles", "false" },
    { "com.epicgames.ue4.GameActivity.BuildConfiguration", "Shipping" }, { "com.epicgames.ue4.GameActivity.CookedFlavors", "ASTC" },
    { "com.epicgames.ue4.GameActivity.bValidateTextureFormats", "true" }, { "com.epicgames.ue4.GameActivity.bUseExternalFilesDir", "true" },
    { "com.epicgames.ue4.GameActivity.bPublicLogFiles", "true" }, { "com.epicgames.ue4.GameActivity.bUseDisplayCutout", "false" },
    { "com.epicgames.ue4.GameActivity.bAllowIMU", "true" }, { "com.epicgames.ue4.GameActivity.bSupportsVulkan", "false" },
    { "com.epicgames.ue4.GameActivity.StartupPermissions", "" },
};
/* The proxy built into the app (HuskProxy, "host:port", in its Info.plist), for where the system has none. */
static const char *own_proxy(bool port)
{
    static char host[256];
    CFStringRef s = CFBundleGetValueForInfoDictionaryKey(CFBundleGetMainBundle(), CFSTR("HuskProxy"));
    if (!s || CFGetTypeID(s) != CFStringGetTypeID() || !CFStringGetCString(s, host, sizeof(host), kCFStringEncodingUTF8)) return NULL;
    char *colon = strrchr(host, ':');
    if (!colon || colon == host || atoi(colon + 1) <= 0) return NULL;
    *colon = 0;
    if (port) tl_log_line("ue4: the game's HTTP goes through the app's own proxy, %s:%s", host, colon + 1);
    return port ? colon + 1 : host;
}
/* The Wi-Fi network's manual HTTP proxy, which Java has in http.proxyHost and http.proxyPort: the engine's libcurl does not look for the system's. */
static const char *http_proxy(bool port)
{
    static char host[256], number[16];
    CFDictionaryRef d = CFNetworkCopySystemProxySettings();
    if (!d) return own_proxy(port);
    int on = 0, n = 0;
    CFNumberRef e = CFDictionaryGetValue(d, kCFNetworkProxiesHTTPEnable), p = CFDictionaryGetValue(d, kCFNetworkProxiesHTTPPort);
    CFStringRef h = CFDictionaryGetValue(d, kCFNetworkProxiesHTTPProxy);
    bool ok = e && CFNumberGetValue(e, kCFNumberIntType, &on) && on && p && CFNumberGetValue(p, kCFNumberIntType, &n) && n > 0
              && h && CFStringGetCString(h, host, sizeof(host), kCFStringEncodingUTF8) && host[0];
    CFRelease(d);
    if (!ok) return own_proxy(port);
    snprintf(number, sizeof(number), "%d", n);
    if (port) tl_log_line("ue4: the game's HTTP goes through the Wi-Fi network's proxy, %s:%s", host, number);
    return port ? number : host;
}

const char *tl_hle_manifest_meta(const char *key);
const char *tl_ue4_meta(const char *key)
{
    /* Not in the manifest: GameActivity computes it from the display's metrics. x dpi, y dpi. */
    if (!strcmp(key, "ue4.displaymetrics.dpi")) return "440.0,440.0";
    /* Likewise AudioManager's answers (PROPERTY_OUTPUT_FRAMES_PER_BUFFER, PROPERTY_OUTPUT_SAMPLE_RATE) and the display's refresh rate. A zero buffer size is not an
     * answer the engine can survive: it rounds its callback buffer up to a multiple of it, and a multiple of zero is never reached. */
    if (!strcmp(key, "audiomanager.framesPerBuffer")) return "256";
    if (!strcmp(key, "audiomanager.optimalSampleRate")) return "48000";
    if (!strcmp(key, "ue4.display.getRefreshRate")) return "60";
    if (!strcmp(key, "ue4.http.proxy.proxyHost")) return http_proxy(false);
    if (!strcmp(key, "ue4.http.proxy.proxyPort")) return http_proxy(true);
    /* A setting forced from the environment ("key=value;key=value", keys without the com.epicgames.ue4.GameActivity. prefix), for trying things. */
    const char *force = getenv("TL_UE4_META");
    if (force) {
        static char buf[160]; size_t pl = strlen("com.epicgames.ue4.GameActivity.");
        if (!strncmp(key, "com.epicgames.ue4.GameActivity.", pl)) {
            for (const char *p = force; *p; ) {
                const char *eq = strchr(p, '='), *end = strchr(p, ';'); if (!end) end = p + strlen(p);
                if (eq && eq < end && (size_t)(eq - p) == strlen(key + pl) && !strncmp(p, key + pl, eq - p)) { snprintf(buf, sizeof(buf), "%.*s", (int)(end - eq - 1), eq + 1); return buf; }
                p = *end ? end + 1 : end;
            }
        }
    }
    const char *m = tl_hle_manifest_meta(key);
    if (m) return m;
    for (size_t i = 0; i < sizeof(k_meta) / sizeof(k_meta[0]); i++) if (!strcmp(key, k_meta[i].key)) return k_meta[i].value;
    return NULL;
}
#define meta tl_ue4_meta
static void GA_hasMeta(tl_jcall *c) { c->ret = vz(meta(S(c->args[0].l)) != NULL); }
static void GA_metaString(tl_jcall *c) { const char *v = meta(S(c->args[0].l)); c->ret = vl(v ? tl_jni_new_string(v) : NULL); }
static void GA_metaBool(tl_jcall *c) { const char *v = meta(S(c->args[0].l)); c->ret = vz(v && !strcmp(v, "true")); }
static void GA_metaInt(tl_jcall *c) { const char *v = meta(S(c->args[0].l)); c->ret = vi(v ? atoi(v) : 0); }
static void GA_metaLong(tl_jcall *c) { const char *v = meta(S(c->args[0].l)); c->ret = vj(v ? atoll(v) : 0); }
static void GA_metaFloat(tl_jcall *c) { const char *v = meta(S(c->args[0].l)); c->ret = vf(v ? (float)atof(v) : 0); }

jobj *tl_hle_assets(void);
static void GA_assetManager(tl_jcall *c) { c->ret = vl(tl_jni_ref(tl_hle_assets())); }

/*
 * ClassLoader.findClass / loadClass, which native code uses (through the activity's loader, as FindClass sees only the system's) to reach the game's own
 * Java classes by their dotted names. The class is there if the framework or the APK has it.
 */
bool tl_dexidx_has_class(const char *name);
static void CL_findClass(tl_jcall *c)
{
    char name[300]; snprintf(name, sizeof(name), "%s", S(c->args[0].l));
    for (char *p = name; *p; p++) if (*p == '.') *p = '/';
    bool framework = !strncmp(name, "android/", 8) || !strncmp(name, "java/", 5) || !strncmp(name, "javax/", 6) || !strncmp(name, "dalvik/", 7);
    if (framework || tl_dexidx_has_class(name)) { c->ret = vl(tl_jni_class_object(name)); return; }
    tl_log_line("ue4: ClassLoader could not find %s", name);
    tl_jni_throw("java/lang/ClassNotFoundException", name);
    c->ret = vl(NULL);
}

/*
 * AndroidThunkJava_ForceQuit: the engine has met something it cannot go on after. Its log is compiled out of a shipping build, so the call chain is
 * the only account of why; it is printed, and the thread stops (on Android the process would be gone in a moment).
 */
#include <unistd.h>
#include "husk-tl-ld.h"
static void GA_forceQuit(tl_jcall *c)
{
    (void)c;
    tl_log_line("ue4: the engine asked to quit (AndroidThunkJava_ForceQuit). Called from:");
    void **fp = __builtin_frame_address(0);
    for (int i = 0; fp && i < 28; i++) {
        if (((uintptr_t)fp & 7) || (uintptr_t)fp < 0x100000) break;
        void *lr = fp[1];
        const char *lib = NULL; const void *sym = NULL;
        const char *name = tl_ld_symbol_at(lr, &lib, &sym);
        tl_log_line("ue4:   %p  %s  %s+%#lx", lr, lib ? lib : "?", name ? name : "?", sym ? (unsigned long)((const char *)lr - (const char *)sym) : 0ul);
        void **next = fp[0];
        if (next <= fp) break;
        fp = next;
    }
    for (;;) sleep(1000);
}

/*
 * AndroidThunkJava_InitHMDs: on Android the activity answers by calling back into the engine (nativeInitHMDs), and the engine's start-up waits for that.
 * There is no headset to report, so it is just the call.
 */
static void GA_initHMDs(tl_jcall *c)
{
    (void)c;
    tl_lib *lib = tl_ld_find_lib("libUE4.so");
    void (*fn)(void *, void *) = lib ? (void (*)(void *, void *))tl_ld_sym(lib, "Java_com_epicgames_ue4_GameActivity_nativeInitHMDs") : NULL;
    if (fn) fn(tl_jni_env(), U.activity);
    else tl_log_line("ue4: nativeInitHMDs is not provided by libUE4");
}

/* The engine's web login: the app shows the page and gives back the address it was sent to, or NULL when the user closed it. */
static void (*g_auth_handler)(const char *url, const char *scheme);
void husk_ue4_set_auth_handler(void (*handler)(const char *url, const char *scheme)) { g_auth_handler = handler; }
void husk_ue4_auth_response(const char *redirect)
{
    tl_lib *lib = tl_ld_find_lib("libUE4.so");
    void (*fn)(void *, void *, void *) = lib ? (void (*)(void *, void *, void *))tl_ld_sym(lib, "Java_com_epicgames_ue4_GameActivity_handleAuthSessionResponse") : NULL;
    tl_log_line("ue4: the login page %s", redirect ? "came back to the game" : "was closed");       /* never the address: it holds the login code */
    if (fn) fn(tl_jni_env(), U.activity, tl_jni_new_string(redirect ? redirect : ""));
}
static void GA_startAuth(tl_jcall *c)
{
    const char *url = S(c->args[0].l);
    bool web = !strncmp(url, "https://", 8);
    tl_log_line("ue4: the game asks for its login page%s", !web ? ", which is not an https address" : g_auth_handler ? "" : ", which nothing here can show");
    if (web && g_auth_handler) g_auth_handler(url, U.pkg);
    else husk_ue4_auth_response(NULL);
}

/* A text box of the game's: the app shows the phone's keyboard with what is in it, and gives back what was typed, or NULL when the user gave up. */
static void (*g_text_handler)(const char *label, const char *text, int input_type);
void husk_ue4_set_text_handler(void (*handler)(const char *label, const char *text, int input_type)) { g_text_handler = handler; }
void husk_ue4_text_result(const char *text)
{
    tl_lib *lib = tl_ld_find_lib("libUE4.so");
    void (*fn)(void *, void *, int, void *) = lib ? (void (*)(void *, void *, int, void *))tl_ld_sym(lib, "Java_com_epicgames_ue4_GameActivity_nativeVirtualKeyboardResult") : NULL;
    if (fn) fn(tl_jni_env(), U.activity, text != NULL, tl_jni_new_string(text ? text : ""));
}
static void GA_showKeyboard(tl_jcall *c)
{
    if (g_text_handler) g_text_handler(S(c->args[1].l), S(c->args[2].l), c->args[0].i);
    else husk_ue4_text_result(NULL);
}
static void GA_hideKeyboard(tl_jcall *c) { (void)c; if (g_text_handler) g_text_handler(NULL, NULL, 0); }

/* The parts of the screen a notch, round corners and the home bar take, as fractions of its size: the game keeps its buttons and text off them. */
static float g_safe[4];
static atomic_bool g_safe_ready;
void tl_ue4_apply_safe_area(void)                                               /* the engine is there to be told, now and from now on */
{
    atomic_store(&g_safe_ready, true);
    tl_lib *lib = tl_ld_find_lib("libUE4.so");
    void (*fn)(void *, void *, int, float, float, float, float) = lib ? (void (*)(void *, void *, int, float, float, float, float))tl_ld_sym(lib, "Java_com_epicgames_ue4_GameActivity_nativeSetSafezoneInfo") : NULL;
    if (fn) fn(tl_jni_env(), U.activity, 0 /* landscape */, g_safe[0], g_safe[1], g_safe[2], g_safe[3]);
}
void husk_ue4_set_safe_area(float left, float top, float right, float bottom)
{
    g_safe[0] = left; g_safe[1] = top; g_safe[2] = right; g_safe[3] = bottom;
    if (atomic_load(&g_safe_ready)) tl_ue4_apply_safe_area();
}

/*
 * BatteryReceiver: the engine keeps the level it is sent and starts from 0, which Fortnite takes for a phone about to die: it stays at
 * 30 fps whatever its settings say. A level not known (yet) is told as a full battery.
 */
int tl_battery(void (*changed)(int));
#define BATTERY "com/epicgames/ue4/BatteryReceiver"
static void battery_event(int b)
{
    void (*fn)(void *, void *, int, int, int) = tl_jni_native(BATTERY, "dispatchEvent", "(III)V");
    if (b < 0) b = 100 | 5 << 8;                                               /* BATTERY_STATUS_FULL */
    int pct = b & 0xff;
    if (pct <= 15 && !strcmp(U.pkg, "com.epicgames.fortnite")) pct = 16;       /* from 15 down it cuts its graphics and frame rate, and once back up warns of "low performance mode" for good */
    if (fn) fn(tl_jni_env(), NULL, b >> 8 & 0xff, pct, 250);              /* status, percent, tenths of a degree: iOS does not say */
}
static void BR_start(tl_jcall *c) { (void)c; battery_event(tl_battery(battery_event)); }

/* The engine is up. Fortnite holds itself to the frame rate chosen in its settings, and its lobby to 30 whatever is chosen, by
 * Swappy or by rhi.SyncInterval. What the console sets there outranks the game's own later tries, so it runs as fast as the device can. */
void tl_set_refresh_rate(int hz);
void tl_egl_uncap(void);
static void GA_dismissSplash(tl_jcall *c)
{
    (void)c;
    const char *const cmd[] = { "a.UseSwappyForFramePacing 0", "rhi.SyncInterval 0", "t.MaxFPS 0",
                                       getenv("TL_UE4_FULL_RES") ? "r.MobileContentScaleFactor 0" : NULL };      /* it draws 720 lines otherwise */
    tl_lib *lib = strcmp(U.pkg, "com.epicgames.fortnite") ? NULL : tl_ld_find_lib("libUE4.so");
    void (*fn)(void *, void *, void *) = lib ? (void (*)(void *, void *, void *))tl_ld_sym(lib, "Java_com_epicgames_ue4_GameActivity_nativeConsoleCommand") : NULL;
    if (fn) { tl_set_refresh_rate(120); tl_egl_uncap(); }
    for (size_t i = 0; fn && i < sizeof(cmd) / sizeof(*cmd); i++) if (cmd[i]) fn(tl_jni_env(), U.activity, tl_jni_new_string(cmd[i]));
}

/* com.epicgames.mobile.eossdk.EOSSDK: the statics Epic Online Services' native library calls while it starts */
#define EOS "com/epicgames/mobile/eossdk/EOSSDK"
static void EOS_void(tl_jcall *c) { (void)c; }
static void EOS_context(tl_jcall *c) { c->ret = vl(U.activity ? tl_jni_ref(U.activity) : NULL); }
static void EOS_osVersion(tl_jcall *c) { c->ret = vl(tl_jni_new_string("14")); }
static void EOS_market(tl_jcall *c) { c->ret = vl(tl_jni_new_string("US")); }
static void EOS_nullString(tl_jcall *c) { c->ret.l = NULL; }
static void EOS_true(tl_jcall *c) { c->ret = vz(1); }
static void EOS_orientation(tl_jcall *c) { c->ret = vi(1); }
static void EOS_zeroLong(tl_jcall *c) { c->ret = vj(0); }

/* android.app.ActivityThread, which native code reaches through the hidden API to find the application's Context */
static void AT_current(tl_jcall *c)
{
    static jobj *thread;
    if (!thread) thread = tl_jni_new_object(tl_jni_class("android/app/ActivityThread"));
    c->ret = vl(tl_jni_ref(thread));
}

static void GA_get(tl_jcall *c) { c->ret = vl(U.activity ? tl_jni_ref(U.activity) : NULL); }
static void GA_packageName(tl_jcall *c) { c->ret = vl(tl_jni_new_string(U.pkg)); }
static void GA_false(tl_jcall *c) { c->ret = vz(0); }
static void GA_true(tl_jcall *c) { c->ret = vz(1); }
static void GA_zero(tl_jcall *c) { c->ret = vi(0); }
static void GA_nullObj(tl_jcall *c) { c->ret.l = NULL; }
static void GA_emptyString(tl_jcall *c) { c->ret = vl(tl_jni_new_string("")); }
static void GA_commandLine(tl_jcall *c) { c->ret = vl(tl_jni_new_string(getenv("TL_UE4_CMDLINE") ? getenv("TL_UE4_CMDLINE") : "")); }
static void GA_fontDir(tl_jcall *c) { c->ret = vl(tl_jni_new_string("/system/fonts/")); }
const char *tl_hle_android_id(void);
static void GA_androidId(tl_jcall *c) { c->ret = vl(tl_jni_new_string(tl_hle_android_id())); }
static void GA_refresh(tl_jcall *c) { c->ret = vi(60); }
/* the rates a game may offer; a screen that is slower shows what it can */
static void GA_refreshRates(tl_jcall *c) { jobj *a = tl_jni_new_prim_array('I', 3); memcpy(a->arr.data, (int[]){ 60, 90, 120 }, 12); c->ret = vl(a); }
static void GA_orientation(tl_jcall *c) { c->ret = vi(1); }                    /* landscape */
static void GA_netType(tl_jcall *c) { c->ret = vi(4); }                        /* ENetworkConnectionType: Wi-Fi (1 is no connection) */
static void GA_netTime(tl_jcall *c) { c->ret = vj(0); }
extern bool tl_pad_connected(int slot);
static void GA_gamepad(tl_jcall *c) { c->ret = vz(tl_pad_connected(0) || tl_pad_connected(1) || tl_pad_connected(2) || tl_pad_connected(3)); }
/* What a controller is. The engine asks at its first event, and drops all it sends when there is no answer. */
static void GA_inputDeviceInfo(tl_jcall *c)
{
#define DEV "android/view/InputDevice"
#define STRING "Ljava/lang/String;"
    jobj *o = tl_jni_new_object(tl_jni_class(CLS "$InputDeviceInfo")), *d = tl_jni_call(tl_jni_class_object(DEV), "getDevice", "(I)L" DEV ";", c->args).l;
    tl_jni_set_field(o, "deviceId", "I", c->args[0]);
    tl_jni_set_field(o, "vendorId", "I", d ? tl_jni_call(d, "getVendorId", "()I", NULL) : vi(0));
    tl_jni_set_field(o, "productId", "I", d ? tl_jni_call(d, "getProductId", "()I", NULL) : vi(0));
    tl_jni_set_field(o, "controllerId", "I", d ? tl_jni_call(d, "getControllerNumber", "()I", NULL) : vi(-1));
    tl_jni_set_field(o, "name", STRING, d ? tl_jni_call(d, "getName", "()" STRING, NULL) : vl(tl_jni_new_string("Unknown")));
    tl_jni_set_field(o, "descriptor", STRING, d ? tl_jni_call(d, "getDescriptor", "()" STRING, NULL) : vl(tl_jni_new_string("Unknown")));
    c->ret = vl(o);
}
static void GA_listInputDevices(tl_jcall *c) { c->ret = vl(tl_jni_new_string("")); }
static void GA_isOBBInAPK(tl_jcall *c) { c->ret = vz(0); }
static void GA_boolObj(tl_jcall *c)                                            /* java.lang.Boolean true */
{
    jobj *b = tl_jni_new_object(tl_jni_class("java/lang/Boolean"));
    jvalue v = vz(1); tl_jni_set_field(b, "value", "Z", v);
    c->ret = vl(b);
}

#define M_(c, n, s, f) { c, n, s, f }
static const tl_jhle k_hle[] = {
    M_(CLS, "AndroidThunkJava_HasMetaDataKey", "(Ljava/lang/String;)Z", GA_hasMeta),
    M_(CLS, "AndroidThunkJava_GetMetaDataString", "(Ljava/lang/String;)Ljava/lang/String;", GA_metaString),
    M_(CLS, "AndroidThunkJava_GetMetaDataBoolean", "(Ljava/lang/String;)Z", GA_metaBool),
    M_(CLS, "AndroidThunkJava_GetMetaDataInt", "(Ljava/lang/String;)I", GA_metaInt),
    M_(CLS, "AndroidThunkJava_GetMetaDataLong", "(Ljava/lang/String;)J", GA_metaLong),
    M_(CLS, "AndroidThunkJava_GetMetaDataFloat", "(Ljava/lang/String;)F", GA_metaFloat),
    M_(CLS, "Get", "()Lcom/epicgames/ue4/GameActivity;", GA_get),
    M_(CLS, "AndroidThunkJava_ForceQuit", "()V", GA_forceQuit),
    M_(CLS, "AndroidThunkJava_InitHMDs", "()V", GA_initHMDs),
    M_(CLS, "AndroidThunkJava_DismissSplashScreen", "()V", GA_dismissSplash),
    M_(CLS, "AndroidThunkJava_StartAuthSession", "(Ljava/lang/String;)V", GA_startAuth),
    M_(CLS, "AndroidThunkJava_ShowVirtualKeyboardInput", "(ILjava/lang/String;Ljava/lang/String;)V", GA_showKeyboard),
    M_(CLS, "AndroidThunkJava_ShowVirtualKeyboardInputDialog", "(ILjava/lang/String;Ljava/lang/String;)V", GA_showKeyboard),
    M_(CLS, "AndroidThunkJava_HideVirtualKeyboardInput", "()V", GA_hideKeyboard),
    M_(CLS, "AndroidThunkJava_HideVirtualKeyboardInputDialog", "()V", GA_hideKeyboard),
    M_(BATTERY, "startReceiver", "(Landroid/app/Activity;)V", BR_start),
    M_("android/app/ActivityThread", "currentActivityThread", "()Landroid/app/ActivityThread;", AT_current),
    M_("android/app/ActivityThread", "currentApplication", "()Landroid/app/Application;", EOS_context),
    M_("android/app/ActivityThread", "getApplication", "()Landroid/app/Application;", EOS_context),
    M_(EOS, "GetApplicationContext", "()Landroid/content/Context;", EOS_context),
    M_(EOS, "GetActivity", "()Landroid/app/Activity;", EOS_context),
    M_(EOS, "setUserAgent", "(Ljava/lang/String;)V", EOS_void),
    M_(EOS, "GetOSVersion", "()Ljava/lang/String;", EOS_osVersion),
    M_(EOS, "GetSalesMarketIdentifier", "()Ljava/lang/String;", EOS_market),
    M_(EOS, "Keychain_ReadValue", "(Ljava/lang/String;)Ljava/lang/String;", EOS_nullString),
    M_(EOS, "Keychain_WriteValue", "(Ljava/lang/String;Ljava/lang/String;)Z", EOS_true),
    M_(EOS, "getDeviceOrientation", "()I", EOS_orientation),
    M_(EOS, "verifyPlatformsOptions", "(Ljava/lang/String;)Z", EOS_true),
    M_(EOS, "PrewarmURL", "(Ljava/lang/String;)J", EOS_zeroLong),
    M_(EOS, "LaunchURL", "(Ljava/lang/String;)J", EOS_zeroLong),
    M_(CLS, "AndroidThunkJava_GetAssetManager", "()Landroid/content/res/AssetManager;", GA_assetManager),
    M_("java/lang/ClassLoader", "findClass", "(Ljava/lang/String;)Ljava/lang/Class;", CL_findClass),
    M_("java/lang/ClassLoader", "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;", CL_findClass),
    M_("dalvik/system/PathClassLoader", "findClass", "(Ljava/lang/String;)Ljava/lang/Class;", CL_findClass),
    M_("dalvik/system/PathClassLoader", "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;", CL_findClass),
    M_(CLS, "getAppPackageName", "()Ljava/lang/String;", GA_packageName),
    M_(CLS, "isOBBInAPK", "()Z", GA_isOBBInAPK),
    M_(CLS, "isStandaloneMode", "()Ljava/lang/Boolean;", GA_boolObj),
    M_(CLS, "isValidGameActivity", "()Ljava/lang/Boolean;", GA_boolObj),
    M_(CLS, "AndroidThunkJava_GetCommandLine", "()Ljava/lang/String;", GA_commandLine),
    M_(CLS, "AndroidThunkJava_GetFontDirectory", "()Ljava/lang/String;", GA_fontDir),
    M_(CLS, "AndroidThunkJava_GetAndroidId", "()Ljava/lang/String;", GA_androidId),
    M_(CLS, "AndroidThunkJava_GetNativeDisplayRefreshRate", "()I", GA_refresh),
    M_(CLS, "AndroidThunkJava_GetSupportedNativeDisplayRefreshRates", "()[I", GA_refreshRates),
    M_(CLS, "AndroidThunkJava_GetDeviceOrientation", "()I", GA_orientation),
    M_(CLS, "AndroidThunkJava_GetNetworkConnectionType", "()I", GA_netType),
    M_(CLS, "AndroidThunkJava_GetNetworkTimeMillis", "()J", GA_netTime),
    M_(CLS, "AndroidThunkJava_IsGamepadAttached", "()Z", GA_gamepad),
    M_(CLS, "AndroidThunkJava_GetInputDeviceInfo", "(I)L" CLS "$InputDeviceInfo;", GA_inputDeviceInfo),
    M_(CLS, "AndroidThunkJava_ListInputDevices", "(I)Ljava/lang/String;", GA_listInputDevices),
    M_(CLS, "AndroidThunkJava_GetFunnelId", "()Ljava/lang/String;", GA_emptyString),
    M_(CLS, "AndroidThunkJava_GetLoginId", "()Ljava/lang/String;", GA_emptyString),
    M_(CLS, "AndroidThunkJava_GetIntentExtrasString", "(Ljava/lang/String;)Ljava/lang/String;", GA_nullObj),
    M_(CLS, "AndroidThunkJava_GetIntentExtrasBoolean", "(Ljava/lang/String;)Z", GA_false),
    M_(CLS, "AndroidThunkJava_GetIntentExtrasInt", "(Ljava/lang/String;)I", GA_zero),
    M_(CLS, "AndroidThunkJava_HasIntentExtrasKey", "(Ljava/lang/String;)Z", GA_false),
    M_(CLS, "AndroidThunkJava_IsMusicActive", "()Z", GA_false),
    M_(CLS, "AndroidThunkJava_IsScreensaverEnabled", "()Z", GA_false),
    M_(CLS, "AndroidThunkJava_IsScreenCaptureDisabled", "()Z", GA_false),
    M_(CLS, "AndroidThunkJava_IapIsAllowedToMakePurchases", "()Z", GA_false),
    M_(CLS, "AndroidThunkJava_GooglePAD_Available", "()Z", GA_false),
    M_(CLS, "AndroidThunkJava_IsAllowedRemoteNotifications", "()Z", GA_false),
    { NULL, NULL, NULL, NULL }
};

void tl_ue4_hle_install(const char *pkg, const char *apk, const char *data, const char *ext_files)
{
    snprintf(U.pkg, sizeof(U.pkg), "%s", pkg);
    snprintf(U.apk, sizeof(U.apk), "%s", apk);
    snprintf(U.data, sizeof(U.data), "%s", data);
    snprintf(U.ext, sizeof(U.ext), "%s", ext_files);
    tl_jni_declare("android/app/NativeActivity", "android/app/Activity");
    tl_jni_declare(CLS, "android/app/NativeActivity");
    tl_jni_declare("com/epicgames/ue4/GameApplication", "android/app/Application");
    tl_jni_declare("java/lang/Boolean", "java/lang/Object");
    tl_jni_register_hle(k_hle);
    /* The enum constants EOS reads off EOSOverlay.BrowserStatus: with no class initialiser to run they would be null, which it takes as a broken SDK. */
    static const char *const status[] = { "BEGIN_LOAD", "CLOSED", "CRASHED", "END_LOAD", "LOAD_ERROR" };
    for (size_t i = 0; i < sizeof(status) / sizeof(status[0]); i++) {
        jvalue v; v.j = 0; v.l = tl_jni_new_object(tl_jni_class("com/epicgames/mobile/eossdk/EOSOverlay$BrowserStatus"));
        tl_jni_set_static("com/epicgames/mobile/eossdk/EOSOverlay$BrowserStatus", status[i], "Lcom/epicgames/mobile/eossdk/EOSOverlay$BrowserStatus;", v);
    }
}

void tl_ue4_set_activity(jobj *activity) { U.activity = activity; }
