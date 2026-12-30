// The part of the app that needs full permissions. The app sends it to GoldHEN's BinLoader and
// talks to it on a local port, one line per message with fields separated by tabs:
//   list                      -> newest <version of the app>, save..., squads..., ready
//   install <save> <squads>   -> step <n>..., then done, same or error <message>
//   update                    -> error <message>, or the app is closed and opened again
// To download something it asks the app: get <url>. See http_get() for the answer.
// It ends when the app closes the connection.
#include <dirent.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "savedata.h"
#include "squads.h"
#include "tiny-json.h"
#include "update.h"

#ifndef ROOT
#define ROOT "" // the tests run in a folder of the PC
#endif
#define WORK   ROOT "/data/fcsquads"
#define MOUNT  WORK "/save"
#define PATH   512
#define PORT   12027
#define ARCHIVE "https://raw.githubusercontent.com/ferrets6/FC26-PS4-SquadUpdater/main/web/public/squads.json"
#define TITLE   "FCSQ00001"
#define CONTENT "IV0000-FCSQ00001_00-FCSQUADUPDATER00"
#ifndef RELEASE
#define RELEASE "https://api.github.com/repos/ferrets6/FC26-PS4-SquadUpdater/releases/latest"
#define PACKAGES "https://github.com/ferrets6/FC26-PS4-SquadUpdater/releases/download/"
#endif
#define MAX_DOWNLOAD (size_t)(32 << 20)
#define HEADER 0x8000 // the squads start well before this position of DATA
#define TAIL   45985  // what follows them: BNRY and zeros

static const struct {
	const char *id, *name, *title, *url;
} GAMES[] = { // the same as in squads.json
	{ "fc27", "FC 27", "CUSA57220", "https://eafc27.content.easports.com/fc/fltOnlineAssets/27A3C9F1-6B2E-4D7A-8C1F-2E9B5A4D6C7E/2027/" },
	{ "fc26", "FC 26", "CUSA52342", "https://eafc26.content.easports.com/fc/fltOnlineAssets/26E4D4D6-8DBB-4A9A-BD99-9C47D3AA341D/2026/" },
};

#define GAME_COUNT (int)(sizeof(GAMES) / sizeof(*GAMES))

static const uint8_t BNRY[] = "BNRY\0\0\0\2LTLE\1\1\3\0\0\0cds\1\0\0\0\0\1\3\0\0\0cds";
static uint8_t tail[TAIL];

static struct {
	int game;
	char user[9], name[40];
} saves[16];
static struct {
	int game;
	char loc[PATH / 2];
} squads[64];
static int save_count, squads_count;

static int client = -1;
static char problem[PATH]; // the last thing that went wrong

static void note(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	vsnprintf(problem, sizeof(problem), format, args);
	va_end(args);

	FILE *file = fopen(WORK "/log.txt", "a");
	if (file != NULL) {
		fprintf(file, "%s\n", problem);
		fclose(file);
	}
}

static void reply(const char *format, ...)
{
	char line[1024];
	va_list args;
	va_start(args, format);
	int n = vsnprintf(line, sizeof(line) - 1, format, args);
	va_end(args);
	if (n > (int)sizeof(line) - 2)
		n = sizeof(line) - 2;
	line[n++] = '\n';
	for (int done = 0; done < n; ) {
		int sent = send(client, line + done, n - done, MSG_NOSIGNAL);
		if (sent <= 0)
			return; // the app was closed: finish the work anyway
		done += sent;
	}
}

