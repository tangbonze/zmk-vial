/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 FalbaTech */
/*
 * FalbaTech ft_vial: Vial Key Overrides runtime engine for ZMK.
 *
 * Intercepts zmk_keycode_state_changed events ahead of ZMK's hid_listener,
 * matches enabled overrides by active layer, trigger keycode, and active/negative
 * modifiers, suppresses configured modifiers via zmk_hid_masked_modifiers_set(),
 * and dispatches the replacement through ft_vial_qmk_to_binding().
 */
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/settings/settings.h>
#include <zephyr/logging/log.h>

#include <zmk/behavior.h>
#include <zmk/endpoints.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/hid.h>
#include <zmk/keymap.h>
#include <zmk/keys.h>
#include <zmk/virtual_key_position.h>

#include "ft_vial_ko.h"
#include "ft_vial_keycodes.h"

LOG_MODULE_DECLARE(ft_vial, CONFIG_ZMK_LOG_LEVEL);

#define KO_COUNT CONFIG_FT_VIAL_KEY_OVERRIDE_COUNT

#if KO_COUNT > 0

#define KO_OPT_ACT_TRIGGER_DOWN             BIT(0)
#define KO_OPT_ACT_REQUIRED_MOD_DOWN        BIT(1)
#define KO_OPT_ACT_NEGATIVE_MOD_UP          BIT(2)
#define KO_OPT_ONE_MOD                      BIT(3)
#define KO_OPT_NO_REREGISTER_TRIGGER        BIT(4)
#define KO_OPT_NO_UNREGISTER_OTHER_KEY_DOWN BIT(5)
#define KO_OPT_ENABLED                      BIT(7)
#define KO_OPT_ALL_ACTIVATIONS              (BIT(0) | BIT(1) | BIT(2))

#define KO_REPEAT_DELAY_MS 500
#define KO_MOD_DEFER_MS    50
#define KO_VPOS            ZMK_VIRTUAL_KEY_POSITION_COMBO(ZMK_COMBOS_LEN)

struct ko_entry {
    uint16_t trigger;
    uint16_t replacement;
    uint16_t layers;
    uint8_t trigger_mods;
    uint8_t negative_mod_mask;
    uint8_t suppressed_mods;
    uint8_t options;
} __packed;
BUILD_ASSERT(sizeof(struct ko_entry) == 10);

enum ko_defer_kind {
    KO_DEFER_NONE = 0,
    KO_DEFER_REPLACEMENT,
    KO_DEFER_REREGISTER,
};

static struct ko_entry kos[KO_COUNT];
static struct k_work_delayable ko_store_work;
static struct k_work_delayable ko_defer_work;

static bool ko_dispatching;
static int active_idx = -1;
static struct ko_entry active_ko;
static bool active_trigger_is_down;
static bool active_trigger_used_full;
static struct zmk_keycode_state_changed active_trigger_ev;

#define KO_MAX_SUPPRESSED 4

static bool last_nonmod_down;
static struct zmk_keycode_state_changed last_nonmod_ev;
static uint16_t last_nonmod_qmk_full;
static uint16_t last_nonmod_qmk_basic;
static int64_t last_nonmod_time;

static struct zmk_keycode_state_changed suppressed_triggers[KO_MAX_SUPPRESSED];
static bool suppressed_trigger_valid[KO_MAX_SUPPRESSED];

static enum ko_defer_kind defer_kind;
static uint16_t defer_replacement_kc;
static struct zmk_keycode_state_changed defer_reregister_ev;

/* ---------------------------------------------------------------- storage */

static void ko_store_work_cb(struct k_work *w) {
    (void)w;
    settings_save_one("ftv_ko/e", kos, sizeof(kos));
}

static int ko_settings_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    if (strcmp(name, "e") != 0) {
        return -ENOENT;
    }
    memset(kos, 0, sizeof(kos));
    int r = read_cb(cb_arg, kos, MIN(len, sizeof(kos)));
    return r < 0 ? r : 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(ftv_ko, "ftv_ko", NULL, ko_settings_set, NULL, NULL);

/* ---------------------------------------------------------------- helpers */

