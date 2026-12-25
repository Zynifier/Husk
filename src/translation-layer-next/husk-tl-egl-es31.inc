/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * GLES 3.1 on a 3.0 driver (included by husk-tl-egl.c, which supplies a_glGetIntegerv / a_eglGetProcAddress).
 *
 * ANGLE over Metal stops at OpenGL ES 3.0, and Minecraft's Android materials hold only "#version 310 es" shaders, chosen by
 * reporting 3.1. For a game that asks for it (tl_egl_es31_shim) the driver is described as 3.1 and each such shader is written
 * down to 300 es: the version line changes, and `layout(binding = N)` -- which 3.0 does not have -- is dropped and applied after
 * the link as glUniform1i / glUniformBlockBinding. What 3.1 really adds (compute, images, buffers) is not there.
 */
static bool g_es31_shim;
static int g_es3_minor = 1;                                 /* the minor version told: 1, or 2 for an app whose manifest needs 3.2 */
void tl_egl_es31_shim(bool on) { g_es31_shim = on; }
void tl_egl_es3_claim(int minor) { if (minor >= 1) { g_es31_shim = true; g_es3_minor = minor > 2 ? 2 : minor; } }

typedef struct { char name[72]; int binding; bool block; } es31_bind;
#define ES31_SHADERS 1024
#define ES31_BINDS 32
#define ES31_ATTACHED 2048
static struct { unsigned shader; bool compute; const char *caught; char *pixels; int n; es31_bind b[ES31_BINDS]; } g_es31_sh[ES31_SHADERS];
static struct { unsigned prog, shader; } g_es31_att[ES31_ATTACHED];
static int g_es31_natt;
static pthread_mutex_t g_es31_mu = PTHREAD_MUTEX_INITIALIZER;

/* "OpenGL ES 3.0 ..." -> "OpenGL ES 3.1 ...", "OpenGL ES GLSL ES 3.00 ..." -> "... 3.10 ..." (a copy: the driver's string is not ours to edit) */
static const char *es31_fix(const char *s, bool glsl)
{
    static char ring[8][300]; static atomic_uint k;
    char *out = ring[atomic_fetch_add(&k, 1) % 8];
    snprintf(out, 300, "%s", s);
    if (glsl) { char *p = strstr(out, "GLSL ES 3.00"); if (p) { p[10] = (char)('0' + g_es3_minor); p[11] = '0'; } }
    else { char *p = strstr(out, "OpenGL ES 3.0"); if (p) p[12] = (char)('0' + g_es3_minor); }
    return out;
}

