// Runs main.c on a PC, in a folder that stands for the PS4. Used by build.sh:
//   ./test                              made-up squads
//   ./test manifest squads.bin DATA expected-DATA    real ones
#include <assert.h>
#include <pthread.h>
#include <stdlib.h>

#define main payload
#include "main.c"
#undef main

#define HOME "/user/home/1a2b3c4d"
#define SAVES HOME "/savedata/CUSA57220"
#define IMAGE SAVES "/sdimg_Squads20261230145804"

static const char *manifest_file = "manifest", *squads_file = "squads";
static char answer[8192];
static int break_writes; // how many writes inside the save go wrong
static bool offline;

static uint8_t *load(const char *path, size_t *size)
{
	int fd = open(path, O_RDONLY);
	assert(fd != -1);
	*size = lseek(fd, 0, SEEK_END);
	uint8_t *data = mmap(NULL, *size + 1, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
	assert(pread(fd, data, *size, 0) == (ssize_t)*size);
	close(fd);
	return data;
}

static void store(const char *path, const void *data, size_t size)
{
	const Part part = { data, size };
	assert(put(path, &part, 1) == 0);
}

static void copy(const char *from, const char *to)
{
	size_t size;
	uint8_t *data = load(from, &size);
	store(to, data, size);
	munmap(data, size + 1);
}

// The "encrypted" save is just its DATA file
static char mounted[PATH];
int savedata_maxver_init(void) { return 0; }
int savedata_mount(SaveData *sd, const char *image, const char *mount)
{
	assert(mounted[0] == '\0');
	strcpy(mounted, image);
	copy(image, MOUNT "/DATA");
	return 0;
}
int savedata_umount(const char *mount)
{
	size_t size, before;
	uint8_t *data = load(MOUNT "/DATA", &size), *old = load(mounted, &before);
	bool changed = size != before || memcmp(data, old, size) != 0;
	if (changed && break_writes > 0) {
		break_writes--;
		data[size / 2] ^= 1;
	}
	store(mounted, data, size);
	mounted[0] = '\0';
	return 0;
}

// The app: give the commands to the engine one at a time, downloading what it asks for
static bool updated;
int update_app(const char *title, const char *path, void (*wait)(void))
{
	size_t size;
	assert(strcmp(title, "FCSQ00001") == 0 && strcmp(path, "/user/data/fcsquads/update.pkg") == 0);
	munmap(load(WORK "/update.pkg", &size), 1);
	updated = size == 0x2000;
	return 0;
}

static void *app(void *arg)
{
	int s = *(int *)arg;
	char line[1100];
	size_t n = 0, all = 0;
	for (char c; read(s, &c, 1) == 1; ) {
		line[n++] = c;
		if (c != '\n')
			continue;
		line[n] = '\0';
		n = 0;
		if (strncmp(line, "get\t", 4) != 0) {
			all += sprintf(answer + all, "%s", line);
			continue;
		}
		int32_t end = offline ? -5 : 0;
		if (!offline) {
			size_t size;
			uint8_t *data = load(strstr(line, ".json") ? "archive" : strstr(line, "releases/latest") ? "release" : strstr(line, ".pkg") ? "new.pkg" : strstr(line, ".xml") ? manifest_file : squads_file, &size);
			for (size_t done = 0; done < size; ) {
				int32_t piece = size - done < 50000 ? size - done : 50000;
				assert(write(s, &piece, 4) == 4 && write(s, data + done, piece) == piece);
				done += piece;
			}
			munmap(data, size + 1);
		}
		assert(write(s, &end, 4) == 4);
	}
	return NULL;
}

static void ask(const char *command)
{
	int pair[2];
	pthread_t thread;
	answer[0] = '\0';
	assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
	client = pair[0];
	assert(pthread_create(&thread, NULL, app, &pair[1]) == 0);
	// serve() would wait for more commands: run just these
	for (char copy[100], *rest = strcpy(copy, command), *line; (line = strsep(&rest, "\n")) != NULL; )
		if (*line != '\0')
			obey(line);
	close(pair[0]);
	pthread_join(thread, NULL);
	close(pair[1]);
	printf("> %s%s", command, answer);
}

static void run(const char *expected_answer, const char *expected_file)
{
	ask("install 0 0\n");
	assert(strstr(answer, expected_answer));
	size_t n, m;
	uint8_t *a = load(ROOT IMAGE, &n), *b = load(expected_file, &m);
	assert(n == m && memcmp(a, b, n) == 0);
	assert(mounted[0] == '\0');
}

static void make_up(void)
{
	enum { DB_SIZE = 40004, START = 1135 };
	static uint8_t db[DB_SIZE], data[START + DB_SIZE + TAIL], bin[2 * DB_SIZE];
	static const char xml[] = "<squadInfo platform=\"ps5\"><dbMajorLoc>no</dbMajorLoc></squadInfo>"
		"<squadInfo platform=\"ps4\"><dbMajorLoc>x/squads_20261215_598_1_9.bin</dbMajorLoc></squadInfo>";
	for (int i = 0; i < DB_SIZE; i++)
		db[i] = i * 7 + i / 256;
	memcpy(db, "DB\0\10", 4);

	size_t n = 10;
	memcpy(bin, "\x10\xFB", 2);
	bin[2] = DB_SIZE >> 16, bin[3] = DB_SIZE >> 8 & 255, bin[4] = DB_SIZE & 255;
	for (int i = 4; i < DB_SIZE; i += 32, n += 33) {
		bin[n] = 0xE7; // 32 literal bytes
		memcpy(bin + n + 1, db + i, 32);
	}
	store("manifest", xml, sizeof(xml) - 1);
	store("squads", bin, n);

	strcpy((char *)data + 16, "DB\0");
	memcpy(data + 1087, "Type_Squads\0\1\2\3\4", 16);
	memcpy(data + START, db, DB_SIZE);
	data[START + 30000] ^= 1;
	store("DATA", data, sizeof(data));
	memset(data + 1099, 0, 4);
	memcpy(data + START, db, DB_SIZE);
	memcpy(data + START + DB_SIZE, BNRY, sizeof(BNRY) - 1);
	store("expected", data, sizeof(data));
}

int main(int argc, char **argv)
{
	const char *data = "DATA", *expected = "expected";
	if (argc == 5)
		manifest_file = argv[1], squads_file = argv[2], data = argv[3], expected = argv[4];
	else
		make_up();
	static const char archive[] = "{\"fc27\":{\"patches\":[{\"version\":\"1.12\",\"date\":\"2026-12-09\"},"
		"{\"version\":\"1.07\",\"date\":\"2026-10-27\"}],\"squads\":["
		"{\"date\":\"2026-12-15\",\"loc\":\"%s\",\"newTeams\":[\"OM Classic\",\"Other\"]},"
		"{\"date\":\"2026-11-03\",\"loc\":\"x/squads_20261103_590_1_9.bin\"},"
		"{\"date\":\"2026-11-02\",\"loc\":\"x/../squads_20261102_1_1_9.bin\"}]}}";
	char text[1000], loc[256];
	size_t n, m;
	assert(squads_latest((char *)load(manifest_file, &n), loc, sizeof(loc)) == 0);
	snprintf(text, sizeof(text), archive, loc);
	store("archive", text, strlen(text));

	assert(system("mkdir -p " WORK "/backup " MOUNT " " ROOT "/mnt/sandbox " ROOT SAVES " " ROOT "/system_data/priv/appmeta/CUSA57220") == 0);
	memcpy(tail, BNRY, sizeof(BNRY) - 1);
	store("release", "{}", 2);
	ask("list\ninstall 0 0\nnonsense\n");
	assert(strcmp(answer, "ready\nerror\tUnknown save or squads\n") == 0);

	static const char sfo[] = "\0PSF\1\1\0\0\x24\0\0\0\x2C\0\0\0\1\0\0\0" "\0\0\4\2\6\0\0\0\x8\0\0\0\0\0\0\0" "APP_VER\0" "01.04\0\0";
	store(ROOT "/system_data/priv/appmeta/CUSA57220/param.sfo", sfo, sizeof(sfo));
	store(ROOT HOME "/username.dat", "tester\0\0\0", 9);
	copy(data, ROOT IMAGE);
	copy("/dev/null", ROOT SAVES "/sdimg_Settings20261230145804");
	ask("list\n");
	assert(strcmp(answer, "save\t0\tFC 27\ttester\t1.04\t2026-12-30\n"
		"squads\t0\t2026-12-15\t1.12\t1\tOM Classic, Other\nsquads\t0\t2026-11-03\t1.07\t0\t\nready\n") == 0);

	offline = true;
	run("error\tThe squads could not be downloaded", data);
	ask("list\n");
	assert(strstr(answer, "error\tEA's servers"));
	offline = false;
	ask("list\n");

	mkdir(ROOT "/mnt/sandbox/CUSA57220_000", 0777);
	run("The game is open", data);
	rmdir(ROOT "/mnt/sandbox/CUSA57220_000");

	break_writes = 1;
	run("were put back", data);
	run("step\t0\nstep\t1\nstep\t2\ndone\n", expected);
	uint8_t *a = load(WORK "/backup/1a2b3c4d_CUSA57220_Squads20261230145804/DATA", &n), *b = load(data, &m);
	assert(n == m && memcmp(a, b, n) == 0);
	run("same\n", expected);

	store("broken", "\x10\xFB\0\0\x20zzzzz\xE0", 11);
	squads_file = "broken";
	run("are damaged", expected);

	#define PAGE "https://github.com/ferrets6/FC26-PS4-SquadUpdater/releases/download/v1.12.0/"
	#define ASSET(url) "{\"browser_download_url\": \"" url "\"}"
	static const char only_exe[] = "{\"tag_name\": \"v1.12.0\", \"assets\": [" ASSET(PAGE "FCSquadUpdater.exe") "]}";
	static const char other[] = "{\"tag_name\": \"v1.12.0\", \"assets\": [" ASSET(PAGE "a.exe") "," ASSET("https://example.com/FCSquadUpdater.pkg") "]}";
	static const char both[] = "{\"tag_name\": \"v1.12.0\", \"assets\": [" ASSET(PAGE "FCSquadUpdater.exe") "," ASSET(PAGE "FCSquadUpdater.pkg") "]}";
	store("release", only_exe, sizeof(only_exe) - 1);
	ask("list\nupdate\n");
	assert(!strstr(answer, "newest") && strstr(answer, "error\tThe new version could not"));
	store("release", other, sizeof(other) - 1);
	ask("list\n");
	assert(!strstr(answer, "newest"));
	store("release", both, sizeof(both) - 1);
	static uint8_t pkg[0x2000] = "\x7F" "CNT";
	store("new.pkg", pkg, sizeof(pkg));
	ask("list\nupdate\n");
	assert(strncmp(answer, "newest\t1.12\n", 12) == 0 && strstr(answer, "error\tThe new version is damaged") && !updated);
	memcpy(pkg + 0x40, "IV0000-FCSQ00001_00-FCSQUADUPDATER00", 36);
	store("new.pkg", pkg, sizeof(pkg));
	ask("update\n");
	assert(answer[0] == '\0' && updated && access(WORK "/update.pkg", F_OK) != 0);
	puts("ok");
	return 0;
}