static inline int ko_send_hid_report(uint16_t usage_page) {
#ifdef ZMK_ENDPOINT_NONE_COUNT
    return zmk_endpoint_send_report(usage_page);
#else
    return zmk_endpoints_send_report(usage_page);
#endif
}

static bool is_hid_key_qmk(uint16_t kc) {
    uint8_t base = kc & 0xFF;
    bool basic = (base >= 0x04 && base <= 0xA4) || (base >= 0xE0 && base <= 0xE7);
    if (!basic) {
        return false;
    }
    return kc <= 0xFF || (kc >= QK_MODS && kc < QK_MOD_TAP);
}

static bool same_kc_ev(const struct zmk_keycode_state_changed *a,
                       const struct zmk_keycode_state_changed *b) {
    return a->usage_page == b->usage_page && a->keycode == b->keycode &&
           a->implicit_modifiers == b->implicit_modifiers &&
           a->explicit_modifiers == b->explicit_modifiers;
}

static bool suppressed_find(const struct zmk_keycode_state_changed *ev, bool remove) {
    for (int i = 0; i < KO_MAX_SUPPRESSED; i++) {
        if (suppressed_trigger_valid[i] && same_kc_ev(ev, &suppressed_triggers[i])) {
            if (remove) {
                suppressed_trigger_valid[i] = false;
            }
            return true;
        }
    }
    return false;
}

static void suppressed_add(const struct zmk_keycode_state_changed *ev) {
    if (suppressed_find(ev, false)) {
        return;
    }
    for (int i = 0; i < KO_MAX_SUPPRESSED; i++) {
        if (!suppressed_trigger_valid[i]) {
            suppressed_triggers[i] = *ev;
            suppressed_trigger_valid[i] = true;
            return;
        }
    }
    suppressed_triggers[0] = *ev;
    suppressed_trigger_valid[0] = true;
}

static bool ko_invoke_kc(uint16_t kc, bool pressed, int64_t ts) {
    struct zmk_behavior_binding b;
    if (kc == QK_NO || !ft_vial_qmk_to_binding(kc, &b)) {
        return false;
    }
    struct zmk_behavior_binding_event bev = {
        .layer = zmk_keymap_highest_layer_active(),
        .position = KO_VPOS,
        .timestamp = ts,
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
        .source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
#endif
    };
    ko_dispatching = true;
    zmk_behavior_invoke_binding(&b, bev, pressed);
    ko_dispatching = false;
    return true;
}

static void ko_send_kc_ev(const struct zmk_keycode_state_changed *tpl, bool state, int64_t ts) {
    struct zmk_keycode_state_changed copy = *tpl;
    copy.state = state;
    copy.timestamp = ts;
    ko_dispatching = true;
    raise_zmk_keycode_state_changed(copy);
    ko_dispatching = false;
}

static void ko_defer_cancel(void) {
    k_work_cancel_delayable(&ko_defer_work);
    defer_kind = KO_DEFER_NONE;
}

static int64_t ko_defer_delay_ms(void) {
    int64_t elapsed = k_uptime_get() - last_nonmod_time;
    if (last_nonmod_time > 0 && elapsed < KO_REPEAT_DELAY_MS) {
        return KO_REPEAT_DELAY_MS - elapsed;
    }
    return KO_MOD_DEFER_MS;
}

static void ko_defer_work_cb(struct k_work *w) {
    (void)w;
    enum ko_defer_kind kind = defer_kind;
    defer_kind = KO_DEFER_NONE;
    if (kind == KO_DEFER_REPLACEMENT && active_idx >= 0) {
        if (!ko_invoke_kc(defer_replacement_kc, true, k_uptime_get()) ||
            !is_hid_key_qmk(defer_replacement_kc)) {
            /* Ensure any suppressed modifiers are flushed even for non-keyboard replacements */
            ko_send_hid_report(HID_USAGE_KEY);
        }
    } else if (kind == KO_DEFER_REREGISTER && active_idx < 0) {
        suppressed_find(&defer_reregister_ev, true);
        ko_send_kc_ev(&defer_reregister_ev, true, k_uptime_get());
    }
}

