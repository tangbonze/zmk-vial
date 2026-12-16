/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 FalbaTech */
/*
 * FalbaTech ft_vial: Vial-editable macros, tap dance, combos and RGB lighting for ZMK.
 *
 * ZMK defines macros, tap dances and combos in the devicetree at build time; Vial edits them at
 * run time. These are small run-time engines with the same data layout as vial-qmk, stored in
 * Zephyr settings ("ft_vial/..."):
 * - macros: &ft_vial_macro N plays macro N of the Vial buffer through the ZMK behavior queue,
 * - tap dance: &ft_vial_tap_dance N (tap / hold / double tap / tap+hold, own tapping term),
 * - combos: matched by keycode like QMK (keys pressed within the combo term), events are
 *   captured and released the same way as ZMK's own combos,
 * - lighting: the VIA qmk_rgblight values mapped to ZMK RGB underglow.
 */
#include <string.h>
#include <stdlib.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/logging/log.h>
#include <drivers/behavior.h>

#include <zmk/behavior.h>
#include <zmk/behavior_queue.h>
#include <zmk/keymap.h>
#include <zmk/sensors.h>
#include <zmk/virtual_key_position.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/events/sensor_event.h>
#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW)
#include <zmk/rgb_underglow.h>
#endif
#if IS_ENABLED(CONFIG_ZMK_BACKLIGHT)
#include <zmk/backlight.h>
#endif

#include "ft_vial_dynamic.h"
#include "ft_vial_keycodes.h"
#include "ft_vial_qs.h"
#include "ft_vial_trackball.h"

LOG_MODULE_DECLARE(ft_vial, CONFIG_ZMK_LOG_LEVEL);

#define MACRO_COUNT CONFIG_FT_VIAL_MACRO_COUNT
#define MACRO_SIZE CONFIG_FT_VIAL_MACRO_BUFFER
#define TD_COUNT CONFIG_FT_VIAL_TAP_DANCE_COUNT
#define COMBO_COUNT CONFIG_FT_VIAL_COMBO_COUNT

struct td_entry {
    uint16_t on_tap, on_hold, on_double_tap, on_tap_hold, tapping_term;
} __packed;
struct combo_entry {
    uint16_t input[4];
    uint16_t output;
} __packed;
BUILD_ASSERT(sizeof(struct td_entry) == 10 && sizeof(struct combo_entry) == 10);

static uint8_t macros[MACRO_SIZE];
static struct td_entry tds[TD_COUNT];
static struct combo_entry combos[COMBO_COUNT];
static uint32_t layout_options;
#if ZMK_KEYMAP_HAS_SENSORS && ZMK_KEYMAP_SENSORS_LEN > 0
static uint16_t encoders[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_SENSORS_LEN][2];
#endif

/* ---------------------------------------------------------------- storage */

static uint8_t dirty; /* bit0 macros, bit1 tap dance, bit2 combos, bit3 encoders, bit4 layout_options */
static struct k_work_delayable store_work;

static void store_work_cb(struct k_work *w) {
    if (dirty & BIT(0)) {
        settings_save_one("ft_vial/m", macros, sizeof(macros));
    }
    if (dirty & BIT(1)) {
        settings_save_one("ft_vial/td", tds, sizeof(tds));
    }
    if (dirty & BIT(2)) {
        settings_save_one("ft_vial/cb", combos, sizeof(combos));
    }
#if ZMK_KEYMAP_HAS_SENSORS && ZMK_KEYMAP_SENSORS_LEN > 0
    if (dirty & BIT(3)) {
        settings_save_one("ft_vial/enc", encoders, sizeof(encoders));
    }
#endif
    if (dirty & BIT(4)) {
        settings_save_one("ft_vial/lo", &layout_options, sizeof(layout_options));
    }
    dirty = 0;
}

static void mark_dirty(uint8_t bit) {
    dirty |= bit;
    k_work_reschedule(&store_work, K_MSEC(1000));
}

static int ftv_settings_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    void *dst = NULL;
    size_t size = 0;
    bool zero_init = true;
    bool is_lo = false;
    if (!strcmp(name, "m")) {
        dst = macros, size = sizeof(macros);
    } else if (!strcmp(name, "td")) {
        dst = tds, size = sizeof(tds);
    } else if (!strcmp(name, "cb")) {
        dst = combos, size = sizeof(combos);
#if ZMK_KEYMAP_HAS_SENSORS && ZMK_KEYMAP_SENSORS_LEN > 0
    } else if (!strcmp(name, "enc")) {
        dst = encoders, size = sizeof(encoders);
        zero_init = false; /* keep stock DTS defaults for any newly added layers */
#endif
    } else if (!strcmp(name, "lo")) {
        dst = &layout_options, size = sizeof(layout_options);
        is_lo = true;
    }
    if (dst == NULL) {
        return -ENOENT;
    }
    if (zero_init) {
        memset(dst, 0, size);
    }
    int r = read_cb(cb_arg, dst, MIN(len, size));
    if (r >= 0 && is_lo) {
        ftv_trackball_apply_layout_options(layout_options);
    }
    return r < 0 ? r : 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(ft_vial, "ft_vial", NULL, ftv_settings_set, NULL, NULL);

