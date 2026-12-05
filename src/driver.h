// Seeed_GFX board/screen selection, read by its User_Setup_Select.h.
// Must live under a directory the compiler searches (platformio.ini's
// `-I src`) -- Seeed_GFX includes this by bare filename, not a path.
//
// platformio.ini's env sets BOARD_SCREEN_COMBO (520 or 522); the
// fallback keeps a build with no flag (e.g. an IDE indexer) on the E1001.
#ifndef BOARD_SCREEN_COMBO
#define BOARD_SCREEN_COMBO 520 // reTerminal E1001 (UC8179, 800x480, 4-level gray)
#endif
// 522: reTerminal E1003 (ED103TC2 / IT8951, 1872x1404, 16-level gray)
