/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 FalbaTech */
/*
 * FalbaTech ft_vial: Vial-configurable trackball input processor and keymap actions.
 *
 * Provides:
 * - zmk,input-processor-ft-vial: dynamic CPI/snipe scaling, scroll mode remapping,
 *   X/Y invert & swap, and Auto-Mouse temporary layer activation.
 * - zmk,behavior-ft-vial-trackball (&ftv_tb): hold/toggle scroll, hold/toggle snipe,
 *   CPI up/down/reset, invert X/Y, swap X/Y, and auto-mouse toggle.
 */
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/input/input.h>
#include <zephyr/dt-bindings/input/input-event-codes.h>
#include <zephyr/settings/settings.h>
#include <zephyr/logging/log.h>
#include <drivers/behavior.h>
#include <drivers/input_processor.h>

#include <zmk/behavior.h>
#include <zmk/keymap.h>
#include <zmk/event_manager.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/events/position_state_changed.h>

#include "ft_vial_trackball.h"
#include "ft_vial_dynamic.h"
#include "ft_vial_keycodes.h"

LOG_MODULE_DECLARE(ft_vial, CONFIG_ZMK_LOG_LEVEL);

#define MAX_TB_DEVS 4

/* Index 0 in each table corresponds to Vial layout_options default (0). */
static const uint16_t cpi_permille[8] = {
    CONFIG_FT_VIAL_TB_DEFAULT_CPI_PCT * 10, 500, 750, 1250, 1500, 2000, 2500, 3000};
static const uint8_t cpi_order[8] = {1, 2, 0, 3, 4, 5, 6, 7}; /* monotonic order */

static const uint16_t snipe_permille[4] = {
    CONFIG_FT_VIAL_TB_SNIPE_PCT * 10, 125, 375, 500};
static const uint16_t scroll_divs[4] = {
    CONFIG_FT_VIAL_TB_SCROLL_DIV, 32, 8, 4};
static const uint16_t automouse_ms[4] = {
    CONFIG_FT_VIAL_TB_AUTOMOUSE_TIMEOUT_MS, 0, 300, 1000};

struct tb_persist {
    uint8_t cpi_idx;
    uint8_t snipe_idx;
    uint8_t scroll_idx;
    uint8_t automouse_idx;
    uint8_t inv_x;
    uint8_t inv_y;
    uint8_t swap_xy;
    uint8_t am_layer;
    uint8_t scroll_layer;
    uint8_t snipe_layer;
} __packed;

static struct tb_persist tb_cfg;
static bool scroll_hold;
static bool scroll_tog;
static bool snipe_hold;
static bool snipe_tog;
static int32_t rem[MAX_TB_DEVS][4]; /* 0:X, 1:Y, 2:WHEEL, 3:HWHEEL */

static struct k_work_delayable tb_store_work;

/* Auto-mouse state */
static bool am_active;
static int am_active_layer = -1;
static int64_t last_key_ts;
static struct k_work am_on_work;
static struct k_work am_off_work;
static struct k_work_delayable am_timer;

/* ---------------------------------------------------------------- persistence & layout_options sync */

static void tb_store_work_cb(struct k_work *w) {
    (void)w;
    settings_save_one("ftv_tb/cfg", &tb_cfg, sizeof(tb_cfg));
}

static uint32_t tb_pack_lo(uint32_t base_lo) {
    uint32_t tb_bits = (((uint32_t)(tb_cfg.am_layer & 0xF)) << 20) |
                       (((uint32_t)(tb_cfg.scroll_layer & 0xF)) << 16) |
                       (((uint32_t)(tb_cfg.snipe_layer & 0xF)) << 12) |
                       ((uint32_t)(tb_cfg.cpi_idx & 0x7) << 9) |
                       ((uint32_t)(tb_cfg.snipe_idx & 0x3) << 7) |
                       ((uint32_t)(tb_cfg.scroll_idx & 0x3) << 5) |
                       ((uint32_t)(tb_cfg.automouse_idx & 0x3) << 3) |
                       ((uint32_t)(tb_cfg.inv_x & 0x1) << 2) |
                       ((uint32_t)(tb_cfg.inv_y & 0x1) << 1) |
                       ((uint32_t)(tb_cfg.swap_xy & 0x1) << 0);
    return (base_lo & ~FTV_TB_LO_MASK) | (tb_bits & FTV_TB_LO_MASK);
}

static void tb_save(void) {
    if (ftv_tb_layout_present()) {
        ftv_layout_options_set(tb_pack_lo(ftv_layout_options_get()));
    }
    k_work_reschedule(&tb_store_work, K_MSEC(1000));
}