// Have the app download url into a buffer to release with munmap(*data, *size + 1); the byte
// after the content is zero. The app answers with pieces: an int32 with the size and the content,
// then 0 at the end or a negative error. Returns 200 or the error.
static int http_get(const char *url, uint8_t **data, size_t *size)
{
	reply("get\t%s", url);
	uint8_t *buf = mmap(NULL, MAX_DOWNLOAD + 1, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
	int32_t n;
	*size = 0;
	for (;;) {
		if (recv(client, &n, sizeof(n), MSG_WAITALL) != sizeof(n))
			n = -1;
		if (n <= 0)
			break;
		if (buf == MAP_FAILED || (size_t)n > MAX_DOWNLOAD - *size || recv(client, buf + *size, n, MSG_WAITALL) != n) {
			shutdown(client, SHUT_RDWR); // the rest cannot be understood any more
			n = -1;
			break;
		}
		*size += n;
	}
	if (buf == MAP_FAILED)
		return -1;
	if (n < 0 || *size == 0) {
		munmap(buf, MAX_DOWNLOAD + 1);
		return n < 0 ? n : -1;
	}
	// give back what was not used
	size_t used = (*size + 1 + 0x3FFF) & ~(size_t)0x3FFF;
	if (used < MAX_DOWNLOAD)
		munmap(buf + used, MAX_DOWNLOAD + 1 - used);
	*data = buf;
	return 200;
}

// ─── DATA files ──────────────────────────────────────────────────────────────

typedef struct {
	const uint8_t *data;
	size_t size;
} Part;

// Whether the file is made of exactly these parts
static bool same(const char *path, const Part *parts, int count)
{
	static uint8_t buf[0x10000];
	int fd = open(path, O_RDONLY);
	if (fd == -1)
		return false;
	bool ok = true;
	for (int i = 0; i < count && ok; i++)
		for (size_t done = 0; done < parts[i].size && ok; ) {
			size_t n = parts[i].size - done;
			if (n > sizeof(buf))
				n = sizeof(buf);
			ok = read(fd, buf, n) == (ssize_t)n && memcmp(buf, parts[i].data + done, n) == 0;
			done += n;
		}
	ok = ok && read(fd, buf, 1) == 0;
	close(fd);
	return ok;
}

static int put(const char *path, const Part *parts, int count)
{
	int fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0777);
	if (fd == -1)
		return -1;
	int ret = 0;
	for (int i = 0; i < count && ret == 0; i++)
		for (size_t done = 0; done < parts[i].size; ) {
			ssize_t n = write(fd, parts[i].data + done, parts[i].size - done);
			if (n <= 0) {
				ret = -2;
				break;
			}
			done += n;
		}
	if (fsync(fd) != 0 && ret == 0)
		ret = -3;
	if (close(fd) != 0 && ret == 0)
		ret = -4;
	return ret;
}

// ─── Saves ───────────────────────────────────────────────────────────────────

static int save_open(const char *image)
{
	static SaveData save; // too big for the stack
	memset(&save, 0, sizeof(save));
	return savedata_mount(&save, image, MOUNT);
}

// Write DATA inside the save, then open the save again to check it
static int save_write(const char *image, const Part *parts, int count)
{
	int ret = save_open(image);
	if (ret != 0)
		return ret;
	ret = put(MOUNT "/DATA", parts, count);
	if (savedata_umount(MOUNT) != 0)
		return -100;
	if (ret != 0)
		return ret - 100;
	if ( (ret = save_open(image)) != 0 )
		return ret;
	bool ok = same(MOUNT "/DATA", parts, count);
	if (savedata_umount(MOUNT) != 0)
		return -110;
	return ok ? 0 : -111;
}

static bool running(const char *title)
{
	DIR *dir = opendir(ROOT "/mnt/sandbox");
	if (dir == NULL)
		return true; // better not to touch the saves
	bool found = false;
	for (struct dirent *e; (e = readdir(dir)) != NULL; )
		found = found || strncmp(e->d_name, title, strlen(title)) == 0;
	closedir(dir);
	return found;
}

typedef enum { FAILED, SAME, DONE } Result;

