// The app's side of the host (app/src/com/nxnative/p3r/Game.java): its window, controller, touches, pauses, the progress of the pipelines made before the start and the game's text box
#include <jni.h>
#include <android/native_window_jni.h>
#include <sys/prctl.h>
#include "dm.h"
#include "dm_input.h"
#include "front.h"
int dm_main(int argc, char **argv);
void vk_window_set(void *native); void dm_gfx_suspend(int on); void dm_audio_suspend(int on); void dm_focus_set(int st); void guest_clock_freeze_for(int reason, int on);
static JavaVM *g_vm; static jclass g_game; static char g_dir[1024];
JNIEXPORT jint JNI_OnLoad(JavaVM *vm, void *r) { (void)r; g_vm = vm; return JNI_VERSION_1_6; }
#define J(ret, name, ...) JNIEXPORT ret JNICALL Java_com_nxnative_p3r_Game_##name(JNIEnv *e, jclass c, ##__VA_ARGS__)

static void *boot(void *p) {
    (void)p; void crash_thread_init(void); crash_thread_init(); prctl(PR_SET_NAME, "p3r-host");
    static char mod[1100]; snprintf(mod, sizeof mod, "%s/mod", g_dir); char *argv[] = {"dmhost", mod, NULL}; int rc = dm_main(2, argv); LOG("the game returned %d", rc); _exit(0); return NULL;
}
// dir: the app's files; env: NAME=value each
J(void, start, jstring dir, jobjectArray env) {
    static int once; if (once++) return;
    g_game = (*e)->NewGlobalRef(e, c); const char *d = (*e)->GetStringUTFChars(e, dir, NULL); snprintf(g_dir, sizeof g_dir, "%s", d); (*e)->ReleaseStringUTFChars(e, dir, d);
    for (jsize i = 0, n = (*e)->GetArrayLength(e, env); i < n; i++) { jstring s = (*e)->GetObjectArrayElement(e, env, i); const char *v = (*e)->GetStringUTFChars(e, s, NULL); char *t = strdup(v), *q = strchr(t, '='); if (q) { *q = 0; setenv(t, q + 1, 1); } free(t); (*e)->ReleaseStringUTFChars(e, s, v); (*e)->DeleteLocalRef(e, s); }
    char a[1100], b[1100]; snprintf(a, sizeof a, "%s/log.txt", g_dir); snprintf(b, sizeof b, "%s/log.previous.txt", g_dir); rename(a, b); int f = open(a, O_CREAT | O_TRUNC | O_WRONLY, 0644); if (f >= 0) { dup2(f, 1); dup2(f, 2); close(f); } setvbuf(stdout, NULL, _IOLBF, 0);
    if (chdir(g_dir)) LOG("[RED] the folder %s cannot be entered", g_dir);
    pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 64u << 20); pthread_t t; if (pthread_create(&t, &at, boot, NULL)) die("cannot start the host's thread"); pthread_detach(t);
}
J(void, window, jobject surface) { (void)c; static ANativeWindow *w; ANativeWindow *n = surface ? ANativeWindow_fromSurface(e, surface) : NULL; vk_window_set(n); if (w) ANativeWindow_release(w); w = n; }
// 0 the window lost the focus, 1 the app went out of sight, 2 it is coming back, 3 it has the focus (front_ios.m front_ios_focus_event)
J(void, focus, jint ev) {
    (void)e; (void)c;
    switch (ev) {
        case 0: dm_focus_set(2); break;
        case 1: dm_focus_set(3); dm_audio_suspend(1); guest_clock_freeze_for(1, 1); dm_gfx_suspend(1); break;
        case 2: dm_gfx_suspend(0); guest_clock_freeze_for(1, 0); dm_audio_suspend(0); dm_focus_set(2); break;
        case 3: dm_focus_set(1); break;
    }
}
static int32_t axis(float v) { return (int32_t)((v < -1 ? -1 : v > 1 ? 1 : v) * DM_STICK_MAX); }
// buttons: DM_BTN_*, of all controllers and the buttons on the screen (Pads.java, Touch.java: those of an Xbox pad may go by letter). Sticks: up and right are positive
void vk_pad_style(int style);   // pads.inc
J(void, padStyle, jint style) { (void)e; (void)c; vk_pad_style(style); }
J(void, pad, jlong buttons, jfloat lx, jfloat ly, jfloat rx, jfloat ry) { (void)e; (void)c; dm_pad_set((uint64_t)buttons, axis(lx), axis(ly), axis(rx), axis(ry)); }
// How far the pipelines are, for a line on the screen; "" = nothing to show
static pthread_mutex_t g_pmu = PTHREAD_MUTEX_INITIALIZER; static char g_prog[160];
void front_progress(const char *title, long done, long total) { pthread_mutex_lock(&g_pmu); if (title) snprintf(g_prog, sizeof g_prog, "%s: %ld of %ld", title, done, total); else g_prog[0] = 0; pthread_mutex_unlock(&g_pmu); }
J(jstring, progress) { (void)c; char t[160]; pthread_mutex_lock(&g_pmu); memcpy(t, g_prog, sizeof t); pthread_mutex_unlock(&g_pmu); return (*e)->NewStringUTF(e, t); }

