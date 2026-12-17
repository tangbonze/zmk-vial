/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 FalbaTech */
/* FalbaTech ft_vial: QMK (Vial protocol 6) keycodes <-> ZMK behavior bindings. */
#include <string.h>
#include <zephyr/kernel.h>
#include <zmk/behavior.h>
#include <zmk/keymap.h>
#include <dt-bindings/zmk/bt.h>
#include <dt-bindings/zmk/ext_power.h>
#include <dt-bindings/zmk/outputs.h>
#include <dt-bindings/zmk/rgb.h>
#include <dt-bindings/zmk/backlight.h>
#include <dt-bindings/zmk/modifiers.h>
#include <dt-bindings/zmk/hid_usage_pages.h>
#include <dt-bindings/zmk/pointing.h>

#include "ft_vial_keycodes.h"
#include "ft_vial_dynamic.h"
#include "ft_vial_trackball.h"

/* ZMK behavior device names (devicetree node names in app/dts/behaviors) */
#define B_KP "key_press"
#define B_MO "momentary_layer"
#define B_TOG "toggle_layer"
#define B_TO "to_layer"
#define B_LT "layer_tap"
#define B_MT "mod_tap"
#define B_TRANS "transparent"
#define B_NONE "none"
#define B_BT "bluetooth"
#define B_OUT "outputs"
#define B_RGB "rgb_ug"
#define B_BOOT "bootload"
#define B_RESET "sysreset"
#define B_SK "sticky_key"
#define B_SL "sticky_layer"
#define B_CAPS "caps_word"
#define B_REP "key_repeat"
#define B_GESC "grave_escape"
#define B_BL "bcklight"
#define B_MKP "mouse_key_press"
#define B_MMV "mouse_move"
#define B_MSC "mouse_scroll"
#define B_EXT_POWER "extpower"

/* QMK quantum keycodes handled here (QK_BOOTLOADER is in ft_vial_keycodes.h) */
#define QK_REBOOT 0x7C01
#define QK_GRAVE_ESCAPE 0x7C16
#define QK_CAPS_WORD_TOGGLE 0x7C73
#define QK_REPEAT_KEY 0x7C79
#define QK_UNDERGLOW_TOGGLE 0x7820
#define QK_BACKLIGHT_ON 0x7800
#define QK_TAP_DANCE 0x5700
#define QK_MACRO 0x7700

/* QMK mouse keycodes in Vial protocol 6 (0xCD..0xDC) */
#define QK_MOUSE_CURSOR_UP 0x00CD
#define QK_MOUSE_CURSOR_DOWN 0x00CE
#define QK_MOUSE_CURSOR_LEFT 0x00CF
#define QK_MOUSE_CURSOR_RIGHT 0x00D0
#define QK_MOUSE_BUTTON_1 0x00D1
#define QK_MOUSE_BUTTON_5 0x00D5
#define QK_MOUSE_WHEEL_UP 0x00D9
#define QK_MOUSE_WHEEL_DOWN 0x00DA
#define QK_MOUSE_WHEEL_LEFT 0x00DB
#define QK_MOUSE_WHEEL_RIGHT 0x00DC

/* QMK QK_BACKLIGHT_ON.. (on, off, toggle, down, up, step) -> ZMK &bl commands */
static const uint8_t bl_cmds[] = {BL_ON_CMD, BL_OFF_CMD, BL_TOG_CMD, BL_DEC_CMD, BL_INC_CMD, BL_CYCLE_CMD};

static const uint8_t rgb_cmds[] = {RGB_TOG_CMD, RGB_EFF_CMD, RGB_EFR_CMD, RGB_HUI_CMD, RGB_HUD_CMD, RGB_SAI_CMD,
                                   RGB_SAD_CMD, RGB_BRI_CMD, RGB_BRD_CMD, RGB_SPI_CMD, RGB_SPD_CMD};

/* QMK basic consumer keycodes 0xA8..0xBE -> HID consumer usage (0 = none) */
static const uint16_t consumer_map[] = {
    /* 0xA8 */ 0xE2, 0xE9, 0xEA, 0xB5, 0xB6, 0xB7, 0xCD, 0x183,
    /* 0xB0 */ 0xB8, 0x18A, 0x192, 0x194, 0x221, 0x223, 0x224, 0x225,
    /* 0xB8 */ 0x226, 0x227, 0x22A, 0xB3, 0xB4, 0x6F, 0x70,
};
#define CONSUMER_FIRST 0xA8

static bool is(const struct zmk_behavior_binding *b, const char *name) {
    return b->behavior_dev && strcmp(b->behavior_dev, name) == 0;
}