/* ---------------------------------------------------------------- shared helpers */

static struct zmk_behavior_binding_event make_event(uint32_t position) {
    struct zmk_behavior_binding_event ev = {
        .layer = zmk_keymap_highest_layer_active(),
        .position = position,
        .timestamp = k_uptime_get(),
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
        .source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
#endif
    };
    return ev;
}

static void invoke_kc(uint16_t kc, uint32_t position, bool pressed) {
    struct zmk_behavior_binding b;
    if (kc != 0 && ft_vial_qmk_to_binding(kc, &b)) {
        zmk_behavior_invoke_binding(&b, make_event(position), pressed);
    }
}

static void tap_kc(uint16_t kc, uint32_t position) {
    invoke_kc(kc, position, true);
    invoke_kc(kc, position, false);
}

/* ---------------------------------------------------------------- macros */

uint8_t ftv_macro_count(void) { return MACRO_COUNT; }
uint16_t ftv_macro_buffer_size(void) { return MACRO_SIZE; }

void ftv_macro_get(uint16_t offset, uint8_t size, uint8_t *out) {
    for (uint8_t i = 0; i < size; i++) {
        out[i] = (offset + i < MACRO_SIZE) ? macros[offset + i] : 0;
    }
}

void ftv_macro_set(uint16_t offset, uint8_t size, const uint8_t *in) {
    for (uint8_t i = 0; i < size && offset + i < MACRO_SIZE; i++) {
        macros[offset + i] = in[i];
    }
    mark_dirty(BIT(0));
}

void ftv_macro_reset(void) {
    memset(macros, 0, sizeof(macros));
    mark_dirty(BIT(0));
}

/* US ASCII 0x20..0x7E -> QMK basic keycode, bit 0x8000 = needs Shift (like send_string) */
#define ASC_SHIFT 0x8000
static const uint16_t ascii_kc[95] = {
    0x2C,     0x1E | ASC_SHIFT, 0x34 | ASC_SHIFT, 0x20 | ASC_SHIFT, 0x21 | ASC_SHIFT, 0x22 | ASC_SHIFT, 0x24 | ASC_SHIFT, 0x34,     /* space ! " # $ % & ' */
    0x26 | ASC_SHIFT, 0x27 | ASC_SHIFT, 0x25 | ASC_SHIFT, 0x2E | ASC_SHIFT, 0x36,     0x2D,     0x37,     0x38,     /* ( ) * + , - . / */
    0x27,     0x1E,     0x1F,     0x20,     0x21,     0x22,     0x23,     0x24,     /* 0-7 */
    0x25,     0x26,     0x33 | ASC_SHIFT, 0x33,     0x36 | ASC_SHIFT, 0x2E,     0x37 | ASC_SHIFT, 0x38 | ASC_SHIFT, /* 8 9 : ; < = > ? */
    0x1F | ASC_SHIFT,                                                                       /* @ */
    0x04 | ASC_SHIFT, 0x05 | ASC_SHIFT, 0x06 | ASC_SHIFT, 0x07 | ASC_SHIFT, 0x08 | ASC_SHIFT, 0x09 | ASC_SHIFT, 0x0A | ASC_SHIFT, 0x0B | ASC_SHIFT, /* A-H */
    0x0C | ASC_SHIFT, 0x0D | ASC_SHIFT, 0x0E | ASC_SHIFT, 0x0F | ASC_SHIFT, 0x10 | ASC_SHIFT, 0x11 | ASC_SHIFT, 0x12 | ASC_SHIFT, 0x13 | ASC_SHIFT, /* I-P */
    0x14 | ASC_SHIFT, 0x15 | ASC_SHIFT, 0x16 | ASC_SHIFT, 0x17 | ASC_SHIFT, 0x18 | ASC_SHIFT, 0x19 | ASC_SHIFT, 0x1A | ASC_SHIFT, 0x1B | ASC_SHIFT, /* Q-X */
    0x1C | ASC_SHIFT, 0x1D | ASC_SHIFT,                                                             /* Y Z */
    0x2F,     0x31,     0x30,     0x23 | ASC_SHIFT, 0x2D | ASC_SHIFT, 0x35,                         /* [ \ ] ^ _ ` */
    0x04,     0x05,     0x06,     0x07,     0x08,     0x09,     0x0A,     0x0B,     /* a-h */
    0x0C,     0x0D,     0x0E,     0x0F,     0x10,     0x11,     0x12,     0x13,     /* i-p */
    0x14,     0x15,     0x16,     0x17,     0x18,     0x19,     0x1A,     0x1B,     /* q-x */
    0x1C,     0x1D,                                                                 /* y z */
    0x2F | ASC_SHIFT, 0x31 | ASC_SHIFT, 0x30 | ASC_SHIFT, 0x35 | ASC_SHIFT,                                         /* { | } ~ */
};
#undef ASC_SHIFT

