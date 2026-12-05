/* ui_lib.c - the LIBRARY screen (docs/sketches/f4-library.png): step 3 of Ф4. Part of karabas-go-core-dx7 (GPL-3). */
#include "ui.h"
#include "ui_screens.h"

void lib_paint(void) { gfx_text(16, 40, "LIBRARY: next (Ф4 step 3)", C_DIM, -1, FONT_N); }
void lib_run(void) { }
