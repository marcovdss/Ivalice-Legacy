// Host tests only: job growth.
#include <stddef.h>
#include <string.h>

#include "growth/growth.h"
#include "growth/growth_facts.h"
#include "growth/growth_table.inc"
#include "ilc/bridge_defaults.h"

using namespace ilc;
namespace gr = ilc::growth;

extern "C" uint64_t ilc_patch_dispatch(ilc::patch::ctx* c);

extern "C" {

uint32_t ILCT_GaSizes(uint32_t* out, uint32_t cap)
{
    const uint32_t v[] = {sizeof(gr::row_mods), sizeof(gr::tmpl), sizeof(gr::accs), sizeof(gr::history),
                          sizeof(gr::status_view), sizeof(gr::counters), sizeof(gr::character), gr::ROWS,
                          sizeof(ilc_growth_member), sizeof(ilc_growth), offsetof(gr::history, jobs),
                          offsetof(gr::history, fp)};
    const uint32_t n = sizeof(v) / sizeof(v[0]);
    for (uint32_t k = 0; k < n && k < cap; ++k) {
        out[k] = v[k];
    }
    return n;
}

void ILCT_GaReset(void) { gr::test_reset(); }

int32_t ILCT_GaRowOf(uint32_t job1, uint32_t job2)
{
    return gr::row_of(static_cast<uint8_t>(job1), static_cast<uint8_t>(job2));
}

int32_t ILCT_GaValidPair(uint32_t job1, uint32_t job2)
{
    return gr::valid_pair(static_cast<uint8_t>(job1), static_cast<uint8_t>(job2)) ? 1 : 0;
}

uint32_t ILCT_GaStatStep(uint32_t acc_bits, uint32_t mod)
{
    float acc;
    memcpy(&acc, &acc_bits, 4);
    const float r = gr::stat_step(acc, mod);
    uint32_t bits;
    memcpy(&bits, &r, 4);
    return bits;
}

int32_t ILCT_GaGrade(uint32_t member, int32_t row, const gr::tmpl* t, const gr::accs* old, gr::accs* stepped,
                     gr::carry* c)
{
    return gr::grade_step(member, row, *t, *old, stepped, c) ? 1 : 0;
}

void ILCT_GaRowEntry(uint32_t member, uint32_t row, gr::row_mods* out) { *out = gr::row_entry(member, row); }
void ILCT_GaCharacter(uint32_t member, gr::character* out) { *out = gr::character_entry(member); }
const char* ILCT_GaRowName(int32_t row) { return gr::row_name(row); }
const char* ILCT_GaJobName(uint32_t job) { return job < gr::JOBS ? gr::table::JOB_NAMES[job] : ""; }
const char* ILCT_GaDigest(void) { return ILC_GROWTH_TABLE_DIGEST; }
void ILCT_GaSetTable(const gr::row_mods* rows) { gr::test_set_table(rows); }
void ILCT_GaSetSetting(int32_t on) { gr::test_set_setting(on != 0); }
void ILCT_GaSetAttached(int32_t attached) { gr::test_set_attached(attached != 0); }
void ILCT_GaBase(uint64_t base) { gr::test_set_base(static_cast<uintptr_t>(base)); }

int32_t ILCT_GaDecide(gr::history* h, int32_t live, uint32_t t, uint32_t job1, uint32_t job2, int32_t on,
                      uint32_t* kind)
{
    uint8_t k = 0;
    const int32_t row = gr::decide(*h, live != 0, t, static_cast<uint8_t>(job1), static_cast<uint8_t>(job2), on != 0,
                                   &k);
    *kind = k;
    return row;
}

void ILCT_GaSettle(gr::history* h) { gr::settle(*h); }

int32_t ILCT_GaAdopt(gr::history* h, const ilc_growth_member* m, uint32_t level, const gr::accs* now)
{
    return gr::adopt(*h, m, level, *now) ? 1 : 0;
}

void ILCT_GaExport(const gr::history* h, ilc_growth_member* out) { gr::export_member(*h, out); }

// The handlers only (no attach, so the tick stays idle). Returns 1 when the engine took both.
int32_t ILCT_GaHookRows(int32_t* pre, int32_t* post)
{
    *pre = gr::row_pre();
    *post = gr::row_post();
    return patch::set_handler(static_cast<uint32_t>(*pre), gr::ga01) &&
                   patch::set_handler(static_cast<uint32_t>(*post), gr::ga02)
               ? 1
               : 0;
}

// which 1: GA-01, 2: GA-02. regs: rdi, rbp, r13.
int32_t ILCT_GaHandler(uint32_t which, const uint64_t* regs)
{
    patch::ctx c;
    memset(&c, 0, sizeof(c));
    c.rdi = regs[0];
    c.rbp = regs[1];
    c.r13 = regs[2];
    return which == 1 ? gr::ga01(&c, 1) : gr::ga02(&c, 1);
}

// GA-02 reached while the layer is not live: the dispatcher leaves the step stock.
void ILCT_GaStockStep(void)
{
    int32_t pre = 0;
    int32_t post = 0;
    ILCT_GaHookRows(&pre, &post);
    patch::ctx c;
    memset(&c, 0, sizeof(c));
    c.index = static_cast<uint32_t>(post);
    ilc_patch_dispatch(&c);
}

// 0xFFFF: the defaults unchanged.
void ILCT_GaConfigure(uint32_t v)
{
    ilc_settings s = default_settings();
    if (v != 0xFFFF) {
        s.job_growth = static_cast<uint8_t>(v);
    }
    gr::configure_from_settings(s);
}

uint32_t ILCT_GaDefaultSetting(void)
{
    constexpr ilc_settings d = default_settings();
    return d.job_growth;
}

void ILCT_GaTick(uint32_t epoch) { gr::tick(epoch); }
void ILCT_GaStep(uint64_t now) { gr::step(now); }
void ILCT_GaStats(gr::counters* out) { memcpy(out, const_cast<const gr::counters*>(gr::stats()), sizeof(*out)); }
void ILCT_GaStatus(gr::status_view* out) { *out = gr::status(); }
int32_t ILCT_GaHistory(uint32_t member, gr::history* out) { return gr::test_history(member, out) ? 1 : 0; }
int32_t ILCT_GaSetHistory(uint32_t member, const gr::history* h) { return gr::test_set_history(member, *h) ? 1 : 0; }
int32_t ILCT_GaGet(ilc_growth* out) { return gr::get_record(out); }
int32_t ILCT_GaSet(const ilc_growth* in) { return gr::set_record(*in); }

}