static bool es31_ident(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

static bool es31_word(const char *s, const char *w)
{
    size_t l = strlen(w);
    for (const char *p = s; (p = strstr(p, w)); p += l) if ((p == s || !es31_ident(p[-1])) && !es31_ident(p[l])) return true;
    return false;
}

static bool es31_directive(const char *src, size_t i)       /* is src[i] on a preprocessor line? */
{
    while (i && src[i - 1] != '\n') i--;
    while (src[i] == ' ' || src[i] == '\t') i++;
    return src[i] == '#';
}

/* The 300 es text of a 310 es shader (malloc'd), with the bindings it dropped in rec[0..*nrec). Anything else is returned as it came.
 * 3.1 pairs a vertex output with a fragment input by location, whatever their names; 3.0 pairs them by name and takes no location there
 * (Unreal 4.27 shaders: var_COLOR0 -> in_COLOR0). Both sides are given the location's name with a #define. */
static char *es31_downgrade(const char *src, size_t n, bool vertex, es31_bind *rec, int *nrec)
{
    char *out = malloc(n * 2 + 4096); size_t o = 0;          /* a #define is shorter than the declaration it is for */
    *nrec = 0;
    const char *ver = strstr(src, "#version 310 es");
    if (!ver) ver = strstr(src, "#version 320 es");
    if (!ver) { memcpy(out, src, n); out[n] = 0; return out; }
    for (size_t i = 0; i < n;) {
        if (src + i == ver) { memcpy(out + o, "#version 300 es", 15); o += 15; i += 15; continue; }
        if (i + 7 <= n && !strncmp(src + i, "layout(", 7) && (i == 0 || !es31_ident(src[i - 1]))) {
            size_t j = i + 7; int depth = 1;
            while (j < n && depth) { if (src[j] == '(') depth++; else if (src[j] == ')') depth--; j++; }
            char q[160]; size_t ql = j - 1 - (i + 7); if (ql >= sizeof(q)) ql = sizeof(q) - 1;
            memcpy(q, src + i + 7, ql); q[ql] = 0;
            char *b = strstr(q, "binding");
            size_t d = j; while (d < n && src[d] != ';' && src[d] != '{') d++;
            char decl[200]; size_t dl = d - j; if (dl >= sizeof(decl)) dl = sizeof(decl) - 1;
            memcpy(decl, src + j, dl); decl[dl] = 0;
            bool opaque = strstr(decl, "image") || strstr(decl, "atomic_uint");
            bool ssbo = !opaque && strstr(decl, "buffer") && d < n && src[d] == '{' && !strstr(decl, "writeonly") && !strstr(decl, "coherent");
            if (ssbo && b) {
                /* A read-only storage block of structs becomes a uniform block of 1024 of them (std140 and std430 lay these structs out alike
                 * when their members are 4-byte scalars); the game's glBindBufferBase on the storage target is redirected to the uniform one. */
                size_t close = d; int depth2 = 0;
                while (close < n) { if (src[close] == '{') depth2++; else if (src[close] == '}' && --depth2 == 0) break; close++; }
                char *eq = strchr(b, '='); int val = eq ? atoi(eq + 1) : -1;
                size_t e = dl;
                while (e && (decl[e - 1] == ' ' || decl[e - 1] == '\n' || decl[e - 1] == '\t' || decl[e - 1] == '\r')) e--;
                size_t st = e; while (st && es31_ident(decl[st - 1])) st--;
                if (close < n && val >= 0 && e > st && e - st < sizeof(rec[0].name) && *nrec < ES31_BINDS) {
                    memcpy(rec[*nrec].name, decl + st, e - st); rec[*nrec].name[e - st] = 0; rec[*nrec].binding = val; rec[*nrec].block = true; (*nrec)++;
                    o += (size_t)sprintf(out + o, "layout(std140) uniform %.*s\n{", (int)(e - st), decl + st);
                    for (size_t k = d + 1; k < close; k++) {
                        if (src[k] == '[' && k + 1 < close && src[k + 1] == ']') { o += (size_t)sprintf(out + o, "[1024]"); k++; }
                        else out[o++] = src[k];
                    }
                    out[o++] = '}';
                    i = close + 1; continue;
                }
            }
            if (b && !opaque && !ssbo) {
                char *eq = strchr(b, '='); int val = eq ? atoi(eq + 1) : -1;
                bool block = d < n && src[d] == '{';
                if (*nrec < ES31_BINDS && val >= 0) {
                    size_t e = dl;
                    while (e && (decl[e - 1] == ' ' || decl[e - 1] == '\n' || decl[e - 1] == '\t' || decl[e - 1] == '\r')) e--;
                    while (e && decl[e - 1] == ']') { while (e && decl[e - 1] != '[') e--; if (e) e--; }
                    size_t st = e; while (st && es31_ident(decl[st - 1])) st--;
                    if (e > st && e - st < sizeof(rec[0].name)) {
                        memcpy(rec[*nrec].name, decl + st, e - st); rec[*nrec].name[e - st] = 0;
                        rec[*nrec].binding = val; rec[*nrec].block = block; (*nrec)++;
                    }
                }
                /* the layout again, without the binding qualifier */
                char keep[160]; size_t kl = 0; const char *tok = q;
                while (tok) {
                    const char *comma = strchr(tok, ',');
                    size_t tl = comma ? (size_t)(comma - tok) : strlen(tok);
                    const char *t = tok; size_t tn = tl; while (tn && *t == ' ') { t++; tn--; }
                    if (!(tn >= 7 && !strncmp(t, "binding", 7)) && tn) { if (kl) keep[kl++] = ','; memcpy(keep + kl, t, tn); kl += tn; }
                    tok = comma ? comma + 1 : NULL;
                }
                if (kl) { memcpy(out + o, "layout(", 7); o += 7; memcpy(out + o, keep, kl); o += kl; out[o++] = ')'; }
                i = j; continue;
            }
            char *loc = strstr(q, "location"), *leq = loc ? strchr(loc, '=') : NULL;
            if (leq && d < n && src[d] == ';' && es31_word(decl, vertex ? "out" : "in") && !es31_directive(src, i)) {
                size_t e = strcspn(decl, "[");
                while (e && !es31_ident(decl[e - 1])) e--;
                size_t st = e; while (st && es31_ident(decl[st - 1])) st--;
                if (e > st) { o += (size_t)sprintf(out + o, "\n#define %.*s husk_v%d\n", (int)(e - st), decl + st, atoi(leq + 1)); i = j; continue; }
            }
            memcpy(out + o, src + i, j - i); o += j - i; i = j; continue;
        }
        out[o++] = src[i++];
    }
    out[o] = 0;
    return out;
}

/* Buffer textures (GL_EXT_texture_buffer) are 2D ones here, ES31_TB_W texels to a row (es31_tb_flush fills them): samplerBuffer becomes
 * sampler2D, and texelFetch() on one goes through a function that turns the index into a row and a column. NULL: nothing to change. */
#define ES31_TB_SHIFT 12
#define ES31_TB_W (1 << ES31_TB_SHIFT)
static char *es31_texbuf_rewrite(const char *src)
{
    const char *first = strstr(src, "samplerBuffer");
    if (!first) return NULL;
    while (first > src && first[-1] != '\n') first--;
    struct { const char *at; size_t n; } name[32]; int names = 0;
    size_t n = strlen(src), o = 0;
    char *out = malloc(n + 1024);
    for (size_t i = 0; i < n;) {
        if (src + i == first)
            for (const char *t = " iu"; *t; t++) {
                char k[2] = { *t == ' ' ? 0 : *t, 0 };
                o += (size_t)sprintf(out + o, "highp %svec4 husk_tb(highp %ssampler2D s, highp int i) { return texelFetch(s, ivec2(i & %d, i >> %d), 0); }\n",
                                     k, k, ES31_TB_W - 1, ES31_TB_SHIFT);
            }
        if (!strncmp(src + i, "samplerBuffer", 13) && !es31_ident(src[i + 13])) {
            memcpy(out + o, "sampler2D", 9); o += 9; i += 13;
            size_t b = i; while (src[b] == ' ' || src[b] == '\t') b++;
            size_t e = b; while (es31_ident(src[e])) e++;
            if (e > b && names < 32) { name[names].at = src + b; name[names++].n = e - b; }
            continue;
        }
        if (!strncmp(src + i, "texelFetch", 10) && (i == 0 || !es31_ident(src[i - 1]))) {
            size_t b = i + 10; while (src[b] == ' ' || src[b] == '(') b++;
            size_t e = b; while (es31_ident(src[e])) e++;
            int k = 0; while (k < names && (name[k].n != e - b || memcmp(name[k].at, src + b, e - b))) k++;
            if (k < names) { memcpy(out + o, "husk_tb", 7); o += 7; i += 10; continue; }
        }
        out[o++] = src[i++];
    }
    out[o] = 0;
    return out;
}

/*
 * Unreal draws a masked mesh (a character) twice, depth alone and then colour where the depth is equal. Metal's compiler may round the position
 * differently in the two shaders, and the pixels where it did are lost: said to be invariant, it is worked out alike. NULL: nothing to change.
 */
static char *es31_invariant(const char *src)
{
    const char *m = src;
    while ((m = strstr(m, "void main(")) && m > src && es31_ident(m[-1])) m++;
    const char *p = strstr(src, "gl_Position");
    if (!m || !p || p < m) return NULL;                     /* it must be said before the first use; one before main() may be saying it */
    char *out = malloc(strlen(src) + 32); size_t at = (size_t)(m - src);
    memcpy(out, src, at); sprintf(out + at, "invariant gl_Position;\n%s", m);
    return out;
}

/* External (camera/video) textures: ANGLE over Metal has no OES_EGL_image_external, so a shader declaring one does not compile,
 * and Flutter's Impeller then draws nothing at all (it builds every pipeline at start). The extension lines go and samplerExternalOES
 * becomes sampler2D, which texture()/texture2D() take as well; games rarely sample a real external image. NULL: nothing to change. */
static char *oes_external_rewrite(const char *src)
{
    if (!strstr(src, "samplerExternalOES") && !strstr(src, "GL_OES_EGL_image_external")) return NULL;
    size_t n = strlen(src);
    char *out = malloc(n + 1); size_t o = 0;
    for (size_t i = 0; i < n;) {
        if ((i == 0 || src[i - 1] == '\n') && src[i] == '#') {
            size_t j = i + 1; while (j < n && (src[j] == ' ' || src[j] == '\t')) j++;
            if (!strncmp(src + j, "extension", 9)) {
                const char *eol = memchr(src + j, '\n', n - j);
                size_t e = eol ? (size_t)(eol - src) : n;
                if (memmem(src + j, e - j, "GL_OES_EGL_image_external", 25)) { i = e; continue; }
            }
        }
        if (!strncmp(src + i, "samplerExternalOES", 18)) { memcpy(out + o, "sampler2D", 9); o += 9; i += 18; continue; }
        out[o++] = src[i++];
    }
    out[o] = 0;
    return out;
}

/*
 * Compute on a 3.0 context: a vertex shader whose output is caught by transform feedback can write a buffer too. That does for the ones Unreal's
 * phone renderer runs each frame, its automatic exposure: without them the exposure other shaders read is never set. NULL: not one of these forms.
 *  - one imageStore to a buffer image, a line of invocations: each is a vertex, its value caught in order ("husk_cs");
 *  - the brightness of the scene, summed through shared memory: a vertex sums a row ("husk_rows"), es31_sum adds the rows.
 * And its sky's look-up pictures (es31_compute_pixels), without which the sky is black: a pixel each is what a fragment shader does.
 * shortcut: only these three forms, any other compute shader is still empty (and logged); add forms as games need them.
 */
static char *es31_compute(const char *src)
{
    if (strstr(src, "shared vec2 SharedLuminance[128]") && strstr(src, "imageAtomicAdd(") && !strstr(src, "imageStore("))
        return strdup("#version 310 es\nprecision highp float;\nprecision highp int;\nuniform vec4 cu_h[1];\nuniform highp int ci0;\n"
                      "uniform highp sampler2D cs0;\nuniform highp sampler2D cs1;\nout highp vec4 husk_rows;\n"
                      "void main()\n{\n vec2 s = vec2(0.0); float y = float(gl_VertexID * 2);\n"
                      " if (y < cu_h[0].y) for (float x = 0.0; x < cu_h[0].x; x += 2.0) {\n"
                      "  vec2 p = (vec2(x, y) + 1.0) * cu_h[0].zw; float w = max(textureLod(cs1, p, 0.0).x, 5.0e-02);\n"
                      "  s += vec2(textureLod(cs0, p, 0.0).x * w, w);\n }\n"
                      " husk_rows = vec4(s * cu_h[0].z * cu_h[0].w * 4.0, 0.0, 0.0); gl_Position = vec4(float(ci0));\n}\n");
    const char *st = strstr(src, "imageStore("), *local = strstr(src, "local_size_x"), *img = strstr(src, "imageBuffer");
    if (!st || strstr(st + 1, "imageStore(") || !local || !strstr(local, "local_size_y = 1,") || !strstr(local, "local_size_z = 1 ") || !img
        || strstr(img + 1, "imageBuffer") || strstr(src, "shared ") || strstr(src, "barrier(") || strstr(src, "imageLoad(") || strstr(src, "imageAtomic")) return NULL;
    bool whole = img > src && img[-1] == 'u';
    if (!strstr(src, whole ? "r32ui" : "rgba32f")) return NULL;
    size_t n = strlen(src), o = 0; char *out = malloc(n * 2 + 1024);
    for (size_t i = 0; i < n;) {
        size_t eol = i; while (src[eol] && src[eol] != '\n') eol++;
        bool start = i == 0 || src[i - 1] == '\n';
        if (start && local >= src + i && local < src + eol) { i = eol; continue; }
        if (start && img >= src + i && img < src + eol) {
            const char *nm = img + 11; while (*nm == ' ') nm++; int l = 0; while (es31_ident(nm[l])) l++;
            o += (size_t)sprintf(out + o, "uniform highp int %.*s;\n%s\nvoid husk_store(highp int i, highp int at, highp %s v) { husk_cs = v%s; gl_Position = vec4(float(i)); }", l, nm,
                                 whole ? "flat out highp uint husk_cs;" : "out highp vec4 husk_cs;", whole ? "uvec4" : "vec4", whole ? ".x" : "");
            i = eol; continue;
        }
        if (!strncmp(src + i, "imageStore(", 11)) { memcpy(out + o, "husk_store(", 11); o += 11; i += 11; continue; }
        if (!strncmp(src + i, "gl_GlobalInvocationID", 21)) { o += (size_t)sprintf(out + o, "uvec3(uint(gl_VertexID), 0u, 0u)"); i += 21; continue; }
        out[o++] = src[i++];
        if (o + 512 > n * 2 + 1024) { free(out); return NULL; }
    }
    out[o] = 0;
    return out;
}

/* Unreal's distant sky light: 64 invocations add their samples through shared memory and the first stores the average. The same without it, one invocation taking every sample in turn. */
static char *es31_compute_sky(const char *src)
{
    static const char k_mem[] = "shared vec3 GroupSkyLuminanceSamples[64];", k_put[] = "GroupSkyLuminanceSamples[i10].xyz = ", k_main[] = "void main()", k_id[] = "gl_GlobalInvocationID";
    const char *put = strstr(src, k_put), *end = put ? strstr(put, "memoryBarrierShared();") : NULL, *px = strstr(src, "(vec3(1.562500e-02,1.562500e-02,1.562500e-02)*(GroupSkyLuminanceSamples[i10]+GroupSkyLuminanceSamples[(i10+1)])).xyzx)");
    if (!strstr(src, k_mem) || !end || !px || px < end || !strstr(src, "local_size_x = 8, local_size_y = 8, local_size_z = 1 ")) return NULL;
    size_t o = 0; char *out = malloc((size_t)(end - src) + 1024);
    for (const char *s = src; s < end;) {
        if (!strncmp(s, k_mem, sizeof(k_mem) - 1)) { o += (size_t)sprintf(out + o, "uvec3 husk_id; vec3 husk_sum;"); s += sizeof(k_mem) - 1; }
        else if (s == put) { o += (size_t)sprintf(out + o, "husk_sum += "); s += sizeof(k_put) - 1; }
        else if (!strncmp(s, k_main, sizeof(k_main) - 1)) { o += (size_t)sprintf(out + o, "void husk_one()"); s += sizeof(k_main) - 1; }
        else if (!strncmp(s, k_id, sizeof(k_id) - 1)) { o += (size_t)sprintf(out + o, "husk_id"); s += sizeof(k_id) - 1; }
        else out[o++] = *s++;
    }
    sprintf(out + o, "}\nvoid main()\n{\n\tif (gl_GlobalInvocationID.x > 0u || gl_GlobalInvocationID.y > 0u) discard;\n\thusk_sum = vec3(0.0);\n"
                     "\tfor (uint i = 0u; i < 64u; i++) { husk_id = uvec3(i %% 8u, i / 8u, 0u); husk_one(); }\n\timageStore( ci0, ivec2(0), (husk_sum / 64.0).xyzx);\n}\n");
    return out;
}

/* One pixel of one float picture per invocation (8x8x1 groups over a 2D one, 4x4x4 over a 3D one), at its own place: the fragment shader for it. */
static char *es31_compute_pixels(const char *src)
{
    char *sky = es31_compute_sky(src); if (sky) { char *px = es31_compute_pixels(sky); free(sky); return px; }
    const char *img = strstr(src, " image2D "), *local = strstr(src, "local_size_x"); bool deep = !img; if (deep) img = strstr(src, " image3D ");
    if (!img || !local || !strstr(src, "rgba32f") || strstr(img + 1, " image2D ") || strstr(img + 1, " image3D ") || strstr(src, "imageBuffer") || !strstr(src, "gl_GlobalInvocationID")) return NULL;
    static const char *const k_not[] = { "shared ", "barrier(", "imageLoad(", "imageAtomic", "gl_LocalInvocation", "gl_WorkGroupID", "gl_GlobalInvocationID+", "gl_GlobalInvocationID.xy+", NULL };
    for (int i = 0; k_not[i]; i++) if (strstr(src, k_not[i])) return NULL;
    if (strncmp(local, deep ? "local_size_x = 4, local_size_y = 4, local_size_z = 4 " : "local_size_x = 8, local_size_y = 8, local_size_z = 1 ", 53)) return NULL;
    size_t n = strlen(src), o = 0, cap = n * 3 + 1024; char *out = malloc(cap);
    for (size_t i = 0; i < n;) {
        size_t eol = i; while (src[eol] && src[eol] != '\n') eol++;
        bool start = i == 0 || src[i - 1] == '\n';
        if (start && local >= src + i && local < src + eol) { i = eol; continue; }
        if (start && img >= src + i && img < src + eol) {
            const char *nm = img + 9; int l = 0; while (es31_ident(nm[l])) l++;
            o += (size_t)sprintf(out + o, "uniform highp int %.*s;\n%slayout(location = 0) out highp vec4 husk_px;\nvoid husk_store(highp int i, highp %s at, highp vec4 v) { husk_px = i < 0 ? vec4(0.0) : v; }",
                                 l, nm, deep ? "uniform highp int husk_z;\n" : "", deep ? "ivec3" : "ivec2");
            i = eol; continue;
        }
        if (!strncmp(src + i, "imageStore(", 11)) { memcpy(out + o, "husk_store(", 11); o += 11; i += 11; continue; }
        if (!strncmp(src + i, "gl_GlobalInvocationID", 21)) { o += (size_t)sprintf(out + o, "uvec3(uvec2(gl_FragCoord.xy), %s)", deep ? "uint(husk_z)" : "0u"); i += 21; continue; }
        out[o++] = src[i++];
        if (o + 512 > cap) { free(out); return NULL; }
    }
    out[o] = 0;
    return out;
}

/* Unreal's decals (sprays), soft particles and water ask how far away the scene behind them is: of the GPU's framebuffer fetch, and where there is
 * none they are told 0, endlessly far, and a decal draws nothing. ANGLE's Metal back end has none: they read a copy (es31_depth_copy). */
#define ES31_DEPTH_UNIT 31
static char *es31_depth_rewrite(const char *src)
{
    static const char none[] = "float DepthbufferFetchES2() { return 0.0; }",
        copy[] = "uniform highp sampler2D husk_depth;\n  float DepthbufferFetchES2() { return texelFetch(husk_depth, ivec2(gl_FragCoord.xy), 0).x; }";
    const char *at = strstr(src, none), *rest = at ? at + sizeof(none) - 1 : NULL;
    if (!rest || !strstr(rest, "DepthbufferFetchES2()")) return NULL;
    char *out = malloc(strlen(src) + sizeof(copy));
    if (out) sprintf(out, "%.*s%s%s", (int)(at - src), src, copy, rest);
    return out;
}

/* Any other compute shader is made an empty vertex shader, as Unreal ends the game over a program that does not link (w_glLinkProgram adds the
 * fragment one): the program is there and dispatching it does nothing. */
static unsigned (*r_glCreateShader)(unsigned);
static unsigned w_glCreateShader(unsigned type)
{
    bool compute = g_es31_shim && type == 0x91B9 /* GL_COMPUTE_SHADER */;
    unsigned sh = r_glCreateShader(compute ? 0x8B31 /* GL_VERTEX_SHADER */ : type);
    if (!g_es31_shim) return sh;
    pthread_mutex_lock(&g_es31_mu);
    int slot = (int)(sh % ES31_SHADERS);
    g_es31_sh[slot].shader = sh; g_es31_sh[slot].compute = compute; g_es31_sh[slot].caught = NULL; free(g_es31_sh[slot].pixels); g_es31_sh[slot].pixels = NULL; g_es31_sh[slot].n = 0;
    pthread_mutex_unlock(&g_es31_mu);
    return sh;
}
static bool es31_is_compute(unsigned sh) { return g_es31_sh[sh % ES31_SHADERS].shader == sh && g_es31_sh[sh % ES31_SHADERS].compute; }

static void (*r_glShaderSource)(unsigned, int, const char *const *, const int *);
static void w_glShaderSource(unsigned sh, int count, const char *const *str, const int *len)
{
    if (count <= 0 || !str) { r_glShaderSource(sh, count, str, len); return; }
    size_t total = 0;
    for (int i = 0; i < count; i++) total += str[i] ? (len && len[i] >= 0 ? (size_t)len[i] : strlen(str[i])) : 0;
    char *cat = malloc(total + 1); size_t k = 0;
    for (int i = 0; i < count; i++) if (str[i]) { size_t l = len && len[i] >= 0 ? (size_t)len[i] : strlen(str[i]); memcpy(cat + k, str[i], l); k += l; }
    cat[k] = 0;
    if (g_es31_shim && es31_is_compute(sh)) {
        char *cs = es31_compute(cat), *px = cs ? NULL : es31_compute_pixels(cat); free(cat);
        if (px) {
            es31_bind none[ES31_BINDS]; int nn = 0; char *fs = es31_downgrade(px, strlen(px), false, none, &nn), *t = es31_texbuf_rewrite(fs); free(px); if (t) { free(fs); fs = t; }
            pthread_mutex_lock(&g_es31_mu); free(g_es31_sh[sh % ES31_SHADERS].pixels); g_es31_sh[sh % ES31_SHADERS].pixels = fs; pthread_mutex_unlock(&g_es31_mu);   /* w_glLinkProgram adds it */
            const char *all = "#version 300 es\nvoid main() { gl_Position = vec4(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0, 0.0, 1.0); }\n";
            r_glShaderSource(sh, 1, &all, NULL);
            return;
        }
        if (!cs) {
            static atomic_int said; if (said < 40 && said++ < 40) tl_log_line("es31: a compute shader that is not run: %.60s", str[0] ? str[0] : "");
            const char *empty = "#version 300 es\nvoid main() { gl_Position = vec4(0.0); }\n";
            r_glShaderSource(sh, 1, &empty, NULL);
            return;
        }
        cat = cs; k = strlen(cat);
        pthread_mutex_lock(&g_es31_mu); g_es31_sh[sh % ES31_SHADERS].caught = strstr(cat, "husk_rows") ? "husk_rows" : "husk_cs"; pthread_mutex_unlock(&g_es31_mu);
    }
    char *ext = oes_external_rewrite(cat);
    if (ext) { free(cat); cat = ext; k = strlen(cat); }
    if (!g_es31_shim) {
        const char *one = cat; int one_len = (int)k;
        r_glShaderSource(sh, 1, &one, &one_len);
        free(cat);
        return;
    }
    es31_bind rec[ES31_BINDS]; int nrec = 0;
    static void (*getiv)(unsigned, unsigned, int *);
    if (!getiv && a_eglGetProcAddress) getiv = a_eglGetProcAddress("glGetShaderiv");
    int type = 0; if (getiv) getiv(sh, 0x8B4F /* GL_SHADER_TYPE */, &type);
    char *down = es31_downgrade(cat, k, type == 0x8B31 /* GL_VERTEX_SHADER */, rec, &nrec);
    char *tb = es31_texbuf_rewrite(down);
    if (tb) { free(down); down = tb; }
    char *depth = type == 0x8B30 /* GL_FRAGMENT_SHADER */ ? es31_depth_rewrite(down) : NULL;
    if (depth) { free(down); down = depth; }
    char *inv = type == 0x8B31 /* GL_VERTEX_SHADER */ ? es31_invariant(down) : NULL;
    if (inv) { free(down); down = inv; }
    /* Unity's 3.1 shaders give uniforms explicit locations (UNITY_LOCATION(x) -> layout(location = x)), which ES 3.0 refuses
     * on anything but inputs and outputs; its own switch turns them off. */
    /* Unity gives explicit locations only to samplers, and the location is the texture unit: each becomes a binding, set after link. */
    for (char *u = down; (u = strstr(u, "#define UNITY_SUPPORTS_UNIFORM_LOCATION 1")); ) {
        u[sizeof("#define UNITY_SUPPORTS_UNIFORM_LOCATION ") - 1] = '0';
        for (const char *l = down; (l = strstr(l, "UNITY_LOCATION(")) && nrec < ES31_BINDS; l++) {
            const char *d = l + sizeof("UNITY_LOCATION(") - 1;
            if (*d < '0' || *d > '9') continue;
            int unit = atoi(d);
            const char *eol = strchr(d, '\n'), *semi = strchr(d, ';');
            if (!semi || (eol && semi > eol) || !strstr(d, "uniform") || strstr(d, "uniform") > semi) continue;
            const char *e = semi;                          /* the name: the identifier before ';', past an array size */
            while (e > d && e[-1] == ' ') e--;
            if (e > d && e[-1] == ']') { while (e > d && e[-1] != '[') e--; if (e > d) e--; while (e > d && e[-1] == ' ') e--; }
            const char *b = e; while (b > d && es31_ident((unsigned char)b[-1])) b--;
            if (e - b <= 0 || e - b >= (long)sizeof(rec[0].name)) continue;
            es31_bind *r = &rec[nrec++];
            memcpy(r->name, b, (size_t)(e - b)); r->name[e - b] = 0; r->binding = unit; r->block = false;
        }
        break;
    }
    pthread_mutex_lock(&g_es31_mu);
    int slot = (int)(sh % ES31_SHADERS);
    g_es31_sh[slot].shader = sh; g_es31_sh[slot].n = nrec; memcpy(g_es31_sh[slot].b, rec, sizeof(es31_bind) * (size_t)nrec);
    pthread_mutex_unlock(&g_es31_mu);
    const char *one = down; int one_len = (int)strlen(down);
    r_glShaderSource(sh, 1, &one, &one_len);
    free(cat); free(down);
}

static void (*r_glAttachShader)(unsigned, unsigned);
static void w_glAttachShader(unsigned prog, unsigned sh)
{
    r_glAttachShader(prog, sh);
    if (!g_es31_shim) return;
    pthread_mutex_lock(&g_es31_mu);
    g_es31_att[g_es31_natt % ES31_ATTACHED].prog = prog; g_es31_att[g_es31_natt % ES31_ATTACHED].shader = sh; g_es31_natt++;
    pthread_mutex_unlock(&g_es31_mu);
}

static void es31_prog_changed(unsigned prog);
static void (*r_glLinkProgram)(unsigned);
static void w_glLinkProgram(unsigned prog)
{
    if (g_es31_shim && a_eglGetProcAddress) {
        bool compute = false; const char *caught = NULL; char *pixels = NULL;
        pthread_mutex_lock(&g_es31_mu);
        for (int a = 0; a < g_es31_natt && a < ES31_ATTACHED && !compute; a++)
            if ((compute = g_es31_att[a].prog == prog && es31_is_compute(g_es31_att[a].shader))) {
                caught = g_es31_sh[g_es31_att[a].shader % ES31_SHADERS].caught; if (g_es31_sh[g_es31_att[a].shader % ES31_SHADERS].pixels) pixels = strdup(g_es31_sh[g_es31_att[a].shader % ES31_SHADERS].pixels);
            }
        pthread_mutex_unlock(&g_es31_mu);
        if (compute) {
            unsigned (*create)(unsigned) = a_eglGetProcAddress("glCreateShader");
            void (*source)(unsigned, int, const char *const *, const int *) = a_eglGetProcAddress("glShaderSource");
            void (*compile)(unsigned) = a_eglGetProcAddress("glCompileShader"), (*del)(unsigned) = a_eglGetProcAddress("glDeleteShader");
            void (*attach)(unsigned, unsigned) = a_eglGetProcAddress("glAttachShader");
            const char *empty = pixels ? pixels : "#version 300 es\nvoid main() {}\n";
            unsigned fs = create(0x8B30 /* GL_FRAGMENT_SHADER */);
            source(fs, 1, &empty, NULL); compile(fs); attach(prog, fs); del(fs); free(pixels);   /* goes with the program */
            if (caught) ((void (*)(unsigned, int, const char *const *, unsigned))a_eglGetProcAddress("glTransformFeedbackVaryings"))(prog, 1, &caught, 0x8C8C /* GL_INTERLEAVED_ATTRIBS */);
        }
    }
    es31_prog_changed(prog);
    r_glLinkProgram(prog);
    if (!g_es31_shim || !a_eglGetProcAddress) return;
    static int (*getloc)(unsigned, const char *); static unsigned (*getblk)(unsigned, const char *);
    static void (*blkbind)(unsigned, unsigned, unsigned), (*uni1i)(int, int), (*useprog)(unsigned), (*getprogiv)(unsigned, unsigned, int *);
    if (!getloc) {
        getloc = a_eglGetProcAddress("glGetUniformLocation"); getblk = a_eglGetProcAddress("glGetUniformBlockIndex");
        blkbind = a_eglGetProcAddress("glUniformBlockBinding"); uni1i = a_eglGetProcAddress("glUniform1i");
        useprog = a_eglGetProcAddress("glUseProgram"); getprogiv = a_eglGetProcAddress("glGetProgramiv");
    }
    if (!getloc || !getblk || !blkbind || !uni1i || !useprog || !getprogiv) return;
    int ok = 0; getprogiv(prog, 0x8B82 /* GL_LINK_STATUS */, &ok);
    if (!ok) return;
    int cur = 0; a_glGetIntegerv(0x8B8D /* GL_CURRENT_PROGRAM */, &cur);
    bool used = false;
    pthread_mutex_lock(&g_es31_mu);
    int total = g_es31_natt < ES31_ATTACHED ? g_es31_natt : ES31_ATTACHED;
    for (int a = 0; a < total; a++) {
        if (g_es31_att[a].prog != prog) continue;
        unsigned sh = g_es31_att[a].shader;
        int slot = (int)(sh % ES31_SHADERS);
        if (g_es31_sh[slot].shader != sh) continue;
        for (int b = 0; b < g_es31_sh[slot].n; b++) {
            const es31_bind *e = &g_es31_sh[slot].b[b];
            if (e->block) { unsigned idx = getblk(prog, e->name); if (idx != 0xFFFFFFFFu) blkbind(prog, idx, (unsigned)e->binding); }
            else { int loc = getloc(prog, e->name); if (loc >= 0) { if (!used) { useprog(prog); used = true; } uni1i(loc, e->binding); } }
        }
    }
    pthread_mutex_unlock(&g_es31_mu);
    if (used) useprog((unsigned)cur);
}

static void (*r_glGetIntegerv)(unsigned, int *);
static void w_glGetIntegerv(unsigned pname, int *data)
{
    /* Unreal rounds each particle system's place in a shared buffer up to a multiple of this: with 0 they all land on the first. The largest texel. */
    if (g_es31_shim && pname == 0x919F /* GL_TEXTURE_BUFFER_OFFSET_ALIGNMENT */ && data) { *data = 16; return; }
    if (g_es31_shim && data) *data = 0;   /* a 3.1-only limit is an error on the 3.0 context, which writes nothing */
    r_glGetIntegerv(pname, data);
    if (g_es31_shim && pname == 0x8C2B /* GL_MAX_TEXTURE_BUFFER_SIZE */ && data) *data = ES31_TB_W * 16384;
    /* Unreal sizes its compute uniform buffer from this and writes to it even so: 0 is a heap overflow. What the other stages have. */
    if (g_es31_shim && pname == 0x8263 /* GL_MAX_COMPUTE_UNIFORM_COMPONENTS */ && data && *data < 1024) *data = 4096;
    if (g_es31_shim && pname == 0x821C /* GL_MINOR_VERSION */ && data && *data == 0) *data = g_es3_minor;
}

/* The storage-buffer target (a block of the game's data) is a uniform buffer here; a buffer the game made for it is grown to what the
 * 1024-element block above needs, so the binding is never smaller than the block. */
static void es31_note_storage(const char *call, unsigned target)
{
    static atomic_int said;
    if (g_es31_shim && target == 0x90D2 && atomic_fetch_add(&said, 1) < 12) tl_log_line("es31: %s on the storage-buffer target", call);
}
#define ES31_UBO_MIN (1024 * 32)
static void (*r_glBindBufferBase)(unsigned, unsigned, unsigned);
static void w_glBindBufferBase(unsigned target, unsigned index, unsigned buffer)
{
    es31_note_storage("glBindBufferBase", target);
    if (g_es31_shim && target == 0x90D2 /* GL_SHADER_STORAGE_BUFFER */) {
        static void (*getparam)(unsigned, unsigned, int *), (*bindbuf)(unsigned, unsigned), (*bufdata)(unsigned, long, const void *, unsigned),
                    (*copysub)(unsigned, unsigned, long, long, long), (*getsub)(unsigned, long, long, void *), (*subdata)(unsigned, long, long, const void *);
        if (!getparam && a_eglGetProcAddress) {
            getparam = a_eglGetProcAddress("glGetBufferParameteriv"); bindbuf = a_eglGetProcAddress("glBindBuffer");
            bufdata = a_eglGetProcAddress("glBufferData"); getsub = a_eglGetProcAddress("glGetBufferSubData"); subdata = a_eglGetProcAddress("glBufferSubData");
            copysub = a_eglGetProcAddress("glCopyBufferSubData");
        }
        if (getparam && bindbuf && bufdata && subdata && copysub && buffer) {
            int size = 0, usage = 0x88E4; /* GL_STATIC_DRAW */
            bindbuf(0x8F36 /* GL_COPY_WRITE_BUFFER */, buffer);
            getparam(0x8F36, 0x8764 /* GL_BUFFER_SIZE */, &size);
            getparam(0x8F36, 0x8765 /* GL_BUFFER_USAGE */, &usage);
            if (size > 0 && size < ES31_UBO_MIN) {
                unsigned tmp = 0; void (*gen)(int, unsigned *) = a_eglGetProcAddress("glGenBuffers"); void (*del)(int, const unsigned *) = a_eglGetProcAddress("glDeleteBuffers");
                if (gen && del) {
                    gen(1, &tmp);
                    bindbuf(0x8F37 /* GL_COPY_READ_BUFFER */, tmp);
                    bufdata(0x8F37, size, NULL, 0x88E4);
                    copysub(0x8F36, 0x8F37, 0, 0, size);
                    bufdata(0x8F36, ES31_UBO_MIN, NULL, (unsigned)usage);
                    copysub(0x8F37, 0x8F36, 0, 0, size);
                    del(1, &tmp);
                }
            }
            bindbuf(0x8F36, 0);
        }
        target = 0x8A11; /* GL_UNIFORM_BUFFER */
    }
    r_glBindBufferBase(target, index, buffer);
}

/* The other calls that name the storage target: it is the uniform one here. The buffer-texture target is GL_COPY_READ_BUFFER. */
#define ES31_STORAGE(t) ((t) == 0x90D2 ? 0x8A11u : (t) == 0x8C2A ? 0x8F36u : (t))

/* A count per buffer (ids share one past ES31_GENS, which costs a needless copy) of the writes to it: a buffer texture whose
 * buffer has been written since it was filled is filled again before the next draw. */
#define ES31_GENS 65536
static atomic_uint g_es31_gen[ES31_GENS];
static atomic_bool g_es31_tb_used;
static void es31_buffer_written(unsigned t)
{
    if (!g_es31_shim || !g_es31_tb_used) return;           /* a buffer texture is always filled once whatever the count */
    unsigned q = t == 0x8892 ? 0x8894 : t == 0x8893 ? 0x8895 : t == 0x88EB ? 0x88ED : t == 0x88EC ? 0x88EF : t == 0x8A11 ? 0x8A28 : t == 0x8C8E ? 0x8C8F : t;
    int b = 0; a_glGetIntegerv(q, &b);
    if (b) atomic_fetch_add(&g_es31_gen[(unsigned)b % ES31_GENS], 1);
}
static unsigned char (*r_glUnmapBuffer)(unsigned);
static unsigned char w_glUnmapBuffer(unsigned t) { if (g_es31_shim) t = ES31_STORAGE(t); unsigned char ok = r_glUnmapBuffer(t); es31_buffer_written(t); return ok; }
static void *(*r_glMapBufferRange)(unsigned, long, long, unsigned);
static void *w_glMapBufferRange(unsigned t, long o, long n, unsigned a) { return r_glMapBufferRange(g_es31_shim ? ES31_STORAGE(t) : t, o, n, a); }
static void (*r_glCopyBufferSubData)(unsigned, unsigned, long, long, long);
static void w_glCopyBufferSubData(unsigned from, unsigned to, long a, long b, long n)
{
    if (g_es31_shim) { from = ES31_STORAGE(from); to = ES31_STORAGE(to); }
    r_glCopyBufferSubData(from, to, a, b, n); es31_buffer_written(to);
}
static void (*r_glBindBuffer)(unsigned, unsigned);
static void w_glBindBuffer(unsigned t, unsigned b) { es31_note_storage("glBindBuffer", t); r_glBindBuffer(g_es31_shim ? ES31_STORAGE(t) : t, b); }
static void (*r_glBufferData)(unsigned, long, const void *, unsigned);
static void w_glBufferData(unsigned t, long n, const void *d, unsigned u) { es31_note_storage("glBufferData", t); if (g_es31_shim) t = ES31_STORAGE(t); r_glBufferData(t, n, d, u); es31_buffer_written(t); }
static void (*r_glBufferSubData)(unsigned, long, long, const void *);
static void w_glBufferSubData(unsigned t, long o, long n, const void *d) { es31_note_storage("glBufferSubData", t); if (g_es31_shim) t = ES31_STORAGE(t); r_glBufferSubData(t, o, n, d); es31_buffer_written(t); }
static void (*r_glBindBufferRange)(unsigned, unsigned, unsigned, long, long);
static void w_glBindBufferRange(unsigned t, unsigned i, unsigned b, long o, long n)
{
    es31_note_storage("glBindBufferRange", t);
    if (g_es31_shim && t == 0x90D2) { w_glBindBufferBase(t, i, b); return; }   /* grows the buffer if need be; the whole buffer is bound */
    r_glBindBufferRange(t, i, b, o, n);
}

/*
 * The ES 3.1 program-interface queries, for the shim's 3.0 context. ANGLE exports them, but on a 3.0 context they only raise
 * GL_INVALID_OPERATION and write nothing, and an engine that was told 3.1 (Unity 6 reflects its shaders this way) then reads
 * uninitialised counts and name lengths and corrupts its heap. They are answered from the 3.0 queries instead: uniforms, uniform
 * blocks (the shim's storage blocks are uniform blocks too, so they are reported as such) and vertex inputs. Any other interface
 * has no resources.
 */
#define ES31_UNIFORM 0x92E1u
#define ES31_UNIFORM_BLOCK 0x92E2u
#define ES31_PROGRAM_INPUT 0x92E3u
static struct {
    bool ready;
    void (*progiv)(unsigned, unsigned, int *);
    void (*active_uniform)(unsigned, unsigned, int, int *, int *, unsigned *, char *);
    void (*active_attrib)(unsigned, unsigned, int, int *, int *, unsigned *, char *);
    void (*uniforms_iv)(unsigned, int, const unsigned *, unsigned, int *);
    void (*block_iv)(unsigned, unsigned, unsigned, int *);
    void (*block_name)(unsigned, unsigned, int, int *, char *);
    unsigned (*block_index)(unsigned, const char *);
    void (*uniform_indices)(unsigned, int, const char *const *, unsigned *);
    int (*uniform_loc)(unsigned, const char *);
    int (*attrib_loc)(unsigned, const char *);
} Q;
static bool es31_q(void)
{
    if (!Q.ready && E.ready && a_eglGetProcAddress) {
        Q.progiv = a_eglGetProcAddress("glGetProgramiv"); Q.active_uniform = a_eglGetProcAddress("glGetActiveUniform");
        Q.active_attrib = a_eglGetProcAddress("glGetActiveAttrib"); Q.uniforms_iv = a_eglGetProcAddress("glGetActiveUniformsiv");
        Q.block_iv = a_eglGetProcAddress("glGetActiveUniformBlockiv"); Q.block_name = a_eglGetProcAddress("glGetActiveUniformBlockName");
        Q.block_index = a_eglGetProcAddress("glGetUniformBlockIndex"); Q.uniform_indices = a_eglGetProcAddress("glGetUniformIndices");
        Q.uniform_loc = a_eglGetProcAddress("glGetUniformLocation"); Q.attrib_loc = a_eglGetProcAddress("glGetAttribLocation");
        Q.ready = Q.progiv && Q.active_uniform && Q.active_attrib && Q.uniforms_iv && Q.block_iv && Q.block_name && Q.block_index
               && Q.uniform_indices && Q.uniform_loc && Q.attrib_loc;
    }
    return Q.ready;
}

static void (*r_glGetProgramInterfaceiv)(unsigned, unsigned, unsigned, int *);
static void w_glGetProgramInterfaceiv(unsigned prog, unsigned iface, unsigned pname, int *params)
{
    if (!g_es31_shim) { r_glGetProgramInterfaceiv(prog, iface, pname, params); return; }
    if (!params) return;
    *params = 0;
    if (!es31_q()) return;
    bool count = pname == 0x92F5 /* GL_ACTIVE_RESOURCES */, maxname = pname == 0x92F6 /* GL_MAX_NAME_LENGTH */;
    if (iface == ES31_UNIFORM) {
        if (count) Q.progiv(prog, 0x8B86 /* GL_ACTIVE_UNIFORMS */, params);
        else if (maxname) Q.progiv(prog, 0x8B87 /* GL_ACTIVE_UNIFORM_MAX_LENGTH */, params);
    } else if (iface == ES31_UNIFORM_BLOCK) {
        int n = 0; Q.progiv(prog, 0x8A36 /* GL_ACTIVE_UNIFORM_BLOCKS */, &n);
        if (count) *params = n;
        else if (maxname) Q.progiv(prog, 0x8A35 /* GL_ACTIVE_UNIFORM_BLOCK_MAX_NAME_LENGTH */, params);
        else if (pname == 0x92F7 /* GL_MAX_NUM_ACTIVE_VARIABLES */)
            for (int i = 0; i < n; i++) { int v = 0; Q.block_iv(prog, (unsigned)i, 0x8A42 /* GL_UNIFORM_BLOCK_ACTIVE_UNIFORMS */, &v); if (v > *params) *params = v; }
    } else if (iface == ES31_PROGRAM_INPUT) {
        if (count) Q.progiv(prog, 0x8B89 /* GL_ACTIVE_ATTRIBUTES */, params);
        else if (maxname) Q.progiv(prog, 0x8B8A /* GL_ACTIVE_ATTRIBUTE_MAX_LENGTH */, params);
    }
}

static unsigned (*r_glGetProgramResourceIndex)(unsigned, unsigned, const char *);
static unsigned w_glGetProgramResourceIndex(unsigned prog, unsigned iface, const char *name)
{
    if (!g_es31_shim) return r_glGetProgramResourceIndex(prog, iface, name);
    if (!name || !es31_q()) return 0xFFFFFFFFu;
    if (iface == ES31_UNIFORM) { unsigned i = 0xFFFFFFFFu; Q.uniform_indices(prog, 1, &name, &i); return i; }
    if (iface == ES31_UNIFORM_BLOCK) return Q.block_index(prog, name);
    if (iface == ES31_PROGRAM_INPUT) {
        int n = 0; Q.progiv(prog, 0x8B89, &n);
        for (int i = 0; i < n; i++) {
            char nm[256]; int len = 0, size = 0; unsigned type = 0; nm[0] = 0;
            Q.active_attrib(prog, (unsigned)i, sizeof(nm), &len, &size, &type, nm);
            if (!strcmp(nm, name)) return (unsigned)i;
        }
    }
    return 0xFFFFFFFFu;
}

static void (*r_glGetProgramResourceName)(unsigned, unsigned, unsigned, int, int *, char *);
static void w_glGetProgramResourceName(unsigned prog, unsigned iface, unsigned index, int bufsize, int *length, char *name)
{
    if (!g_es31_shim) { r_glGetProgramResourceName(prog, iface, index, bufsize, length, name); return; }
    if (length) *length = 0;
    if (name && bufsize > 0) name[0] = 0;
    if (!es31_q()) return;
    int size = 0; unsigned type = 0;
    if (iface == ES31_UNIFORM) Q.active_uniform(prog, index, bufsize, length, &size, &type, name);
    else if (iface == ES31_UNIFORM_BLOCK) Q.block_name(prog, index, bufsize, length, name);
    else if (iface == ES31_PROGRAM_INPUT) Q.active_attrib(prog, index, bufsize, length, &size, &type, name);
}

static void (*r_glGetProgramResourceiv)(unsigned, unsigned, unsigned, int, const unsigned *, int, int *, int *);
static void w_glGetProgramResourceiv(unsigned prog, unsigned iface, unsigned index, int nprops, const unsigned *props, int bufsize,
                                     int *length, int *params)
{
    if (!g_es31_shim) { r_glGetProgramResourceiv(prog, iface, index, nprops, props, bufsize, length, params); return; }
    int k = 0;
    bool q = es31_q();
    char nm[256]; nm[0] = 0;
    int asize = 0; unsigned atype = 0;
    if (q && iface == ES31_PROGRAM_INPUT) { int l = 0; Q.active_attrib(prog, index, sizeof(nm), &l, &asize, &atype, nm); }
    for (int p = 0; props && params && p < nprops && k < bufsize; p++) {
        unsigned prop = props[p];
        int v = 0;
        if (q && iface == ES31_UNIFORM) {
            unsigned up = prop == 0x92FA ? 0x8A37 : prop == 0x92FB ? 0x8A38 : prop == 0x92F9 ? 0x8A39 : prop == 0x92FD ? 0x8A3A
                        : prop == 0x92FC ? 0x8A3B : prop == 0x92FE ? 0x8A3C : prop == 0x92FF ? 0x8A3D : prop == 0x9300 ? 0x8A3E : 0;
            if (up) Q.uniforms_iv(prog, 1, &index, up, &v);
            else if (prop == 0x930E /* GL_LOCATION */) {
                int l = 0, s = 0; unsigned t = 0; Q.active_uniform(prog, index, sizeof(nm), &l, &s, &t, nm);
                v = Q.uniform_loc(prog, nm);
            } else if (prop >= 0x9306 && prop <= 0x930B) v = prop == 0x9306 || prop == 0x930A;   /* referenced by vertex, fragment */
            else if (prop == 0x9301 /* GL_ATOMIC_COUNTER_BUFFER_INDEX */) v = -1;
        } else if (q && iface == ES31_UNIFORM_BLOCK) {
            unsigned bp = prop == 0x9302 ? 0x8A3F : prop == 0x9303 ? 0x8A40 : prop == 0x92F9 ? 0x8A41 : prop == 0x9304 ? 0x8A42
                        : prop == 0x9306 ? 0x8A44 : prop == 0x930A ? 0x8A46 : 0;
            if (prop == 0x9305 /* GL_ACTIVE_VARIABLES: one value per member */) {
                int n = 0; Q.block_iv(prog, index, 0x8A42, &n);
                if (n > 0 && n <= 4096) {
                    int *ix = calloc((size_t)n, sizeof(int));
                    if (ix) { Q.block_iv(prog, index, 0x8A43, ix); for (int i = 0; i < n && k < bufsize; i++) params[k++] = ix[i]; free(ix); }
                }
                continue;
            }
            if (bp) Q.block_iv(prog, index, bp, &v);
        } else if (q && iface == ES31_PROGRAM_INPUT) {
            if (prop == 0x92FA) v = (int)atype;
            else if (prop == 0x92FB) v = asize;
            else if (prop == 0x92F9) v = nm[0] ? (int)strlen(nm) + 1 : 0;
            else if (prop == 0x930E) v = nm[0] ? Q.attrib_loc(prog, nm) : -1;
            else if (prop == 0x9306) v = 1;
        }
        params[k++] = v;
    }
    if (length) *length = k;
}
/* 3.1's indexed limits (compute work-group counts and sizes) are errors on the 3.0 context, which writes nothing: they read as zero. */
static void (*r_glGetIntegeri_v)(unsigned, unsigned, int *);
static void w_glGetIntegeri_v(unsigned p, unsigned i, int *d) { if (g_es31_shim && d) *d = 0; r_glGetIntegeri_v(p, i, d); }

/*
 * What each program's vertex inputs are: bits 0-15 used, 16-31 whole numbers, 32-47 signed ones, bit 62 drawn with, 63 known. Unreal gives a mesh without a
 * second set of bones a colour in place of its indices: Android's drivers take the bits as they are, Metal refuses the draw and the character is
 * not there. es31_va_flush gives each input the kind the program reads.
 */
#define ES31_PROGS 65536
static _Atomic uint64_t g_es31_in[ES31_PROGS];
static void es31_prog_changed(unsigned prog) { if (prog < ES31_PROGS) g_es31_in[prog] = 0; }
static uint64_t es31_prog_inputs(unsigned prog)
{
    uint64_t in = prog < ES31_PROGS ? g_es31_in[prog] : 0;
    if (in || !prog || !es31_q()) return in;
    int n = 0; Q.progiv(prog, 0x8B89 /* GL_ACTIVE_ATTRIBUTES */, &n);
    for (int i = 0; i < n; i++) {
        char nm[256] = ""; int len = 0, size = 0; unsigned t = 0; Q.active_attrib(prog, (unsigned)i, sizeof(nm), &len, &size, &t, nm);
        int at = Q.attrib_loc(prog, nm);
        if (at < 0 || at > 15) continue;
        bool is = t == 0x1404 || (t >= 0x8B53 && t <= 0x8B55), un = t == 0x1405 || (t >= 0x8DC6 && t <= 0x8DC8);
        in |= 1ull << at | (uint64_t)(is || un) << (at + 16) | (uint64_t)is << (at + 32);
    }
    int depth = Q.uniform_loc(prog, "husk_depth");
    if (depth >= 0) { void (*u1i)(int, int) = a_eglGetProcAddress("glUniform1i"); u1i(depth, ES31_DEPTH_UNIT); in |= 1ull << 61; }    /* it is the program in use */
    in |= 1ull << 63;
    if (prog < ES31_PROGS) g_es31_in[prog] = in;
    return in;
}

/*
 * 3.1's separate vertex format and buffer binding (glVertexAttribFormat, glBindVertexBuffer...), the only way Unreal 4.27 gives
 * its vertices: errors on the 3.0 context, whose draws then read a null client array. The state is kept here and becomes
 * glVertexAttribPointer / glVertexAttribDivisor calls before the next draw.
 * shortcut: one vertex array object per context, as Unreal has; key the state by VAO too for an engine that switches them.
 */
#define ES31_VA 16
typedef struct {
    EGLContext ctx;
    struct { int size; unsigned type, rel, binding; bool norm, integer; } a[ES31_VA];
    struct { unsigned buffer, divisor; long offset; int stride; } b[ES31_VA];
    unsigned dirty;                                         /* attributes whose pointer is out of date */
    uint64_t in; uint8_t as[ES31_VA]; unsigned prog;        /* the program and its inputs, the kind each was last given as */
    unsigned unit, tb[32], sampler[32], tb_units, image[8], level, pfb, cfb, rows, sum; bool depth_fresh; int depth_w, depth_h; unsigned depth_tex, depth_fb, depth_fmt; /* es31_depth_copy; image units; for compute: a framebuffer, the rows, their adder; the active unit; each unit's buffer texture and sampler object; the units with one */
} es31_va;
static es31_va *es31_va_get(void)
{
    static es31_va pool[8]; static _Thread_local es31_va *last;
    EGLContext c = a_eglGetCurrentContext ? a_eglGetCurrentContext() : NULL;
    if (!c) return NULL;
    if (last && last->ctx == c) return last;
    es31_va *v = NULL;
    pthread_mutex_lock(&g_es31_mu);
    for (int i = 0; i < 8 && !v; i++) {
        if (pool[i].ctx && pool[i].ctx != c) continue;
        v = &pool[i];
        if (!v->ctx) { v->ctx = c; for (unsigned k = 0; k < ES31_VA; k++) { v->a[k].size = 4; v->a[k].type = 0x1406 /* GL_FLOAT */; v->a[k].binding = k; v->b[k].stride = 16; } }
    }
    pthread_mutex_unlock(&g_es31_mu);
    return last = v;
}
static void es31_va_touch(es31_va *v, unsigned binding) { for (unsigned k = 0; k < ES31_VA; k++) if (v->a[k].binding == binding) v->dirty |= 1u << k; }

/* The type to give attribute `k` as: 0 as the game said, else one the program can read (es31_prog_inputs). */
static unsigned es31_va_kind(const es31_va *v, unsigned k)
{
    if (!(v->in >> k & 1)) return 0;
    unsigned t = v->a[k].type; bool whole = v->in >> (k + 16) & 1, is = v->in >> (k + 32) & 1;
    if (!whole) return v->a[k].integer ? 0x1406 : 0;        /* numbers read as floats: any type will do */
    if (t < 0x1400 || t > 0x1406) return v->a[k].integer ? 0 : 0x1401;
    unsigned want = t == 0x1406 /* GL_FLOAT */ ? (is ? 0x1404 : 0x1405) : is ? t & ~1u : t | 1u;
    return v->a[k].integer && want == t ? 0 : want;
}
static void (*r_glUseProgram)(unsigned);
static void w_glUseProgram(unsigned prog)
{
    r_glUseProgram(prog);
    es31_va *v = g_es31_shim ? es31_va_get() : NULL;
    if (!v) return;
    uint64_t in = es31_prog_inputs(prog); v->prog = prog;
    if (in == v->in) return;
    v->in = in;
    for (unsigned k = 0; k < ES31_VA; k++) if (v->as[k] != (es31_va_kind(v, k) & 0xff)) v->dirty |= 1u << k;
}
static void (*r_glProgramBinary)(unsigned, unsigned, const void *, int);
static void w_glProgramBinary(unsigned prog, unsigned fmt, const void *p, int n) { es31_prog_changed(prog); r_glProgramBinary(prog, fmt, p, n); }

static void (*r_glBindVertexBuffer)(unsigned, unsigned, long, int);
static void w_glBindVertexBuffer(unsigned i, unsigned buffer, long offset, int stride)
{
    es31_va *v = g_es31_shim && i < ES31_VA ? es31_va_get() : NULL;
    if (!v) { r_glBindVertexBuffer(i, buffer, offset, stride); return; }
    v->b[i].buffer = buffer; v->b[i].offset = offset; v->b[i].stride = stride; es31_va_touch(v, i);
}
static void (*r_glVertexBindingDivisor)(unsigned, unsigned);
static void w_glVertexBindingDivisor(unsigned i, unsigned divisor)
{
    es31_va *v = g_es31_shim && i < ES31_VA ? es31_va_get() : NULL;
    if (!v) { r_glVertexBindingDivisor(i, divisor); return; }
    v->b[i].divisor = divisor; es31_va_touch(v, i);
}
static void (*r_glVertexAttribBinding)(unsigned, unsigned);
static void w_glVertexAttribBinding(unsigned a, unsigned binding)
{
    es31_va *v = g_es31_shim && a < ES31_VA && binding < ES31_VA ? es31_va_get() : NULL;
    if (!v) { r_glVertexAttribBinding(a, binding); return; }
    v->a[a].binding = binding; v->dirty |= 1u << a;
}
static bool es31_va_format(unsigned a, int size, unsigned type, bool norm, bool integer, unsigned rel)
{
    es31_va *v = g_es31_shim && a < ES31_VA ? es31_va_get() : NULL;
    if (!v) return false;
    v->a[a].size = size; v->a[a].type = type; v->a[a].norm = norm; v->a[a].integer = integer; v->a[a].rel = rel; v->dirty |= 1u << a;
    return true;
}
static void (*r_glVertexAttribFormat)(unsigned, int, unsigned, unsigned, unsigned);
static void w_glVertexAttribFormat(unsigned a, int size, unsigned type, unsigned norm, unsigned rel)
{ if (!es31_va_format(a, size, type, norm & 0xff, false, rel)) r_glVertexAttribFormat(a, size, type, norm & 0xff, rel); }
static void (*r_glVertexAttribIFormat)(unsigned, int, unsigned, unsigned);
static void w_glVertexAttribIFormat(unsigned a, int size, unsigned type, unsigned rel)
{ if (!es31_va_format(a, size, type, false, true, rel)) r_glVertexAttribIFormat(a, size, type, rel); }

/* Buffer textures: the 2D texture standing for each, and what it holds. */
static struct { unsigned buffer, ifmt, seen; long off, size; int w, h; } *g_es31_tb;   /* by texture id, under g_es31_mu */
static unsigned g_es31_ntb;
static const struct { unsigned ifmt, fmt, type; int bpp; } k_es31_tbf[] = {
    { 0x8229, 0x1903, 0x1401, 1 }, { 0x822D, 0x1903, 0x140B, 2 }, { 0x822E, 0x1903, 0x1406, 4 },                                  /* R8 R16F R32F */
    { 0x8231, 0x8D94, 0x1400, 1 }, { 0x8232, 0x8D94, 0x1401, 1 }, { 0x8233, 0x8D94, 0x1402, 2 }, { 0x8234, 0x8D94, 0x1403, 2 },   /* R8I R8UI R16I R16UI */
    { 0x8235, 0x8D94, 0x1404, 4 }, { 0x8236, 0x8D94, 0x1405, 4 },                                                                 /* R32I R32UI */
    { 0x822B, 0x8227, 0x1401, 2 }, { 0x822F, 0x8227, 0x140B, 4 }, { 0x8230, 0x8227, 0x1406, 8 },                                  /* RG8 RG16F RG32F */
    { 0x8237, 0x8228, 0x1400, 2 }, { 0x8238, 0x8228, 0x1401, 2 }, { 0x8239, 0x8228, 0x1402, 4 }, { 0x823A, 0x8228, 0x1403, 4 },   /* RG8I RG8UI RG16I RG16UI */
    { 0x823B, 0x8228, 0x1404, 8 }, { 0x823C, 0x8228, 0x1405, 8 },                                                                 /* RG32I RG32UI */
    { 0x8058, 0x1908, 0x1401, 4 }, { 0x8F97, 0x1908, 0x1400, 4 }, { 0x881A, 0x1908, 0x140B, 8 }, { 0x8814, 0x1908, 0x1406, 16 },  /* RGBA8 RGBA8_SNORM RGBA16F RGBA32F */
    { 0x8D8E, 0x8D99, 0x1400, 4 }, { 0x8D7C, 0x8D99, 0x1401, 4 }, { 0x8D88, 0x8D99, 0x1402, 8 }, { 0x8D76, 0x8D99, 0x1403, 8 },   /* RGBA8I RGBA8UI RGBA16I RGBA16UI */
    { 0x8D82, 0x8D99, 0x1404, 16 }, { 0x8D70, 0x8D99, 0x1405, 16 },                                                               /* RGBA32I RGBA32UI */
};
static struct {
    void (*active)(unsigned), (*bind)(unsigned, unsigned), (*bindbuf)(unsigned, unsigned), (*sampler)(unsigned, unsigned), (*store)(unsigned, int),
         (*param)(unsigned, unsigned, int), (*bufparam)(unsigned, unsigned, int *),
         (*image)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *),
         (*sub)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
} TB;
static bool es31_tb_ready(void)
{
    if (!TB.sub && a_eglGetProcAddress) {
        TB.active = a_eglGetProcAddress("glActiveTexture"); TB.bind = a_eglGetProcAddress("glBindTexture"); TB.bindbuf = a_eglGetProcAddress("glBindBuffer");
        TB.sampler = a_eglGetProcAddress("glBindSampler"); TB.store = a_eglGetProcAddress("glPixelStorei"); TB.param = a_eglGetProcAddress("glTexParameteri");
        TB.bufparam = a_eglGetProcAddress("glGetBufferParameteriv"); TB.image = a_eglGetProcAddress("glTexImage2D"); TB.sub = a_eglGetProcAddress("glTexSubImage2D");
    }
    return TB.sub != NULL;
}

