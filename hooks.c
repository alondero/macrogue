/* Mac Rogue: what the generic runtime cannot know about this game. */
#include "runtime.h"

/* The game rests and runs in loops that only end on a mouse press; let a pending close or
 * menu choice end them too, so the window can always be closed. */
void macrogue_init(void) { rt_button_breaks_waits = 1; }
