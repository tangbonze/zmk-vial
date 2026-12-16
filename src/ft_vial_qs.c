/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 FalbaTech */
/*
 * FalbaTech ft_vial: QMK Settings runtime engine for ZMK.
 *
 * Supported QSIDs (out-of-tree, no ZMK core changes):
 * - QSID 1:  Grave Escape overrides (Alt/Ctrl/GUI/Shift always send Escape)
 * - QSID 2:  Combo term (ms) for Vial dynamic combos
 * - QSID 5:  One Shot Keys tap-toggle count (0..50; >=2 locks until tapped again)
 * - QSID 6:  One Shot Keys timeout (ms)
 * - QSID 18: Tap code delay (ms) for Vial macros
 * - QSID 21: Magic settings (key/modifier swaps & no-GUI; NKRO bit 7 is compile-time in ZMK)
 */
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/logging/log.h>

#include <zmk/behavior.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/hid.h>
#include <zmk/keymap.h>
#include <zmk/keys.h>
#include <zmk/virtual_key_position.h>

#include "ft_vial_qs.h"

LOG_MODULE_DECLARE(ft_vial, CONFIG_ZMK_LOG_LEVEL);

#define QSID_GRAVE_ESC      1
#define QSID_COMBO_TERM     2
#define QSID_OSK_TAP_TOGGLE 5
#define QSID_OSK_TIMEOUT    6
#define QSID_TAP_CODE_DELAY 18
#define QSID_MAGIC          21

#define MAGIC_SWAP_CTL_CAPS BIT(0)
#define MAGIC_CAPS_TO_CTL   BIT(1)
#define MAGIC_SWAP_LALT_GUI BIT(2)
#define MAGIC_SWAP_RALT_GUI BIT(3)
#define MAGIC_NO_GUI        BIT(4)
#define MAGIC_SWAP_GRV_ESC  BIT(5)
#define MAGIC_SWAP_BSLS_BSP BIT(6)
#define MAGIC_NKRO          BIT(7) /* stored only; ZMK NKRO/HKRO is compile-time */
#define MAGIC_SWAP_LCTL_GUI BIT(8)
#define MAGIC_SWAP_RCTL_GUI BIT(9)
#define MAGIC_KEY_MASK                                                                             \
    (MAGIC_SWAP_CTL_CAPS | MAGIC_CAPS_TO_CTL | MAGIC_SWAP_LALT_GUI | MAGIC_SWAP_RALT_GUI |         \
     MAGIC_NO_GUI | MAGIC_SWAP_GRV_ESC | MAGIC_SWAP_BSLS_BSP | MAGIC_SWAP_LCTL_GUI |               \
     MAGIC_SWAP_RCTL_GUI)

#define DEFAULT_OSK_TIMEOUT    1000
#define DEFAULT_TAP_CODE_DELAY 10

#define MAX_GRESC 4
#define MAX_OSK   4

struct ftv_qs_data {
    uint16_t combo_term;
    uint16_t osk_timeout;
    uint16_t tap_code_delay;
    uint8_t grave_esc;
    uint8_t osk_tap_toggle;
    uint32_t magic;
} __packed;

static struct ftv_qs_data qs = {
    .combo_term = CONFIG_FT_VIAL_COMBO_TERM_MS,
    .osk_timeout = DEFAULT_OSK_TIMEOUT,
    .tap_code_delay = DEFAULT_TAP_CODE_DELAY,
};
static struct k_work_delayable qs_store_work;

static const uint16_t supported_qsids[] = {
    QSID_GRAVE_ESC, QSID_COMBO_TERM, QSID_OSK_TAP_TOGGLE,
    QSID_OSK_TIMEOUT, QSID_TAP_CODE_DELAY, QSID_MAGIC,
};

/* ---------------------------------------------------------------- grave escape */

struct gresc_slot {
    bool active;
    uint32_t position;
    uint8_t keycode;
};

static struct gresc_slot gresc_slots[MAX_GRESC];

/* ---------------------------------------------------------------- one shot keys */