static void (*r_glActiveTexture)(unsigned);
static void w_glActiveTexture(unsigned u) { es31_va *v = g_es31_shim ? es31_va_get() : NULL; if (v) v->unit = u - 0x84C0; r_glActiveTexture(u); }
static void (*r_glBindSampler)(unsigned, unsigned);
static void w_glBindSampler(unsigned u, unsigned s)
{
    es31_va *v = g_es31_shim && u < 32 ? es31_va_get() : NULL;
    if (v) { v->sampler[u] = s; if (v->tb[u]) s = 0; }      /* a filtering sampler would make a float or integer texture read as nothing */
    r_glBindSampler(u, s);
}
static void (*r_glBindTexture)(unsigned, unsigned);
static void w_glBindTexture(unsigned t, unsigned id)
{
    es31_va *v = g_es31_shim ? es31_va_get() : NULL;
    if (v && v->unit < 32 && (t == 0x8C2A /* GL_TEXTURE_BUFFER */ || (t == 0x0DE1 && v->tb[v->unit])) && es31_tb_ready()) {
        unsigned u = v->unit, now = t == 0x8C2A ? id : 0;
        if (!now != !v->tb[u]) TB.sampler(u, now ? 0 : v->sampler[u]);
        v->tb[u] = now; v->tb_units = now ? v->tb_units | 1u << u : v->tb_units & ~(1u << u);
        t = 0x0DE1 /* GL_TEXTURE_2D */;
    }
    r_glBindTexture(t, id);
}
static void es31_tex_buffer(unsigned ifmt, unsigned buffer, long off, long size)
{
    es31_va *v = es31_va_get();
    unsigned id = v && v->unit < 32 ? v->tb[v->unit] : 0;
    if (!id || id >= 1u << 24 || !es31_tb_ready()) return;
    TB.param(0x0DE1, 0x2801 /* GL_TEXTURE_MIN_FILTER */, 0x2600 /* GL_NEAREST */); TB.param(0x0DE1, 0x2800 /* GL_TEXTURE_MAG_FILTER */, 0x2600);
    pthread_mutex_lock(&g_es31_mu);
    if (id >= g_es31_ntb) {
        unsigned n = id * 2 + 1024; void *more = realloc(g_es31_tb, n * sizeof(*g_es31_tb));
        if (!more) { pthread_mutex_unlock(&g_es31_mu); return; }
        g_es31_tb = more; memset(g_es31_tb + g_es31_ntb, 0, (n - g_es31_ntb) * sizeof(*g_es31_tb)); g_es31_ntb = n;
    }
    g_es31_tb_used = true;
    memset(&g_es31_tb[id], 0, sizeof(*g_es31_tb));
    g_es31_tb[id].buffer = buffer; g_es31_tb[id].ifmt = ifmt; g_es31_tb[id].off = off; g_es31_tb[id].size = size;
    pthread_mutex_unlock(&g_es31_mu);
}
static void w_glTexBuffer(unsigned t, unsigned ifmt, unsigned buffer) { (void)t; es31_tex_buffer(ifmt, buffer, 0, 0); }
static void w_glTexBufferRange(unsigned t, unsigned ifmt, unsigned buffer, long off, long size) { (void)t; es31_tex_buffer(ifmt, buffer, off, size); }

