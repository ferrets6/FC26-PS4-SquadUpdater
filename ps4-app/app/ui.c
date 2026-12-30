#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma clang diagnostic ignored "-Wunused-function"
#include "stb_truetype.h"
#include "ui.h"

// ─── Behaviour ───────────────────────────────────────────────────────────────

static bool older(const char *a, const char *b)
{
	int a1 = 0, a2 = 0, b1 = 0, b2 = 0;
	if (sscanf(a, "%d.%d", &a1, &a2) != 2 || sscanf(b, "%d.%d", &b1, &b2) != 2)
		return false;
	return a1 < b1 || (a1 == b1 && a2 < b2);
}

bool ui_warns(const Ui *ui, int squads)
{
	return ui->squads[squads].teams[0] != '\0' && older(ui->saves[ui->save].version, ui->squads[squads].version);
}

// Move the choice to another release of the same game
static void move(Ui *ui, int step)
{
	for (int i = ui->choice + step; i >= 0 && i < ui->squads_count; i += step)
		if (ui->squads[i].game == ui->saves[ui->save].game) {
			ui->choice = i;
			return;
		}
}

static void select_save(Ui *ui, int save)
{
	ui->save = save;
	ui->choice = -1;
	move(ui, 1);
}

void ui_clear(Ui *ui)
{
	bool refused = ui->update_refused;
	memset(ui, 0, sizeof(*ui));
	ui->update_refused = refused;
}

void ui_message(Ui *ui, char *line)
{
	char *field[8] = {0};
	int n = 0;
	for (char *p = line; p != NULL && n < 7; )
		field[n++] = strsep(&p, "\t");
	#define COPY(to, from) snprintf(to, sizeof(to), "%s", from)

	if (strcmp(field[0], "save") == 0 && n == 6 && ui->save_count < 16) {
		int i = ui->save_count++;
		ui->saves[i].game = atoi(field[1]);
		COPY(ui->saves[i].name, field[2]);
		COPY(ui->saves[i].user, field[3]);
		COPY(ui->saves[i].version, field[4]);
		COPY(ui->saves[i].date, field[5]);
	}
	else if (strcmp(field[0], "squads") == 0 && n == 6 && ui->squads_count < 64) {
		int i = ui->squads_count++;
		ui->squads[i].game = atoi(field[1]);
		COPY(ui->squads[i].date, field[2]);
		COPY(ui->squads[i].version, field[3]);
		ui->squads[i].latest = field[4][0] == '1';
		COPY(ui->squads[i].teams, field[5]);
	}
	else if (strcmp(field[0], "newest") == 0 && n == 2)
		COPY(ui->newest, field[1]);
	else if (strcmp(field[0], "ready") == 0) {
		// start from the newest save
		int newest = 0;
		for (int i = 1; i < ui->save_count; i++)
			if (strcmp(ui->saves[i].date, ui->saves[newest].date) > 0)
				newest = i;
		if (ui->save_count != 0)
			select_save(ui, newest);
		ui->view = older(VERSION, ui->newest) && !ui->update_refused ? UPDATE : LIST;
	}
	else if (strcmp(field[0], "step") == 0 && n == 2)
		ui->step = atoi(field[1]);
	else if (strcmp(field[0], "done") == 0)
		ui->view = DONE;
	else if (strcmp(field[0], "same") == 0)
		ui->view = SAME;
	else if (strcmp(field[0], "error") == 0 && n == 2) {
		COPY(ui->message, field[1]);
		ui->view = FAILED;
	}
}