static Result update(const char *image, const char *backup, const char *title, const uint8_t *db, size_t db_size)
{
	char path[PATH];
	mkdir(backup, 0777);
	snprintf(path, sizeof(path), "%s/DATA", backup);

	reply("step\t1");
	int ret = save_open(image);
	if (ret != 0) {
		note("The save cannot be opened (%d)", ret);
		return FAILED;
	}
	off_t size = file_getsize(MOUNT "/DATA");
	uint8_t *old = MAP_FAILED;
	if (size > HEADER && size < (32 << 20))
		old = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
	bool ok = old != MAP_FAILED && readfile(MOUNT "/DATA", old, size, 0) == size;
	if (savedata_umount(MOUNT) != 0)
		ok = false;

	Result result = FAILED;
	const Part original = { old, size };
	size_t start = ok ? squads_find(old, HEADER) : 0;
	size_t checksum = start != 0 ? squads_checksum(old, start) : 0;
	// bytes 8-20 of the squads tell their structure: another one would break the save
	if (checksum == 0 || start + db_size + TAIL != (size_t)size || memcmp(old + start + 8, db + 8, 12) != 0)
		note("These squads do not fit this save");
	else if (memcmp(old + start, db, db_size) == 0)
		result = SAME;
	else if (put(path, &original, 1) != 0 || !same(path, &original, 1))
		note("The backup failed, nothing was changed");
	else if (running(title))
		note("The game is open. Close it and try again");
	else {
		reply("step\t2");
		static uint8_t header[HEADER];
		memcpy(header, old, start);
		memset(header + checksum, 0, 4);
		const Part parts[] = { { header, start }, { db, db_size }, { tail, TAIL } };
		if ( (ret = save_write(image, parts, 3)) == 0 )
			result = DONE;
		else {
			int undo = save_write(image, &original, 1);
			note(undo == 0 ? "Writing failed (%d). The squads you had were put back"
				: "Writing failed (%d). Import the backup in /data/fcsquads with Apollo Save Tool", ret);
		}
	}
	if (old != MAP_FAILED)
		munmap(old, size);
	return result;
}

// ─── Games ───────────────────────────────────────────────────────────────────

// Copy src without the characters that would break a message
static void clean(char *dst, size_t size, const char *src)
{
	size_t n = 0;
	for (; *src != '\0' && n + 1 < size; src++)
		if ((uint8_t)*src >= ' ')
			dst[n++] = *src;
	dst[n] = '\0';
}

// Version of an installed game, from its param.sfo
static void game_version(const char *title, char version[8])
{
	char path[PATH];
	static uint8_t sfo[0x4000];
	version[0] = '\0';
	snprintf(path, sizeof(path), ROOT "/system_data/priv/appmeta/%s/param.sfo", title);
	ssize_t size = readfile(path, sfo, sizeof(sfo) - 1, 0);
	if (size < 20)
		return;
	sfo[size] = '\0';
	uint32_t keys, values, count;
	memcpy(&keys, sfo + 8, 4);
	memcpy(&values, sfo + 12, 4);
	memcpy(&count, sfo + 16, 4);
	for (uint32_t i = 0; i < count && 36 + i * 16 <= (size_t)size; i++) {
		uint16_t key;
		uint32_t value;
		memcpy(&key, sfo + 20 + i * 16, 2);
		memcpy(&value, sfo + 32 + i * 16, 4);
		if ((uint64_t)keys + key >= (size_t)size || (uint64_t)values + value >= (size_t)size)
			return;
		if (strcmp((char *)sfo + keys + key, "APP_VER") == 0) {
			clean(version, 8, (char *)sfo + values + value);
			if (version[0] == '0')
				memmove(version, version + 1, 7); // 01.04 -> 1.04
			return;
		}
	}
}

