// Draws the screens on a PC and checks the keys: ./preview title.ttf text.ttf folder
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui.h"

static uint32_t pixels[WIDTH * HEIGHT];
static Ui ui;

static uint8_t *load(const char *path)
{
	FILE *file = fopen(path, "rb");
	assert(file != NULL);
	uint8_t *data = malloc(4 << 20);
	assert(fread(data, 1, 4 << 20, file) > 0);
	fclose(file);
	return data;
}

static void tell(const char *lines)
{
	char copy[2000], *rest = copy;
	strcpy(copy, lines);
	for (char *line; (line = strsep(&rest, "\n")) != NULL; )
		if (*line != '\0')
			ui_message(&ui, line);
}

static void shot(const char *folder, const char *name)
{
	char path[500];
	ui_draw(&ui, pixels);
	ui_spin(&ui, pixels, 10);
	snprintf(path, sizeof(path), "%s/%s.ppm", folder, name);
	FILE *file = fopen(path, "wb");
	assert(file != NULL);
	fprintf(file, "P6 %d %d 255\n", WIDTH, HEIGHT);
	for (int i = 0; i < WIDTH * HEIGHT; i++)
		fwrite((uint8_t[]){ pixels[i] >> 16, pixels[i] >> 8, pixels[i] }, 1, 3, file);
	fclose(file);
}

int main(int argc, char **argv)
{
	assert(argc == 4 && ui_init(load(argv[1]), load(argv[2])));
	const char *out = argv[3];
	ui_clear(&ui);
	assert(ui_key(&ui, CROSS) == NOTHING);
	shot(out, "1loading");
	tell("save\t1\tFC 26\ttester\t1.25\t2026-06-03\nsave\t0\tFC 27\ttester\t1.04\t2026-12-30\n"
		"squads\t0\t2026-12-15\t1.12\t1\tOlympique de Marseille Classic\nsquads\t0\t2026-11-03\t1.07\t0\t\n"
		"squads\t1\t2026-07-23\t1.25\t1\tCuraçao\nready");
	assert(ui.view == LIST && ui.save == 1 && ui.choice == 0);
	shot(out, "2list");
	assert(ui_key(&ui, CROSS) == NOTHING && ui.view == CONFIRM);
	shot(out, "3confirm");
	ui_key(&ui, CIRCLE);
	ui_key(&ui, DOWN);
	ui_key(&ui, DOWN);
	assert(ui.choice == 1); // never the squads of another game
	ui_key(&ui, L1);
	assert(ui.save == 0 && ui.choice == 2 && !ui_warns(&ui, 2));
	shot(out, "2other");
	ui_key(&ui, LEFT);
	assert(ui_key(&ui, CIRCLE) == NOTHING && ui.quitting);
	shot(out, "3quit");
	assert(ui_key(&ui, CIRCLE) == NOTHING && !ui.quitting);
	ui_key(&ui, CIRCLE);
	assert(ui_key(&ui, CROSS) == QUIT);
	ui.quitting = false;
	ui_key(&ui, DOWN);
	assert(ui_key(&ui, CROSS) == INSTALL && ui.view == INSTALLING);
	tell("step\t1");
	assert(ui_key(&ui, SQUARE) == NOTHING && ui_key(&ui, CIRCLE) == NOTHING && !ui.quitting);
	shot(out, "4installing");
	tell("done");
	shot(out, "5done");
	ui_key(&ui, CROSS);
	assert(ui.view == LIST);
	for (int i = 0; i < 9; i++)
		tell("squads\t0\t2026-10-07\t1.05\t0\tSome Team, Another Team, One More Team With a Long Name");
	for (int i = 0; i < 20; i++)
		ui_key(&ui, DOWN);
	shot(out, "6long");
	ui_clear(&ui);
	tell("newest\t1.00\nsave\t0\tFC 27\ttester\t1.04\t2026-12-30\nsquads\t0\t2026-12-15\t1.12\t1\t\nready");
	assert(ui.view == LIST); // it is this version
	tell("newest\t1.12\nready");
	assert(ui.view == UPDATE);
	shot(out, "9update");
	assert(ui_key(&ui, CIRCLE) == NOTHING && ui.view == LIST);
	ui_clear(&ui);
	tell("newest\t1.12\nready");
	assert(ui.view == LIST); // do not insist
	ui.update_refused = false;
	tell("ready");
	assert(ui_key(&ui, CROSS) == UPGRADE && ui.view == UPDATING && ui_key(&ui, CIRCLE) == NOTHING);
	shot(out, "9updating");
	tell("error\tThe game is open. Close it and try again");
	assert(ui.view == FAILED && ui_key(&ui, CROSS) == REFRESH);
	shot(out, "7failed");
	ui.view = NO_LOADER;
	shot(out, "8loader");
	puts("ok");
	return 0;
}