/* layer id (behavior param) <-> layer index (what Vial calls a layer) */
static int layer_id_to_index(uint32_t id) {
    for (int i = 0; i < ZMK_KEYMAP_LAYERS_LEN; i++) {
        zmk_keymap_layer_id_t li = zmk_keymap_layer_index_to_id(i);
        if (li == ZMK_KEYMAP_LAYER_ID_INVAL) {
            break;
        }
        if (li == id) {
            return i;
        }
    }
    return -1;
}

static int layer_index_to_id(uint8_t idx) {
    zmk_keymap_layer_id_t li = zmk_keymap_layer_index_to_id(idx);
    return li == ZMK_KEYMAP_LAYER_ID_INVAL ? -1 : li;
}

/* ZMK implicit-mods byte -> QMK 5-bit mods (bit4 = right hand). -1 if left and right are mixed. */
static int zmk_mods_to_qmk(uint8_t m) {
    if (m == 0) {
        return 0;
    }
    if ((m & 0xF0) && (m & 0x0F)) {
        return -1;
    }
    return (m & 0xF0) ? (0x10 | (m >> 4)) : m;
}

static uint8_t qmk_mods_to_zmk(uint8_t q) { return (q & 0x10) ? ((q & 0x0F) << 4) : (q & 0x0F); }

/* ZMK HID usage (with implicit mods) -> QMK basic keycode 0x04..0xE7 (mods returned separately).
 * Returns -1 if there is no QMK basic code. */
static int usage_to_basic(uint32_t usage, uint8_t *mods) {
    uint8_t page = ZMK_HID_USAGE_PAGE(usage);
    uint16_t id = ZMK_HID_USAGE_ID(usage);
    *mods = SELECT_MODS(usage);
    if (page == HID_USAGE_KEY) {
        if ((id >= 0x04 && id <= 0xA4) || (id >= 0xE0 && id <= 0xE7)) {
            return id;
        }
        return -1;
    }
    if (page == HID_USAGE_CONSUMER) {
        for (size_t i = 0; i < ARRAY_SIZE(consumer_map); i++) {
            if (consumer_map[i] == id) {
                return CONSUMER_FIRST + i;
            }
        }
    }
    return -1;
}

uint16_t ft_vial_hid_to_qmk(uint16_t usage_page, uint32_t keycode, uint8_t implicit_modifiers,
                            uint16_t *basic_out) {
    int basic = usage_to_basic(ZMK_HID_USAGE(usage_page, keycode), &(uint8_t){0});
    if (basic_out) {
        *basic_out = basic >= 0 ? (uint16_t)basic : 0;
    }
    if (basic < 0) {
        return 0;
    }
    if (implicit_modifiers != 0 && usage_page == HID_USAGE_KEY) {
        int qm = zmk_mods_to_qmk(implicit_modifiers);
        if (qm >= 0) {
            return ((uint16_t)qm << 8) | (uint16_t)basic;
        }
    }
    return (uint16_t)basic;
}

/* QMK basic keycode -> ZMK HID usage (no mods). 0 if none. */
static uint32_t basic_to_usage(uint8_t kc) {
    if ((kc >= 0x04 && kc <= 0xA4) || (kc >= 0xE0 && kc <= 0xE7)) {
        return ZMK_HID_USAGE(HID_USAGE_KEY, kc);
    }
    if (kc >= CONSUMER_FIRST && kc < CONSUMER_FIRST + ARRAY_SIZE(consumer_map)) {
        return ZMK_HID_USAGE(HID_USAGE_CONSUMER, consumer_map[kc - CONSUMER_FIRST]);
    }
    return 0;
}

/* modifier usage (e.g. LSHIFT) possibly with implicit mods -> ZMK mods byte, or -1 */
static int modkey_to_mods(uint32_t usage) {
    uint8_t page = ZMK_HID_USAGE_PAGE(usage);
    uint16_t id = ZMK_HID_USAGE_ID(usage);
    if (page != HID_USAGE_KEY || id < 0xE0 || id > 0xE7) {
        return -1;
    }
    return (1 << (id - 0xE0)) | SELECT_MODS(usage);
}

/* ZMK mods byte -> one modifier usage carrying the rest as implicit mods */
static uint32_t mods_to_modkey(uint8_t m) {
    for (int i = 0; i < 8; i++) {
        if (m & (1 << i)) {
            uint8_t rest = m & ~(1 << i);
            return ((uint32_t)rest << 24) | ((uint32_t)HID_USAGE_KEY << 16) | (uint32_t)(0xE0 + i);
        }
    }
    return 0;
}

