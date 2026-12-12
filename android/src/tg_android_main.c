/*
 * tg_android_main.c — Trap Gunner's main() on Android.
 *
 * SDL's Java activity loads libmain.so and calls main() on its SDL thread.
 * The runtime's own main() (renamed tg_runtime_main by cmake/tg_android.cmake)
 * anchors every file it reads or writes on the directory of argv[0] — beside
 * the executable on a PC. Here that directory is the app's private storage,
 * which the Java side (TrapGunnerActivity / ImportActivity) has already
 * filled with the runtime data from the APK and the player's disc image.
 *
 * Before handing over this file:
 *   - copies stdout/stderr (the runtime logs with printf) to logcat and to
 *     runtime.log beside the game's files;
 *   - points argv[0] at <files>/Trap_Gunner and chdirs there;
 *   - keeps the Back button for the game and starts the touch controls
 *     (tg_touch_pad.c: Back acts as Escape, the system menu).
 */
#include <SDL3/SDL.h>

#include <android/log.h>
#include <jni.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "tg_touch_pad.h"

extern int tg_runtime_main(int argc, char **argv);

#define TAG "TrapGunner"

/* ---- stdout/stderr -> logcat + runtime.log ------------------------------- */
static int   s_log_pipe[2] = { -1, -1 };
static FILE *s_log_file = NULL;

static void *log_pump(void *arg) {
    (void)arg;
    char buf[2048];
    size_t used = 0;
    for (;;) {
        ssize_t n = read(s_log_pipe[0], buf + used, sizeof buf - 1 - used);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            break;
        }
        used += (size_t)n;
        buf[used] = 0;
        char *start = buf, *nl;
        while ((nl = strchr(start, '\n')) != NULL) {
            *nl = 0;
            __android_log_write(ANDROID_LOG_INFO, TAG, start);
            if (s_log_file) { fputs(start, s_log_file); fputc('\n', s_log_file); fflush(s_log_file); }
            start = nl + 1;
        }
        used = (size_t)(buf + used - start);
        memmove(buf, start, used);
        if (used == sizeof buf - 1) {   /* overlong line: flush as is */
            buf[used] = 0;
            __android_log_write(ANDROID_LOG_INFO, TAG, buf);
            if (s_log_file) { fputs(buf, s_log_file); fputc('\n', s_log_file); fflush(s_log_file); }
            used = 0;
        }
    }
    return NULL;
}

static void start_log_pump(const char *dir) {
    char path[1024];
    snprintf(path, sizeof path, "%s/runtime.log", dir);
    /* Keep the previous session's log one generation back. */
    char prev[1100];
    snprintf(prev, sizeof prev, "%s/runtime.prev.log", dir);
    rename(path, prev);
    s_log_file = fopen(path, "w");
    setvbuf(stdout, NULL, _IOLBF, 0);
    setvbuf(stderr, NULL, _IOLBF, 0);
    if (pipe(s_log_pipe) != 0) return;
    dup2(s_log_pipe[1], STDOUT_FILENO);
    dup2(s_log_pipe[1], STDERR_FILENO);
    pthread_t t;
    if (pthread_create(&t, NULL, log_pump, NULL) == 0) pthread_detach(t);
}

/* The runtime's "restart" (after changing mods, for example). On a PC it
 * re-executes itself; here GameActivity.relaunchApp() queues a fresh start
 * of the app and this process ends, so the new one picks up the changes. */
void psx_relaunch_self(int argc, char **argv) {
    (void)argc; (void)argv;
    fprintf(stdout, "tg_android: relaunching the app\n");
    fflush(stdout);
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject act = (jobject)SDL_GetAndroidActivity();
    if (env && act) {
        jclass cls = (*env)->GetObjectClass(env, act);
        jmethodID m = cls ? (*env)->GetMethodID(env, cls, "relaunchApp", "()V") : NULL;
        if (m) (*env)->CallVoidMethod(env, act, m);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        (*env)->DeleteLocalRef(env, act);
        if (cls) (*env)->DeleteLocalRef(env, cls);
    }
    usleep(200 * 1000);   /* let the activity manager take the start request */
    _exit(0);
}

/* SDLActivity.getMainFunction() == "main": found with dlsym, so exported. */
__attribute__((visibility("default")))
int main(int argc, char **argv) {
    const char *files = SDL_GetAndroidInternalStoragePath();
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", files ? files : ".");
    mkdir(dir, 0700);
    start_log_pump(dir);
    if (chdir(dir) != 0)
        fprintf(stderr, "tg_android: chdir(%s) failed: %s\n", dir, strerror(errno));

    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");      /* taps drive the launcher */
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "1");   /* stop the game in the background */
    tg_touch_pad_init();

    /* argv[0] is SDL's "app_process"; the runtime wants its own folder. */
    static char exe[1100];
    snprintf(exe, sizeof exe, "%s/Trap_Gunner", dir);
    char **args = (char **)calloc((size_t)(argc > 0 ? argc : 1) + 1, sizeof(char *));
    args[0] = exe;
    for (int i = 1; i < argc; i++) args[i] = argv[i];
    int nargs = argc > 0 ? argc : 1;

    fprintf(stdout, "tg_android: files=%s\n", dir);
    int rc = tg_runtime_main(nargs, args);
    fprintf(stdout, "tg_android: runtime exited (%d)\n", rc);
    fflush(stdout);
    free(args);
    return rc;
}
