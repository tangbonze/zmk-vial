/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 FalbaTech */
/* FalbaTech ft_vial: QMK (Vial protocol 6) keycodes <-> ZMK behavior bindings. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <zmk/behavior.h>
#include <zephyr/sys/util.h>

/* QMK keycode ranges used by Vial (quantum/keycodes.h, VIA protocol 9) */
#define QK_NO 0x0000
#define QK_TRNS 0x0001
#define QK_MODS 0x0100
#define QK_MOD_TAP 0x2000
#define QK_LAYER_TAP 0x4000
#define QK_TO 0x5200
#define QK_MOMENTARY 0x5220
#define QK_TOGGLE_LAYER 0x5260
#define QK_ONE_SHOT_LAYER 0x5280
#define QK_ONE_SHOT_MOD 0x52A0
#define QK_BOOTLOADER 0x7C00
#define QK_KB 0x7E00

/* Custom keycodes (QK_KB + n), listed in the same order as "customKeycodes" in vial.json */
enum ft_vial_custom {
    FTV_BT_SEL_0 = 0, /* .. FTV_BT_SEL_0 + 4 */
    FTV_BT_CLR = 5,
    FTV_BT_CLR_ALL,
    FTV_BT_NXT,
    FTV_BT_PRV,
    FTV_OUT_USB,
    FTV_OUT_BLE,
    FTV_OUT_TOG,
    FTV_ZMK_OTHER, /* a ZMK binding with no Vial equivalent (read only) */
#if IS_ENABLED(CONFIG_FT_VIAL_TRACKBALL)
    FTV_TB_SCROLL,
    FTV_TB_SCROLL_TOG,
    FTV_TB_SNIPE,
    FTV_TB_SNIPE_TOG,
    FTV_TB_CPI_UP,
    FTV_TB_CPI_DN,
    FTV_TB_CPI_RST,
    FTV_TB_INV_X,
    FTV_TB_INV_Y,
    FTV_TB_SWAP_XY,
    FTV_TB_AUTOMOUSE_TOG,
#endif
    FTV_EXT_POWER_TOG, /* &ext_power EP_TOG */
    FTV_CUSTOM_COUNT,
};

/* Binding -> QMK keycode. Unknown bindings become QK_KB + FTV_ZMK_OTHER. */
uint16_t ft_vial_binding_to_qmk(const struct zmk_behavior_binding *b);

/* QMK keycode -> binding. Returns false if the keycode has no ZMK equivalent here. */
bool ft_vial_qmk_to_binding(uint16_t kc, struct zmk_behavior_binding *out);

/* ZMK HID (usage_page, keycode, implicit_modifiers) -> QMK keycode, or 0 if none.
 * When basic_out is non-NULL, receives the modifier-stripped QMK keycode (e.g. KC_9 for LSFT(KC_9)). */
uint16_t ft_vial_hid_to_qmk(uint16_t usage_page, uint32_t keycode, uint8_t implicit_modifiers,
                            uint16_t *basic_out);
