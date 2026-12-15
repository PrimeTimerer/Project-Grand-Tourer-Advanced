#ifndef GT6_HEADLIGHT_CTRL_H
#define GT6_HEADLIGHT_CTRL_H

#include <stdint.h>

namespace gt6_hl {

enum L3State : uint8_t {
    L3_AUTO        = 0,
    L3_MANUAL_OFF  = 1,
    L3_MANUAL_LOW  = 3,
    L3_MANUAL_HIGH = 4
};

struct CarL3Slot {
    uint32_t car_key;
    uint8_t  state;
    uint8_t  prev_pressed;
    uint8_t  used;
    uint8_t  pad;
    uint64_t last_toggle_ms;
};

struct L3StateTable {
    static constexpr int kMaxCars = 32;
    CarL3Slot slots[kMaxCars]{};
    uint32_t  rotor = 0;

    void reset() {
        for (int i = 0; i < kMaxCars; ++i) {
            slots[i] = CarL3Slot{};
        }
        rotor = 0;
    }

    CarL3Slot& get_or_alloc(uint32_t car_key) {
        for (int i = 0; i < kMaxCars; ++i) {
            if (slots[i].used && slots[i].car_key == car_key) {
                return slots[i];
            }
        }
        for (int i = 0; i < kMaxCars; ++i) {
            if (!slots[i].used) {
                slots[i] = CarL3Slot{};
                slots[i].used = 1;
                slots[i].car_key = car_key;
                return slots[i];
            }
        }
        const uint32_t idx = rotor++ % (uint32_t)kMaxCars;
        slots[idx] = CarL3Slot{};
        slots[idx].used = 1;
        slots[idx].car_key = car_key;
        return slots[idx];
    }
};

struct L3StepInput {
    uint32_t car_key;
    uint8_t  pad_flags;        /* byte at pad_ctrl + 0x20: 0x40=LIGHT_TYPE, 0x10=PASSING */
    uint8_t  cur_s0;           /* CarObject + 0x720 */
    uint32_t cur_s4;           /* CarObject + 0x724 */
    uint8_t  cur_drv_31f1;     /* CarDriverHuman + 0x31F1 */
    bool     auto_lights_on;   /* true if auto-headlights currently emit beam */
    uint64_t now_ms;
    uint64_t debounce_ms;
};

struct L3StepOutput {
    uint8_t  out_s0;
    uint32_t out_s4;
    uint8_t  out_drv_31f1;
    bool     toggled;
};

/* Rising-edge L3 headlight state machine (Off/Auto -> Low -> High -> Off -> Low).
 * - ButtonCode 0x18 (LIGHT_TYPE_AND_PASSING, default L3) sets both 0x40 and 0x10.
 * - ButtonCode 0x16 (LIGHT_TYPE) sets 0x40.
 * - ButtonCode 0x14 (PASSING) sets only 0x10 (flash without mode toggle).
 */
inline L3StepOutput headlight_l3_step(L3StateTable& tbl, const L3StepInput& in) {
    CarL3Slot& slot = tbl.get_or_alloc(in.car_key);

    /* If CarObject ctor reset s+0 back to 0 (new race / car reload), reset tracked state. */
    if (in.cur_s0 == 0 && slot.state != L3_AUTO) {
        slot.state = L3_AUTO;
        slot.prev_pressed = 0;
        slot.last_toggle_ms = 0;
    }

    const uint8_t pressed = (in.pad_flags & 0x40u) ? 1u : 0u;
    bool toggled = false;

    if (pressed && !slot.prev_pressed) {
        const bool cooldown_ok = (slot.last_toggle_ms == 0) ||
                                 (in.now_ms >= slot.last_toggle_ms + in.debounce_ms);
        if (cooldown_ok) {
            switch (slot.state) {
            case L3_AUTO:
                slot.state = in.auto_lights_on ? L3_MANUAL_HIGH : L3_MANUAL_LOW;
                break;
            case L3_MANUAL_LOW:
                slot.state = L3_MANUAL_HIGH;
                break;
            case L3_MANUAL_HIGH:
                slot.state = L3_MANUAL_OFF;
                break;
            case L3_MANUAL_OFF:
            default:
                slot.state = L3_MANUAL_LOW;
                break;
            }
            slot.last_toggle_ms = in.now_ms;
            toggled = true;
        }
    }
    slot.prev_pressed = pressed;

    L3StepOutput out{};
    out.toggled = toggled;
    out.out_s0 = slot.state;
    out.out_s4 = in.cur_s4;
    out.out_drv_31f1 = in.cur_drv_31f1;

    if (slot.state == L3_MANUAL_HIGH) {
        out.out_s4 |= 0x00080000u;
        out.out_drv_31f1 = 1u;
    } else if (slot.state == L3_MANUAL_LOW || slot.state == L3_MANUAL_OFF) {
        out.out_s4 &= ~0x00080000u;
        out.out_drv_31f1 = 0u;
    }
    return out;
}

struct AutoDuskInput {
    uint32_t impl_key;        /* CarGraphics::Impl guest ptr */
    int32_t  clock_ms;        /* *(int32_t*)(Impl + 0x18F8), [0, 86400000) */
    bool     has_probe;       /* true if 0x003EF304 captured S->vtbl[0x20] for this Impl */
    float    probe_v;         /* brightness v from 0x003EF304 fpr[1] when has_probe */
    float    dark_timer;      /* *(float*)(Impl + 0x1920) */
    uint8_t  in_zone;         /* *(uint8_t*)(Impl + 0x190D) */
    uint8_t  dark_hyst;       /* *(uint8_t*)(Impl + 0x1911) */
    int32_t  vanilla_mode;    /* *(int32_t*)(Impl + 0x1904) */
    int32_t  vanilla_level;   /* *(int32_t*)(Impl + 0x1908), 0=day 1=twilight 2=night */
    uint8_t  passing;         /* *(uint8_t*)(Impl + 0x190C) */
    uint8_t  manual_mode;     /* 0=Auto, 1=Off, 2=Park, 3=Low, 4=High */
    uint8_t  high_beam;       /* bit 19 (0x80000) from DirectCarStatus/CarStatus */
    bool     enable_dusk_auto;
};

struct AutoDuskOutput {
    int32_t  out_mode;
    uint32_t out_beam_enable; /* Impl + 0x448 */
    bool     auto_wants_on;
};

/* Deterministic per-car dusk stagger in [0, 300000] ms (up to 5 min before 17:00).
 * Ensures all cars are ON by 17:00:00 (61,200,000 ms) while staggering turn-on
 * during 16:55..17:00 so CPU cars do not all snap on at the exact same frame.
 */
inline int32_t dusk_car_advance_ms(uint32_t impl_key) {
    const uint32_t h = ((impl_key >> 6) ^ (impl_key >> 13)) * 2654435761u;
    return (int32_t)(h % 300001u);
}

inline AutoDuskOutput headlight_auto_decide(const AutoDuskInput& in) {
    AutoDuskOutput out{};

    const int32_t adv_ms = dusk_car_advance_ms(in.impl_key);
    const int32_t dusk_start_ms = 61200000 - adv_ms; /* 16:55:00 .. 17:00:00 */
    const int32_t dawn_end_ms   = 23400000 - adv_ms; /* 06:25:00 .. 06:30:00 */

    /* Vanilla GT6 sets lv1 (twilight) at v <= 0.02*k and lv2 (night) at v <= 0.005*k,
     * while bright daytime tracks (e.g. Trial Mountain day) measure v ~= 0.202.
     * Treat v <= 0.05 (with small per-car stagger) as dusk/twilight so static daytime
     * tracks with clock_ms == 0 stay OFF while twilight/dusk presets turn ON. */
    const float dusk_v_thresh = 0.045f + 0.010f * ((float)adv_ms / 300000.0f);
    const bool probe_valid = in.has_probe && (in.probe_v == in.probe_v) && (in.probe_v >= 0.0f);

    const bool time_dusk_or_night =
        (in.clock_ms >= dusk_start_ms) ||
        (in.clock_ms > 0 && in.clock_ms <= dawn_end_ms) ||
        (in.clock_ms == 0 && probe_valid && in.probe_v <= dusk_v_thresh);

    const bool probe_dusk =
        (probe_valid && in.probe_v <= dusk_v_thresh) ||
        (in.vanilla_level >= 1);

    const bool tunnel_dark =
        (in.dark_hyst == 0 && in.dark_timer > 1.5f) ||
        (in.in_zone != 0 && in.dark_timer > 1.0f) ||
        (in.vanilla_mode == 2 && (in.in_zone != 0 || in.dark_timer > 0.5f));

    out.auto_wants_on = time_dusk_or_night || probe_dusk || tunnel_dark || (in.vanilla_mode >= 3);

    if (in.manual_mode != 0) {
        if (in.manual_mode == L3_MANUAL_OFF) {
            out.out_mode = L3_MANUAL_OFF;
            out.out_beam_enable = (in.passing != 0) ? 1u : 0u;
        } else {
            out.out_mode = (int32_t)in.manual_mode;
            out.out_beam_enable = (in.manual_mode > 1 || in.passing != 0) ? 1u : 0u;
        }
        return out;
    }

    if (in.enable_dusk_auto && out.auto_wants_on) {
        out.out_mode = (in.vanilla_mode >= 3) ? in.vanilla_mode : (in.high_beam ? 4 : 3);
        out.out_beam_enable = 1u;
    } else {
        out.out_mode = in.vanilla_mode;
        out.out_beam_enable = (in.vanilla_mode > 1 || in.passing != 0) ? 1u : 0u;
    }
    return out;
}

} // namespace gt6_hl

#endif