enum osk_state {
    OSK_IDLE = 0,
    OSK_HELD_NO_OTHER,
    OSK_HELD_USED,
    OSK_ARMED,
    OSK_WAIT_MOD_UP,
    OSK_LOCKED,
};

struct osk_slot {
    enum osk_state state;
    uint32_t position;
    uint32_t param1;
    uint8_t tap_count;
    uint16_t mod_up_page;
    uint32_t mod_up_kc;
    struct k_work_delayable timer;
};

static struct osk_slot osk_slots[MAX_OSK];
static bool osk_dispatching;
static bool osk_unlock_pending[MAX_OSK];
static uint32_t osk_unlock_pos[MAX_OSK];

/* ---------------------------------------------------------------- defaults & settings */

static void qs_load_defaults(void) {
    qs.combo_term = CONFIG_FT_VIAL_COMBO_TERM_MS;
    qs.osk_timeout = DEFAULT_OSK_TIMEOUT;
    qs.tap_code_delay = DEFAULT_TAP_CODE_DELAY;
    qs.grave_esc = 0;
    qs.osk_tap_toggle = 0;
    qs.magic = 0;
}

static void qs_store_work_cb(struct k_work *w) {
    (void)w;
    settings_save_one("ftv_qs/s", &qs, sizeof(qs));
}

static int qs_settings_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    if (strcmp(name, "s") != 0) {
        return -ENOENT;
    }
    qs_load_defaults();
    int r = read_cb(cb_arg, &qs, MIN(len, sizeof(qs)));
    return r < 0 ? r : 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(ftv_qs, "ftv_qs", NULL, qs_settings_set, NULL, NULL);

/* ---------------------------------------------------------------- helpers */

static const struct zmk_behavior_binding *active_binding_at(uint32_t position) {
    for (int i = ZMK_KEYMAP_LAYERS_LEN - 1; i >= 0; i--) {
        zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(i);
        if (id == ZMK_KEYMAP_LAYER_ID_INVAL || !zmk_keymap_layer_active(id)) {
            continue;
        }
        const struct zmk_behavior_binding *b = zmk_keymap_get_layer_binding_at_idx(id, position);
        if (b && b->behavior_dev && strcmp(b->behavior_dev, "transparent") != 0) {
            return b;
        }
    }
    return NULL;
}

static void osk_send_kp(uint32_t encoded, bool pressed, int64_t ts) {
    struct zmk_behavior_binding b = {
        .behavior_dev = "key_press",
        .param1 = encoded,
        .param2 = 0,
    };
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_LOCAL_IDS_IN_BINDINGS)
    b.local_id = zmk_behavior_get_local_id("key_press");
#endif
    struct zmk_behavior_binding_event bev = {
        .layer = zmk_keymap_highest_layer_active(),
        .position = ZMK_VIRTUAL_KEY_POSITION_COMBO(ZMK_COMBOS_LEN),
        .timestamp = ts,
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
        .source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
#endif
    };
    osk_dispatching = true;
    zmk_behavior_invoke_binding(&b, bev, pressed);
    osk_dispatching = false;
}

static void osk_release_slot(struct osk_slot *s, int64_t ts) {
    if (s->state == OSK_IDLE) {
        return;
    }
    k_work_cancel_delayable(&s->timer);
    uint32_t p1 = s->param1;
    s->state = OSK_IDLE;
    s->tap_count = 0;
    s->mod_up_page = 0;
    s->mod_up_kc = 0;
    osk_send_kp(p1, false, ts);
}

static void osk_timer_cb(struct k_work *w) {
    struct k_work_delayable *dw = k_work_delayable_from_work(w);
    struct osk_slot *s = CONTAINER_OF(dw, struct osk_slot, timer);
    if (s->state == OSK_ARMED) {
        osk_release_slot(s, k_uptime_get());
    }
}

/* ---------------------------------------------------------------- Magic (QSID 21) */

