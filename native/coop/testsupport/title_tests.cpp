// Host tests only: the title screen.
#include "overlay/font.h"
#include "overlay/gpu.h"
#include "title/title_art.h"
#include "title/title_link.h"
#include "title/title_menu.h"
#include "title/title_screen.h"

namespace tt = ilc::title;
namespace ov = ilc::overlay;

static ov::batch g_title_batch;

extern "C" {

int32_t ILCT_TitleLoad(const wchar_t* painting, const wchar_t* archive) { return tt::art::test_load(painting, archive) ? 1 : 0; }
int32_t ILCT_TitleRead(const uint8_t* file, uint32_t size) { return tt::art::test_read(file, size) ? 1 : 0; }
void ILCT_TitleBase(uint64_t base) { tt::screen::test_base(static_cast<uintptr_t>(base)); }
void ILCT_TitleStep(uint64_t now) { tt::screen::step(now); }
void ILCT_TitleLog(void) { tt::screen::log_step(); }
uint32_t ILCT_TitleWish(void) { return tt::link::test_wish(); }
int32_t ILCT_TitleWaits(void) { return tt::screen::waits_for_world() ? 1 : 0; }
int32_t ILCT_TitleOpen(void) { return tt::menu_open() ? 1 : 0; }
uint32_t ILCT_TitleNext(uint32_t cursor, uint32_t gone, int32_t down, int32_t repeat)
{
    return tt::screen::next_row(cursor, gone, down != 0, repeat != 0);
}

// Returns gpu::result; 99 without the pictures.
int32_t ILCT_TitleDraw(uint64_t renderer, uint32_t w, uint32_t h, float shown, float list, uint32_t cursor, uint32_t gone,
                       float prompt, const char* status)
{
    ov::batch& b = g_title_batch;
    const tt::art::sheet* const s = tt::art::ready();
    if (s == nullptr) {
        return 99;
    }
    const ov::space sp = ov::make_space(w, h);
    ov::font::set_pixel_scale(sp.scale);
    const ov::gpu::picture p = {s->w, s->h, tt::art::LEVELS, s->level};
    ov::gpu::want_picture(&p);
    b.clear();
    tt::screen::look l = {shown, list, cursor, gone, prompt, {}};
    for (uint32_t i = 0; status != nullptr && status[i] != '\0' && i + 1 < tt::screen::STATUS_MAX; ++i) {
        l.status[i] = status[i];
    }
    tt::screen::compose(b, l, *s, ov::margins_of(sp));
    ov::gpu::frame_info info = {};
    return ov::gpu::frame(renderer, b, &info);
}

}
