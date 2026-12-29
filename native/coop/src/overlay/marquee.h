// Carousel for text wider than its column. Text that fits never moves; wider text is clipped to the column
// (batch::clip) with a soft fade at each clipped edge, no "...":
//   * unfocused: shows its start, faded at the right edge;
//   * focused: holds motion.marquee_hold_ms at the start, glides left at motion.marquee_speed units/s until its end
//     meets the column's right edge, holds, glides back and repeats; `since` restarts it.
// motion.marquee_on false (reduced motion): focused text behaves like unfocused text. Pure; any thread.
#pragma once

#include <stdint.h>

#include "overlay/batch.h"

namespace ilc::overlay::marquee {

// How far (authoring units, 0..text_w - col_w) the text is shifted left at `now` for a focus that began at `since`.
// 0 whenever the text fits, the speed is not positive (or not a number), now is before since, or one glide would take
// a minute or more; a hold above theme::MARQUEE_HOLD_MAX_MS counts as that maximum (the cycle is never 0 or huge).
float offset(uint64_t now, uint64_t since, float text_w, float col_w, float speed, uint32_t hold_ms);

// Draws `s` in the column [x, x + col_w): as text() when it fits; else clipped with soft edges, shifted by offset()
// when focused, `pace` times faster than the theme says. Returns the width used (at most col_w); the clip is restored.
float text(batch& b, uint32_t face, float x, float y, float em, const char* s, uint32_t n, const text_style& st,
           float col_w, uint64_t now, uint64_t since, bool focused, uint32_t pace = 1);

}  // namespace ilc::overlay::marquee
