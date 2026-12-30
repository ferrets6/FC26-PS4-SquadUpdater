#pragma once

// Close the app, install the package over it and open it again. path is as the system
// sees it (/user/data/...). wait() returns when the new version is installed, or gives up.
// Returns 0 or an error; the app is opened again in any case.
int update_app(const char *title, const char *path, void (*wait)(void));