Action ui_key(Ui *ui, Key key)
{
	if (ui->quitting) {
		if (key == CROSS)
			return QUIT;
		if (key == CIRCLE)
			ui->quitting = false;
		return NOTHING;
	}
	if (key == CIRCLE && (ui->view == LIST || ui->view == FAILED || ui->view == NO_LOADER)) {
		ui->quitting = true;
		return NOTHING;
	}
	bool back = key == LEFT || key == L1, next = key == RIGHT || key == R1;
	switch (ui->view) {
		case LIST:
			if (key == SQUARE || (key == CROSS && ui->save_count == 0))
				return REFRESH;
			if (ui->save_count == 0)
				return NOTHING;
			if (key == UP || key == DOWN)
				move(ui, key == UP ? -1 : 1);
			else if (back || next)
				select_save(ui, (ui->save + (back ? ui->save_count - 1 : 1)) % ui->save_count);
			else if (key == CROSS && ui->choice >= 0) {
				if (ui_warns(ui, ui->choice)) {
					ui->view = CONFIRM;
					return NOTHING;
				}
				ui->step = 0;
				ui->view = INSTALLING;
				return INSTALL;
			}
			return NOTHING;
		case CONFIRM:
			if (key == CROSS) {
				ui->step = 0;
				ui->view = INSTALLING;
				return INSTALL;
			}
			if (key == CIRCLE)
				ui->view = LIST;
			return NOTHING;
		case UPDATE:
			if (key == CROSS) {
				ui->view = UPDATING;
				return UPGRADE;
			}
			if (key == CIRCLE) {
				ui->update_refused = true; // until the app is opened again
				ui->view = LIST;
			}
			return NOTHING;
		case DONE:
		case SAME:
			if (key == CROSS || key == CIRCLE)
				ui->view = LIST;
			return NOTHING;
		case FAILED:
		case NO_LOADER:
			return key == CROSS || key == SQUARE ? REFRESH : NOTHING;
		default:
			return NOTHING; // busy
	}
}

// ─── Drawing ─────────────────────────────────────────────────────────────────

enum {
	BG = 0x111713, INK = 0xEEF4EF, SOFT = 0xA3B3A9, LINE = 0x2C3830, PICK = 0x1B2C21, WARN = 0xFFB866,
	GRASS = 0x1E7B43, STRIPE = 0x1A6F3C, DEEP = 0x0C3A20, GO = 0xFFDF3D, DARK = 0x10201A, PALE = 0xC9E2D1, WHITE = 0xFFFFFF,
};

static uint32_t *px;
static stbtt_fontinfo fonts[2];
enum { TITLE, TEXT };

bool ui_init(const uint8_t *title_font, const uint8_t *text_font)
{
	return stbtt_InitFont(&fonts[TITLE], title_font, 0) && stbtt_InitFont(&fonts[TEXT], text_font, 0);
}

static void blend(int x, int y, uint32_t color, float alpha)
{
	if (x < 0 || y < 0 || x >= WIDTH || y >= HEIGHT || alpha <= 0)
		return;
	uint32_t *p = &px[y * WIDTH + x], out = 0xFF;
	int a = alpha >= 1 ? 256 : (int)(alpha * 256);
	for (int shift = 16; shift >= 0; shift -= 8) {
		int from = *p >> shift & 255, to = color >> shift & 255;
		out = out << 8 | (from + ((to - from) * a >> 8));
	}
	*p = out;
}

static void rect(int x, int y, int w, int h, uint32_t color)
{
	for (int j = y < 0 ? 0 : y; j < y + h && j < HEIGHT; j++)
		for (int i = x < 0 ? 0 : x; i < x + w && i < WIDTH; i++)
			px[j * WIDTH + i] = 0xFF000000 | color;
}

static void round_rect(int x, int y, int w, int h, float r, uint32_t color)
{
	for (int j = 0; j < h; j++)
		for (int i = 0; i < w; i++) {
			float dx = fmaxf(fabsf(i + .5f - w / 2.f) - (w / 2.f - r), 0), dy = fmaxf(fabsf(j + .5f - h / 2.f) - (h / 2.f - r), 0);
			blend(x + i, y + j, color, r - sqrtf(dx * dx + dy * dy) + .5f);
		}
}

// Part of a circle outline: angles in turns, clockwise from the top
static void ring(float cx, float cy, float r, float stroke, uint32_t color, float alpha, float from, float to)
{
	for (int y = cy - r - stroke; y <= cy + r + stroke; y++)
		for (int x = cx - r - stroke; x <= cx + r + stroke; x++) {
			float dx = x + .5f - cx, dy = y + .5f - cy;
			float cover = stroke / 2 - fabsf(sqrtf(dx * dx + dy * dy) - r) + .5f;
			if (cover <= 0)
				continue;
			float turn = atan2f(dx, -dy) / 6.2831853f;
			turn -= floorf(turn);
			if ((turn >= from && turn <= to) || (turn + 1 >= from && turn + 1 <= to))
				blend(x, y, color, fminf(cover, 1) * alpha);
		}
}

static void disc(float cx, float cy, float r, uint32_t color)
{
	round_rect(cx - r, cy - r, 2 * r, 2 * r, r, color);
}

