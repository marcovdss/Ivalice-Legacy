// The online password: a text file in the game folder that the players write themselves.
#pragma once

#include <stdint.h>

#include "../../../net/include/iln.h"

#define ILC_PASSWORD_FILE "IvaliceLegacy-Password.txt"

namespace ilc::online {

// Boot: x64_dir's parent is the game folder; nullptr: unknown. Writes an empty password file there when none exists.
void attach_password_file(const wchar_t* x64_dir);

// ILC_ONLINE_REASON_NONE, NO_PASSWORD or BAD_PASSWORD. The caller wipes `out`.
uint32_t read_password(char (&out)[ILN_NAME_MAX]);

}