#define OTHER (QK_KB + FTV_ZMK_OTHER)

uint16_t ft_vial_binding_to_qmk(const struct zmk_behavior_binding *b) {
    if (is(b, B_TRANS)) {
        return QK_TRNS;
    }
    if (is(b, B_NONE)) {
        return QK_NO;
    }
    if (is(b, B_KP)) {
        uint8_t m;
        int kc = usage_to_basic(b->param1, &m);
        int qm = zmk_mods_to_qmk(m);
        if (kc < 0 || qm < 0 || (qm && kc > 0xFF)) {
            return OTHER;
        }
        return qm ? ((qm << 8) | kc) : kc; /* QMK LSFT(kc) = 0x0200 | kc: mods << 8, no range bit */
    }
    if (is(b, B_MO) || is(b, B_TO) || is(b, B_TOG) || is(b, B_SL)) {
        int l = layer_id_to_index(b->param1);
        if (l < 0 || l > 31 || (is(b, B_SL) && l > 31)) {
            return OTHER;
        }
        uint16_t base = is(b, B_MO) ? QK_MOMENTARY : is(b, B_TO) ? QK_TO : is(b, B_TOG) ? QK_TOGGLE_LAYER : QK_ONE_SHOT_LAYER;
        return base | l;
    }
    if (is(b, B_LT)) {
        int l = layer_id_to_index(b->param1);
        uint8_t m;
        int kc = usage_to_basic(b->param2, &m);
        if (l < 0 || l > 15 || kc < 0 || m) {
            return OTHER;
        }
        return QK_LAYER_TAP | (l << 8) | kc;
    }
    if (is(b, B_MT)) {
        int zm = modkey_to_mods(b->param1);
        uint8_t m;
        int kc = usage_to_basic(b->param2, &m);
        int qm = zm < 0 ? -1 : zmk_mods_to_qmk(zm);
        if (qm <= 0 || kc < 0 || m) {
            return OTHER;
        }
        return QK_MOD_TAP | (qm << 8) | kc;
    }
    if (is(b, B_SK)) {
        int zm = modkey_to_mods(b->param1);
        int qm = zm < 0 ? -1 : zmk_mods_to_qmk(zm);
        return qm <= 0 ? OTHER : (QK_ONE_SHOT_MOD | qm);
    }
    if (is(b, B_BT)) {
        switch (b->param1) {
        case BT_SEL_CMD:
            return b->param2 <= 4 ? QK_KB + FTV_BT_SEL_0 + b->param2 : OTHER;
        case BT_CLR_CMD:
            return QK_KB + FTV_BT_CLR;
        case BT_CLR_ALL_CMD:
            return QK_KB + FTV_BT_CLR_ALL;
        case BT_NXT_CMD:
            return QK_KB + FTV_BT_NXT;
        case BT_PRV_CMD:
            return QK_KB + FTV_BT_PRV;
        }
        return OTHER;
    }
    if (is(b, B_OUT)) {
        switch (b->param1) {
        case OUT_USB:
            return QK_KB + FTV_OUT_USB;
        case OUT_BLE:
            return QK_KB + FTV_OUT_BLE;
        case OUT_TOG:
            return QK_KB + FTV_OUT_TOG;
        }
        return OTHER;
    }
    if (is(b, B_RGB)) {
        for (size_t i = 0; i < ARRAY_SIZE(rgb_cmds); i++) {
            if (rgb_cmds[i] == b->param1) {
                return QK_UNDERGLOW_TOGGLE + i;
            }
        }
        return OTHER;
    }
    if (is(b, B_BL)) {
        for (size_t i = 0; i < ARRAY_SIZE(bl_cmds); i++) {
            if (bl_cmds[i] == b->param1) {
                return QK_BACKLIGHT_ON + i;
            }
        }
        return OTHER;
    }
    if (is(b, B_BOOT)) {
        return QK_BOOTLOADER;
    }
    if (is(b, B_RESET)) {
        return QK_REBOOT;
    }
    if (is(b, B_CAPS)) {
        return QK_CAPS_WORD_TOGGLE;
    }
    if (is(b, B_REP)) {
        return QK_REPEAT_KEY;
    }
    if (is(b, B_GESC)) {
        return QK_GRAVE_ESCAPE;
    }
    if (is(b, B_MKP)) {
        for (uint8_t i = 0; i < 5; i++) {
            if (b->param1 == BIT(i)) {
                return QK_MOUSE_BUTTON_1 + i;
            }
        }
        return OTHER;
    }
    if (is(b, B_MMV)) {
        switch (b->param1) {
        case MOVE_UP:
            return QK_MOUSE_CURSOR_UP;
        case MOVE_DOWN:
            return QK_MOUSE_CURSOR_DOWN;
        case MOVE_LEFT:
            return QK_MOUSE_CURSOR_LEFT;
        case MOVE_RIGHT:
            return QK_MOUSE_CURSOR_RIGHT;
        }
        return OTHER;
    }
    if (is(b, B_MSC)) {
        switch (b->param1) {
        case SCRL_UP:
            return QK_MOUSE_WHEEL_UP;
        case SCRL_DOWN:
            return QK_MOUSE_WHEEL_DOWN;
        case SCRL_LEFT:
            return QK_MOUSE_WHEEL_LEFT;
        case SCRL_RIGHT:
            return QK_MOUSE_WHEEL_RIGHT;
        }
        return OTHER;
    }
    if (is(b, FTV_B_MACRO) && b->param1 < 0x80) {
        return QK_MACRO + b->param1;
    }
    if (is(b, FTV_B_TAP_DANCE) && b->param1 < 0x100) {
        return QK_TAP_DANCE + b->param1;
    }
#if IS_ENABLED(CONFIG_FT_VIAL_TRACKBALL)
    if (is(b, FTV_B_TRACKBALL) && b->param1 < (FTV_EXT_POWER_TOG - FTV_TB_SCROLL)) {
        return QK_KB + FTV_TB_SCROLL + b->param1;
    }
#endif
    if (is(b, B_EXT_POWER) && b->param1 == EP_TOG) {
        return QK_KB + FTV_EXT_POWER_TOG;
    }
    return OTHER;
}