static void stroke(float x1, float y1, float x2, float y2, float width, uint32_t color)
{
	float dx = x2 - x1, dy = y2 - y1, length = dx * dx + dy * dy;
	for (int y = fminf(y1, y2) - width; y <= fmaxf(y1, y2) + width; y++)
		for (int x = fminf(x1, x2) - width; x <= fmaxf(x1, x2) + width; x++) {
			float ax = x + .5f - x1, ay = y + .5f - y1, t = fmaxf(0, fminf(1, (ax * dx + ay * dy) / length));
			blend(x, y, color, width / 2 - hypotf(ax - t * dx, ay - t * dy) + .5f);
		}
}

static void shirt(float cx, float cy, float scale, uint32_t color)
{
	static const float p[][2] = {
		{-9,-15}, {-24,-7}, {-19,5}, {-13,2}, {-13,18}, {13,18}, {13,2}, {19,5}, {24,-7}, {9,-15}, {5,-12.4}, {0,-11.5}, {-5,-12.4},
	};
	enum { N = sizeof(p) / sizeof(*p), SUB = 4 };
	for (int y = cy - 16 * scale; y <= cy + 19 * scale; y++)
		for (int x = cx - 25 * scale; x <= cx + 25 * scale; x++) {
			int in = 0;
			for (int s = 0; s < SUB * SUB; s++) {
				float u = (x + (s % SUB + .5f) / SUB - cx) / scale, v = (y + (s / SUB + .5f) / SUB - cy) / scale;
				bool inside = false;
				for (int i = 0, j = N - 1; i < N; j = i++)
					if ((p[i][1] > v) != (p[j][1] > v) && u < (p[j][0] - p[i][0]) * (v - p[i][1]) / (p[j][1] - p[i][1]) + p[i][0])
						inside = !inside;
				in += inside;
			}
			blend(x, y, color, in / (float)(SUB * SUB));
		}
}

static int next_char(const char **s)
{
	const uint8_t *p = (const uint8_t *)*s;
	int c = *p++, more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
	if (more != 0)
		c &= 0x3F >> more;
	for (; more > 0 && (*p & 0xC0) == 0x80; more--)
		c = c << 6 | (*p++ & 0x3F);
	*s = (const char *)p;
	return c;
}

// Write the first n bytes of s on a baseline. Returns the width; color -1 only measures.
static int write_n(int font, float size, int x, int y, int64_t color, const char *s, size_t n)
{
	const stbtt_fontinfo *f = &fonts[font];
	float scale = stbtt_ScaleForMappingEmToPixels(f, size), at = x;
	for (const char *end = s + n; s < end; ) {
		int c = next_char(&s), advance, bearing, w, h, left, top;
		stbtt_GetCodepointHMetrics(f, c, &advance, &bearing);
		if (color >= 0) {
			uint8_t *glyph = stbtt_GetCodepointBitmapSubpixel(f, scale, scale, at - floorf(at), 0, c, &w, &h, &left, &top);
			for (int i = 0; glyph != NULL && i < w * h; i++)
				if (glyph[i] != 0)
					blend((int)floorf(at) + left + i % w, y + top + i / w, color, glyph[i] / 255.f);
			stbtt_FreeBitmap(glyph, NULL);
		}
		at += advance * scale;
	}
	return at - x + .5f;
}

static int text(int font, float size, int x, int y, int64_t color, const char *s)
{
	return write_n(font, size, x, y, color, s, strlen(s));
}

// Write on as many lines as needed. Returns the baseline after the last one.
static int paragraph(int font, float size, int x, int y, int width, int64_t color, const char *s)
{
	while (*s != '\0') {
		size_t fit = 0;
		for (size_t i = 1; ; i++)
			if (s[i] == ' ' || s[i] == '\0') {
				if (fit != 0 && write_n(font, size, 0, 0, -1, s, i) > width)
					break;
				fit = i;
				if (s[i] == '\0')
					break;
			}
		write_n(font, size, x, y, color, s, fit);
		y += size * 1.35f;
		s += fit + (s[fit] == ' ');
	}
	return y;
}