static bool ko_mods_match(const struct ko_entry *ko, uint8_t mods) {
    if (ko->negative_mod_mask & mods) {
        return false;
    }
    if (ko->trigger_mods == 0) {
        return true;
    }
    if (ko->options & KO_OPT_ONE_MOD) {
        return (ko->trigger_mods & mods) != 0;
    }
    uint8_t req = (ko->trigger_mods & 0x0F) | (ko->trigger_mods >> 4);
    uint8_t act = ko->trigger_mods & mods;
    uint8_t act_one = (act & 0x0F) | (act >> 4);
    return act_one == req;
}

static bool ko_check_activation(const struct ko_entry *ko, bool key_down, bool is_mod_ev) {
    uint8_t opts = ko->options;
    if ((opts & KO_OPT_ALL_ACTIVATIONS) == 0) {
        opts |= KO_OPT_ALL_ACTIVATIONS;
    }
    if (is_mod_ev) {
        return key_down ? (opts & KO_OPT_ACT_REQUIRED_MOD_DOWN) != 0
                        : (opts & KO_OPT_ACT_NEGATIVE_MOD_UP) != 0;
    }
    return key_down && (opts & KO_OPT_ACT_TRIGGER_DOWN) != 0;
}

static void ko_deactivate(bool allow_reregister, bool mod_release_bubbles, int64_t ts) {
    if (active_idx < 0) {
        return;
    }
    bool replacement_was_deferred = (defer_kind == KO_DEFER_REPLACEMENT);
    ko_defer_cancel();

    if (!replacement_was_deferred && active_ko.replacement != QK_NO) {
        ko_invoke_kc(active_ko.replacement, false, ts);
    }

    int mods_changed = zmk_hid_masked_modifiers_clear();
    if (mods_changed > 0 && !mod_release_bubbles) {
        ko_send_hid_report(HID_USAGE_KEY);
    }

    if (allow_reregister && !(active_ko.options & KO_OPT_NO_REREGISTER_TRIGGER) &&
        active_trigger_is_down && active_ko.trigger != QK_NO) {
        defer_reregister_ev = active_trigger_ev;
        defer_kind = KO_DEFER_REREGISTER;
        k_work_reschedule(&ko_defer_work, K_MSEC(ko_defer_delay_ms()));
    }

    active_idx = -1;
    active_trigger_is_down = false;
}

static bool ko_matches_rule_trigger(const struct ko_entry *ko, uint16_t qmk_full, uint16_t qmk_basic,
                                    uint8_t explicit_mods, uint8_t full_mods, bool *used_full) {
    if (qmk_full != 0 && qmk_full != qmk_basic && ko->trigger == qmk_full) {
        *used_full = true;
        return ko_mods_match(ko, explicit_mods);
    }
    if (qmk_basic != 0 && ko->trigger == qmk_basic) {
        *used_full = false;
        return ko_mods_match(ko, full_mods);
    }
    return false;
}

