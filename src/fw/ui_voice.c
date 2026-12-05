/* ui_voice.c - the VOICE screen (docs/sketches/f4-voice.png): step 4 of Ф4. Part of karabas-go-core-dx7 (GPL-3). */
#include "ui.h"
#include "ui_screens.h"

void voice_paint(void) { gfx_text(16, 40, "VOICE: next (Ф4 step 4)", C_DIM, -1, FONT_N); }
void voice_run(void) { }