#define WAIT_MS 10

static int queue_kc(const struct zmk_behavior_binding_event *ev, uint16_t kc, bool press, uint32_t wait) {
    struct zmk_behavior_binding b;
    if (!ft_vial_qmk_to_binding(kc, &b)) {
        return 0;
    }
    return zmk_behavior_queue_add(ev, b, press, wait);
}

static void play_macro(uint8_t id, uint32_t position) {
    if (id >= MACRO_COUNT || macros[MACRO_SIZE - 1] != 0) {
        return;
    }
    uint32_t off = 0;
    while (id > 0) {
        if (off >= MACRO_SIZE) {
            return;
        }
        if (macros[off++] == 0) {
            id--;
        }
    }
    uint16_t tap_ms = ftv_qs_tap_code_delay();
    struct zmk_behavior_binding_event ev = make_event(position);
    while (off < MACRO_SIZE && macros[off] != 0) {
        uint8_t c = macros[off++];
        if (c == 0x01) { /* SS_QMK_PREFIX */
            uint8_t action = macros[off++];
            if (action == 1 || action == 2 || action == 3) { /* tap / down / up, 1-byte keycode */
                uint8_t kc = macros[off++];
                if (action != 3) {
                    queue_kc(&ev, kc, true, action == 1 ? tap_ms : WAIT_MS);
                }
                if (action != 2) {
                    queue_kc(&ev, kc, false, WAIT_MS);
                }
            } else if (action == 4) { /* delay: (d0-1) + (d1-1)*255 ms */
                uint8_t d0 = macros[off++], d1 = macros[off++];
                if (d0 && d1) {
                    /* a no-op entry that only waits */
                    struct zmk_behavior_binding none;
                    if (ft_vial_qmk_to_binding(0x0000, &none)) {
                        zmk_behavior_queue_add(&ev, none, false, (d0 - 1) + (d1 - 1) * 255);
                    }
                }
            } else if (action >= 5 && action <= 7) { /* Vial 16-bit keycode tap / down / up */
                uint16_t kc = macros[off] | (macros[off + 1] << 8);
                off += 2;
                if (kc > 0xFF00) {
                    kc = (kc & 0xFF) << 8; /* vial-qmk decode_keycode */
                }
                if (action != 7) {
                    queue_kc(&ev, kc, true, action == 5 ? tap_ms : WAIT_MS);
                }
                if (action != 6) {
                    queue_kc(&ev, kc, false, WAIT_MS);
                }
            }
        } else {
            uint16_t kc = 0;
            if (c >= 0x20 && c <= 0x7E) {
                kc = ascii_kc[c - 0x20];
            } else if (c == '\n') {
                kc = 0x28;
            } else if (c == '\t') {
                kc = 0x2B;
            } else if (c == '\b') {
                kc = 0x2A;
            }
            if (kc) {
                bool shift = kc & 0x8000;
                kc &= 0xFF;
                if (shift) {
                    queue_kc(&ev, 0xE1, true, 0);
                }
                queue_kc(&ev, kc, true, tap_ms);
                queue_kc(&ev, kc, false, shift ? 0 : WAIT_MS);
                if (shift) {
                    queue_kc(&ev, 0xE1, false, WAIT_MS);
                }
            }
        }
    }
}

#define DT_DRV_COMPAT zmk_behavior_ft_vial_macro
static int macro_pressed(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event) {
    play_macro(binding->param1, event.position);
    return ZMK_BEHAVIOR_OPAQUE;
}
static int macro_released(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event) {
    return ZMK_BEHAVIOR_OPAQUE;
}
static const struct behavior_driver_api macro_api = {
    .binding_pressed = macro_pressed,
    .binding_released = macro_released,
};
#define FTV_MACRO_INST(n)                                                                          \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &macro_api);
DT_INST_FOREACH_STATUS_OKAY(FTV_MACRO_INST)
#undef DT_DRV_COMPAT

/* ---------------------------------------------------------------- tap dance */

