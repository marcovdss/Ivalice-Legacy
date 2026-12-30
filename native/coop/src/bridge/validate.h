// Validates the module's own aligned copy. Reports the first failure: header, fields in table order, cross-field rules.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"

namespace ilc {

struct reject {
    int32_t code;    // ilc_error
    uint32_t field;  // (struct id << 8) | field index, 0 = none
    uint32_t outer;  // ilc_location
    uint32_t inner;  // element index within the field
};

// magic -> BAD_HEADER, abi_version -> ABI_MISMATCH, record_type -> BAD_TYPE, size != in_len -> BAD_LENGTH.
bool validate_header(const ilc_header& header, uint32_t in_len, uint16_t record_type, reject* out);

// CONFLICT for hotkeys that would act twice on one press: kill switch vs guest toggle, equal guest toggles, and
// either vs the keyboard seat's keys. Pad bindings never clash.
bool validate_settings(const ilc_settings& settings, reject* out);

// Header already passed.
bool validate_command(const ilc_command& command, reject* out);

// Unused entries must be zero. A foe's crown element is 0..7 or 255; CROWNED needs 0..7.
bool validate_hud_states(const ilc_hud_states& states, reject* out);

// A field the action does not use is zero.
bool validate_online_command(const ilc_online_command& command, reject* out);
// Exactly one of RESET and LOAD; RESET carries no member. A member present: tracked_from <= max_level = fp_level,
// max_level >= 1, a valid job pair per level in (tracked_from, max_level], 255 255 elsewhere. Absent: all zero.
bool validate_growth(const ilc_growth& growth, reject* out);

// Generation 0 is refused where a generation is required.
uint32_t header_generation_field();

// A refused seat is reported at that seat's location.
uint32_t kbm_seat_field();

// A developer-only command is refused while it is 0.
uint32_t developer_field();

// FNV-1a 32 over bytes [16, size): the body without the header.
uint32_t settings_digest(const ilc_settings& settings);

}
