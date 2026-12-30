#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

#include "update.h"

typedef struct {
	uint32_t size, user, options;
	uint64_t crash_report;
	uint32_t flags;
} LaunchParam;

typedef struct {
	int user, entitlement;
	const char *id, *url, *extra_url, *name, *icon, *sku;
	int options;
	const char *scenario, *date, *type, *subtype;
	uint64_t size;
	unsigned slot;
} InstallParam;

int sceAppInstUtilInitialize(void);
int sceAppInstUtilAppPrepareOverwritePkg(const char *path);
int sceLncUtilInitialize(void);
int sceLncUtilGetAppId(const char *title);
int sceLncUtilLaunchApp(const char *title, const char **args, LaunchParam *param);
int sceSystemServiceKillApp(int id, int how, int reason, int core_dump);
int sceUserServiceInitialize(void *param);
int sceUserServiceGetForegroundUser(int *user);

static int install(const char *path)
{
	// not among the libraries of the SDK
	void *bgft = dlopen("/system/common/lib/libSceBgft.sprx", RTLD_LAZY);
	if (bgft == NULL)
		return -1;
	int (*init)(void *) = dlsym(bgft, "sceBgftServiceInit");
	int (*term)(void) = dlsym(bgft, "sceBgftServiceTerm");
	int (*add)(InstallParam *, int *) = dlsym(bgft, "sceBgftServiceIntDownloadRegisterTaskByStorageEx");
	int (*start)(int) = dlsym(bgft, "sceBgftServiceDownloadStartTask");
	if (init == NULL || term == NULL || add == NULL || start == NULL)
		return -2;

	struct { void *heap; size_t size; } memory = { calloc(1, 1 << 20), 1 << 20 };
	InstallParam param = { .entitlement = 5, .id = "", .url = path, .name = "FC Squad Updater", .icon = "", .scenario = "0" };
	int task = -1, ret;
	sceAppInstUtilInitialize();
	if ( (ret = init(&memory)) == 0 ) {
		// without this the answer is "already installed" (0x80990088)
		if ( (ret = sceAppInstUtilAppPrepareOverwritePkg(path)) == 0 && (ret = add(&param, &task)) == 0 )
			ret = start(task);
		term();
	}
	free(memory.heap);
	return ret;
}

int update_app(const char *title, const char *path, void (*wait)(void))
{
	LaunchParam launch = { .size = sizeof(launch) };
	int user = -1;
	sceUserServiceInitialize(NULL);
	sceUserServiceGetForegroundUser(&user);
	launch.user = user;
	sceLncUtilInitialize();

	int id = sceLncUtilGetAppId(title);
	if (id > 0)
		sceSystemServiceKillApp(id, -1, 0, 0);
	for (int i = 0; i < 20 && sceLncUtilGetAppId(title) > 0; i++)
		usleep(500000);
	sleep(2);

	int ret = install(path);
	if (ret == 0)
		wait();
	sceLncUtilLaunchApp(title, NULL, &launch);
	return ret;
}
