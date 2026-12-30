// The PS4 app: screen, controller and connection to the engine, which does the real work
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <orbis/libkernel.h>
#include <orbis/Pad.h>
#include <orbis/SystemService.h>
#include <orbis/UserService.h>
#include <orbis/VideoOut.h>

#include "http.h"
#include "ui.h"

#define ENGINE_PORT 12027
#define LOADER_PORT 9090   // GoldHEN's BinLoader
#define BUFFER      0x800000 // more than a 1920x1080 screen
// the toolchain has the values of Linux
#define PS4_DONTWAIT 0x80
#define PS4_NOSIGNAL 0x20000

static Ui ui;

// ─── Files ───────────────────────────────────────────────────────────────────

static uint8_t *load(const char *path, size_t *size)
{
	FILE *file = fopen(path, "rb");
	if (file == NULL)
		return NULL;
	fseek(file, 0, SEEK_END);
	*size = ftell(file);
	rewind(file);
	uint8_t *data = malloc(*size);
	if (data != NULL && fread(data, 1, *size, file) != *size) {
		free(data);
		data = NULL;
	}
	fclose(file);
	return data;
}

// ─── Engine ──────────────────────────────────────────────────────────────────

static uint8_t *engine;
static size_t engine_size;
static int engine_socket = -1;
static int wait_frames; // how long to wait for the engine to start

static int connect_to(int port)
{
	struct sockaddr_in address = {0};
	address.sin_len = sizeof(address);
	address.sin_family = AF_INET;
	address.sin_port = htons(port);
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	int s = socket(AF_INET, SOCK_STREAM, 0);
	if (s >= 0 && connect(s, (struct sockaddr *)&address, sizeof(address)) != 0) {
		close(s);
		return -1;
	}
	return s;
}

static bool send_all(int s, const void *data, size_t size)
{
	for (size_t done = 0; done < size; ) {
		ssize_t n = send(s, (const uint8_t *)data + done, size - done, PS4_NOSIGNAL);
		if (n <= 0)
			return false;
		done += n;
	}
	return true;
}

static void disconnect(void)
{
	if (engine_socket >= 0)
		close(engine_socket);
	engine_socket = -1;
}

// Downloads happen here because the engine lives in a system process that is never restarted,
// where the PS4's network library stops working after about ten runs
static bool send_piece(const void *data, size_t size)
{
	int32_t n = size;
	return send_all(engine_socket, &n, sizeof(n)) && send_all(engine_socket, data, size);
}

static void *download(void *url)
{
	int32_t result = http_get(url, send_piece);
	char line[80];
	snprintf(line, sizeof(line), "[fcsquads] download: %#x\n", result);
	sceKernelDebugOutText(0, line);
	send_all(engine_socket, &result, sizeof(result));
	return NULL;
}

static void start_download(const char *address)
{
	static char url[600];
	OrbisPthread thread;
	snprintf(url, sizeof(url), "%s", address);
	if (scePthreadCreate(&thread, NULL, download, url, "download") != 0)
		download(url);
	else
		scePthreadDetach(thread);
}

static void fail(const char *message)
{
	disconnect();
	wait_frames = 0;
	snprintf(ui.message, sizeof(ui.message), "%s", message);
	ui.view = FAILED;
}

// Read the list again, starting the engine if it is not there
static void refresh(void)
{
	ui_clear(&ui);
	if (engine_socket >= 0 && send_all(engine_socket, "list\n", 5))
		return;
	disconnect();
	int loader = connect_to(LOADER_PORT);
	if (loader < 0) {
		ui.view = NO_LOADER;
		return;
	}
	bool sent = send_all(loader, engine, engine_size);
	close(loader);
	if (sent)
		wait_frames = 20 * 60;
	else
		fail("The BinLoader refused the app");
}

static void command(const char *line)
{
	if (engine_socket < 0 || !send_all(engine_socket, line, strlen(line)))
		fail("The connection was lost, nothing was changed");
}

static void install(void)
{
	char line[40];
	snprintf(line, sizeof(line), "install %d %d\n", ui.save, ui.choice);
	command(line);
}

// Returns whether something changed on the screen
static bool listen_to_engine(void)
{
	static char line[1100];
	static size_t length;

	if (wait_frames > 0) {
		if (--wait_frames == 0) {
			fail("The app could not get the permissions to open the saves");
			return true;
		}
		if (wait_frames % 30 != 0 || (engine_socket = connect_to(ENGINE_PORT)) < 0)
			return false;
		wait_frames = 0;
		length = 0;
		send_all(engine_socket, "list\n", 5);
	}
	if (engine_socket < 0)
		return false;

	char data[2048];
	ssize_t n = recv(engine_socket, data, sizeof(data), PS4_DONTWAIT);
	if (n < 0)
		return false; // nothing new
	if (n == 0) {
		// it stopped: a problem only if we were waiting for it
		disconnect();
		if (ui.view == LOADING || ui.view == INSTALLING || ui.view == UPDATING)
			fail("The app stopped while working. The backup is in /data/fcsquads");
		return true;
	}
	for (ssize_t i = 0; i < n; i++) {
		if (data[i] == '\n') {
			line[length] = '\0';
			length = 0;
			if (strncmp(line, "get\t", 4) == 0)
				start_download(line + 4);
			else
				ui_message(&ui, line);
		}
		else if (length + 1 < sizeof(line))
			line[length++] = data[i];
	}
	return true;
}

