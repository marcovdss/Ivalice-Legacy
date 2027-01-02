// Walks the units of a friend's game to where the host's units are.
#pragma once

#include <stdint.h>

namespace ilc::online {

void puppets_attach(uintptr_t image_base);   // at boot, before the hooks are armed
// On only while mirror_step() runs every frame.
void puppets_walk(bool on);
// This actor stays where it is and looks as it looks, whatever the pad says. 0 = nobody.
void puppets_stand(uintptr_t actor);

}
