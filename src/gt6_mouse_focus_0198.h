#pragma once
#include <stdint.h>

namespace gt6_mouse_focus {

inline uint32_t pad_report_length(uint16_t reserved, uint16_t header) {
    if (reserved != 0u) return 0u;
    switch (header) {
    case 0x74u: return 8u;
    case 0x7Au: return 24u;
    case 0x7Cu: return 28u;
    default: return 0u;
    }
}

inline uint32_t physical_buttons(bool enabled, int32_t report_len, uint32_t raw,
                                 uint32_t previous) {
    if (report_len > 0) return raw;
    return enabled ? previous : 0u;
}

inline bool physical_controls_focus(bool enabled, bool mouse_owns_focus, uint32_t physical) {
    return (enabled || mouse_owns_focus) && (physical & 0xFFFFu) != 0;
}

}  // namespace gt6_mouse_focus