// A button of the controller followed by what it does. Returns the position after it.
static int hint(Key key, int x, int y, uint32_t color, float size, int font, const char *label)
{
	float r = size * .62f, cx = x + r, cy = y - size * .33f, d = r * .42f;
	ring(cx, cy, r, 2.5f, color, 1, 0, 1);
	if (key == CROSS) {
		stroke(cx - d, cy - d, cx + d, cy + d, 3, color);
		stroke(cx - d, cy + d, cx + d, cy - d, 3, color);
	}
	else if (key == CIRCLE)
		ring(cx, cy, d * 1.15f, 3, color, 1, 0, 1);
	else if (key == SQUARE)
		for (int i = 0; i < 4; i++)
			stroke(cx + (i % 3 ? d : -d), cy + (i / 2 ? d : -d), cx + (i < 2 ? d : -d), cy + (i % 3 ? d : -d), 3, color);
	x += 2 * r + size * .45f;
	return x + text(font, size, x, y, color, label);
}

static const char *long_date(const char *iso)
{
	static const char *months[] = { "January", "February", "March", "April", "May", "June", "July", "August",
		"September", "October", "November", "December" };
	static char out[32];
	int y, m, d;
	if (sscanf(iso, "%d-%d-%d", &y, &m, &d) != 3 || m < 1 || m > 12)
		return iso;
	snprintf(out, sizeof(out), "%d %s %d", d, months[m - 1], y);
	return out;
}

enum { SIDE = 730, X = SIDE + 72, W = WIDTH - 96 - X, BOX = 740, FIRST = 300, LAST = 900 };

static void draw_side(const Ui *ui)
{
	const float k = SIDE / 380.f;
	#define K(v) (int)((v) * k + .5f)
	for (int y = 0; y < BOX; y += K(80)) {
		rect(0, y, SIDE, K(40), STRIPE);
		rect(0, y + K(40), SIDE, K(40), GRASS);
	}
	static const float lines[][4] = { // x, y, width, height
		{24,24,332,3}, {24,24,3,500}, {353,24,3,500}, {104,24,3,88}, {273,24,3,88}, {104,109,172,3},
		{146,24,3,32}, {231,24,3,32}, {146,53,88,3}, {24,354,332,3},
	};
	for (size_t i = 0; i < sizeof(lines) / sizeof(*lines); i++)
		rect(K(lines[i][0]), K(lines[i][1]), K(lines[i][2]), K(lines[i][3]), 0xC3DDCC);
	ring(190 * k, 356 * k, 52 * k, 3 * k, 0xC3DDCC, 1, 0, 1);
	ring(190 * k, 84 * k, 45 * k, 3 * k, 0xC3DDCC, 1, .351f, .649f);

	static const int team[][2] = { {190,60}, {64,160}, {148,146}, {232,146}, {316,160}, {106,236}, {190,222}, {274,236},
		{80,312}, {190,300}, {300,312} };
	for (int i = 0; i < 11; i++) {
		shirt((team[i][0] + 4) * k, (team[i][1] + 4) * k, k, DEEP);
		shirt(team[i][0] * k, team[i][1] * k, k, i == 0 ? GO : WHITE);
	}

	rect(0, BOX, SIDE, HEIGHT - BOX, DEEP);
	text(TITLE, 34, 96, BOX + 60, WHITE, ui->save_count > 1 ? "Which game?" : "Your save");
	if (ui->save_count == 0) {
		text(TEXT, 30, 96, BOX + 118, PALE, ui->view == LOADING ? "Looking for it" : "None found");
		return;
	}

	// a tab for every save, two at a time
	int shown = ui->save_count > 1 ? 2 : 1, first = ui->save / 2 * 2;
	if (first + shown > ui->save_count)
		first = ui->save_count - shown;
	int width = (SIDE - 2 * 96 - (shown - 1) * 18) / shown;
	for (int i = first; i < first + shown; i++) {
		bool on = i == ui->save;
		int x = 96 + (i - first) * (width + 18), y = BOX + 88;
		uint32_t soft = on ? DARK : PALE;
		char line[60];
		round_rect(x, y, width, 164, 14, on ? GO : GRASS);
		text(TITLE, 54, x + 24, y + 62, on ? DARK : WHITE, ui->saves[i].name);
		text(TEXT, 26, x + 24, y + 102, soft, ui->saves[i].user);
		snprintf(line, sizeof(line), "%s", long_date(ui->saves[i].date));
		text(TEXT, 24, x + 24, y + 138, soft, line);
	}
	if (ui->save_count > 1 && (ui->view == LIST || ui->view == CONFIRM)) {
		static const char *names[] = { "L1", "R1" };
		for (int i = 0; i < 2; i++) {
			int x = i == 0 ? 24 : SIDE - 24 - 60;
			round_rect(x, BOX + 146, 60, 44, 10, WHITE);
			text(TITLE, 28, x + 30 - text(TITLE, 28, 0, 0, -1, names[i]) / 2, BOX + 178, DEEP, names[i]);
		}
	}
	if (ui->save_count > 2) {
		char line[40];
		snprintf(line, sizeof(line), "%d of %d", ui->save + 1, ui->save_count);
		text(TEXT, 26, SIDE - 96 - text(TEXT, 26, 0, 0, -1, line), BOX + 60, PALE, line);
	}
}