static void list_saves(void)
{
	save_count = 0;
	DIR *users = opendir(ROOT "/user/home");
	if (users == NULL)
		return;
	for (struct dirent *user; (user = readdir(users)) != NULL; ) {
		if (strlen(user->d_name) != 8)
			continue;
		char path[PATH], name[33] = "", version[8];
		snprintf(path, sizeof(path), ROOT "/user/home/%.8s/username.dat", user->d_name);
		if (readfile(path, (uint8_t *)name, sizeof(name) - 1, 0) <= 0)
			strcpy(name, user->d_name);
		clean(name, sizeof(name), name);

		for (int game = 0; game < GAME_COUNT; game++) {
			snprintf(path, sizeof(path), ROOT "/user/home/%.8s/savedata/%s", user->d_name, GAMES[game].title);
			DIR *dir = opendir(path);
			if (dir == NULL)
				continue;
			game_version(GAMES[game].title, version);
			for (struct dirent *e; (e = readdir(dir)) != NULL && save_count < 16; ) {
				// sdimg_Squads20261230145804
				const char *digits = e->d_name + 12;
				if (strncmp(e->d_name, "sdimg_Squads", 12) != 0 || strlen(digits) != 14 || strspn(digits, "0123456789") != 14)
					continue;
				saves[save_count].game = game;
				strcpy(saves[save_count].user, user->d_name);
				snprintf(saves[save_count].name, sizeof(saves->name), "Squads%.14s", digits);
				reply("save\t%d\t%s\t%s\t%s\t%.4s-%.2s-%.2s", game, GAMES[game].name, name, version, digits, digits + 4, digits + 6);
				save_count++;
			}
			closedir(dir);
		}
	}
	closedir(users);
}