// ─── Screen ──────────────────────────────────────────────────────────────────

static int video;
static uint32_t *buffers[2];
static OrbisKernelEqueue flips;

static bool screen_init(void)
{
	off_t offset;
	void *memory = NULL;
	OrbisVideoOutBufferAttribute attribute;

	video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
	if (video < 0 || sceKernelCreateEqueue(&flips, "flips") < 0)
		return false;
	sceVideoOutAddFlipEvent(flips, video, 0);
	if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), 2 * BUFFER, 0x200000, 3, &offset) < 0
			|| sceKernelMapDirectMemory(&memory, 2 * BUFFER, 0x33, 0, offset, 0x200000) < 0)
		return false;
	buffers[0] = memory;
	buffers[1] = buffers[0] + BUFFER / 4;
	sceVideoOutSetBufferAttribute(&attribute, 0x80000000, 1, 0, WIDTH, HEIGHT, WIDTH);
	if (sceVideoOutRegisterBuffers(video, 0, (void **)buffers, 2, &attribute) != 0)
		return false;
	sceVideoOutSetFlipRate(video, 0);
	return true;
}

static void screen_show(int frame)
{
	sceVideoOutSubmitFlip(video, frame % 2, ORBIS_VIDEO_OUT_FLIP_VSYNC, frame);
	for (;;) {
		OrbisVideoOutFlipStatus status;
		OrbisKernelEvent event;
		int count;
		sceVideoOutGetFlipStatus(video, &status);
		if (status.flipArg == frame || sceKernelWaitEqueue(flips, &event, 1, &count, 0) != 0)
			break;
	}
}

// ─── Controller ──────────────────────────────────────────────────────────────

static bool read_keys(int pad)
{
	static const struct { uint32_t button; Key key; } keys[] = {
		{ ORBIS_PAD_BUTTON_UP, UP }, { ORBIS_PAD_BUTTON_DOWN, DOWN }, { ORBIS_PAD_BUTTON_LEFT, LEFT }, { ORBIS_PAD_BUTTON_RIGHT, RIGHT },
		{ ORBIS_PAD_BUTTON_CROSS, CROSS }, { ORBIS_PAD_BUTTON_CIRCLE, CIRCLE }, { ORBIS_PAD_BUTTON_SQUARE, SQUARE },
		{ ORBIS_PAD_BUTTON_L1, L1 }, { ORBIS_PAD_BUTTON_R1, R1 },
	};
	static uint32_t before = ~0u; // the button that opened the app does not count
	OrbisPadData data = {0};
	if (scePadReadState(pad, &data) != 0 || !data.connected)
		return false;
	uint32_t now = data.buttons;
	now |= data.leftStick.y < 50 ? ORBIS_PAD_BUTTON_UP : data.leftStick.y > 205 ? ORBIS_PAD_BUTTON_DOWN : 0;
	now |= data.leftStick.x < 50 ? ORBIS_PAD_BUTTON_LEFT : data.leftStick.x > 205 ? ORBIS_PAD_BUTTON_RIGHT : 0;
	uint32_t pressed = now & ~before;
	before = now;

	bool changed = false;
	for (size_t i = 0; i < sizeof(keys) / sizeof(*keys); i++)
		if (pressed & keys[i].button) {
			Action action = ui_key(&ui, keys[i].key);
			if (action == REFRESH)
				refresh();
			else if (action == INSTALL)
				install();
			else if (action == UPGRADE)
				command("update\n");
			else if (action == QUIT) {
				disconnect(); // the engine ends too
				sceSystemServiceLoadExec("exit", NULL);
			}
			changed = true;
		}
	return changed;
}

int main(void)
{
	size_t size;
	uint8_t *title = load("/app0/assets/title.ttf", &size), *text = load("/app0/assets/text.ttf", &size);
	uint32_t *drawing = malloc(WIDTH * HEIGHT * 4);
	engine = load("/app0/assets/engine.elf", &engine_size);

	OrbisUserServiceInitializeParams param = { .priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST };
	int user = -1;
	sceUserServiceInitialize(&param);
	sceUserServiceGetInitialUser(&user);
	scePadInit();
	int pad = scePadOpen(user, 0, 0, NULL);

	if (title == NULL || text == NULL || engine == NULL || drawing == NULL || !ui_init(title, text) || !screen_init())
		return 1;
	sceSystemServiceHideSplashScreen();

	bool changed = true;
	for (int frame = 0; ; frame++) {
		// show the first screen before the connection, which may take a moment
		if (frame == 2)
			refresh();
		changed = read_keys(pad) || changed;
		changed = listen_to_engine() || changed || frame == 2;
		if (changed)
			ui_draw(&ui, drawing);
		changed = false;
		memcpy(buffers[frame % 2], drawing, WIDTH * HEIGHT * 4);
		ui_spin(&ui, buffers[frame % 2], frame);
		screen_show(frame);
	}
}
