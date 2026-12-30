// Host tests only: class skills on the Quickening rows.
#include "skills/skills.h"
#include "skills/use_skill.h"
#include "title/title_menu.h"

namespace sk = ilc::skills;

extern "C" {

int32_t ILCT_SkAttach(uint64_t base) { return sk::attach(static_cast<uintptr_t>(base)) ? 1 : 0; }
int32_t ILCT_SkLive(void) { return sk::live() ? 1 : 0; }
int32_t ILCT_SkRow(void) { return sk::test_row(); }
int32_t ILCT_SkLockRow(void) { return sk::test_lock_row(); }
void ILCT_SkReset(void) { sk::test_reset(); }
void ILCT_TitleMenuAttach(uint64_t base) { ilc::title::menu_attach(static_cast<uintptr_t>(base)); }
int32_t ILCT_SkUseAttach(void) { return sk::attach_use() ? 1 : 0; }
void ILCT_SkUseStep(void) { sk::use_step(); }
uint32_t ILCT_SkUseOutcome(int32_t result) { return sk::use_outcome(result); }
void ILCT_SkUseReset(void) { sk::test_reset_use(); }

}