// CDN paths end up in an address: accept only what they are made of
static bool valid_loc(const char *loc)
{
	return loc != NULL && strlen(loc) < sizeof(squads->loc) && strstr(loc, "/squads_") != NULL && strstr(loc, "..") == NULL
		&& loc[strspn(loc, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-./")] == '\0';
}

static void add_squads(int game, const char *loc, const json_t *archive, const json_t *teams, bool latest)
{
	if (squads_count == 64)
		return;
	// .../squads_20261215_598_1_113284575.bin
	char date[11], names[300] = "";
	const char *day = strstr(loc, "/squads_") + 8, *version = "";
	snprintf(date, sizeof(date), "%.4s-%.2s-%.2s", day, day + 4, day + 6);

	const json_t *patch = archive != NULL ? json_getProperty(archive, "patches") : NULL;
	for (patch = patch != NULL ? json_getChild(patch) : NULL; patch != NULL; patch = json_getSibling(patch)) {
		const char *from = json_getPropertyValue(patch, "date"), *v = json_getPropertyValue(patch, "version");
		if (from != NULL && v != NULL && strcmp(from, date) <= 0) {
			version = v;
			break;
		}
	}
	for (teams = teams != NULL ? json_getChild(teams) : NULL; teams != NULL; teams = json_getSibling(teams)) {
		size_t n = strlen(names);
		snprintf(names + n, sizeof(names) - n, "%s%s", n != 0 ? ", " : "", json_getValue(teams));
	}
	squads[squads_count].game = game;
	strcpy(squads[squads_count].loc, loc);
	squads_count++;
	reply("squads\t%d\t%s\t%s\t%d\t%s", game, date, version, latest, names);
}

// The latest squads from EA, then the older ones of the archive
static bool list_squads(int game, const json_t *archive)
{
	char url[PATH], loc[PATH / 2] = "";
	uint8_t *xml;
	size_t size;
	snprintf(url, sizeof(url), "%sfc/fclive/genxtitle/rosterupdate.xml", GAMES[game].url);
	int ret = http_get(url, &xml, &size);
	if (ret == 200) {
		if (squads_latest((const char *)xml, loc, sizeof(loc)) != 0 || !valid_loc(loc))
			loc[0] = '\0';
		munmap(xml, size + 1);
	}
	if (loc[0] == '\0')
		note("EA's servers did not answer (%#x)", ret);

	const json_t *list = archive != NULL ? json_getProperty(archive, "squads") : NULL;
	list = list != NULL ? json_getChild(list) : NULL;
	const json_t *known = NULL;
	for (const json_t *s = list; s != NULL; s = json_getSibling(s)) {
		const char *l = json_getPropertyValue(s, "loc");
		if (l != NULL && strcmp(l, loc) == 0)
			known = s;
	}
	int before = squads_count;
	if (loc[0] != '\0')
		add_squads(game, loc, archive, known != NULL ? json_getProperty(known, "newTeams") : NULL, true);
	for (const json_t *s = list; s != NULL; s = json_getSibling(s)) {
		const char *l = json_getPropertyValue(s, "loc");
		if (s != known && valid_loc(l))
			add_squads(game, l, archive, json_getProperty(s, "newTeams"), false);
	}
	return squads_count > before;
}

// ─── Updates of the app ──────────────────────────────────────────────────────

static char newest[8], package[PATH]; // version and address of the last release

// Look for a release with the package of the PS4. No answer is not a problem: there is always
// the next time.
static void find_update(void)
{
	uint8_t *text;
	size_t size;
	int major, minor;
	newest[0] = '\0';
	if (http_get(RELEASE, &text, &size) != 200)
		return;
	const char *tag = strstr((char *)text, "\"tag_name\"");
	const char *end = strstr((char *)text, "/FCSquadUpdater.pkg\"");
	const char *url = NULL;
	for (const char *p = (char *)text; end != NULL && (p = strstr(p, PACKAGES)) != NULL && p < end; p++)
		url = p;
	if (tag != NULL && url != NULL && sscanf(tag, "\"tag_name\" : \"v%2d.%2d", &major, &minor) == 2
			&& (size_t)(end - url) + 20 < sizeof(package) && memchr(url, '"', end - url) == NULL) {
		snprintf(newest, sizeof(newest), "%d.%02d", major, minor);
		snprintf(package, sizeof(package), "%.*s/FCSquadUpdater.pkg", (int)(end - url), url);
		reply("newest\t%s", newest);
	}
	munmap(text, size + 1);
}

static void wait_update(void)
{
	char version[8] = "";
	for (int i = 0; i < 60 && strcmp(version, newest) != 0; i++) {
		sleep(1);
		game_version(TITLE, version);
	}
	sleep(3);
}

static void upgrade(void)
{
	uint8_t *file;
	size_t size;
	int ret = newest[0] != '\0' ? http_get(package, &file, &size) : -1;
	if (ret != 200) {
		note("The new version could not be downloaded (%#x)", ret);
		reply("error\t%s", problem);
		return;
	}
	const Part part = { file, size };
	bool ok = size > 0x1000 && memcmp(file, "\x7F" "CNT", 4) == 0 && memcmp(file + 0x40, CONTENT, sizeof(CONTENT)) == 0;
	ok = ok && put(WORK "/update.pkg", &part, 1) == 0 && same(WORK "/update.pkg", &part, 1);
	munmap(file, size + 1);
	if (!ok) {
		note("The new version is damaged, or there is no space for it");
		reply("error\t%s", problem);
	}
	else if ( (ret = update_app(TITLE, "/user/data/fcsquads/update.pkg", wait_update)) != 0 )
		note("The new version could not be installed (%#x)", ret);
	unlink(WORK "/update.pkg");
}

static void list(void)
{
	static json_t pool[8192];
	uint8_t *text = NULL;
	size_t size;
	bool ok = true;

	find_update();
	list_saves();
	squads_count = 0;
	// without the archive there are still the latest squads
	const json_t *archive = NULL;
	int ret = save_count != 0 ? http_get(ARCHIVE, &text, &size) : 0;
	if (ret == 200)
		archive = json_create((char *)text, pool, sizeof(pool) / sizeof(*pool));
	else if (save_count != 0)
		note("The list of older squads is not available (%#x)", ret);

	for (int game = 0; game < GAME_COUNT; game++) {
		bool used = false;
		for (int i = 0; i < save_count; i++)
			used = used || saves[i].game == game;
		if (used && !list_squads(game, archive != NULL ? json_getProperty(archive, GAMES[game].id) : NULL))
			ok = false;
	}
	if (ret == 200)
		munmap(text, size + 1);
	if (ok)
		reply("ready");
	else
		reply("error\t%s", problem);
}

// Download squads and unpack them. Returns NULL on errors.
static uint8_t *download(int game, const char *loc, size_t *size)
{
	char url[PATH];
	uint8_t *file, *db = MAP_FAILED;
	size_t n;

	snprintf(url, sizeof(url), "%s%s", GAMES[game].url, loc);
	int ret = http_get(url, &file, &n);
	if (ret != 200) {
		note("The squads could not be downloaded (%#x)", ret);
		return NULL;
	}
	*size = squads_unpacked_size(file, n);
	if (*size != 0)
		db = mmap(NULL, *size, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
	if (db != MAP_FAILED && squads_unpack(file, n, db, *size) != 0) {
		munmap(db, *size);
		db = MAP_FAILED;
	}
	munmap(file, n + 1);
	if (db == MAP_FAILED) {
		note("The downloaded squads are damaged");
		return NULL;
	}
	return db;
}

static void install(int save, int choice)
{
	if (save < 0 || save >= save_count || choice < 0 || choice >= squads_count || saves[save].game != squads[choice].game) {
		reply("error\tUnknown save or squads");
		return;
	}
	int game = saves[save].game;
	const char *title = GAMES[game].title;
	char image[PATH], backup[PATH];
	size_t size;
	reply("step\t0");
	uint8_t *db = download(game, squads[choice].loc, &size);
	Result result = FAILED;
	if (db != NULL) {
		snprintf(image, sizeof(image), ROOT "/user/home/%s/savedata/%s/sdimg_%s", saves[save].user, title, saves[save].name);
		snprintf(backup, sizeof(backup), WORK "/backup/%s_%s_%s", saves[save].user, title, saves[save].name);
		result = update(image, backup, title, db, size);
		munmap(db, size);
	}
	if (result == FAILED)
		reply("error\t%s", problem);
	else
		reply(result == DONE ? "done" : "same");
}

// Obey the app until it closes the connection
static void obey(const char *line)
{
	int save, choice;
	if (strcmp(line, "list") == 0)
		list();
	else if (sscanf(line, "install %d %d", &save, &choice) == 2)
		install(save, choice);
	else if (strcmp(line, "update") == 0)
		upgrade();
}

static void serve(void)
{
	char line[100];
	size_t n = 0;
	for (char c; recv(client, &c, 1, 0) == 1; ) {
		if (c != '\n') {
			if (n + 1 < sizeof(line))
				line[n++] = c;
			continue;
		}
		line[n] = '\0';
		n = 0;
		obey(line);
	}
}

int main(void)
{
	setuid(0);
	mkdir(WORK, 0777);
	mkdir(WORK "/backup", 0777);
	mkdir(MOUNT, 0777);
	unlink(WORK "/log.txt");
	memcpy(tail, BNRY, sizeof(BNRY) - 1);

	struct sockaddr_in address = {0};
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // only this PS4
	address.sin_port = htons(PORT);
	int on = 1, server = socket(AF_INET, SOCK_STREAM, 0);
	setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
	if (server < 0 || bind(server, (struct sockaddr *)&address, sizeof(address)) != 0 || listen(server, 1) != 0) {
		note("the port is busy");
		if (server >= 0)
			close(server);
		return 1;
	}
	// never stay in memory without the app
	struct pollfd wait = { .fd = server, .events = POLLIN };
	if (poll(&wait, 1, 30000) == 1)
		client = accept(server, NULL, NULL);
	close(server);
	if (client < 0)
		return 1;

	int ret = savedata_maxver_init();
	if (ret != 0)
		reply("error\tThis PS4 does not let the app open saves (%d)", ret);
	else
		serve();
	close(client);
	return 0;
}
