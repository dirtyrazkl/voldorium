/* android_main.c -- Quest standalone entry (NativeActivity + android_native_app_glue).
 * The game (m1.c m1_android_run) runs on its own thread with a 64 MB stack, like on the PC;
 * this thread only keeps the activity's events flowing.
 * Files: the app's folder on the headset's storage, /sdcard/Android/data/<package>/files
 * (adb push puts them there): disc/soulcalibur.gdi + tracks, biosfont.bin, voldorium.ini
 * (made on the first start), m1_log.txt (the game's log, also in `adb logcat -s voldorium`).
 * quest_env.txt there: one NAME=VALUE per line, set before the game starts (test switches). */
#if defined(__ANDROID__)
#include <android_native_app_glue.h>
#include <android/log.h>
#include <jni.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#define ALOG(...) __android_log_print(ANDROID_LOG_INFO, "voldorium", __VA_ARGS__)

JavaVM *m1_android_vm;
jobject m1_android_activity;
volatile int m1_android_quit;
int m1_android_run(int argc, char **argv);	/* m1.c */

static char dir[512], gdi[640], logpath[640];

/* the game's stdout and stderr: to logcat and to m1_log.txt, line by line */
static int log_pipe[2];
static void *log_thread(void *arg)
{
	(void)arg;
	FILE *in = fdopen(log_pipe[0], "r"), *f = fopen(logpath, "w");
	char line[2048];
	while (in && fgets(line, sizeof(line), in))
	{
		__android_log_write(ANDROID_LOG_INFO, "voldorium", line);
		if (f)
			fputs(line, f), fflush(f);
	}
	return 0;
}

static void load_env_file(void)
{
	char p[640], line[512];
	snprintf(p, sizeof(p), "%s/quest_env.txt", dir);
	FILE *f = fopen(p, "r");
	while (f && fgets(line, sizeof(line), f))
	{
		line[strcspn(line, "\r\n")] = 0;
		char *eq = strchr(line, '=');
		if (line[0] == '#' || !eq)
			continue;
		*eq = 0;
		setenv(line, eq + 1, 1);
		ALOG("quest_env.txt: %s=%s", line, eq + 1);
	}
	if (f)
		fclose(f);
}

void m1_sampler_start(const char *dir);	/* sampler.c: M1_SAMPLE=1 */
static void *game_thread(void *arg)
{
	(void)arg;
	m1_sampler_start(dir);
	if (chdir(dir))
		ALOG("cannot enter %s", dir);
	char *argv[] = { "voldorium", "--disc", gdi, 0 };
	const int rc = m1_android_run(3, argv);
	ALOG("game ended (%d)", rc);
	fflush(stdout);
	exit(rc);
	return 0;
}

static void on_cmd(struct android_app *app, int32_t cmd)
{
	(void)app;
	if (cmd == APP_CMD_DESTROY)
		m1_android_quit = 1;
}

void android_main(struct android_app *app)
{
	app->onAppCmd = on_cmd;
	m1_android_vm = app->activity->vm;
	m1_android_activity = app->activity->clazz;
	snprintf(dir, sizeof(dir), "%s", app->activity->externalDataPath ? app->activity->externalDataPath : "/sdcard/voldorium");
	snprintf(gdi, sizeof(gdi), "%s/disc/soulcalibur.gdi", dir);
	snprintf(logpath, sizeof(logpath), "%s/m1_log.txt", dir);
	ALOG("start: files in %s", dir);
	{
		/* the folders the files are pushed into: made by the app, so the app can read them
		   (folders made by adb belong to the shell user and are closed to the app) */
		char d[640];
		mkdir(dir, 0770);
		snprintf(d, sizeof(d), "%s/disc", dir), mkdir(d, 0770);
		snprintf(d, sizeof(d), "%s/textures", dir), mkdir(d, 0770);
	}

	/* the PC launcher's VR settings (launch_vr.sh), then quest_env.txt on top */
	setenv("M1_XR", "1", 1);
	setenv("M1_XR3D", "1", 1);
	setenv("M1_XR_VIEW_SAVED", "1", 1);	/* the view chosen in the GRAPHICS menu ([vr] view) */
	setenv("M1_WINDOW", "1280x720", 1);
	setenv("M1_RESOLUTION", "1280x720", 1);
	setenv("M1_MSAA", "0", 1);
	setenv("M1_FULLSCREEN", "0", 1);
	setenv("M1_GAME", "libsc_game.so", 1);	/* in the APK's lib folder */
	setenv("M1_EXE_DIR", dir, 1);
	char font[640];
	snprintf(font, sizeof(font), "%s/biosfont.bin", dir);
	setenv("M1_FONT", font, 1);
	char feed[640];
	snprintf(feed, sizeof(feed), "%s/vold-pad", app->activity->internalDataPath ? app->activity->internalDataPath : dir);
	setenv("M1_PAD_FEED", feed, 1);
	load_env_file();

	if (!pipe(log_pipe))
	{
		dup2(log_pipe[1], 1);
		dup2(log_pipe[1], 2);
		setvbuf(stdout, 0, _IOLBF, 0);
		pthread_t lt;
		pthread_create(&lt, 0, log_thread, 0);
	}

	pthread_attr_t a;
	pthread_t t;
	pthread_attr_init(&a);
	pthread_attr_setstacksize(&a, 64u << 20);
	pthread_create(&t, &a, game_thread, 0);

	while (!app->destroyRequested)
	{
		int events;
		struct android_poll_source *src;
		if (ALooper_pollOnce(-1, 0, &events, (void **)&src) >= 0 && src)
			src->process(app, src);
	}
	ALOG("activity destroyed: ending");
	m1_android_quit = 1;
	fflush(stdout);
	usleep(200000);
	exit(0);
}
#endif