uint8_t ftv_tap_dance_count(void) { return TD_COUNT; }

int ftv_tap_dance_get(uint8_t idx, uint8_t *out10) {
    if (idx >= TD_COUNT) {
        return -1;
    }
    memcpy(out10, &tds[idx], 10);
    return 0;
}

int ftv_tap_dance_set(uint8_t idx, const uint8_t *in10) {
    if (idx >= TD_COUNT) {
        return -1;
    }
    memcpy(&tds[idx], in10, 10);
    mark_dirty(BIT(1));
    return 0;
}

enum td_phase { TD_IDLE, TD_DOWN, TD_WAIT_NEXT, TD_HOLDING };
static struct {
    enum td_phase phase;
    uint8_t idx;
    uint8_t count;
    uint32_t position;
    uint16_t held_kc;
    struct k_work_delayable timer;
} td;

static uint16_t td_term(void) {
    uint16_t t = tds[td.idx].tapping_term;
    return t ? t : CONFIG_FT_VIAL_TAPPING_TERM_MS;
}

/* finish a pending tap dance as taps (used on timeout and when another key interrupts) */
static void td_finish_taps(void) {
    const struct td_entry *e = &tds[td.idx];
    if (td.count >= 2 && e->on_double_tap) {
        tap_kc(e->on_double_tap, td.position);
    } else {
        for (uint8_t i = 0; i < td.count; i++) {
            tap_kc(e->on_tap, td.position);
        }
    }
    td.phase = TD_IDLE;
}

/* the key is still down past the term (or another key was pressed while it is down): hold */
static void td_start_hold(void) {
    const struct td_entry *e = &tds[td.idx];
    uint16_t kc;
    if (td.count >= 2) {
        if (e->on_tap_hold) {
            kc = e->on_tap_hold;
        } else {
            tap_kc(e->on_tap, td.position);
            kc = e->on_tap;
        }
    } else {
        kc = e->on_hold ? e->on_hold : e->on_tap;
    }
    td.held_kc = kc;
    invoke_kc(kc, td.position, true);
    td.phase = TD_HOLDING;
}

static void td_timer_cb(struct k_work *w) {
    if (td.phase == TD_DOWN) {
        td_start_hold();
    } else if (td.phase == TD_WAIT_NEXT) {
        td_finish_taps();
    }
}

static void td_interrupt(void) {
    k_work_cancel_delayable(&td.timer);
    if (td.phase == TD_DOWN) {
        td_start_hold();
    } else if (td.phase == TD_WAIT_NEXT) {
        td_finish_taps();
    }
}

#define DT_DRV_COMPAT zmk_behavior_ft_vial_tap_dance
static int td_pressed(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event) {
    uint8_t idx = binding->param1;
    if (idx >= TD_COUNT) {
        return ZMK_BEHAVIOR_OPAQUE;
    }
    if (td.phase == TD_WAIT_NEXT && td.idx == idx && td.position == event.position) {
        td.count++;
    } else {
        if (td.phase != TD_IDLE) {
            td_interrupt();
        }
        td.idx = idx;
        td.count = 1;
        td.position = event.position;
    }
    td.phase = TD_DOWN;
    k_work_reschedule(&td.timer, K_MSEC(td_term()));
    return ZMK_BEHAVIOR_OPAQUE;
}

static int td_released(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event) {
    if (td.position != event.position) {
        return ZMK_BEHAVIOR_OPAQUE;
    }
    if (td.phase == TD_HOLDING) {
        invoke_kc(td.held_kc, td.position, false);
        td.phase = TD_IDLE;
    } else if (td.phase == TD_DOWN) {
        const struct td_entry *e = &tds[td.idx];
        bool more_possible = td.count == 1 && (e->on_double_tap || e->on_tap_hold);
        if (more_possible) {
            td.phase = TD_WAIT_NEXT;
            k_work_reschedule(&td.timer, K_MSEC(td_term()));
        } else {
            k_work_cancel_delayable(&td.timer);
            td_finish_taps();
        }
    }
    return ZMK_BEHAVIOR_OPAQUE;
}
static const struct behavior_driver_api td_api = {
    .binding_pressed = td_pressed,
    .binding_released = td_released,
};
#define FTV_TD_INST(n)                                                                             \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &td_api);
DT_INST_FOREACH_STATUS_OKAY(FTV_TD_INST)
#undef DT_DRV_COMPAT

/* ---------------------------------------------------------------- combos */

uint8_t ftv_combo_count(void) { return COMBO_COUNT; }

int ftv_combo_get(uint8_t idx, uint8_t *out10) {
    if (idx >= COMBO_COUNT) {
        return -1;
    }
    memcpy(out10, &combos[idx], 10);
    return 0;
}