static uint8_t magic_transform_mods(uint8_t mods) {
    uint32_t m = qs.magic;
    if (m & MAGIC_SWAP_LALT_GUI) {
        bool a = (mods & MOD_LALT) != 0, g = (mods & MOD_LGUI) != 0;
        if (a != g) {
            mods ^= (MOD_LALT | MOD_LGUI);
        }
    }
    if (m & MAGIC_SWAP_RALT_GUI) {
        bool a = (mods & MOD_RALT) != 0, g = (mods & MOD_RGUI) != 0;
        if (a != g) {
            mods ^= (MOD_RALT | MOD_RGUI);
        }
    }
    if (m & MAGIC_SWAP_LCTL_GUI) {
        bool c = (mods & MOD_LCTL) != 0, g = (mods & MOD_LGUI) != 0;
        if (c != g) {
            mods ^= (MOD_LCTL | MOD_LGUI);
        }
    }
    if (m & MAGIC_SWAP_RCTL_GUI) {
        bool c = (mods & MOD_RCTL) != 0, g = (mods & MOD_RGUI) != 0;
        if (c != g) {
            mods ^= (MOD_RCTL | MOD_RGUI);
        }
    }
    if (m & MAGIC_NO_GUI) {
        mods &= ~(MOD_LGUI | MOD_RGUI);
    }
    return mods;
}

