// Host tests only: Online without a game.
#include <string.h>

#include "online/online.h"
#include "online/party_code.h"
#include "online/text.h"

using namespace ilc;

extern "C" {

void ILCT_OnlineForceReady(int32_t forced) { online::test_force_ready(forced); }
void ILCT_OnlineForceWorld(int32_t forced) { online::test_force_world(forced); }

// HOST or CONNECT with a given code and address instead of the clipboard's.
int32_t ILCT_OnlineOpen(uint32_t action, uint32_t route, const char* code, const char* address)
{
    ilc_online_command c = {};
    c.action = static_cast<uint8_t>(action);
    c.route = static_cast<uint8_t>(route);
    return online::test_open(c, code, address);
}

int32_t ILCT_OnlineNewCode(char* out)
{
    online::party_code code;
    if (!online::new_code(&code)) {
        return 0;
    }
    memcpy(out, code.text, sizeof(code.text));
    return 1;
}

int32_t ILCT_OnlineReadCode(const wchar_t* text, uint32_t n, char* out)
{
    online::party_code code;
    if (!online::read_code(text, n, &code)) {
        return 0;
    }
    memcpy(out, code.text, sizeof(code.text));
    return 1;
}

int32_t ILCT_OnlineAwake(void) { return online::g_awake != 0 ? 1 : 0; }
uint32_t ILCT_OnlinePolls(void) { return online::test_polls(); }
void ILCT_OnlineForceField(int32_t forced) { online::test_force_field(forced); }
void ILCT_OnlineTellQuestions(uint64_t now) { online::tell_questions(now); }
void ILCT_OnlineCleanName(const char* raw, uint32_t cap, char* out)
{
    uint8_t name[ILC_ONLINE_NAME_MAX];
    online::clean_name(raw, cap, name);
    memcpy(out, name, sizeof(name));
}
uint32_t ILCT_OnlineSteps(void) { return online::test_steps(); }
void ILCT_OnlineStep(uint32_t from) { online::step(static_cast<online::source>(from)); }
void ILCT_OnlineHold(void) { online::test_hold(); }
void ILCT_OnlineShutDown(void) { online::shut_down(); }
void ILCT_OnlineLog(void) { online::log_changes(); }
const char* ILCT_OnlineBuildId(void) { return online::build_id(); }

}  // extern "C"
