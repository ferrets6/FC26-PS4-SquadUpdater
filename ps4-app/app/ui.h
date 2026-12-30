// The screens of the app: they only know memory, so preview.c can draw them on a PC too.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define WIDTH  1920
#define HEIGHT 1080
#ifndef VERSION
#define VERSION "1.00"
#endif

typedef enum { LOADING, LIST, CONFIRM, INSTALLING, DONE, SAME, FAILED, NO_LOADER, UPDATE, UPDATING } View;
typedef enum { UP, DOWN, LEFT, RIGHT, CROSS, CIRCLE, SQUARE, L1, R1 } Key;
typedef enum { NOTHING, REFRESH, INSTALL, UPGRADE, QUIT } Action;

typedef struct {
	View view;
	bool quitting; // asking whether to close the app
	struct { int game; char name[12], user[33], version[8], date[11]; } saves[16];
	struct { int game; char date[11], version[8], teams[300]; bool latest; } squads[64];
	int save_count, squads_count;
	int save, choice; // selected ones
	int step;
	char newest[8]; // version of the app
	bool update_refused;
	char message[300];
} Ui;

// Load the fonts (the content of two .ttf files)
bool ui_init(const uint8_t *title_font, const uint8_t *text_font);

void ui_clear(Ui *ui);              // back to LOADING, before asking for the list
void ui_message(Ui *ui, char *line); // a line from the engine
Action ui_key(Ui *ui, Key key);
bool ui_warns(const Ui *ui, int squads); // whether they have teams this game may not know

void ui_draw(const Ui *ui, uint32_t *pixels);
void ui_spin(const Ui *ui, uint32_t *pixels, int frame); // the moving part, over ui_draw()