static bool make(struct zmk_behavior_binding *out, const char *name, uint32_t p1, uint32_t p2) {
    /* only bindings whose behavior is compiled into this firmware */
    if (zmk_behavior_get_binding(name) == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->behavior_dev = name;
    out->param1 = p1;
    out->param2 = p2;
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_LOCAL_IDS_IN_BINDINGS)
    out->local_id = zmk_behavior_get_local_id(name);
#endif
    return true;
}

bool ft_vial_qmk_to_binding(uint16_t kc, struct zmk_behavior_binding *out) {
    if (kc == QK_NO) {
        return make(out, B_NONE, 0, 0);
    }
    if (kc == QK_TRNS) {
        return make(out, B_TRANS, 0, 0);
    }
    if (kc >= QK_MOUSE_BUTTON_1 && kc <= QK_MOUSE_BUTTON_5) {
        return make(out, B_MKP, BIT(kc - QK_MOUSE_BUTTON_1), 0);
    }
    switch (kc) {
    case QK_MOUSE_CURSOR_UP:
        return make(out, B_MMV, MOVE_UP, 0);
    case QK_MOUSE_CURSOR_DOWN:
        return make(out, B_MMV, MOVE_DOWN, 0);
    case QK_MOUSE_CURSOR_LEFT:
        return make(out, B_MMV, MOVE_LEFT, 0);
    case QK_MOUSE_CURSOR_RIGHT:
        return make(out, B_MMV, MOVE_RIGHT, 0);
    case QK_MOUSE_WHEEL_UP:
        return make(out, B_MSC, SCRL_UP, 0);
    case QK_MOUSE_WHEEL_DOWN:
        return make(out, B_MSC, SCRL_DOWN, 0);
    case QK_MOUSE_WHEEL_LEFT:
        return make(out, B_MSC, SCRL_LEFT, 0);
    case QK_MOUSE_WHEEL_RIGHT:
        return make(out, B_MSC, SCRL_RIGHT, 0);
    }
    if (kc <= 0xFF) {
        uint32_t u = basic_to_usage(kc);
        return u && make(out, B_KP, u, 0);
    }
    if (kc >= QK_MODS && kc < QK_MOD_TAP) {
        uint32_t u = basic_to_usage(kc & 0xFF);
        if (!u || ZMK_HID_USAGE_PAGE(u) != HID_USAGE_KEY) {
            return false;
        }
        return make(out, B_KP, ((uint32_t)qmk_mods_to_zmk((kc >> 8) & 0x1F) << 24) | u, 0);
    }
    if (kc >= QK_MOD_TAP && kc < QK_LAYER_TAP) {
        uint32_t u = basic_to_usage(kc & 0xFF);
        uint32_t mk = mods_to_modkey(qmk_mods_to_zmk((kc >> 8) & 0x1F));
        return u && mk && make(out, B_MT, mk, u);
    }
    if (kc >= QK_LAYER_TAP && kc < 0x5000) {
        int l = layer_index_to_id((kc >> 8) & 0x0F);
        uint32_t u = basic_to_usage(kc & 0xFF);
        return l >= 0 && u && make(out, B_LT, l, u);
    }
    if (kc >= QK_TO && kc < QK_TO + 0x20) {
        int l = layer_index_to_id(kc & 0x1F);
        return l >= 0 && make(out, B_TO, l, 0);
    }
    if (kc >= QK_MOMENTARY && kc < QK_MOMENTARY + 0x20) {
        int l = layer_index_to_id(kc & 0x1F);
        return l >= 0 && make(out, B_MO, l, 0);
    }
    if (kc >= QK_TOGGLE_LAYER && kc < QK_TOGGLE_LAYER + 0x20) {
        int l = layer_index_to_id(kc & 0x1F);
        return l >= 0 && make(out, B_TOG, l, 0);
    }
    if (kc >= QK_ONE_SHOT_LAYER && kc < QK_ONE_SHOT_LAYER + 0x20) {
        int l = layer_index_to_id(kc & 0x1F);
        return l >= 0 && make(out, B_SL, l, 0);
    }
    if (kc >= QK_ONE_SHOT_MOD && kc < QK_ONE_SHOT_MOD + 0x20) {
        uint32_t mk = mods_to_modkey(qmk_mods_to_zmk(kc & 0x1F));
        return mk && make(out, B_SK, mk, 0);
    }
    if (kc >= QK_BACKLIGHT_ON && kc < QK_BACKLIGHT_ON + ARRAY_SIZE(bl_cmds)) {
        return make(out, B_BL, bl_cmds[kc - QK_BACKLIGHT_ON], 0);
    }
    if (kc >= QK_UNDERGLOW_TOGGLE && kc < QK_UNDERGLOW_TOGGLE + ARRAY_SIZE(rgb_cmds)) {
        return make(out, B_RGB, rgb_cmds[kc - QK_UNDERGLOW_TOGGLE], 0);
    }
    switch (kc) {
    case QK_BOOTLOADER:
        return make(out, B_BOOT, 0, 0);
    case QK_REBOOT:
        return make(out, B_RESET, 0, 0);
    case QK_CAPS_WORD_TOGGLE:
        return make(out, B_CAPS, 0, 0);
    case QK_REPEAT_KEY:
        return make(out, B_REP, 0, 0);
    case QK_GRAVE_ESCAPE:
        return make(out, B_GESC, 0, 0);
    }
    if (kc >= QK_MACRO && kc < QK_MACRO + 0x80) {
        return make(out, FTV_B_MACRO, kc - QK_MACRO, 0);
    }
    if (kc >= QK_TAP_DANCE && kc < QK_TAP_DANCE + 0x100) {
        return make(out, FTV_B_TAP_DANCE, kc - QK_TAP_DANCE, 0);
    }
    if (kc >= QK_KB && kc < QK_KB + FTV_CUSTOM_COUNT) {
        int n = kc - QK_KB;
        if (n <= FTV_BT_SEL_0 + 4) {
            return make(out, B_BT, BT_SEL_CMD, n - FTV_BT_SEL_0);
        }
        switch (n) {
        case FTV_BT_CLR:
            return make(out, B_BT, BT_CLR_CMD, 0);
        case FTV_BT_CLR_ALL:
            return make(out, B_BT, BT_CLR_ALL_CMD, 0);
        case FTV_BT_NXT:
            return make(out, B_BT, BT_NXT_CMD, 0);
        case FTV_BT_PRV:
            return make(out, B_BT, BT_PRV_CMD, 0);
        case FTV_OUT_USB:
            return make(out, B_OUT, OUT_USB, 0);
        case FTV_OUT_BLE:
            return make(out, B_OUT, OUT_BLE, 0);
        case FTV_OUT_TOG:
            return make(out, B_OUT, OUT_TOG, 0);
        case FTV_EXT_POWER_TOG:
            return make(out, B_EXT_POWER, EP_TOG, 0);
        }
#if IS_ENABLED(CONFIG_FT_VIAL_TRACKBALL)
        if (n >= FTV_TB_SCROLL && n < FTV_EXT_POWER_TOG) {
            return make(out, FTV_B_TRACKBALL, n - FTV_TB_SCROLL, 0);
        }
#endif
    }
    return false; /* FTV_ZMK_OTHER and anything unknown: keep the existing binding */
}
