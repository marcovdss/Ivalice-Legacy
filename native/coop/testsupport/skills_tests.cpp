// Host tests only: class skills on the Quickening rows.
#include "skills/skills.h"

namespace sk = ilc::skills;

extern "C" {

int32_t ILCT_SkAttach(uint64_t base) { return sk::attach(static_cast<uintptr_t>(base)) ? 1 : 0; }
int32_t ILCT_SkLive(void) { return sk::live() ? 1 : 0; }
int32_t ILCT_SkRow(void) { return sk::test_row(); }
void ILCT_SkReset(void) { sk::test_reset(); }

}