// Draw a release (or only measure it). Returns its height.
static int row(const Ui *ui, int i, int y, bool draw)
{
	char line[500];
	int at = y + 54, height = 112;
	bool selected = i == ui->choice, warns = ui_warns(ui, i);
	if (ui->squads[i].teams[0] != '\0') {
		snprintf(line, sizeof(line), warns ? "Adds %s. Your game is %s, so it may have no name, crest or kits." : "Adds %s.",
			ui->squads[i].teams, ui->saves[ui->save].version);
		height = paragraph(TEXT, 26, 0, 124, W - 128, -1, line) - 8;
	}
	if (!draw)
		return height;
	if (selected)
		round_rect(X, y, W, height, 16, PICK);
	else
		rect(X, y + height - 1, W, 2, LINE);
	disc(X + 46, y + 42, 16, selected ? GO : LINE);
	disc(X + 46, y + 42, 12, selected ? PICK : BG);
	if (selected)
		disc(X + 46, y + 42, 8, GO);
	text(TITLE, 38, X + 92, at, INK, long_date(ui->squads[i].date));
	if (ui->squads[i].latest)
		text(TEXT, 28, X + W - 28 - text(TEXT, 28, 0, 0, -1, "Latest"), at, SOFT, "Latest");
	if (ui->squads[i].version[0] != '\0') {
		char version[60];
		snprintf(version, sizeof(version), "Released for game version %s", ui->squads[i].version);
		text(TEXT, 26, X + 92, y + 90, SOFT, version);
	}
	if (ui->squads[i].teams[0] != '\0')
		paragraph(TEXT, 26, X + 92, y + 124, W - 128, warns ? WARN : SOFT, line);
	return height;
}

static void draw_list(const Ui *ui)
{
	// skip the first ones when the selected one would not fit
	int game = ui->saves[ui->save].game, first = 0;
	for (;; first++) {
		int y = FIRST;
		for (int i = first; i <= ui->choice; i++)
			if (ui->squads[i].game == game)
				y += row(ui, i, 0, false) + 8;
		if (y <= LAST || first >= ui->choice)
			break;
	}
	for (int i = first, y = FIRST; i < ui->squads_count; i++)
		if (ui->squads[i].game == game) {
			int height = row(ui, i, 0, false);
			if (y + height > LAST)
				break;
			row(ui, i, y, true);
			y += height + 8;
		}
}

static const char *STEPS[] = { "Download the squads", "Back up the save", "Write and check" };

static void draw_steps(const Ui *ui)
{
	for (int i = 0; i < 3; i++) {
		int y = FIRST + 40 + i * 84;
		bool ok = ui->view != FAILED && (ui->view != INSTALLING || i < ui->step), now = ui->view == INSTALLING && i == ui->step;
		if (ok) {
			disc(X + 22, y, 22, GRASS);
			stroke(X + 12, y + 1, X + 19, y + 8, 4, WHITE);
			stroke(X + 19, y + 8, X + 32, y - 7, 4, WHITE);
		}
		else
			ring(X + 22, y, 20, 4, LINE, 1, 0, 1);
		text(TEXT, 34, X + 68, y + 12, ok || now ? INK : SOFT, STEPS[i]);
	}
}

static void button(Key key, const char *label)
{
	int width = 34 * 2 + 40 + text(TEXT, 32, 0, 0, -1, label) + 18;
	round_rect(X + W - width, 944, width, 76, 12, GO);
	hint(key, X + W - width + 34, 993, DARK, 32, TEXT, label);
}

static void header(const char *title, const char *lead)
{
	text(TITLE, 72, X, 148, INK, title);
	paragraph(TEXT, 30, X, 206, W, SOFT, lead);
}