int ftv_qs_magic_keycode_event(const zmk_event_t *eh) {
    if ((qs.magic & MAGIC_KEY_MASK) == 0) {
        return ZMK_EV_EVENT_BUBBLE;
    }
    struct zmk_keycode_state_changed *ev = as_zmk_keycode_state_changed(eh);
    if (ev == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    ev->implicit_modifiers = magic_transform_mods(ev->implicit_modifiers);
    ev->explicit_modifiers = magic_transform_mods(ev->explicit_modifiers);

    if (ev->usage_page != HID_USAGE_KEY) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    const uint32_t m = qs.magic;
    switch (ev->keycode) {
    case 0x39: /* CAPS_LOCK */
    case 0x82: /* LOCKING_CAPS_LOCK */
        if (m & (MAGIC_SWAP_CTL_CAPS | MAGIC_CAPS_TO_CTL)) {
            ev->keycode = 0xE0;
        }
        break;
    case 0xE0: /* LCTRL */
        if (m & MAGIC_SWAP_CTL_CAPS) {
            ev->keycode = 0x39;
        } else if (m & MAGIC_SWAP_LCTL_GUI) {
            if (m & MAGIC_NO_GUI) {
                return ZMK_EV_EVENT_HANDLED;
            }
            ev->keycode = 0xE3;
        }
        break;
    case 0xE2: /* LALT */
        if (m & MAGIC_SWAP_LALT_GUI) {
            if (m & MAGIC_NO_GUI) {
                return ZMK_EV_EVENT_HANDLED;
            }
            ev->keycode = 0xE3;
        }
        break;
    case 0xE3: /* LGUI */
        if (m & MAGIC_SWAP_LALT_GUI) {
            ev->keycode = 0xE2;
        } else if (m & MAGIC_SWAP_LCTL_GUI) {
            ev->keycode = 0xE0;
        } else if (m & MAGIC_NO_GUI) {
            return ZMK_EV_EVENT_HANDLED;
        }
        break;
    case 0xE4: /* RCTRL */
        if (m & MAGIC_SWAP_RCTL_GUI) {
            if (m & MAGIC_NO_GUI) {
                return ZMK_EV_EVENT_HANDLED;
            }
            ev->keycode = 0xE7;
        }
        break;
    case 0xE6: /* RALT */
        if (m & MAGIC_SWAP_RALT_GUI) {
            if (m & MAGIC_NO_GUI) {
                return ZMK_EV_EVENT_HANDLED;
            }
            ev->keycode = 0xE7;
        }
        break;
    case 0xE7: /* RGUI */
        if (m & MAGIC_SWAP_RALT_GUI) {
            ev->keycode = 0xE6;
        } else if (m & MAGIC_SWAP_RCTL_GUI) {
            ev->keycode = 0xE4;
        } else if (m & MAGIC_NO_GUI) {
            return ZMK_EV_EVENT_HANDLED;
        }
        break;
    case 0x35: /* GRAVE */
        if (m & MAGIC_SWAP_GRV_ESC) {
            ev->keycode = 0x29;
        }
        break;
    case 0x29: /* ESCAPE */
        if (m & MAGIC_SWAP_GRV_ESC) {
            ev->keycode = 0x35;
        }
        break;
    case 0x31: /* BACKSLASH */
        if (m & MAGIC_SWAP_BSLS_BSP) {
            ev->keycode = 0x2A;
        }
        break;
    case 0x2A: /* BACKSPACE */
        if (m & MAGIC_SWAP_BSLS_BSP) {
            ev->keycode = 0x31;
        }
        break;
    default:
        break;
    }

    return ZMK_EV_EVENT_BUBBLE;
}

/* ---------------------------------------------------------------- Position proxies (Grave Escape & OSK) */

static int handle_gresc_down(uint32_t position, int64_t ts) {
    uint8_t mods = zmk_hid_get_explicit_mods();
    bool alt = (mods & (MOD_LALT | MOD_RALT)) != 0;
    bool ctl = (mods & (MOD_LCTL | MOD_RCTL)) != 0;
    bool gui = (mods & (MOD_LGUI | MOD_RGUI)) != 0;
    bool sft = (mods & (MOD_LSFT | MOD_RSFT)) != 0;

    bool force_esc = ((qs.grave_esc & BIT(0)) && alt) || ((qs.grave_esc & BIT(1)) && ctl) ||
                     ((qs.grave_esc & BIT(2)) && gui) || ((qs.grave_esc & BIT(3)) && sft);
    uint8_t kc = (!force_esc && (sft || gui)) ? 0x35 : 0x29; /* GRAVE : ESC */

    for (int i = 0; i < MAX_GRESC; i++) {
        if (!gresc_slots[i].active) {
            gresc_slots[i].active = true;
            gresc_slots[i].position = position;
            gresc_slots[i].keycode = kc;
            break;
        }
    }
    raise_zmk_keycode_state_changed_from_encoded(ZMK_HID_USAGE(HID_USAGE_KEY, kc), true, ts);
    return ZMK_EV_EVENT_HANDLED;
}

static bool handle_gresc_up(uint32_t position, int64_t ts) {
    for (int i = 0; i < MAX_GRESC; i++) {
        if (gresc_slots[i].active && gresc_slots[i].position == position) {
            uint8_t kc = gresc_slots[i].keycode;
            gresc_slots[i].active = false;
            raise_zmk_keycode_state_changed_from_encoded(ZMK_HID_USAGE(HID_USAGE_KEY, kc), false,
                                                         ts);
            return true;
        }
    }
    return false;
}

static int handle_osk_down(uint32_t position, uint32_t param1, int64_t ts) {
    /* First check if this param1 already has an active OSK slot */
    for (int i = 0; i < MAX_OSK; i++) {
        struct osk_slot *s = &osk_slots[i];
        if (s->state == OSK_IDLE || s->param1 != param1) {
            continue;
        }
        if (s->state == OSK_LOCKED) {
            osk_release_slot(s, ts);
            for (int u = 0; u < MAX_OSK; u++) {
                if (!osk_unlock_pending[u]) {
                    osk_unlock_pending[u] = true;
                    osk_unlock_pos[u] = position;
                    break;
                }
            }
            return ZMK_EV_EVENT_HANDLED;
        }
        if (s->state == OSK_ARMED || s->state == OSK_WAIT_MOD_UP) {
            k_work_cancel_delayable(&s->timer);
            s->state = OSK_HELD_NO_OTHER;
            s->position = position;
            s->tap_count++;
            s->mod_up_page = 0;
            s->mod_up_kc = 0;
            return ZMK_EV_EVENT_HANDLED;
        }
    }

    for (int i = 0; i < MAX_OSK; i++) {
        struct osk_slot *s = &osk_slots[i];
        if (s->state == OSK_IDLE) {
            s->state = OSK_HELD_NO_OTHER;
            s->position = position;
            s->param1 = param1;
            s->tap_count = 1;
            s->mod_up_page = 0;
            s->mod_up_kc = 0;
            osk_send_kp(param1, true, ts);
            return ZMK_EV_EVENT_HANDLED;
        }
    }

    return ZMK_EV_EVENT_BUBBLE;
}

static bool handle_osk_up(uint32_t position, int64_t ts) {
    for (int u = 0; u < MAX_OSK; u++) {
        if (osk_unlock_pending[u] && osk_unlock_pos[u] == position) {
            osk_unlock_pending[u] = false;
            return true;
        }
    }

    for (int i = 0; i < MAX_OSK; i++) {
        struct osk_slot *s = &osk_slots[i];
        if ((s->state == OSK_HELD_NO_OTHER || s->state == OSK_HELD_USED) &&
            s->position == position) {
            if (s->state == OSK_HELD_USED) {
                osk_release_slot(s, ts);
            } else if (qs.osk_tap_toggle >= 2 && s->tap_count >= qs.osk_tap_toggle) {
                s->state = OSK_LOCKED;
            } else {
                s->state = OSK_ARMED;
                if (qs.osk_timeout > 0) {
                    k_work_reschedule(&s->timer, K_MSEC(qs.osk_timeout));
                }
            }
            return true;
        }
    }
    return false;
}

int ftv_qs_position_event(const zmk_event_t *eh) {
    const struct zmk_position_state_changed *ev = as_zmk_position_state_changed(eh);
    if (ev == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    if (!ev->state) {
        if (handle_gresc_up(ev->position, ev->timestamp)) {
            return ZMK_EV_EVENT_HANDLED;
        }
        if (handle_osk_up(ev->position, ev->timestamp)) {
            return ZMK_EV_EVENT_HANDLED;
        }
        return ZMK_EV_EVENT_BUBBLE;
    }

    const struct zmk_behavior_binding *b = active_binding_at(ev->position);
    if (b == NULL || b->behavior_dev == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    if (strcmp(b->behavior_dev, "grave_escape") == 0) {
        return handle_gresc_down(ev->position, ev->timestamp);
    }
    if (strcmp(b->behavior_dev, "sticky_key") == 0) {
        return handle_osk_down(ev->position, b->param1, ev->timestamp);
    }

    return ZMK_EV_EVENT_BUBBLE;
}

int ftv_qs_osk_keycode_event(const zmk_event_t *eh, const struct zmk_listener *self) {
    if (osk_dispatching) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    const struct zmk_keycode_state_changed *ev = as_zmk_keycode_state_changed(eh);
    if (ev == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    if (ev->state && is_mod(ev->usage_page, ev->keycode)) {
        /* Allow stacking sticky keys or combining with explicit modifiers */
        return ZMK_EV_EVENT_BUBBLE;
    }

    bool release_after = false;
    struct osk_slot *to_release[MAX_OSK] = {NULL};

    for (int i = 0; i < MAX_OSK; i++) {
        struct osk_slot *s = &osk_slots[i];
        if (ev->state) {
            if (s->state == OSK_HELD_NO_OTHER) {
                s->state = OSK_HELD_USED;
            } else if (s->state == OSK_ARMED) {
                k_work_cancel_delayable(&s->timer);
                s->state = OSK_WAIT_MOD_UP;
                s->mod_up_page = ev->usage_page;
                s->mod_up_kc = ev->keycode;
            }
        } else {
            if (s->state == OSK_WAIT_MOD_UP && s->mod_up_page == ev->usage_page &&
                s->mod_up_kc == ev->keycode) {
                to_release[i] = s;
                release_after = true;
            }
        }
    }

    if (!release_after) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    struct zmk_keycode_state_changed_event dupe = copy_raised_zmk_keycode_state_changed(ev);
    zmk_event_manager_raise_after(&dupe.header, self);

    for (int i = 0; i < MAX_OSK; i++) {
        if (to_release[i] != NULL) {
            osk_release_slot(to_release[i], ev->timestamp);
        }
    }

    return ZMK_EV_EVENT_CAPTURED;
}

/* ---------------------------------------------------------------- Vial QMK Settings protocol */

void ftv_qs_query(uint16_t qsid_gt, uint8_t *out32) {
    memset(out32, 0xFF, 32);
    uint8_t off = 0;
    for (size_t i = 0; i < ARRAY_SIZE(supported_qsids) && off + 2 <= 32; i++) {
        if (supported_qsids[i] > qsid_gt) {
            sys_put_le16(supported_qsids[i], &out32[off]);
            off += 2;
        }
    }
}

int ftv_qs_get(uint16_t qsid, uint8_t *out, uint8_t maxsz) {
    switch (qsid) {
    case QSID_GRAVE_ESC:
        if (maxsz < 1) {
            return -1;
        }
        out[0] = qs.grave_esc;
        return 0;
    case QSID_COMBO_TERM:
        if (maxsz < 2) {
            return -1;
        }
        sys_put_le16(qs.combo_term, out);
        return 0;
    case QSID_OSK_TAP_TOGGLE:
        if (maxsz < 1) {
            return -1;
        }
        out[0] = qs.osk_tap_toggle;
        return 0;
    case QSID_OSK_TIMEOUT:
        if (maxsz < 2) {
            return -1;
        }
        sys_put_le16(qs.osk_timeout, out);
        return 0;
    case QSID_TAP_CODE_DELAY:
        if (maxsz < 2) {
            return -1;
        }
        sys_put_le16(qs.tap_code_delay, out);
        return 0;
    case QSID_MAGIC:
        if (maxsz < 4) {
            return -1;
        }
        sys_put_le32(qs.magic, out);
        return 0;
    default:
        return -1;
    }
}

int ftv_qs_set(uint16_t qsid, const uint8_t *in, uint8_t sz) {
    switch (qsid) {
    case QSID_GRAVE_ESC:
        if (sz < 1) {
            return -1;
        }
        qs.grave_esc = in[0] & 0x0F;
        break;
    case QSID_COMBO_TERM:
        if (sz < 2) {
            return -1;
        }
        qs.combo_term = MIN(sys_get_le16(in), 10000);
        break;
    case QSID_OSK_TAP_TOGGLE:
        if (sz < 1) {
            return -1;
        }
        qs.osk_tap_toggle = MIN(in[0], 50);
        if (qs.osk_tap_toggle < 2) {
            for (int i = 0; i < MAX_OSK; i++) {
                if (osk_slots[i].state == OSK_LOCKED) {
                    osk_release_slot(&osk_slots[i], k_uptime_get());
                }
            }
        }
        break;
    case QSID_OSK_TIMEOUT:
        if (sz < 2) {
            return -1;
        }
        qs.osk_timeout = MIN(sys_get_le16(in), 60000);
        break;
    case QSID_TAP_CODE_DELAY:
        if (sz < 2) {
            return -1;
        }
        qs.tap_code_delay = MIN(sys_get_le16(in), 1000);
        break;
    case QSID_MAGIC:
        if (sz < 4) {
            return -1;
        }
        qs.magic = sys_get_le32(in) & 0x03FF;
        break;
    default:
        return -1;
    }

    k_work_reschedule(&qs_store_work, K_MSEC(CONFIG_FT_VIAL_SAVE_DELAY_MS));
    return 0;
}

void ftv_qs_reset(void) {
    k_work_cancel_delayable(&qs_store_work);
    for (int i = 0; i < MAX_OSK; i++) {
        osk_release_slot(&osk_slots[i], k_uptime_get());
    }
    memset(osk_unlock_pending, 0, sizeof(osk_unlock_pending));
    memset(gresc_slots, 0, sizeof(gresc_slots));
    qs_load_defaults();
    settings_delete("ftv_qs/s");
}

uint16_t ftv_qs_combo_term(void) { return qs.combo_term; }
uint16_t ftv_qs_tap_code_delay(void) { return qs.tap_code_delay; }

static int ftv_qs_init(void) {
    k_work_init_delayable(&qs_store_work, qs_store_work_cb);
    for (int i = 0; i < MAX_OSK; i++) {
        k_work_init_delayable(&osk_slots[i].timer, osk_timer_cb);
    }
    return 0;
}
SYS_INIT(ftv_qs_init, APPLICATION, 90);