static int resolve_tb_layer(uint8_t choice, int kconfig_default) {
    int l;
    if (choice == 1) {
        return -1;
    } else if (choice >= 2) {
        l = (int)choice - 1;
    } else {
        l = kconfig_default;
    }
    if (l <= 0 || l >= ZMK_KEYMAP_LAYERS_LEN) {
        return -1;
    }
    return l;
}

static int am_layer_index(void) {
    return resolve_tb_layer(tb_cfg.am_layer, CONFIG_FT_VIAL_TB_AUTOMOUSE_LAYER);
}

static int scroll_layer_index(void) {
    return resolve_tb_layer(tb_cfg.scroll_layer, CONFIG_FT_VIAL_TB_SCROLL_LAYER);
}

static int snipe_layer_index(void) {
    return resolve_tb_layer(tb_cfg.snipe_layer, CONFIG_FT_VIAL_TB_SNIPE_LAYER);
}

static bool layer_idx_active(int l) {
    if (l <= 0 || l >= ZMK_KEYMAP_LAYERS_LEN) {
        return false;
    }
    zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(l);
    return id != ZMK_KEYMAP_LAYER_ID_INVAL && zmk_keymap_layer_active(id);
}

void ftv_trackball_apply_layout_options(uint32_t lo) {
    if (!ftv_tb_layout_present()) {
        return;
    }
    int old_am = am_layer_index();
    tb_cfg.am_layer = (lo >> 20) & 0xF;
    tb_cfg.scroll_layer = (lo >> 16) & 0xF;
    tb_cfg.snipe_layer = (lo >> 12) & 0xF;
    tb_cfg.cpi_idx = (lo >> 9) & 0x7;
    tb_cfg.snipe_idx = (lo >> 7) & 0x3;
    tb_cfg.scroll_idx = (lo >> 5) & 0x3;
    tb_cfg.automouse_idx = (lo >> 3) & 0x3;
    tb_cfg.inv_x = (lo >> 2) & 0x1;
    tb_cfg.inv_y = (lo >> 1) & 0x1;
    tb_cfg.swap_xy = (lo >> 0) & 0x1;
    if (am_active && am_layer_index() != old_am) {
        k_work_cancel_delayable(&am_timer);
        k_work_submit(&am_off_work);
    }
}

void ftv_trackball_reset(void) {
    memset(&tb_cfg, 0, sizeof(tb_cfg));
    scroll_hold = scroll_tog = snipe_hold = snipe_tog = false;
    memset(rem, 0, sizeof(rem));
    k_work_cancel_delayable(&tb_store_work);
    if (am_active) {
        k_work_cancel_delayable(&am_timer);
        k_work_submit(&am_off_work);
    }
    settings_delete("ftv_tb/cfg");
}

static int tb_settings_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    if (!strcmp(name, "cfg")) {
        struct tb_persist tmp = {0};
        int r = read_cb(cb_arg, &tmp, MIN(len, sizeof(tmp)));
        if (r < 0) {
            return r;
        }
        tmp.cpi_idx &= 0x7;
        tmp.snipe_idx &= 0x3;
        tmp.scroll_idx &= 0x3;
        tmp.automouse_idx &= 0x3;
        tmp.inv_x &= 0x1;
        tmp.inv_y &= 0x1;
        tmp.swap_xy &= 0x1;
        tmp.am_layer &= 0xF;
        tmp.scroll_layer &= 0xF;
        tmp.snipe_layer &= 0xF;
        tb_cfg = tmp;
        return 0;
    }
    return -ENOENT;
}
SETTINGS_STATIC_HANDLER_DEFINE(ftv_tb, "ftv_tb", NULL, tb_settings_set, NULL, NULL);

/* ---------------------------------------------------------------- auto-mouse layer */