// The game's text box (a name). The guest's thread has a stack of the host's, which Java does not accept: a thread of its own asks, and the answer comes back through textDone
static pthread_mutex_t g_tmu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_tcv = PTHREAD_COND_INITIALIZER;
static struct { const char *title, *sub, *guide, *init; int max, state; char *out; int cap; } T;   // state: 1 asked, 2 confirmed, 3 cancelled
static jstring utf(JNIEnv *e, const char *s) {   // NewStringUTF takes only Java's own UTF-8
    jsize n = (jsize)strlen(s ? s : ""); jbyteArray b = (*e)->NewByteArray(e, n); (*e)->SetByteArrayRegion(e, b, 0, n, (const jbyte *)s); jclass k = (*e)->FindClass(e, "java/lang/String");
    return (*e)->NewObject(e, k, (*e)->GetMethodID(e, k, "<init>", "([BLjava/lang/String;)V"), b, (*e)->NewStringUTF(e, "UTF-8"));
}
static void *ask(void *p) {
    (void)p; JNIEnv *e; if ((*g_vm)->AttachCurrentThread(g_vm, &e, NULL)) return NULL;
    jmethodID m = (*e)->GetStaticMethodID(e, g_game, "askText", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;I)V");
    if (m) (*e)->CallStaticVoidMethod(e, g_game, m, utf(e, T.title), utf(e, T.sub), utf(e, T.guide), utf(e, T.init), (jint)T.max);
    if (!m || (*e)->ExceptionCheck(e)) { (*e)->ExceptionDescribe(e); (*e)->ExceptionClear(e); pthread_mutex_lock(&g_tmu); T.state = 3; pthread_cond_broadcast(&g_tcv); pthread_mutex_unlock(&g_tmu); }
    (*g_vm)->DetachCurrentThread(g_vm); return NULL;
}
int front_text_input(const char *title, const char *sub, const char *guide, const char *initial, int max_chars, char *out, int out_cap) {
    if (!g_game) return -1;
    pthread_mutex_lock(&g_tmu); T.title = title; T.sub = sub; T.guide = guide; T.init = initial; T.max = max_chars; T.out = out; T.cap = out_cap; T.state = 1;
    pthread_t t; if (pthread_create(&t, NULL, ask, NULL)) { pthread_mutex_unlock(&g_tmu); return -1; } pthread_detach(t);
    while (T.state == 1) pthread_cond_wait(&g_tcv, &g_tmu);
    int ok = T.state == 2; T.state = 0; pthread_mutex_unlock(&g_tmu); return ok;
}
J(void, textDone, jbyteArray v) {   // UTF-8; null = cancelled
    (void)c; pthread_mutex_lock(&g_tmu);
    if (T.state == 1) { if (v) { jsize n = (*e)->GetArrayLength(e, v); if (n > T.cap - 1) { n = T.cap - 1; } (*e)->GetByteArrayRegion(e, v, 0, n, (jbyte *)T.out); while (n > 0 && n == T.cap - 1 && (T.out[n - 1] & 0xc0) == 0x80) n--; T.out[n] = 0; } T.state = v ? 2 : 3; pthread_cond_broadcast(&g_tcv); }
    pthread_mutex_unlock(&g_tmu);
}

// The second screen (second.c): the game's state as lines of text, and what a touch asks for
J(jstring, second) { (void)c; void second_text(char *t, size_t n); static char t[16384]; second_text(t, sizeof t); return (*e)->NewStringUTF(e, t); }
J(void, secondLog, jstring s) { (void)c; const char *u = s ? (*e)->GetStringUTFChars(e, s, NULL) : NULL; if (u) { LOG("second screen: %s", u); (*e)->ReleaseStringUTFChars(e, s, u); } }   // the companion's own lines, in log.txt
J(void, secondAsk, jint what, jint a, jint b, jint n) { (void)e; (void)c; void second_ask(int what, int a, int b, int c); second_ask(what, a, b, n); }
int front_display_pixels(int *w, int *h) { *w = 1920; *h = 1080; return 1; }