int ftv_combo_set(uint8_t idx, const uint8_t *in10) {
    if (idx >= COMBO_COUNT) {
        return -1;
    }
    memcpy(&combos[idx], in10, 10);
    mark_dirty(BIT(2));
    return 0;
}

#define MAX_HELD 4
static struct zmk_position_state_changed_event held[MAX_HELD];
static uint16_t held_kc[MAX_HELD];
static uint8_t held_count;
static int active_combo = -1;            /* combo whose output is currently pressed */
static uint32_t active_positions[MAX_HELD];
static uint8_t active_count;
static struct k_work_delayable combo_timer;

static bool combo_valid(const struct combo_entry *c) { return c->output && c->input[0] && c->input[1]; }

static uint8_t combo_len(const struct combo_entry *c) {
    uint8_t n = 0;
    while (n < 4 && c->input[n]) {
        n++;
    }
    return n;
}

static bool kc_in_combo(const struct combo_entry *c, uint16_t kc) {
    for (int i = 0; i < 4 && c->input[i]; i++) {
        if (c->input[i] == kc) {
            return true;
        }
    }
    return false;
}

/* can the keys held so far (+ kc) still become this combo? */
static bool combo_possible(const struct combo_entry *c, uint16_t extra) {
    if (!combo_valid(c) || !kc_in_combo(c, extra)) {
        return false;
    }
    for (int i = 0; i < held_count; i++) {
        if (!kc_in_combo(c, held_kc[i])) {
            return false;
        }
    }
    return held_count + 1 <= combo_len(c);
}

static uint16_t kc_at(uint32_t position) {
    for (int i = ZMK_KEYMAP_LAYERS_LEN - 1; i >= 0; i--) {
        zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(i);
        if (id == ZMK_KEYMAP_LAYER_ID_INVAL || !zmk_keymap_layer_active(id)) {
            continue;
        }
        const struct zmk_behavior_binding *b = zmk_keymap_get_layer_binding_at_idx(id, position);
        if (b == NULL) {
            continue;
        }
        uint16_t kc = ft_vial_binding_to_qmk(b);
        if (kc != 0x0001) { /* not transparent */
            return kc;
        }
    }
    return 0;
}

static void release_held(void) {
    k_work_cancel_delayable(&combo_timer);
    uint8_t n = held_count;
    held_count = 0;
    for (int i = 0; i < n; i++) {
        if (i == 0) {
            ZMK_EVENT_RELEASE(held[i]);
        } else {
            ZMK_EVENT_RAISE(held[i]);
        }
    }
}

static void combo_timer_cb(struct k_work *w) { release_held(); }

static int combo_down(const struct zmk_position_state_changed *ev) {
    bool any = false;
    for (int i = 0; i < COMBO_COUNT; i++) {
        if (combo_valid(&combos[i])) {
            any = true;
            break;
        }
    }
    if (!any) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    uint16_t kc = kc_at(ev->position);
    bool possible = false;
    for (int i = 0; i < COMBO_COUNT; i++) {
        if (combo_possible(&combos[i], kc)) {
            possible = true;
            if (held_count + 1 == combo_len(&combos[i])) {
                /* complete: press the output, swallow the inputs */
                k_work_cancel_delayable(&combo_timer);
                active_combo = i;
                active_count = 0;
                for (int k = 0; k < held_count; k++) {
                    active_positions[active_count++] = held[k].data.position;
                }
                active_positions[active_count++] = ev->position;
                held_count = 0;
                invoke_kc(combos[i].output, ev->position, true);
                return ZMK_EV_EVENT_HANDLED;
            }
        }
    }
    if (!possible) {
        if (held_count) {
            release_held(); /* held keys first, then this one bubbles */
        }
        return ZMK_EV_EVENT_BUBBLE;
    }
    if (held_count == MAX_HELD) {
        release_held();
        return ZMK_EV_EVENT_BUBBLE;
    }
    held_kc[held_count] = kc;
    held[held_count++] = copy_raised_zmk_position_state_changed(ev);
    k_work_reschedule(&combo_timer, K_MSEC(ftv_qs_combo_term()));
    return ZMK_EV_EVENT_CAPTURED;
}

static int combo_up(const struct zmk_position_state_changed *ev) {
    for (int i = 0; i < active_count; i++) {
        if (active_positions[i] == ev->position) {
            if (active_combo >= 0) {
                invoke_kc(combos[active_combo].output, ev->position, false);
                active_combo = -1;
            }
            active_positions[i] = active_positions[--active_count];
            return ZMK_EV_EVENT_HANDLED;
        }
    }
    for (int i = 0; i < held_count; i++) {
        if (held[i].data.position == ev->position) {
            release_held(); /* press(es) go first, then this release bubbles */
            break;
        }
    }
    return ZMK_EV_EVENT_BUBBLE;
}