static void dialog(const char *title, const char *message, const char *yes, const char *no)
{
	for (int i = 0; i < WIDTH * HEIGHT; i++)
		px[i] = 0xFF000000 | ((px[i] >> 2 & 0x3F3F3F) + 0x092B18);
	enum { CW = 900, CX = (WIDTH - CW) / 2 };
	int height = paragraph(TEXT, 30, 0, 152, CW - 112, -1, message) + 110, y = (HEIGHT - height) / 2;
	round_rect(CX, y, CW, height, 20, BG);
	text(TITLE, 48, CX + 56, y + 92, INK, title);
	paragraph(TEXT, 30, CX + 56, y + 152, CW - 112, SOFT, message);
	int x = hint(CROSS, CX + 56, y + height - 56, GO, 32, TEXT, yes);
	hint(CIRCLE, x + 60, y + height - 56, INK, 32, TEXT, no);
}

void ui_draw(const Ui *ui, uint32_t *pixels)
{
	char line[400];
	px = pixels;
	rect(0, 0, WIDTH, HEIGHT, BG);
	draw_side(ui);
	int exit = X;
	if (ui->view == LIST || ui->view == CONFIRM || ui->view == FAILED || ui->view == NO_LOADER)
		exit = hint(CIRCLE, X, 993, SOFT, 28, TEXT, "Close app");

	switch (ui->view) {
		case LOADING:
			header("Getting ready", "Reading your saves and the list of squads.");
			break;
		case LIST:
		case CONFIRM:
		case UPDATE:
			if (ui->save_count == 0) {
				header("No squads save yet", "Open the game, save the squads once from its menu and come back here.");
				button(CROSS, "Try again");
				break;
			}
			snprintf(line, sizeof(line), "Choose the %s squads", ui->saves[ui->save].name);
			header(line, "They replace the ones in this save. A backup is made first.");
			draw_list(ui);
			hint(SQUARE, exit + 48, 993, SOFT, 28, TEXT, "Refresh");
			button(CROSS, "Install");
			break;
		case UPDATING:
			header("Updating the app", "It closes and opens again by itself in about a minute. Do not turn off the PS4.");
			break;
		case INSTALLING:
			header("Installing the squads", "Do not turn off the PS4.");
			draw_steps(ui);
			break;
		case DONE:
			header("Squads installed", "You can open the game: it loads them by itself.");
			draw_steps(ui);
			button(CROSS, "OK");
			break;
		case SAME:
			header("Already up to date", "This save already has these squads. Nothing was changed.");
			button(CROSS, "OK");
			break;
		case FAILED:
			snprintf(line, sizeof(line), "%s.", ui->message);
			header("Something went wrong", line);
			button(CROSS, "Try again");
			break;
		case NO_LOADER:
			header("Turn on the BinLoader", "The app needs it to open your saves.");
			paragraph(TEXT, 34, X, FIRST + 40, W, INK, "1. Open the PS4's settings, then GoldHEN's.");
			paragraph(TEXT, 34, X, FIRST + 110, W, INK, "2. Turn on the BinLoader server.");
			paragraph(TEXT, 34, X, FIRST + 180, W, INK, "3. Come back here and try again.");
			button(CROSS, "Try again");
			break;
	}

	if (ui->view == CONFIRM) {
		snprintf(line, sizeof(line), "%s may have no name, crest or kits, because your game is %s and these squads are for %s.",
			ui->squads[ui->choice].teams, ui->saves[ui->save].version, ui->squads[ui->choice].version);
		dialog("Your game may not know these teams", line, "Install anyway", "Cancel");
	}
	else if (ui->view == UPDATE) {
		snprintf(line, sizeof(line), "Version %s is out and you have %s. The app closes, updates and opens again by itself.", ui->newest, VERSION);
		dialog("Update the app?", line, "Update", "Not now");
	}
	else if (ui->quitting)
		dialog("Close the app?", "You will go back to the home screen.", "Close", "Cancel");
}

void ui_spin(const Ui *ui, uint32_t *pixels, int frame)
{
	px = pixels;
	float turn = (frame % 60) / 60.f;
	if (ui->view == LOADING || ui->view == UPDATING)
		ring(X + 30, FIRST + 40, 28, 6, GO, 1, turn, turn + .7f);
	else if (ui->view == INSTALLING)
		ring(X + 22, FIRST + 40 + ui->step * 84, 20, 4, GO, 1, turn, turn + .7f);
}
