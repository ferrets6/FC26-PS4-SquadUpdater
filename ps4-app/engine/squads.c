#include <string.h>

#include "squads.h"

static const uint8_t DB[4] = { 'D', 'B', 0, 8 };

int squads_latest(const char *xml, char *loc, size_t size)
{
	const char *start = strstr(xml, "platform=\"ps4\"");
	if (start == NULL)
		return -1;
	const char *end = strstr(start, "</squadInfo>");
	start = strstr(start, "<dbMajorLoc>");
	if (start == NULL || end == NULL || start > end)
		return -2;
	start += strlen("<dbMajorLoc>");
	size_t n = strcspn(start, "<");
	if (n == 0 || n >= size)
		return -3;
	memcpy(loc, start, n);
	loc[n] = '\0';
	return 0;
}

size_t squads_unpacked_size(const uint8_t *bin, size_t size)
{
	if (size < 10 || bin[1] != 0xFB)
		return 0;
	return (size_t)bin[2] << 16 | (size_t)bin[3] << 8 | bin[4];
}

int squads_unpack(const uint8_t *bin, size_t size, uint8_t *out, size_t out_size)
{
	if (out_size < sizeof(DB) || out_size != squads_unpacked_size(bin, size))
		return -1;
	memcpy(out, DB, sizeof(DB));
	size_t in = 10, pos = sizeof(DB);

	while (in < size && pos < out_size) {
		uint8_t c = bin[in++];
		size_t literal, length = 0, offset = 0;

		size_t extra = c < 0x80 ? 1 : c < 0xC0 ? 2 : c < 0xE0 ? 3 : 0;
		if (extra > size - in)
			return -2;
		const uint8_t *b = bin + in;
		in += extra;

		if (c < 0x80) {
			literal = c & 3;
			length = ((c >> 2) & 7) + 3;
			offset = ((c & 0x60) << 3) + b[0] + 1;
		}
		else if (c < 0xC0) {
			literal = b[0] >> 6;
			length = (c & 0x3F) + 4;
			offset = ((b[0] & 0x3F) << 8 | b[1]) + 1;
		}
		else if (c < 0xE0) {
			literal = c & 3;
			length = ((c & 0x0C) << 6) + b[2] + 5;
			offset = ((c & 0x10) << 12 | b[0] << 8 | b[1]) + 1;
		}
		else {
			literal = (c & 0x1F) * 4 + 4;
			if (literal > 0x70) // end of the file
				literal = c & 3;
		}

		if (literal > size - in || literal > out_size - pos)
			return -3;
		memcpy(out + pos, bin + in, literal);
		in += literal;
		pos += literal;

		if (length > out_size - pos || (length != 0 && offset > pos))
			return -4;
		for (; length != 0; length--, pos++) // may overlap: byte by byte
			out[pos] = out[pos - offset];
	}
	return pos == out_size ? 0 : -5;
}

size_t squads_find(const uint8_t *data, size_t size)
{
	// the first bytes hold the save name, which may contain "DB"
	for (size_t i = 1000; i + sizeof(DB) <= size; i++)
		if (memcmp(data + i, DB, sizeof(DB)) == 0)
			return i;
	return 0;
}

size_t squads_checksum(const uint8_t *data, size_t squads)
{
	static const char sign[] = "Type_Squads"; // with its final zero
	for (size_t i = 0; i + sizeof(sign) + 4 <= squads; i++)
		if (memcmp(data + i, sign, sizeof(sign)) == 0)
			return i + sizeof(sign);
	return 0;
}