/* Before a draw: the buffer textures in use whose buffer was written are filled from it, on the GPU's side (the buffer is the unpack buffer).
 * shortcut: the whole buffer each time, note the written ranges if a game streams into a large one every frame. */
static void es31_tb_flush(es31_va *v)
{
    static const unsigned k_store[] = { 0x0CF5 /* ALIGNMENT */, 0x0CF2 /* ROW_LENGTH */, 0x0CF3 /* SKIP_ROWS */, 0x0CF4 /* SKIP_PIXELS */ };
    int was[4], pbo = 0; bool begun = false;
    pthread_mutex_lock(&g_es31_mu);
    for (unsigned m = v->tb_units; m; m &= m - 1) {
        unsigned u = (unsigned)__builtin_ctz(m), id = v->tb[u];
        if (id >= g_es31_ntb || !g_es31_tb[id].buffer) continue;
        typeof(g_es31_tb) e = &g_es31_tb[id];
        unsigned gen = atomic_load(&g_es31_gen[e->buffer % ES31_GENS]);
        if (e->w && e->seen == gen) continue;
        size_t f = 0; while (f < sizeof(k_es31_tbf) / sizeof(k_es31_tbf[0]) && k_es31_tbf[f].ifmt != e->ifmt) f++;
        if (f == sizeof(k_es31_tbf) / sizeof(k_es31_tbf[0])) { tl_log_line("es31: no buffer texture of format 0x%x", e->ifmt); e->buffer = 0; continue; }
        if (!begun) {
            begun = true; a_glGetIntegerv(0x88EF /* GL_PIXEL_UNPACK_BUFFER_BINDING */, &pbo);
            for (int i = 0; i < 4; i++) { was[i] = 0; a_glGetIntegerv(k_store[i], &was[i]); TB.store(k_store[i], i == 0); }
        }
        TB.active(0x84C0 + u);
        TB.bindbuf(0x88EC /* GL_PIXEL_UNPACK_BUFFER */, e->buffer);
        int bytes = 0; TB.bufparam(0x88EC, 0x8764 /* GL_BUFFER_SIZE */, &bytes);
        long have = bytes - e->off; if (e->size && e->size < have) have = e->size;
        long n = have / k_es31_tbf[f].bpp; if (n > (long)ES31_TB_W * 16384) n = (long)ES31_TB_W * 16384;
        e->seen = gen;
        if (n <= 0) continue;
        int w = n < ES31_TB_W ? (int)n : ES31_TB_W, h = (int)((n + ES31_TB_W - 1) / ES31_TB_W), full = (int)(n / w), rest = (int)(n % w);
        if (w != e->w || h != e->h) {
            TB.bindbuf(0x88EC, 0); TB.image(0x0DE1, 0, (int)e->ifmt, w, h, 0, k_es31_tbf[f].fmt, k_es31_tbf[f].type, NULL); TB.bindbuf(0x88EC, e->buffer);
            e->w = w; e->h = h;
        }
        TB.sub(0x0DE1, 0, 0, 0, w, full, k_es31_tbf[f].fmt, k_es31_tbf[f].type, (const void *)e->off);
        if (rest) TB.sub(0x0DE1, 0, 0, full, rest, 1, k_es31_tbf[f].fmt, k_es31_tbf[f].type, (const void *)(e->off + (long)full * w * k_es31_tbf[f].bpp));
    }
    pthread_mutex_unlock(&g_es31_mu);
    if (!begun) return;
    for (int i = 0; i < 4; i++) TB.store(k_store[i], was[i]);
    TB.bindbuf(0x88EC, (unsigned)pbo); TB.active(0x84C0 + v->unit);
}