int ftv_dynamic_position_event(const zmk_event_t *eh) {
    const struct zmk_position_state_changed *ev = as_zmk_position_state_changed(eh);
    if (ev == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    ftv_trackball_position_event(ev);
    if (ev->state && (td.phase == TD_DOWN || td.phase == TD_WAIT_NEXT) && ev->position != td.position) {
        td_interrupt();
    }
    return ev->state ? combo_down(ev) : combo_up(ev);
}

/* ---------------------------------------------------------------- layout options */

uint32_t ftv_layout_options_get(void) { return layout_options; }

void ftv_layout_options_set(uint32_t val) {
    if (layout_options == val) {
        return;
    }
    layout_options = val;
    ftv_trackball_apply_layout_options(layout_options);
    mark_dirty(BIT(4));
}

void ftv_layout_options_reset(void) {
    dirty &= ~BIT(4);
    layout_options = 0;
    settings_delete("ft_vial/lo");
}

/* ---------------------------------------------------------------- encoders */

#if ZMK_KEYMAP_HAS_SENSORS && ZMK_KEYMAP_SENSORS_LEN > 0

#define _FTV_SENSOR_ENTRY(idx, layer)                                                              \
    {                                                                                              \
        .behavior_dev = DEVICE_DT_NAME(DT_PHANDLE_BY_IDX(layer, sensor_bindings, idx)),            \
        .param1 = COND_CODE_0(DT_PHA_HAS_CELL_AT_IDX(layer, sensor_bindings, idx, param1), (0),    \
                              (DT_PHA_BY_IDX(layer, sensor_bindings, idx, param1))),               \
        .param2 = COND_CODE_0(DT_PHA_HAS_CELL_AT_IDX(layer, sensor_bindings, idx, param2), (0),    \
                              (DT_PHA_BY_IDX(layer, sensor_bindings, idx, param2))),               \
    }

#define _FTV_SENSOR_LAYER(node)                                                                    \
    COND_CODE_1(                                                                                   \
        DT_NODE_HAS_PROP(node, sensor_bindings),                                                   \
        ({LISTIFY(DT_PROP_LEN(node, sensor_bindings), _FTV_SENSOR_ENTRY, (, ), node)}),            \
        ({}))

#define _FTV_LAYERS_FOREACH_SEP(_fn, _sep)                                                         \
    COND_CODE_1(IS_ENABLED(CONFIG_ZMK_KEYMAP_LAYER_REORDERING),                                    \
                (DT_FOREACH_CHILD_SEP(DT_INST(0, zmk_keymap), _fn, _sep)),                         \
                (DT_FOREACH_CHILD_STATUS_OKAY_SEP(DT_INST(0, zmk_keymap), _fn, _sep)))

static const struct zmk_behavior_binding
    stock_sensors[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_SENSORS_LEN] = {
        _FTV_LAYERS_FOREACH_SEP(_FTV_SENSOR_LAYER, (, ))};

static struct sensor_value enc_remainder[ZMK_KEYMAP_SENSORS_LEN];

static void load_stock_encoders(void) {
    for (int l = 0; l < ZMK_KEYMAP_LAYERS_LEN; l++) {
        for (int s = 0; s < ZMK_KEYMAP_SENSORS_LEN; s++) {
            const struct zmk_behavior_binding *sb = &stock_sensors[l][s];
            if (sb->behavior_dev == NULL || strcmp(sb->behavior_dev, "transparent") == 0) {
                encoders[l][s][0] = QK_TRNS;
                encoders[l][s][1] = QK_TRNS;
            } else if (strcmp(sb->behavior_dev, "none") == 0) {
                encoders[l][s][0] = QK_NO;
                encoders[l][s][1] = QK_NO;
            } else if (strcmp(sb->behavior_dev, "enc_key_press") == 0) {
                struct zmk_behavior_binding kp = {.behavior_dev = "key_press"};
                kp.param1 = sb->param2; /* CCW -> dir 0 */
                encoders[l][s][0] = ft_vial_binding_to_qmk(&kp);
                kp.param1 = sb->param1; /* CW -> dir 1 */
                encoders[l][s][1] = ft_vial_binding_to_qmk(&kp);
            } else {
                encoders[l][s][0] = QK_KB + FTV_ZMK_OTHER;
                encoders[l][s][1] = QK_KB + FTV_ZMK_OTHER;
            }
        }
    }
}

uint16_t ftv_encoder_get(uint8_t layer, uint8_t idx, uint8_t dir) {
    zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(layer);
    if (id == ZMK_KEYMAP_LAYER_ID_INVAL || id >= ZMK_KEYMAP_LAYERS_LEN ||
        idx >= ZMK_KEYMAP_SENSORS_LEN || dir > 1) {
        return QK_NO;
    }
    return encoders[id][idx][dir];
}

void ftv_encoder_set(uint8_t layer, uint8_t idx, uint8_t dir, uint16_t kc) {
    zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(layer);
    if (id == ZMK_KEYMAP_LAYER_ID_INVAL || id >= ZMK_KEYMAP_LAYERS_LEN ||
        idx >= ZMK_KEYMAP_SENSORS_LEN || dir > 1) {
        return;
    }
    if (kc == QK_KB + FTV_ZMK_OTHER || encoders[id][idx][dir] == kc) {
        return;
    }
    encoders[id][idx][dir] = kc;
    mark_dirty(BIT(3));
}

void ftv_encoder_reset(void) {
    dirty &= ~BIT(3);
    load_stock_encoders();
    settings_delete("ft_vial/enc");
}

static uint16_t resolve_encoder_kc(uint8_t sensor_index, uint8_t dir) {
    zmk_keymap_layer_id_t def_id = zmk_keymap_layer_default();
    for (int layer_idx = ZMK_KEYMAP_LAYERS_LEN - 1; layer_idx >= 0; layer_idx--) {
        zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(layer_idx);
        if (id == ZMK_KEYMAP_LAYER_ID_INVAL || id >= ZMK_KEYMAP_LAYERS_LEN ||
            !zmk_keymap_layer_active(id)) {
            continue;
        }
        uint16_t kc = encoders[id][sensor_index][dir];
        if (kc != QK_TRNS) {
            return kc;
        }
        if (id == def_id) {
            return QK_NO;
        }
    }
    return QK_NO;
}

int ftv_dynamic_sensor_event(const zmk_event_t *eh) {
    const struct zmk_sensor_event *ev = as_zmk_sensor_event(eh);
    if (ev == NULL || ev->sensor_index >= ZMK_KEYMAP_SENSORS_LEN || ev->channel_data_size == 0) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    const struct zmk_sensor_config *cfg = zmk_sensors_get_config_at_index(ev->sensor_index);
    if (cfg == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    const struct sensor_value value = ev->channel_data[0].value;
    uint8_t approx_dir = (value.val1 > 0 || (value.val1 == 0 && value.val2 > 0)) ? 1 : 0;
    if (resolve_encoder_kc(ev->sensor_index, approx_dir) == QK_KB + FTV_ZMK_OTHER) {
        return ZMK_EV_EVENT_BUBBLE; /* let ZMK's own sensor-bindings handle it */
    }

    int triggers;
    if (value.val1 == 0) {
        triggers = value.val2;
    } else {
        struct sensor_value *rem = &enc_remainder[ev->sensor_index];
        rem->val1 += value.val1;
        rem->val2 += value.val2;
        if (abs(rem->val2) >= 1000000) {
            rem->val1 += rem->val2 / 1000000;
            rem->val2 %= 1000000;
        }
        int trigger_degrees = 360 / MAX(1, cfg->triggers_per_rotation);
        triggers = rem->val1 / trigger_degrees;
        rem->val1 %= trigger_degrees;
    }
    if (triggers == 0) {
        return ZMK_EV_EVENT_HANDLED;
    }

    uint8_t dir = triggers > 0 ? 1 : 0; /* 1 = CW, 0 = CCW */
    int count = triggers > 0 ? triggers : -triggers;
    uint16_t kc = resolve_encoder_kc(ev->sensor_index, dir);
    if (kc == QK_KB + FTV_ZMK_OTHER) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    struct zmk_behavior_binding b;
    if (kc != QK_NO && kc != QK_TRNS && ft_vial_qmk_to_binding(kc, &b)) {
        struct zmk_behavior_binding_event bev = {
            .layer = zmk_keymap_highest_layer_active(),
            .position = ZMK_VIRTUAL_KEY_POSITION_SENSOR(ev->sensor_index),
            .timestamp = ev->timestamp,
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
            .source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
#endif
        };
        for (int i = 0; i < count; i++) {
            zmk_behavior_queue_add(&bev, b, true, CONFIG_FT_VIAL_ENCODER_TAP_MS);
            zmk_behavior_queue_add(&bev, b, false, 0);
        }
    }
    return ZMK_EV_EVENT_HANDLED;
}

#else

uint16_t ftv_encoder_get(uint8_t layer, uint8_t idx, uint8_t dir) { return QK_NO; }
void ftv_encoder_set(uint8_t layer, uint8_t idx, uint8_t dir, uint16_t kc) {}
void ftv_encoder_reset(void) {}
int ftv_dynamic_sensor_event(const zmk_event_t *eh) { return ZMK_EV_EVENT_BUBBLE; }

#endif /* ZMK_KEYMAP_HAS_SENSORS && ZMK_KEYMAP_SENSORS_LEN > 0 */

/* ---------------------------------------------------------------- lighting (VIA qmk_rgblight / qmk_backlight) */

#if IS_ENABLED(CONFIG_ZMK_RGB_UNDERGLOW)
static uint8_t speed_cache = 128;

/* VIA rgblight effect ids: 0 off, 1 solid, 2-5 breathing, 6-8 rainbow mood, 9-14 rainbow swirl */
static int via_to_zmk_effect(uint8_t e) { return e >= 9 ? 3 : e >= 6 ? 2 : e >= 2 ? 1 : 0; }
static uint8_t zmk_to_via_effect(int e) { return e == 3 ? 9 : e == 2 ? 6 : e == 1 ? 2 : 1; }

static bool rgb_get(uint8_t *d) {
    struct zmk_led_hsb c = zmk_rgb_underglow_calc_hue(0);
    bool on = false;
    zmk_rgb_underglow_get_state(&on);
    switch (d[0]) {
    case 0x80: /* brightness */
        d[1] = c.b * 255 / 100;
        return true;
    case 0x81: /* effect */
        d[1] = on ? zmk_to_via_effect(zmk_rgb_underglow_calc_effect(0)) : 0;
        return true;
    case 0x82: /* effect speed */
        d[1] = speed_cache;
        return true;
    case 0x83: /* color */
        d[1] = c.h * 255 / 359;
        d[2] = c.s * 255 / 100;
        return true;
    }
    return false;
}

static bool rgb_set(const uint8_t *d) {
    struct zmk_led_hsb c = zmk_rgb_underglow_calc_hue(0);
    switch (d[0]) {
    case 0x80:
        c.b = d[1] * 100 / 255;
        zmk_rgb_underglow_set_hsb(c);
        return true;
    case 0x81:
        if (d[1] == 0) {
            zmk_rgb_underglow_off();
        } else {
            zmk_rgb_underglow_on();
            zmk_rgb_underglow_select_effect(via_to_zmk_effect(d[1]));
        }
        return true;
    case 0x82:
        speed_cache = d[1];
        for (int i = 0; i < 5; i++) {
            zmk_rgb_underglow_change_spd(-1);
        }
        for (int i = 0; i < d[1] * 4 / 255; i++) {
            zmk_rgb_underglow_change_spd(1);
        }
        return true;
    case 0x83:
        c.h = d[1] * 359 / 255;
        c.s = d[2] * 100 / 255;
        zmk_rgb_underglow_set_hsb(c);
        return true;
    }
    return false;
}
#else
static bool rgb_get(uint8_t *d) { return false; }
static bool rgb_set(const uint8_t *d) { return false; }
#endif

#if IS_ENABLED(CONFIG_ZMK_BACKLIGHT)
/* VIA qmk_backlight: 0x09 brightness 0-255, 0x0A effect (breathing, not in ZMK: always 0) */
static bool bl_get(uint8_t *d) {
    switch (d[0]) {
    case 0x09:
        d[1] = zmk_backlight_is_on() ? zmk_backlight_get_brt() * 255 / 100 : 0;
        return true;
    case 0x0A:
        d[1] = 0;
        return true;
    }
    return false;
}
static bool bl_set(const uint8_t *d) {
    switch (d[0]) {
    case 0x09:
        if (d[1] == 0) {
            zmk_backlight_off();
        } else {
            zmk_backlight_set_brt(MAX(1, d[1] * 100 / 255));
        }
        return true;
    case 0x0A:
        return true;
    }
    return false;
}
#else
static bool bl_get(uint8_t *d) { return false; }
static bool bl_set(const uint8_t *d) { return false; }
#endif

bool ftv_lighting_get(uint8_t *d) { return rgb_get(d) || bl_get(d); }
bool ftv_lighting_set(const uint8_t *d) { return rgb_set(d) || bl_set(d); }

/* ---------------------------------------------------------------- init */

static int ftv_dynamic_init(void) {
    k_work_init_delayable(&store_work, store_work_cb);
    k_work_init_delayable(&td.timer, td_timer_cb);
    k_work_init_delayable(&combo_timer, combo_timer_cb);
#if ZMK_KEYMAP_HAS_SENSORS && ZMK_KEYMAP_SENSORS_LEN > 0
    load_stock_encoders();
#endif
    return 0;
}
SYS_INIT(ftv_dynamic_init, APPLICATION, 90);
