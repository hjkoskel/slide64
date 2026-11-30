/* Computer drivers: follow the track's AI zones (C64PORTPLAN.md §10). */
#ifndef SLIDE64_AI_H
#define SLIDE64_AI_H

void ai_start(unsigned char index);
/* The joystick bits this computer car "presses" this frame. */
unsigned char ai_joy(unsigned char index);

#endif
