// Host tests only: the main menu diorama.
#include <string.h>

#include "hud/menus_draw.h"
#include "ilc/bridge_defaults.h"
#include "overlay/batch.h"
#include "overlay/diorama.h"
#include "overlay/diorama_scene.h"
#include "overlay/never_draw.h"
#include "runtime/guard.h"

using namespace ilc;
using namespace ilc::overlay;

namespace {
batch g_dio_batch;
}

extern "C" {

uint32_t ILCT_DioSizes(uint32_t* out, uint32_t cap)
{
    const uint32_t v[] = {sizeof(diorama::labels_record), sizeof(diorama::party_record), sizeof(diorama::member_card),
                          sizeof(diorama::active_card),   sizeof(diorama::menu_state),   sizeof(diorama::want_in),
                          sizeof(diorama::status_view),   sizeof(diorama::counters),     sizeof(diorama_scene::output),
                          sizeof(diorama::footer_record), sizeof(ilc_settings)};
    const uint32_t n = sizeof(v) / sizeof(v[0]);
    for (uint32_t k = 0; k < n && k < cap; ++k) {
        out[k] = v[k];
    }
    return n;
}

int32_t ILCT_DioGate(uint32_t mode, uint32_t id, uint32_t flag, uint64_t list, uint64_t handler, uint64_t expected)
{
    return diorama::menu_gate(static_cast<uint8_t>(mode), id, flag, list, handler, expected) ? 1 : 0;
}
uint32_t ILCT_DioFocus(uint32_t list_flags, uint32_t panel_flags, int32_t found)
{
    return diorama::focus_of(list_flags, panel_flags, found != 0);
}
int32_t ILCT_DioPresentable(const diorama::want_in* in) { return diorama::presentable(*in) ? 1 : 0; }
uint32_t ILCT_DioWanted(const diorama::want_in* in) { return diorama::wanted(*in); }
uint32_t ILCT_DioFooterPieces(uint32_t hud_held) { return diorama::footer_pieces(hud_held); }
uint64_t ILCT_DioHelpTextOf(uint64_t pending, uint64_t handler, uint64_t expected, uint32_t flags, uint64_t text)
{
    return diorama::help_text_of(pending, handler, expected, flags, text);
}
uint64_t ILCT_DioTargetedMask(const int16_t* member, const uint32_t* flags)
{
    return diorama::targeted_mask(member, flags);
}


void ILCT_DioReset(void)
{
    diorama::test_reset();
    hud::menus_draw::test_reset();
}
void ILCT_DioSetBase(uint64_t base)
{
    diorama::test_set_image_base(static_cast<uintptr_t>(base));
    hud::menus_draw::test_set_image_base(static_cast<uintptr_t>(base));
}
void ILCT_DioForceGate(int32_t s) { diorama::test_force_gate(s); }
void ILCT_DioForcePins(int32_t s) { diorama::test_force_pins(s); }
void ILCT_DioSetEnabled(int32_t on) { diorama::test_set_enabled(on != 0); }
int32_t ILCT_DioConfigure(uint32_t main_menu)
{
    ilc_settings s = default_settings();
    s.main_menu = static_cast<uint8_t>(main_menu);
    diorama::configure_from_settings(s);
    return diorama::enabled() ? 1 : 0;
}
uint32_t ILCT_DioDefaultMainMenu(void) { return default_settings().main_menu; }
void ILCT_DioPublish(const diorama::labels_record* labels, const diorama::party_record* party)
{
    diorama::test_publish(labels, party);
}
int32_t ILCT_DioBegin(uint64_t now, diorama::menu_state* state, diorama::labels_record* labels,
                      diorama::party_record* party)
{
    guard::attach();
    return diorama::begin(now, state, labels, party) ? 1 : 0;
}
void ILCT_DioNoteDrawn(uint64_t now) { diorama::note_drawn(now); }
int32_t ILCT_DioDrawingNow(uint64_t now, uint64_t limit) { return diorama::drawing_now(now, limit) ? 1 : 0; }
void ILCT_DioWatch(uint64_t now)
{
    guard::attach();
    diorama::test_watch(now);
}
void ILCT_DioExit(void)
{
    guard::attach();
    diorama::restore_at_exit();
}
void ILCT_DioStatus(diorama::status_view* out) { *out = diorama::status(); }
void ILCT_DioStats(diorama::counters* out)
{
    memcpy(out, const_cast<diorama::counters*>(diorama::stats()), sizeof(*out));
}
int32_t ILCT_DioSample(uint64_t now, diorama::labels_record* labels, diorama::party_record* party)
{
    return diorama::test_sample(now, labels, party) ? 1 : 0;
}
int32_t ILCT_DioSampleFooter(uint64_t now, diorama::footer_record* footer)
{
    return diorama::test_sample_footer(now, footer) ? 1 : 0;
}
void ILCT_DioPublishFooter(const diorama::footer_record* footer) { diorama::test_publish_footer(footer); }
int32_t ILCT_DioReadFooter(uint64_t now, diorama::footer_record* out) { return diorama::read_footer(now, out) ? 1 : 0; }

void ILCT_NdReset(void) { never_draw::test_reset(); }
uint32_t ILCT_NdDecide(const never_draw::entry* found, uint64_t handler)
{
    return never_draw::decide(found, handler);
}
int32_t ILCT_NdSet(uint32_t who, const never_draw::entry* entries, uint32_t n)
{
    return never_draw::set(who, entries, n) ? 1 : 0;
}
void ILCT_NdClear(uint32_t who) { never_draw::clear(who); }
uint32_t ILCT_NdCount(uint32_t who) { return never_draw::count(who); }
int32_t ILCT_NdFind(uint64_t window, never_draw::entry* out) { return never_draw::find(window, out) ? 1 : 0; }
uint32_t ILCT_NdLookup(uint64_t window, uint64_t handler)
{
    return never_draw::test_lookup(window, handler);
}
void ILCT_NdPokeSeq(uint32_t slot, uint32_t seq) { never_draw::test_poke_seq(slot, seq); }
uint32_t ILCT_NdSeq(uint32_t slot) { return never_draw::test_seq(slot); }
void ILCT_NdForceReady(int32_t s) { never_draw::test_force_ready(s); }
void ILCT_NdSetBase(uint64_t base) { never_draw::test_set_base(static_cast<uintptr_t>(base)); }
// rbx = `window`. 1 RESUME (*resume set), 0 RUN_ORIGINAL.
int32_t ILCT_NdHandler(uint64_t window, uint64_t* resume)
{
    patch::ctx c = {};
    c.rbx = window;
    const int32_t r = never_draw::test_handler(&c);
    *resume = c.resume;
    return r == patch::RESUME ? 1 : 0;
}
void ILCT_NdStats(never_draw::counters* out)
{
    memcpy(out, const_cast<never_draw::counters*>(never_draw::stats()), sizeof(*out));
}

uint32_t ILCT_DioComposeFooter(const diorama::menu_state* state, const diorama::labels_record* labels,
                               const diorama::party_record* party, const diorama::footer_record* footer, uint64_t now,
                               quad* out, uint32_t cap, diorama_scene::output* o);
uint32_t ILCT_DioComposeWindow(const diorama::menu_state* state, const diorama::labels_record* labels,
                               const diorama::party_record* party, const diorama::footer_record* footer, uint64_t now,
                               uint32_t w, uint32_t h, quad* out, uint32_t cap, diorama_scene::output* o);
uint32_t ILCT_DioCompose(const diorama::menu_state* state, const diorama::labels_record* labels,
                         const diorama::party_record* party, uint64_t now, quad* out, uint32_t cap,
                         diorama_scene::output* o)
{
    return ILCT_DioComposeFooter(state, labels, party, nullptr, now, out, cap, o);
}
uint32_t ILCT_DioComposeFooter(const diorama::menu_state* state, const diorama::labels_record* labels,
                               const diorama::party_record* party, const diorama::footer_record* footer, uint64_t now,
                               quad* out, uint32_t cap, diorama_scene::output* o)
{
    return ILCT_DioComposeWindow(state, labels, party, footer, now, 0, 0, out, cap, o);
}
uint32_t ILCT_DioComposeWindow(const diorama::menu_state* state, const diorama::labels_record* labels,
                               const diorama::party_record* party, const diorama::footer_record* footer, uint64_t now,
                               uint32_t w, uint32_t h, quad* out, uint32_t cap, diorama_scene::output* o)
{
    g_dio_batch.clear();
    diorama_scene::input in = {};
    in.state = state;
    in.labels = labels;
    in.party = party;
    in.footer = footer;
    in.now = now;
    in.theme_icons = 1;
    in.edge = margins_of(make_space(w, h));
    diorama_scene::output res = {};
    diorama_scene::compose(g_dio_batch, in, &res);
    if (o != nullptr) {
        *o = res;
    }
    const uint32_t n = g_dio_batch.count();
    for (uint32_t k = 0; k < n && k < cap; ++k) {
        out[k] = g_dio_batch.at(k);
    }
    return n;
}
float ILCT_DioRowTop(uint32_t row) { return diorama_scene::list_row_top(row); }
float ILCT_DioClusterX(uint32_t k) { return diorama_scene::cluster_x(k); }
int32_t ILCT_DioCardKo(const diorama::member_card* m) { return diorama_scene::card_ko(*m) ? 1 : 0; }
float ILCT_DioCardTop(uint32_t k) { return diorama_scene::card_top(k); }
uint32_t ILCT_DioUpper(const char* in, char* out, uint32_t cap) { return diorama_scene::upper(in, out, cap); }
float ILCT_DioFade(uint64_t opened, uint64_t now) { return diorama_scene::fade(opened, now); }
uint32_t ILCT_DioHints(uint32_t page, uint32_t focus, int32_t marked, uint8_t* out)
{
    diorama_scene::hint h[diorama_scene::HINTS_MAX] = {};
    const uint32_t n = diorama_scene::hints_of(static_cast<uint8_t>(page), static_cast<uint8_t>(focus), marked != 0, h);
    for (uint32_t k = 0; k < n; ++k) {
        out[2 * k] = h[k].key;
        out[2 * k + 1] = h[k].label;
    }
    return n;
}
uint32_t ILCT_DioPlayTime(uint32_t h, uint32_t m, uint32_t s, char* out, uint32_t cap)
{
    return diorama_scene::play_time(h, m, s, out, cap);
}
const char* ILCT_DioCommandHelp(uint32_t text_id) { return diorama_scene::command_help(static_cast<uint16_t>(text_id)); }
const char* ILCT_DioPartyHelp(void) { return diorama_scene::PARTY_HELP; }
uint32_t ILCT_DioSwapPrompt(const diorama::party_record* p, int32_t marked, char* out, uint32_t cap)
{
    return diorama_scene::swap_prompt(*p, static_cast<int8_t>(marked), out, cap);
}
void ILCT_DioConstants(float* out)
{
    const float v[] = {diorama_scene::LIST_X,      diorama_scene::LIST_TOP,    diorama_scene::LIST_PITCH,
                       diorama_scene::CLUSTER_TOP, diorama_scene::CLUSTER_W,   diorama_scene::CLUSTER_H,
                       diorama_scene::CARD_X,      diorama_scene::CARD_W,      diorama_scene::LIST_BAND_W};
    memcpy(out, v, sizeof(v));
}

}  // extern "C"