static void es31_va_flush(void)
{
    es31_va *v = g_es31_shim ? es31_va_get() : NULL;
    if (v && v->tb_units) es31_tb_flush(v);
    if (!v || !v->dirty) return;
    static void (*bind)(unsigned, unsigned), (*ptr)(unsigned, int, unsigned, unsigned, int, const void *),
                (*iptr)(unsigned, int, unsigned, int, const void *), (*divisor)(unsigned, unsigned);
    if (!divisor) {
        bind = a_eglGetProcAddress("glBindBuffer"); ptr = a_eglGetProcAddress("glVertexAttribPointer");
        iptr = a_eglGetProcAddress("glVertexAttribIPointer"); divisor = a_eglGetProcAddress("glVertexAttribDivisor");
    }
    int was = 0; a_glGetIntegerv(0x8894 /* GL_ARRAY_BUFFER_BINDING */, &was);
    for (unsigned k = 0; k < ES31_VA; k++) {
        if (!(v->dirty & (1u << k))) continue;
        unsigned i = v->a[k].binding;
        if (!v->b[i].buffer) continue;                      /* stays dirty until it has a buffer */
        const void *at = (const void *)(v->b[i].offset + (long)v->a[k].rel);
        bind(0x8892 /* GL_ARRAY_BUFFER */, v->b[i].buffer);
        unsigned as = es31_va_kind(v, k); v->as[k] = (uint8_t)as;
        if (as) {
            static atomic_int said;
            if (said < 8 && said++ < 8) tl_log_line("es31: vertex input %u given as type 0x%x (whole %d, stride %d), read as 0x%x", k, v->a[k].type, v->a[k].integer, v->b[i].stride, as);
            int size = v->a[k].size > 4 ? 4 : v->a[k].size;
            if (as == 0x1406) ptr(k, size, v->a[k].type, 0, v->b[i].stride, at); else iptr(k, size, as, v->b[i].stride, at);
        }
        else if (v->a[k].integer) iptr(k, v->a[k].size, v->a[k].type, v->b[i].stride, at);
        else ptr(k, v->a[k].size, v->a[k].type, v->a[k].norm, v->b[i].stride, at);
        /* a stride of 0 repeats one element for every vertex here, and means "packed" there: one element for all instances */
        divisor(k, v->b[i].stride ? v->b[i].divisor : 0x7fffffff);
        v->dirty &= ~(1u << k);
    }
    bind(0x8892, (unsigned)was);
}
static unsigned a_glGetError(void) { static unsigned (*get)(void); if (!get) get = a_eglGetProcAddress("glGetError"); return get(); }
/* What a program reads, as text: input, size x type, whole, buffer + stride. */
static void es31_inputs(es31_va *v, char *s, size_t cap)
{
    size_t o = 0; s[0] = 0;
    for (unsigned k = 0; k < ES31_VA; k++) if (v->in >> k & 1 && o + 48 < cap)
        o += (size_t)snprintf(s + o, cap - o, " %u:%dx%x%s/%u+%d@%ld", k, v->a[k].size, v->a[k].type, v->a[k].integer ? "i" : "", v->b[v->a[k].binding].buffer, v->b[v->a[k].binding].stride, v->b[v->a[k].binding].offset + (long)v->a[k].rel);
}
/* A program's first draw is checked: one the driver refuses is otherwise just something missing from the picture. */
static bool es31_check(void)
{
    es31_va *v = g_es31_shim ? es31_va_get() : NULL;
    if (!v || !v->prog || v->prog >= ES31_PROGS || (atomic_fetch_or(&g_es31_in[v->prog], 1ull << 62) >> 62 & 1)) return false;
    for (int i = 0; i < 16 && a_glGetError(); i++) {}
    return true;
}
static void es31_checked(const char *what, int count)
{
    es31_va *v = es31_va_get(); unsigned e = a_glGetError(); static atomic_int said;
    if (!e || said++ >= 20) return;
    char s[900]; es31_inputs(v, s, sizeof(s));
    tl_log_line("es31: a draw was refused: %s of %d, program %u, error 0x%x, inputs%s", what, count, v->prog, e, s);
}

