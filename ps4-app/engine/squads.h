// The same steps as main.py: find the latest squads, unpack them, put them in a save.
#pragma once
#include <stddef.h>
#include <stdint.h>

// Copy the CDN path of the latest PS4 squads from EA's manifest. Returns 0 on success.
int squads_latest(const char *xml, char *loc, size_t size);

// Size of the squads once unpacked, or 0 if this is not an EA .bin file.
size_t squads_unpacked_size(const uint8_t *bin, size_t size);

// Unpack (EA RefPack) into out, which has room for squads_unpacked_size() bytes.
// Returns 0 only if the file is valid and fills out exactly.
int squads_unpack(const uint8_t *bin, size_t size, uint8_t *out, size_t out_size);

// Position of the squads in a DATA file, or 0 if missing.
size_t squads_find(const uint8_t *data, size_t size);

// Position of the checksum to clear in the header of a DATA file, or 0 if missing.
size_t squads_checksum(const uint8_t *data, size_t squads);