static void am_on_cb(struct k_work *w) {
    (void)w;
    int l = am_layer_index();
    if (l < 0 || am_active) {
        return;
    }
    zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(l);
#ifdef ZMK_KEYMAP_LAYERS_FOREACH
    if (id != ZMK_KEYMAP_LAYER_ID_INVAL && zmk_keymap_layer_activate(id, false) == 0) {
#else
    if (id != ZMK_KEYMAP_LAYER_ID_INVAL && zmk_keymap_layer_activate(id) == 0) {
#endif
        am_active = true;
        am_active_layer = l;
    }
}

static void am_off_cb(struct k_work *w) {
    (void)w;
    int l = (am_active_layer >= 0) ? am_active_layer : am_layer_index();
    if (!am_active) {
        return;
    }
    am_active = false;
    am_active_layer = -1;
    if (l < 0) {
        return;
    }
    zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(l);
    if (id != ZMK_KEYMAP_LAYER_ID_INVAL && zmk_keymap_layer_active(id)) {
#ifdef ZMK_KEYMAP_LAYERS_FOREACH
        zmk_keymap_layer_deactivate(id, false);
#else
        zmk_keymap_layer_deactivate(id);
#endif
    }
}

static void am_timer_cb(struct k_work *w) {
    (void)w;
    k_work_submit(&am_off_work);
}

static int am_layer_listener(const zmk_event_t *eh) {
    (void)eh;
    if (am_active && am_active_layer >= 0) {
        zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(am_active_layer);
        if (id != ZMK_KEYMAP_LAYER_ID_INVAL && !zmk_keymap_layer_active(id)) {
            am_active = false;
            am_active_layer = -1;
            k_work_cancel_delayable(&am_timer);
        }
    }
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(ftv_tb_layer, am_layer_listener);
ZMK_SUBSCRIPTION(ftv_tb_layer, zmk_layer_state_changed);

static bool is_pointer_binding(const struct zmk_behavior_binding *b) {
    if (!b || !b->behavior_dev) {
        return false;
    }
    return strcmp(b->behavior_dev, "mouse_key_press") == 0 ||
           strcmp(b->behavior_dev, "mouse_move") == 0 ||
           strcmp(b->behavior_dev, "mouse_scroll") == 0 ||
           strcmp(b->behavior_dev, FTV_B_TRACKBALL) == 0;
}

void ftv_trackball_position_event(const struct zmk_position_state_changed *ev) {
    if (!ev || !ev->state) {
        return;
    }
    int l = am_layer_index();
    if (l >= 0 && am_active) {
        zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(l);
        const struct zmk_behavior_binding *b =
            id != ZMK_KEYMAP_LAYER_ID_INVAL ? zmk_keymap_get_layer_binding_at_idx(id, ev->position) : NULL;
        if (is_pointer_binding(b)) {
            uint16_t timeout = automouse_ms[tb_cfg.automouse_idx & 0x3];
            if (timeout > 0) {
                k_work_reschedule(&am_timer, K_MSEC(timeout));
            }
            return;
        }
        k_work_cancel_delayable(&am_timer);
        k_work_submit(&am_off_work);
    }
    last_key_ts = ev->timestamp;
}

/* ---------------------------------------------------------------- input processor driver */

static int axis_slot(uint16_t code) {
    switch (code) {
    case INPUT_REL_X:
        return 0;
    case INPUT_REL_Y:
        return 1;
    case INPUT_REL_WHEEL:
        return 2;
    case INPUT_REL_HWHEEL:
        return 3;
    default:
        return -1;
    }
}

static int ftv_tb_handle_event(const struct device *dev, struct input_event *event,
                               uint32_t param1, uint32_t param2,
                               struct zmk_input_processor_state *state) {
    (void)dev;
    (void)param1;
    (void)param2;
    if (event->type != INPUT_EV_REL) {
        return ZMK_INPUT_PROC_CONTINUE;
    }
    if (event->code != INPUT_REL_X && event->code != INPUT_REL_Y) {
        return ZMK_INPUT_PROC_CONTINUE;
    }

    if (tb_cfg.swap_xy) {
        event->code = (event->code == INPUT_REL_X) ? INPUT_REL_Y : INPUT_REL_X;
    }
    if ((tb_cfg.inv_x && event->code == INPUT_REL_X) ||
        (tb_cfg.inv_y && event->code == INPUT_REL_Y)) {
        event->value = -event->value;
    }

    bool scroll = scroll_hold || scroll_tog || layer_idx_active(scroll_layer_index());
    bool snipe = snipe_hold || snipe_tog || layer_idx_active(snipe_layer_index());
    if (scroll) {
        if (event->code == INPUT_REL_X) {
            event->code = INPUT_REL_HWHEEL;
        } else {
            event->code = INPUT_REL_WHEEL;
            event->value = -event->value; /* ball up -> scroll up */
        }
    }

    uint8_t dev_idx = (state && state->input_device_index < MAX_TB_DEVS) ? state->input_device_index : 0;
    int slot = axis_slot(event->code);
    if (slot >= 0) {
        int32_t mul, div;
        if (scroll) {
            mul = 1;
            div = MAX(1, scroll_divs[tb_cfg.scroll_idx & 0x3]);
        } else if (snipe) {
            mul = snipe_permille[tb_cfg.snipe_idx & 0x3];
            div = 1000;
        } else {
            mul = cpi_permille[tb_cfg.cpi_idx & 0x7];
            div = 1000;
        }
        int32_t acc = (int32_t)event->value * mul + rem[dev_idx][slot];
        int32_t scaled = acc / div;
        rem[dev_idx][slot] = acc - (scaled * div);
        event->value = (int16_t)CLAMP(scaled, INT16_MIN, INT16_MAX);
    }

    int l = am_layer_index();
    uint16_t timeout = automouse_ms[tb_cfg.automouse_idx & 0x3];
    if (l >= 0 && timeout > 0 && !scroll && event->value != 0) {
        if (!am_active && (k_uptime_get() - last_key_ts) >= CONFIG_FT_VIAL_TB_AUTOMOUSE_IDLE_MS) {
            k_work_submit(&am_on_work);
        }
        k_work_reschedule(&am_timer, K_MSEC(timeout));
    }

    return ZMK_INPUT_PROC_CONTINUE;
}

static struct zmk_input_processor_driver_api ftv_tb_ip_api = {
    .handle_event = ftv_tb_handle_event,
};

#define DT_DRV_COMPAT zmk_input_processor_ft_vial
#define FTV_TB_IP_INST(n)                                                                          \
    DEVICE_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                  \
                          CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &ftv_tb_ip_api);
DT_INST_FOREACH_STATUS_OKAY(FTV_TB_IP_INST)
#undef DT_DRV_COMPAT

/* ---------------------------------------------------------------- trackball action behavior (&ftv_tb) */

static void step_cpi(int delta) {
    int pos = 2; /* index of 100% in cpi_order */
    for (int i = 0; i < 8; i++) {
        if (cpi_order[i] == tb_cfg.cpi_idx) {
            pos = i;
            break;
        }
    }
    pos = CLAMP(pos + delta, 0, 7);
    tb_cfg.cpi_idx = cpi_order[pos];
    tb_save();
}

static int tb_action_pressed(struct zmk_behavior_binding *binding,
                             struct zmk_behavior_binding_event event) {
    (void)event;
    uint16_t action = FTV_TB_SCROLL + binding->param1;
    switch (action) {
    case FTV_TB_SCROLL:
        scroll_hold = true;
        break;
    case FTV_TB_SCROLL_TOG:
        scroll_tog = !scroll_tog;
        break;
    case FTV_TB_SNIPE:
        snipe_hold = true;
        break;
    case FTV_TB_SNIPE_TOG:
        snipe_tog = !snipe_tog;
        break;
    case FTV_TB_CPI_UP:
        step_cpi(1);
        break;
    case FTV_TB_CPI_DN:
        step_cpi(-1);
        break;
    case FTV_TB_CPI_RST:
        tb_cfg.cpi_idx = 0;
        tb_save();
        break;
    case FTV_TB_INV_X:
        tb_cfg.inv_x = !tb_cfg.inv_x;
        tb_save();
        break;
    case FTV_TB_INV_Y:
        tb_cfg.inv_y = !tb_cfg.inv_y;
        tb_save();
        break;
    case FTV_TB_SWAP_XY:
        tb_cfg.swap_xy = !tb_cfg.swap_xy;
        tb_save();
        break;
    case FTV_TB_AUTOMOUSE_TOG:
        tb_cfg.automouse_idx = (tb_cfg.automouse_idx == 1) ? 0 : 1;
        if (tb_cfg.automouse_idx == 1) {
            k_work_cancel_delayable(&am_timer);
            k_work_submit(&am_off_work);
        }
        tb_save();
        break;
    default:
        break;
    }
    return ZMK_BEHAVIOR_OPAQUE;
}

static int tb_action_released(struct zmk_behavior_binding *binding,
                              struct zmk_behavior_binding_event event) {
    (void)event;
    uint16_t action = FTV_TB_SCROLL + binding->param1;
    if (action == FTV_TB_SCROLL) {
        scroll_hold = false;
    } else if (action == FTV_TB_SNIPE) {
        snipe_hold = false;
    }
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api ftv_tb_behavior_api = {
    .binding_pressed = tb_action_pressed,
    .binding_released = tb_action_released,
};

#define DT_DRV_COMPAT zmk_behavior_ft_vial_trackball
#define FTV_TB_BEH_INST(n)                                                                         \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &ftv_tb_behavior_api);
DT_INST_FOREACH_STATUS_OKAY(FTV_TB_BEH_INST)
#undef DT_DRV_COMPAT

static int ftv_tb_init(void) {
    k_work_init_delayable(&tb_store_work, tb_store_work_cb);
    k_work_init(&am_on_work, am_on_cb);
    k_work_init(&am_off_work, am_off_cb);
    k_work_init_delayable(&am_timer, am_timer_cb);
    return 0;
}
SYS_INIT(ftv_tb_init, APPLICATION, 90);