static bool try_activate(const struct zmk_keycode_state_changed *ev, uint16_t qmk_full,
                         uint16_t qmk_basic, bool is_mod_ev, uint8_t explicit_mods,
                         uint8_t full_mods, bool *activated) {
    uint8_t layer = zmk_keymap_highest_layer_active();
    *activated = false;

    for (int i = 0; i < KO_COUNT; i++) {
        const struct ko_entry *ko = &kos[i];
        if (!(ko->options & KO_OPT_ENABLED) || ko->layers == 0 ||
            (ko->trigger == QK_NO && ko->replacement == QK_NO)) {
            continue;
        }
        if (i == active_idx) {
            continue;
        }
        if (layer >= 16 || !(ko->layers & BIT(layer))) {
            continue;
        }
        if (!ko_check_activation(ko, ev->state, is_mod_ev)) {
            continue;
        }

        const bool no_trigger = (ko->trigger == QK_NO);
        bool trigger_down = false;
        bool used_full = false;

        if (no_trigger) {
            if (!ko_mods_match(ko, full_mods)) {
                continue;
            }
        } else if (!is_mod_ev && ev->state &&
                   ko_matches_rule_trigger(ko, qmk_full, qmk_basic, explicit_mods, full_mods,
                                           &used_full)) {
            trigger_down = true;
        } else if (last_nonmod_down &&
                   ko_matches_rule_trigger(ko, last_nonmod_qmk_full, last_nonmod_qmk_basic,
                                           explicit_mods,
                                           explicit_mods | last_nonmod_ev.implicit_modifiers,
                                           &used_full)) {
            trigger_down = false;
        } else {
            continue;
        }

        ko_deactivate(false, false, ev->timestamp);

        active_idx = i;
        active_ko = *ko;
        active_trigger_is_down = !no_trigger;
        active_trigger_used_full = used_full;
        active_trigger_ev = trigger_down ? *ev : last_nonmod_ev;

        if (!trigger_down && !no_trigger && last_nonmod_down) {
            if (!suppressed_find(&last_nonmod_ev, false)) {
                ko_send_kc_ev(&last_nonmod_ev, false, ev->timestamp);
                suppressed_add(&last_nonmod_ev);
            }
        } else if (trigger_down) {
            suppressed_add(ev);
        }

        int masked_changed = zmk_hid_masked_modifiers_set(ko->suppressed_mods);

        if (ko->replacement != QK_NO) {
            if (is_mod_ev) {
                defer_replacement_kc = ko->replacement;
                defer_kind = KO_DEFER_REPLACEMENT;
                k_work_reschedule(&ko_defer_work, K_MSEC(ko_defer_delay_ms()));
                if (masked_changed > 0 && !ev->state) {
                    /* Negative-mod-up bubbles to hid_listener which sends the report */
                } else if (masked_changed > 0 && !trigger_down) {
                    /* Mod-down also bubbles to hid_listener */
                }
            } else {
                bool invoked = ko_invoke_kc(ko->replacement, true, ev->timestamp);
                if (masked_changed > 0 && (!invoked || !is_hid_key_qmk(ko->replacement))) {
                    ko_send_hid_report(HID_USAGE_KEY);
                }
            }
        } else if (trigger_down && masked_changed > 0) {
            ko_send_hid_report(HID_USAGE_KEY);
        }

        *activated = true;
        /* Swallow trigger key down; let mod events continue to hid_listener. */
        return !trigger_down;
    }

    return true;
}

/* ---------------------------------------------------------------- public API */

bool ftv_ko_is_dispatching(void) { return ko_dispatching; }

uint8_t ftv_ko_count(void) { return KO_COUNT; }

int ftv_ko_get(uint8_t idx, uint8_t *out10) {
    if (idx >= KO_COUNT) {
        return -1;
    }
    memcpy(out10, &kos[idx], sizeof(struct ko_entry));
    return 0;
}

int ftv_ko_set(uint8_t idx, const uint8_t *in10) {
    if (idx >= KO_COUNT) {
        return -1;
    }
    if (active_idx == idx) {
        ko_deactivate(false, false, k_uptime_get());
    }
    memcpy(&kos[idx], in10, sizeof(struct ko_entry));
    k_work_reschedule(&ko_store_work, K_MSEC(CONFIG_FT_VIAL_SAVE_DELAY_MS));
    return 0;
}

void ftv_ko_reset(void) {
    k_work_cancel_delayable(&ko_store_work);
    ko_deactivate(false, false, k_uptime_get());
    last_nonmod_down = false;
    memset(suppressed_trigger_valid, 0, sizeof(suppressed_trigger_valid));
    memset(kos, 0, sizeof(kos));
    settings_delete("ftv_ko/e");
}