/* A compute dispatch (es31_compute): vertices whose output lands in the buffer the program's image is of. */
static void w_glBindImageTexture(unsigned u, unsigned tex, int level, unsigned char layered, int layer, unsigned access, unsigned fmt)
{ (void)layered; (void)layer; (void)access; (void)fmt; es31_va *v = es31_va_get(); if (v && u < 8) { v->image[u] = tex; if (!u) v->level = (unsigned)level; } }
static struct {
    void (*varying)(unsigned, unsigned, int, int *, int *, unsigned *, char *), (*range)(unsigned, unsigned, unsigned, long, long), (*base)(unsigned, unsigned, unsigned), (*begin)(unsigned), (*end)(void),
         (*draw)(unsigned, int, int), (*on)(unsigned), (*off)(unsigned), (*fb)(unsigned, unsigned), (*use)(unsigned), (*u1i)(int, int), (*getu)(unsigned, int, unsigned *), (*data)(unsigned, long, const void *, unsigned);
} C;
static void es31_catch(unsigned buffer, long off, long size, int vertices)
{
    C.range(0x8C8E /* GL_TRANSFORM_FEEDBACK_BUFFER */, 0, buffer, off, size);
    C.begin(0 /* GL_POINTS */); C.draw(0, 0, vertices); C.end();
    C.base(0x8C8E, 0, 0); C.fb(0x8C8E, 0);
    atomic_fetch_add(&g_es31_gen[buffer % ES31_GENS], 1);
}
static bool es31_compute_ready(es31_va *v)
{
    void *(*p)(const char *) = (void *(*)(const char *))a_eglGetProcAddress;
    if (!C.varying) {
        C.range = p("glBindBufferRange"); C.base = p("glBindBufferBase"); C.begin = p("glBeginTransformFeedback"); C.end = p("glEndTransformFeedback"); C.draw = p("glDrawArrays");
        C.on = p("glEnable"); C.off = p("glDisable"); C.use = p("glUseProgram"); C.u1i = p("glUniform1i"); C.getu = p("glGetUniformuiv"); C.data = p("glBufferData"); C.varying = p("glGetTransformFeedbackVarying");
    }
    C.fb = TB.bindbuf;
    if (v->cfb) return v->sum != 0;
    void (*gen)(int, unsigned *) = p("glGenFramebuffers"), (*bind)(unsigned, unsigned) = p("glBindFramebuffer"), (*rgen)(int, unsigned *) = p("glGenRenderbuffers"), (*rbind)(unsigned, unsigned) = p("glBindRenderbuffer");
    void (*rstore)(unsigned, unsigned, int, int) = p("glRenderbufferStorage"), (*att)(unsigned, unsigned, unsigned, unsigned) = p("glFramebufferRenderbuffer"), (*bgen)(int, unsigned *) = p("glGenBuffers");
    int fb = 0, rb = 0, ub = 0; unsigned r = 0; a_glGetIntegerv(0x8CA6, &fb); a_glGetIntegerv(0x8CA7 /* GL_RENDERBUFFER_BINDING */, &rb); a_glGetIntegerv(0x8A28 /* GL_UNIFORM_BUFFER_BINDING */, &ub);
    rgen(1, &r); rbind(0x8D41, r); rstore(0x8D41, 0x8058, 1, 1); rbind(0x8D41, (unsigned)rb);
    gen(1, &v->cfb); bind(0x8CA9 /* GL_DRAW_FRAMEBUFFER */, v->cfb); att(0x8CA9, 0x8CE0, 0x8D41, r); bind(0x8CA9, (unsigned)fb);
    bgen(1, &v->rows); C.fb(0x8A11, v->rows); C.data(0x8A11, 1024 * 16, NULL, 0x88EA /* GL_DYNAMIC_COPY */); C.fb(0x8A11, (unsigned)ub);
    const char *vs = "#version 300 es\nprecision highp float;\nprecision highp int;\nlayout(std140) uniform husk_b { vec4 row[1024]; };\nuniform int n;\nflat out highp uvec2 husk_cs;\n"
                     "void main() { vec2 s = vec2(0.0); for (int i = 0; i < n; i++) s += row[i].xy; husk_cs = uvec2(s * 1.0e+05); gl_Position = vec4(0.0); }\n", *fs = "#version 300 es\nvoid main() {}\n", *out = "husk_cs";
    unsigned (*sh)(unsigned) = p("glCreateShader"), (*pr)(void) = p("glCreateProgram"), a = sh(0x8B31), b = sh(0x8B30), g = pr(); void (*src)(unsigned, int, const char *const *, const int *) = p("glShaderSource"), (*comp)(unsigned) = p("glCompileShader");
    void (*attach)(unsigned, unsigned) = p("glAttachShader"), (*vary)(unsigned, int, const char *const *, unsigned) = p("glTransformFeedbackVaryings"), (*link)(unsigned) = p("glLinkProgram");
    src(a, 1, &vs, NULL); comp(a); src(b, 1, &fs, NULL); comp(b); attach(g, a); attach(g, b); vary(g, 1, &out, 0x8C8C); link(g);
    int ok = 0; Q.progiv(g, 0x8B82, &ok); if (ok) v->sum = g; else tl_log_line("es31: the adder for compute did not link");
    return ok;
}
/* A dispatch of es31_compute_pixels' form: drawn over the picture (each layer of a 3D one), whatever the game had set for its own drawing put back. */
static bool es31_dispatch_pixels(es31_va *v, unsigned x, unsigned y, unsigned z)
{
    static void (*gen)(int, unsigned *), (*bind)(unsigned, unsigned), (*tex2)(unsigned, unsigned, unsigned, unsigned, int), (*layer)(unsigned, unsigned, unsigned, int, int), (*view)(int, int, int, int);
    static void (*mask)(unsigned char, unsigned char, unsigned char, unsigned char); static unsigned (*status)(unsigned); static unsigned char (*is)(unsigned);
    static const unsigned k_state[] = { 0x0C11 /* SCISSOR_TEST */, 0x0B44 /* CULL_FACE */, 0x0BE2 /* BLEND */ };
    if (!is) {
        gen = a_eglGetProcAddress("glGenFramebuffers"); bind = a_eglGetProcAddress("glBindFramebuffer"); tex2 = a_eglGetProcAddress("glFramebufferTexture2D"); layer = a_eglGetProcAddress("glFramebufferTextureLayer");
        view = a_eglGetProcAddress("glViewport"); mask = a_eglGetProcAddress("glColorMask"); status = a_eglGetProcAddress("glCheckFramebufferStatus"); is = a_eglGetProcAddress("glIsEnabled");
    }
    if (!v->image[0]) return false;
    int at = Q.uniform_loc(v->prog, "husk_z"), fb = 0, vp[4], m[4], g = at >= 0 ? 4 : 8; bool on[3], ok = true;
    if (v->tb_units) es31_tb_flush(v);
    a_glGetIntegerv(0x8CA6, &fb); a_glGetIntegerv(0x0BA2, vp); a_glGetIntegerv(0x0C23, m);
    for (int i = 0; i < 3; i++) if ((on[i] = is(k_state[i]) & 1)) C.off(k_state[i]);
    if (!v->pfb) gen(1, &v->pfb);
    bind(0x8CA9, v->pfb); mask(1, 1, 1, 1); view(0, 0, (int)x * g, (int)y * g);
    for (int i = 0; ok && i < (at >= 0 ? (int)z * g : 1); i++) {
        if (at >= 0) { layer(0x8CA9, 0x8CE0, v->image[0], (int)v->level, i); C.u1i(at, i); } else tex2(0x8CA9, 0x8CE0, 0x0DE1, v->image[0], (int)v->level);
        if (status(0x8CA9) != 0x8CD5 /* GL_FRAMEBUFFER_COMPLETE */) { ok = i > 0; break; }     /* fewer layers than the groups cover */
        C.draw(4 /* GL_TRIANGLES */, 0, 3);
    }
    tex2(0x8CA9, 0x8CE0, 0x0DE1, 0, 0); bind(0x8CA9, (unsigned)fb); view(vp[0], vp[1], vp[2], vp[3]); mask((unsigned char)m[0], (unsigned char)m[1], (unsigned char)m[2], (unsigned char)m[3]);
    for (int i = 0; i < 3; i++) if (on[i]) C.on(k_state[i]);
    return ok;
}
static void w_glDispatchCompute(unsigned x, unsigned y, unsigned z)
{
    es31_va *v = es31_va_get(); int n = 0, len = 0, size = 0, bytes = 0, fb = 0, was = 0; unsigned type = 0; char name[32] = ""; static atomic_int said;
    if (!v || !v->prog || !es31_q() || !es31_tb_ready()) return;
    Q.progiv(v->prog, 0x8C83 /* GL_TRANSFORM_FEEDBACK_VARYINGS */, &n);
    if (!n && Q.uniform_loc(v->prog, "ci0") >= 0 && es31_compute_ready(v) && es31_dispatch_pixels(v, x, y, z)) return;
    unsigned id = v->image[0]; pthread_mutex_lock(&g_es31_mu);
    unsigned buffer = id < g_es31_ntb ? g_es31_tb[id].buffer : 0; long off = buffer ? g_es31_tb[id].off : 0;
    pthread_mutex_unlock(&g_es31_mu);
    if (n != 1 || !buffer || !es31_compute_ready(v)) { if (said < 20 && said++ < 20) tl_log_line("es31: compute program %u (%ux%ux%u) was not run", v->prog, x, y, z); return; }
    C.varying(v->prog, 0, sizeof(name), &len, &size, &type, name);
    a_glGetIntegerv(0x8F37 /* GL_COPY_WRITE_BUFFER_BINDING */, &was); C.fb(0x8F37, buffer); TB.bufparam(0x8F37, 0x8764, &bytes); C.fb(0x8F37, (unsigned)was);
    if (v->tb_units) es31_tb_flush(v);
    static void (*bindfb)(unsigned, unsigned); if (!bindfb) bindfb = a_eglGetProcAddress("glBindFramebuffer");
    a_glGetIntegerv(0x8CA6, &fb); bindfb(0x8CA9, v->cfb); C.on(0x8C89 /* GL_RASTERIZER_DISCARD */);
    if (!strcmp(name, "husk_rows")) {
        /* shortcut: the sums replace what is in the buffer, and Unreal always clears it first; add to it if a game does not */
        int rows = y * 16 > 1024 ? 1024 : (int)y * 16, ub = 0, ub0 = 0; void (*geti)(unsigned, unsigned, int *) = a_eglGetProcAddress("glGetIntegeri_v");
        es31_catch(v->rows, 0, rows * 16l, rows);
        a_glGetIntegerv(0x8A28, &ub); geti(0x8A28, 0, &ub0);
        int64_t at = 0, sz = 0; void (*geti64)(unsigned, unsigned, int64_t *) = a_eglGetProcAddress("glGetInteger64i_v"); geti64(0x8A29 /* GL_UNIFORM_BUFFER_START */, 0, &at); geti64(0x8A2A /* GL_UNIFORM_BUFFER_SIZE */, 0, &sz);
        C.use(v->sum); C.u1i(Q.uniform_loc(v->sum, "n"), rows); C.base(0x8A11, 0, v->rows);
        if (bytes >= off + 8) es31_catch(buffer, off, 8, 1);
        if (sz) C.range(0x8A11, 0, (unsigned)ub0, (long)at, (long)sz); else C.base(0x8A11, 0, (unsigned)ub0);
        C.fb(0x8A11, (unsigned)ub); C.use(v->prog);
    } else if (type == 0x1405 /* GL_UNSIGNED_INT: Unreal's fill, cu_u[1] the first and cu_u[2] the end */) {
        unsigned from[4] = { 0 }, end[4] = { 0 }; C.getu(v->prog, Q.uniform_loc(v->prog, "cu_u[1]"), from); C.getu(v->prog, Q.uniform_loc(v->prog, "cu_u[2]"), end);
        long k = (long)end[0] - from[0], room = (bytes - off) / 4 - (long)from[0]; if (k > 64l * x) k = 64l * x; if (k > room) k = room;
        if (k > 0) es31_catch(buffer, off + from[0] * 4l, k * 4, (int)k);
    } else {
        long k = x, room = (bytes - off) / 16; if (k > room) k = room;
        if (k > 0) es31_catch(buffer, off, k * 16, (int)k);
    }
    C.off(0x8C89); bindfb(0x8CA9, (unsigned)fb);
}