int ftv_ko_keycode_event(const zmk_event_t *eh) {
    if (ko_dispatching) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    const struct zmk_keycode_state_changed *ev = as_zmk_keycode_state_changed(eh);
    if (ev == NULL) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    bool any_enabled = (active_idx >= 0) || (defer_kind == KO_DEFER_REREGISTER);
    for (int i = 0; !any_enabled && i < KO_COUNT; i++) {
        if (kos[i].options & KO_OPT_ENABLED) {
            any_enabled = true;
        }
    }
    if (!any_enabled) {
        return ZMK_EV_EVENT_BUBBLE;
    }

    const bool is_mod_ev = is_mod(ev->usage_page, ev->keycode);
    uint8_t explicit_mods = zmk_hid_get_explicit_mods();
    if (is_mod_ev) {
        uint8_t mod_bits = BIT(ev->keycode - HID_USAGE_KEY_KEYBOARD_LEFTCONTROL) |
                           ev->explicit_modifiers;
        if (ev->state) {
            explicit_mods |= mod_bits;
        } else {
            explicit_mods &= ~mod_bits;
        }
    } else {
        explicit_mods |= ev->explicit_modifiers;
    }
    const uint8_t full_mods = explicit_mods | ev->implicit_modifiers;

    uint16_t qmk_basic = 0;
    uint16_t qmk_full = ft_vial_hid_to_qmk(ev->usage_page, ev->keycode, ev->implicit_modifiers,
                                           &qmk_basic);

    if (!is_mod_ev) {
        if (ev->state) {
            ko_defer_cancel();
            suppressed_find(ev, true);
            last_nonmod_down = true;
            last_nonmod_ev = *ev;
            last_nonmod_qmk_full = qmk_full;
            last_nonmod_qmk_basic = qmk_basic;
            last_nonmod_time = k_uptime_get();
        } else {
            bool cancelled_rereg =
                (defer_kind == KO_DEFER_REREGISTER && same_kc_ev(ev, &defer_reregister_ev));
            bool was_suppressed = suppressed_find(ev, true);
            if (last_nonmod_down && same_kc_ev(ev, &last_nonmod_ev)) {
                if (defer_kind == KO_DEFER_REPLACEMENT) {
                    ko_defer_cancel();
                }
                last_nonmod_down = false;
                last_nonmod_time = 0;
            }
            if (cancelled_rereg) {
                ko_defer_cancel();
                return ZMK_EV_EVENT_HANDLED;
            }
            if (was_suppressed && !(active_idx >= 0 && active_trigger_is_down &&
                                    same_kc_ev(ev, &active_trigger_ev))) {
                return ZMK_EV_EVENT_HANDLED;
            }
        }
    }

    bool forward_event = true;
    bool activated = false;

    if (is_mod_ev || ev->state) {
        forward_event =
            try_activate(ev, qmk_full, qmk_basic, is_mod_ev, explicit_mods, full_mods, &activated);
    }

    if (!activated && active_idx >= 0) {
        if (is_mod_ev) {
            uint8_t check_mods = (active_trigger_is_down && !active_trigger_used_full)
                                     ? (explicit_mods | active_trigger_ev.implicit_modifiers)
                                     : explicit_mods;
            if (!ko_mods_match(&active_ko, check_mods)) {
                ko_deactivate(true, true, ev->timestamp);
            }
        } else {
            bool is_active_trigger = active_trigger_is_down && same_kc_ev(ev, &active_trigger_ev);
            if (is_active_trigger && !ev->state) {
                active_trigger_is_down = false;
                ko_deactivate(false, false, ev->timestamp);
                return ZMK_EV_EVENT_HANDLED;
            } else if (ev->state && !(active_ko.options & KO_OPT_NO_UNREGISTER_OTHER_KEY_DOWN)) {
                ko_deactivate(false, false, ev->timestamp);
            }
        }
    }

    return forward_event ? ZMK_EV_EVENT_BUBBLE : ZMK_EV_EVENT_HANDLED;
}

static int ftv_ko_init(void) {
    k_work_init_delayable(&ko_store_work, ko_store_work_cb);
    k_work_init_delayable(&ko_defer_work, ko_defer_work_cb);
    return 0;
}
SYS_INIT(ftv_ko_init, APPLICATION, 90);

#else /* KO_COUNT == 0 */

bool ftv_ko_is_dispatching(void) { return false; }

uint8_t ftv_ko_count(void) { return 0; }
int ftv_ko_get(uint8_t idx, uint8_t *out10) {
    (void)idx;
    (void)out10;
    return -1;
}
int ftv_ko_set(uint8_t idx, const uint8_t *in10) {
    (void)idx;
    (void)in10;
    return -1;
}
void ftv_ko_reset(void) {}
int ftv_ko_keycode_event(const zmk_event_t *eh) {
    (void)eh;
    return ZMK_EV_EVENT_BUBBLE;
}

#endif /* KO_COUNT > 0 */