static __thread int t_late = -1;                                      /* husk-tl-egl-async.inc: -1 wait for Metal; 0 in a draw that need not; 1 it was refused */
/* After a refused draw: whether to leave it out. Only see-through draws tested against the scene's depth are: they come back every
 * frame, where something drawn just once (a captured sky, a shadow kept for later) would be missing for good. */
static bool es31_late(void)
{
    static unsigned char (*on)(unsigned); if (!on) on = a_eglGetProcAddress("glIsEnabled");
    es31_va *v = es31_va_get();
    t_late = -1;
    for (int i = 0; i < 16 && a_glGetError(); i++) {}
    r_glUseProgram(0); r_glUseProgram(v->prog);                       /* or ANGLE takes the pipeline of the draw before for this one's */
    if (!on(0x0BE2 /* GL_BLEND */) || !on(0x0B71 /* GL_DEPTH_TEST */)) return false;
    if (v->prog < ES31_PROGS) atomic_fetch_and(&g_es31_in[v->prog], ~(1ull << 62));       /* its first draw is still to come */
    return true;
}
static bool es31_may_be_late(void) { es31_va *v = g_es31_shim ? es31_va_get() : NULL; return v && v->prog; }
/*
 * The scene's depth as it is now, for programs that read it: Metal cannot read the depth a pass is drawing to, so it is copied, once until
 * something is drawn into it again (Unreal draws all that is solid first).
 * shortcut: a clear with no new framebuffer bound does not count as a change, and the last texture unit is taken; no game seen does either.
 */
static void es31_depth_copy(es31_va *v)
{
    static void (*get)(unsigned, int *), (*att)(unsigned, unsigned, unsigned, int *), (*bind)(unsigned, unsigned), (*act)(unsigned), (*tex)(unsigned, unsigned), (*gent)(int, unsigned *), (*delt)(int, const unsigned *),
        (*genf)(int, unsigned *), (*store)(unsigned, int, unsigned, int, int), (*param)(unsigned, unsigned, int), (*fbtex)(unsigned, unsigned, unsigned, unsigned, int), (*blit)(int, int, int, int, int, int, int, int, unsigned, unsigned),
        (*en)(unsigned), (*dis)(unsigned); static unsigned char (*on)(unsigned);
    if (!get) {
        att = a_eglGetProcAddress("glGetFramebufferAttachmentParameteriv"); bind = a_eglGetProcAddress("glBindFramebuffer"); act = a_eglGetProcAddress("glActiveTexture"); tex = a_eglGetProcAddress("glBindTexture");
        gent = a_eglGetProcAddress("glGenTextures"); delt = a_eglGetProcAddress("glDeleteTextures"); genf = a_eglGetProcAddress("glGenFramebuffers"); store = a_eglGetProcAddress("glTexStorage2D"); param = a_eglGetProcAddress("glTexParameteri");
        fbtex = a_eglGetProcAddress("glFramebufferTexture2D"); blit = a_eglGetProcAddress("glBlitFramebuffer"); en = a_eglGetProcAddress("glEnable"); dis = a_eglGetProcAddress("glDisable"); on = a_eglGetProcAddress("glIsEnabled");
        get = a_eglGetProcAddress("glGetIntegerv");
    }
    v->depth_fresh = true;
    int draw = 0, read = 0, vp[4] = { 0 }, has = 0, bits = 0, kind = 0, sten = 0;
    get(0x8CA6 /* GL_DRAW_FRAMEBUFFER_BINDING */, &draw); get(0x8CAA /* GL_READ_FRAMEBUFFER_BINDING */, &read); get(0x0BA2 /* GL_VIEWPORT */, vp);
    if (draw) att(0x8CA9, 0x8D00 /* GL_DEPTH_ATTACHMENT */, 0x8CD0 /* its object type */, &has);
    int w = vp[0] + vp[2], h = vp[1] + vp[3];
    if (!has || w <= 0 || h <= 0) { act(0x84C0 + ES31_DEPTH_UNIT); tex(0x0DE1, 0); act(0x84C0 + v->unit); return; }    /* nothing behind: no texture reads as 0 */
    att(0x8CA9, 0x8D00, 0x8216 /* depth bits */, &bits); att(0x8CA9, 0x8D00, 0x8211 /* component type */, &kind);
    has = 0; att(0x8CA9, 0x8D20 /* GL_STENCIL_ATTACHMENT */, 0x8CD0, &has); if (has) att(0x8CA9, 0x8D20, 0x8217 /* stencil bits */, &sten);
    unsigned fmt = kind == 0x1406 /* GL_FLOAT */ ? (sten ? 0x8CAD : 0x8CAC) : bits == 16 ? 0x81A5 : sten ? 0x88F0 : 0x81A6;      /* a depth blit wants the same format */
    act(0x84C0 + ES31_DEPTH_UNIT);
    if (!v->depth_fb) genf(1, &v->depth_fb);
    bind(0x8CA9, v->depth_fb);
    if (v->depth_fmt != fmt || v->depth_w < w || v->depth_h < h) {
        if (v->depth_tex) delt(1, &v->depth_tex);
        gent(1, &v->depth_tex); tex(0x0DE1, v->depth_tex); store(0x0DE1, 1, fmt, w, h);
        param(0x0DE1, 0x2801, 0x2600); param(0x0DE1, 0x2800, 0x2600); param(0x0DE1, 0x2802, 0x812F); param(0x0DE1, 0x2803, 0x812F);     /* GL_NEAREST, GL_CLAMP_TO_EDGE */
        fbtex(0x8CA9, 0x821A, 0x0DE1, 0, 0); fbtex(0x8CA9, sten ? 0x821A /* GL_DEPTH_STENCIL_ATTACHMENT */ : 0x8D00, 0x0DE1, v->depth_tex, 0);
        v->depth_fmt = fmt; v->depth_w = w; v->depth_h = h;
    } else tex(0x0DE1, v->depth_tex);
    act(0x84C0 + v->unit);
    bind(0x8CA8, (unsigned)draw);
    bool cut = on(0x0C11 /* GL_SCISSOR_TEST */); if (cut) dis(0x0C11);
    for (int i = 0; i < 16 && a_glGetError(); i++) {}
    blit(0, 0, w, h, 0, 0, w, h, 0x100 /* GL_DEPTH_BUFFER_BIT */, 0x2600);
    unsigned e = a_glGetError(); static atomic_int said;
    if (e && atomic_fetch_add(&said, 1) < 8) tl_log_line("es31: the scene's depth could not be copied (%dx%d, format 0x%x): error 0x%x", w, h, fmt, e);
    if (cut) en(0x0C11);
    bind(0x8CA9, (unsigned)draw); bind(0x8CA8, (unsigned)read);
}
static void es31_depth(void)
{
    es31_va *v = g_es31_shim ? es31_va_get() : NULL;
    if (!v) return;
    if (v->in >> 61 & 1 && !v->depth_fresh) es31_depth_copy(v);
    if (t_depth_write) v->depth_fresh = false;
}
static void (*r_glBindFramebuffer)(unsigned, unsigned);
static void w_glBindFramebuffer(unsigned t, unsigned f) { es31_va *v = g_es31_shim ? es31_va_get() : NULL; if (v) v->depth_fresh = false; r_glBindFramebuffer(t, f); }
#define ES31_DRAW(name, count, call) do { \
    es31_va_flush(); es31_depth(); bool c_ = es31_check(), left_out_ = false; \
    t_late = es31_may_be_late() ? 0 : -1; \
    call; \
    if (t_late == 1 && !(left_out_ = es31_late())) call; \
    t_late = -1; \
    if (c_ && !left_out_) es31_checked(name, count); \
} while (0)
static void (*r_glDrawArrays)(unsigned, int, int);
static void w_glDrawArrays(unsigned m, int f, int n) { ES31_DRAW("glDrawArrays", n, r_glDrawArrays(m, f, n)); }
static void (*r_glDrawElements)(unsigned, int, unsigned, const void *);
static void w_glDrawElements(unsigned m, int n, unsigned t, const void *p) { ES31_DRAW("glDrawElements", n, r_glDrawElements(m, n, t, p)); }
static void (*r_glDrawArraysInstanced)(unsigned, int, int, int);
static void w_glDrawArraysInstanced(unsigned m, int f, int n, int c) { ES31_DRAW("glDrawArraysInstanced", n, r_glDrawArraysInstanced(m, f, n, c)); }
static void (*r_glDrawElementsInstanced)(unsigned, int, unsigned, const void *, int);
static void w_glDrawElementsInstanced(unsigned m, int n, unsigned t, const void *p, int c) { ES31_DRAW("glDrawElementsInstanced", n, r_glDrawElementsInstanced(m, n, t, p, c)); }
