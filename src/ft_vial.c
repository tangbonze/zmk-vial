/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 FalbaTech */
/*
 * FalbaTech ft_vial: the Vial protocol (VIA protocol 9 + Vial protocol 6) for ZMK.
 *
 * A second USB HID interface (raw HID, usage page 0xFF60 / usage 0x61, 32-byte
 * reports, like QMK) answers the Vial app. Keymap reads/writes go through the
 * ZMK runtime keymap (the same storage ZMK Studio uses) and are saved shortly
 * after the last change. Stage 1: keymap, matrix tester, unlock. Macros,
 * combos, tap dance are reported as 0 entries.
 */
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/sys/byteorder.h>
#include "ft_vial_transport.h"
#include <zephyr/usb/usb_device.h>
#include <zephyr/usb/class/usb_hid.h>
#include <zephyr/logging/log.h>

#include <zmk/keymap.h>
#include <zmk/sensors.h>
#include <zmk/event_manager.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/events/sensor_event.h>
#include <dt-bindings/zmk/reset.h>

#include "ft_vial_keycodes.h"
#include "ft_vial_dynamic.h"
#include "ft_vial_ko.h"
#include "ft_vial_qs.h"
#include "ft_vial_trackball.h"
#include "ft_vial_keyboard.h" /* generated: definition, UID, matrix map, unlock keys */

LOG_MODULE_REGISTER(ft_vial, CONFIG_ZMK_LOG_LEVEL);

#define EPSIZE 32
#define VIA_PROTOCOL_VERSION 0x0009
#define VIAL_PROTOCOL_VERSION 0x00000006

enum {
    id_get_protocol_version = 0x01,
    id_get_keyboard_value = 0x02,
    id_set_keyboard_value = 0x03,
    id_dynamic_keymap_get_keycode = 0x04,
    id_dynamic_keymap_set_keycode = 0x05,
    id_dynamic_keymap_reset = 0x06,
    id_lighting_set_value = 0x07,
    id_lighting_get_value = 0x08,
    id_lighting_save = 0x09,
    id_eeprom_reset = 0x0A,
    id_bootloader_jump = 0x0B,
    id_dynamic_keymap_macro_get_count = 0x0C,
    id_dynamic_keymap_macro_get_buffer_size = 0x0D,
    id_dynamic_keymap_macro_get_buffer = 0x0E,
    id_dynamic_keymap_macro_set_buffer = 0x0F,
    id_dynamic_keymap_macro_reset = 0x10,
    id_dynamic_keymap_get_layer_count = 0x11,
    id_dynamic_keymap_get_buffer = 0x12,
    id_dynamic_keymap_set_buffer = 0x13,
    id_vial_prefix = 0xFE,
    id_unhandled = 0xFF,
};
enum { id_uptime = 0x01, id_layout_options = 0x02, id_switch_matrix_state = 0x03, id_firmware_version = 0x04 };
enum {
    vial_get_keyboard_id = 0x00,
    vial_get_size = 0x01,
    vial_get_def = 0x02,
    vial_get_encoder = 0x03,
    vial_set_encoder = 0x04,
    vial_get_unlock_status = 0x05,
    vial_unlock_start = 0x06,
    vial_unlock_poll = 0x07,
    vial_lock = 0x08,
    vial_qmk_settings_query = 0x09,
    vial_qmk_settings_get = 0x0A,
    vial_qmk_settings_set = 0x0B,
    vial_qmk_settings_reset = 0x0C,
    vial_dynamic_entry_op = 0x0D,
};
#define UNLOCK_COUNTER_MAX 50

static const struct device *hid_dev;
struct vial_request {
    struct bt_conn *conn;
    uint8_t sequence;
    uint8_t data[EPSIZE];
};

K_MSGQ_DEFINE(vial_requests, sizeof(struct vial_request), 4, 4);
static bool bootloader_requested;
static uint8_t tx[EPSIZE];
static struct k_work rx_work;
static struct k_work_delayable save_work;

static int vial_unlocked = IS_ENABLED(CONFIG_FT_VIAL_INSECURE);
static int unlock_in_progress;
static int unlock_counter;
static int64_t unlock_timer;

/* ---------------------------------------------------------------- matrix state */

static uint8_t pressed[(FTV_KEY_COUNT + 7) / 8];

static bool is_pressed(int pos) { return pos >= 0 && pos < FTV_KEY_COUNT && (pressed[pos / 8] & BIT(pos % 8)); }

extern const struct zmk_listener zmk_listener_ft_vial;

static int ft_vial_listener(const zmk_event_t *eh) {
    const struct zmk_position_state_changed *ev = as_zmk_position_state_changed(eh);
    if (ev) {
        if (ev->position < FTV_KEY_COUNT) {
            WRITE_BIT(pressed[ev->position / 8], ev->position % 8, ev->state);
        }
        int r = ftv_dynamic_position_event(eh); /* combos, tap dance interruption */
        if (r != ZMK_EV_EVENT_BUBBLE) {
            return r;
        }
        return ftv_qs_position_event(eh); /* grave_escape, one-shot keys */
    }
    if (as_zmk_keycode_state_changed(eh) != NULL) {
        if (!ftv_ko_is_dispatching()) {
            int r = ftv_qs_magic_keycode_event(eh);
            if (r != ZMK_EV_EVENT_BUBBLE) {
                return r;
            }
        }
        int r = ftv_ko_keycode_event(eh);
        if (r != ZMK_EV_EVENT_BUBBLE) {
            return r;
        }
        return ftv_qs_osk_keycode_event(eh, &zmk_listener_ft_vial);
    }
#if ZMK_KEYMAP_HAS_SENSORS
    if (as_zmk_sensor_event(eh) != NULL) {
        return ftv_dynamic_sensor_event(eh);
    }
#endif
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(ft_vial, ft_vial_listener);
ZMK_SUBSCRIPTION(ft_vial, zmk_position_state_changed);
ZMK_SUBSCRIPTION(ft_vial, zmk_keycode_state_changed);
#if ZMK_KEYMAP_HAS_SENSORS
ZMK_SUBSCRIPTION(ft_vial, zmk_sensor_event);
#endif

static int rc_to_pos(uint8_t row, uint8_t col) {
    if (row >= FTV_ROWS || col >= FTV_COLS) {
        return -1;
    }
    return ftv_matrix_to_pos[row * FTV_COLS + col];
}

bool ftv_tb_layout_present(void) {
#ifdef FTV_TB_LAYOUT_PRESENT
    return true;
#else
    return false;
#endif
}

/* ---------------------------------------------------------------- keymap access */

static int layer_count(void) {
    int n = 0;
    while (n < ZMK_KEYMAP_LAYERS_LEN && zmk_keymap_layer_index_to_id(n) != ZMK_KEYMAP_LAYER_ID_INVAL) {
        n++;
    }
    return n;
}

static uint16_t get_keycode(uint8_t layer, uint8_t row, uint8_t col) {
    int pos = rc_to_pos(row, col);
    zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(layer);
    if (pos < 0 || id == ZMK_KEYMAP_LAYER_ID_INVAL) {
        return QK_NO;
    }
    const struct zmk_behavior_binding *b = zmk_keymap_get_layer_binding_at_idx(id, pos);
    return b ? ft_vial_binding_to_qmk(b) : QK_NO;
}

static void set_keycode(uint8_t layer, uint8_t row, uint8_t col, uint16_t kc) {
    int pos = rc_to_pos(row, col);
    zmk_keymap_layer_id_t id = zmk_keymap_layer_index_to_id(layer);
    struct zmk_behavior_binding b;
    if (pos < 0 || id == ZMK_KEYMAP_LAYER_ID_INVAL || !ft_vial_qmk_to_binding(kc, &b)) {
        LOG_DBG("ft_vial: not setting %d/%d/%d to 0x%04x", layer, row, col, kc);
        return;
    }
    if (zmk_keymap_set_layer_binding_at_idx(id, pos, b) == 0) {
        k_work_reschedule(&save_work, K_MSEC(CONFIG_FT_VIAL_SAVE_DELAY_MS));
    }
}

static void save_work_cb(struct k_work *work) {
    int err = zmk_keymap_save_changes();
    if (err < 0) {
        LOG_WRN("ft_vial: saving keymap failed (%d)", err);
    }
}

/* Vial's flat keymap buffer: layer-major, then row, then column, 2 bytes big-endian per key */
static void buffer_io(uint16_t offset, uint8_t size, uint8_t *data, bool write) {
    const uint32_t per_layer = FTV_ROWS * FTV_COLS * 2;
    const uint32_t total = per_layer * layer_count();
    for (uint8_t i = 0; i < size; i++) {
        uint32_t at = offset + i;
        if (at >= total) {
            break;
        }
        uint8_t layer = at / per_layer;
        uint32_t key = (at % per_layer) / 2;
        uint8_t row = key / FTV_COLS, col = key % FTV_COLS;
        if (!write) {
            uint16_t kc = get_keycode(layer, row, col);
            data[i] = (at & 1) ? (kc & 0xFF) : (kc >> 8);
        } else if ((at & 1) && i > 0) { /* write when both bytes of a key are in this packet */
            set_keycode(layer, row, col, (data[i - 1] << 8) | data[i]);
        }
    }
}

/* ---------------------------------------------------------------- protocol */

static void handle_vial(uint8_t *msg) {
    switch (msg[1]) {
    case vial_get_keyboard_id: {
        static const uint8_t uid[8] = FTV_KEYBOARD_UID;
        memset(msg, 0, EPSIZE);
        sys_put_le32(VIAL_PROTOCOL_VERSION, msg);
        memcpy(&msg[4], uid, 8);
        break;
    }
    case vial_get_size:
        sys_put_le32(sizeof(ftv_keyboard_definition), msg);
        break;
    case vial_get_def: {
        uint32_t start = (msg[2] | (msg[3] << 8)) * EPSIZE;
        if (start >= sizeof(ftv_keyboard_definition)) {
            return;
        }
        uint32_t len = MIN(EPSIZE, sizeof(ftv_keyboard_definition) - start);
        memcpy(msg, &ftv_keyboard_definition[start], len);
        break;
    }
    case vial_get_encoder: {
        uint8_t layer = msg[2], idx = msg[3];
        uint16_t ccw = ftv_encoder_get(layer, idx, 0);
        uint16_t cw = ftv_encoder_get(layer, idx, 1);
        msg[0] = ccw >> 8;
        msg[1] = ccw & 0xFF;
        msg[2] = cw >> 8;
        msg[3] = cw & 0xFF;
        break;
    }
    case vial_set_encoder: {
        uint16_t kc = (msg[5] << 8) | msg[6];
        if (kc == QK_BOOTLOADER && !vial_unlocked) {
            break;
        }
        ftv_encoder_set(msg[2], msg[3], msg[4], kc);
        break;
    }
    case vial_get_unlock_status:
        memset(msg, 0xFF, EPSIZE);
        msg[0] = vial_unlocked;
        msg[1] = unlock_in_progress;
        msg[2] = FTV_UNLOCK_ROW0;
        msg[3] = FTV_UNLOCK_COL0;
        msg[4] = FTV_UNLOCK_ROW1;
        msg[5] = FTV_UNLOCK_COL1;
        break;
    case vial_unlock_start:
        unlock_in_progress = 1;
        unlock_counter = UNLOCK_COUNTER_MAX;
        unlock_timer = k_uptime_get();
        break;
    case vial_unlock_poll:
        if (unlock_in_progress) {
            bool holding = is_pressed(rc_to_pos(FTV_UNLOCK_ROW0, FTV_UNLOCK_COL0)) &&
                           is_pressed(rc_to_pos(FTV_UNLOCK_ROW1, FTV_UNLOCK_COL1));
            if (k_uptime_get() - unlock_timer > 100 && holding) {
                unlock_timer = k_uptime_get();
                if (--unlock_counter == 0) {
                    unlock_in_progress = 0;
                    vial_unlocked = 1;
                }
            } else if (!holding) {
                unlock_counter = UNLOCK_COUNTER_MAX;
            }
        }
        msg[0] = vial_unlocked;
        msg[1] = unlock_in_progress;
        msg[2] = unlock_counter;
        break;
    case vial_lock:
        unlock_in_progress = 0;
        unlock_counter = 0;
        vial_unlocked = IS_ENABLED(CONFIG_FT_VIAL_INSECURE);
        break;
    case vial_qmk_settings_query:
        ftv_qs_query(sys_get_le16(&msg[2]), msg);
        break;
    case vial_qmk_settings_get: {
        uint16_t qsid = sys_get_le16(&msg[2]);
        memset(msg, 0, EPSIZE);
        msg[0] = ftv_qs_get(qsid, &msg[1], EPSIZE - 1) == 0 ? 0 : 0xFF;
        break;
    }
    case vial_qmk_settings_set: {
        uint16_t qsid = sys_get_le16(&msg[2]);
        msg[0] = ftv_qs_set(qsid, &msg[4], EPSIZE - 4) == 0 ? 0 : 0xFF;
        break;
    }
    case vial_qmk_settings_reset:
        ftv_qs_reset();
        break;
    case vial_dynamic_entry_op: {
        uint8_t op = msg[2], idx = msg[3];
        uint8_t entry[10];
        switch (op) {
        case 0x00: /* number of entries: tap dance, combos, key overrides, alt repeat; last byte = extras */
            memset(msg, 0, EPSIZE);
            msg[0] = ftv_tap_dance_count();
            msg[1] = ftv_combo_count();
            msg[2] = ftv_ko_count();
            break;
        case 0x01: /* tap dance get */
            memset(entry, 0, sizeof(entry));
            msg[0] = ftv_tap_dance_get(idx, entry) ? 1 : 0;
            memcpy(&msg[1], entry, 10);
            break;
        case 0x02: /* tap dance set */
            msg[0] = ftv_tap_dance_set(idx, &msg[4]) ? 1 : 0;
            break;
        case 0x03: /* combo get */
            memset(entry, 0, sizeof(entry));
            msg[0] = ftv_combo_get(idx, entry) ? 1 : 0;
            memcpy(&msg[1], entry, 10);
            break;
        case 0x04: /* combo set */
            msg[0] = ftv_combo_set(idx, &msg[4]) ? 1 : 0;
            break;
        case 0x05: /* key override get */
            memset(entry, 0, sizeof(entry));
            msg[0] = ftv_ko_get(idx, entry) ? 1 : 0;
            memcpy(&msg[1], entry, 10);
            break;
        case 0x06: /* key override set */
            msg[0] = ftv_ko_set(idx, &msg[4]) ? 1 : 0;
            break;
        default:
            msg[0] = 1;
        }
        break;
    }
    default:
        break;
    }
}

static void handle(uint8_t *data) {
    uint8_t *cmd = &data[0], *d = &data[1];

    if (unlock_in_progress && !(data[0] == id_vial_prefix &&
                                (data[1] == vial_get_keyboard_id || data[1] == vial_get_size ||
                                 data[1] == vial_get_def || data[1] == vial_get_unlock_status ||
                                 data[1] == vial_unlock_start || data[1] == vial_unlock_poll ||
                                 data[1] == vial_lock))) {
        return;
    }

    switch (*cmd) {
    case id_get_protocol_version:
        d[0] = VIA_PROTOCOL_VERSION >> 8;
        d[1] = VIA_PROTOCOL_VERSION & 0xFF;
        break;
    case id_get_keyboard_value:
        switch (d[0]) {
        case id_uptime:
            sys_put_be32(k_uptime_get_32(), &d[1]);
            break;
        case id_layout_options:
            sys_put_be32(ftv_layout_options_get(), &d[1]);
            break;
        case id_switch_matrix_state: {
            if (!vial_unlocked) {
                break;
            }
            const uint8_t bytes = FTV_COLS > 8 ? 2 : 1;
            for (uint8_t r = 0; r < FTV_ROWS && 1 + (r + 1) * bytes <= EPSIZE - 1; r++) {
                uint16_t v = 0;
                for (uint8_t c = 0; c < FTV_COLS; c++) {
                    if (is_pressed(rc_to_pos(r, c))) {
                        v |= BIT(c);
                    }
                }
                if (bytes == 2) {
                    d[1 + r * 2] = v >> 8;
                    d[2 + r * 2] = v & 0xFF;
                } else {
                    d[1 + r] = v & 0xFF;
                }
            }
            break;
        }
        case id_firmware_version:
            sys_put_be32(0, &d[1]);
            break;
        default:
            *cmd = id_unhandled;
        }
        break;
    case id_set_keyboard_value:
        if (d[0] == id_layout_options) {
            ftv_layout_options_set(sys_get_be32(&d[1]));
        } else {
            *cmd = id_unhandled;
        }
        break;
    case id_dynamic_keymap_get_keycode: {
        uint16_t kc = get_keycode(d[0], d[1], d[2]);
        d[3] = kc >> 8;
        d[4] = kc & 0xFF;
        break;
    }
    case id_dynamic_keymap_set_keycode:
        set_keycode(d[0], d[1], d[2], (d[3] << 8) | d[4]);
        break;
    case id_dynamic_keymap_reset:
        zmk_keymap_reset_settings();
        ftv_encoder_reset();
        ftv_layout_options_reset();
        ftv_ko_reset();
        ftv_qs_reset();
        ftv_trackball_reset();
        break;
    case id_dynamic_keymap_macro_get_count:
        d[0] = ftv_macro_count();
        break;
    case id_dynamic_keymap_macro_get_buffer_size:
        d[0] = ftv_macro_buffer_size() >> 8;
        d[1] = ftv_macro_buffer_size() & 0xFF;
        break;
    case id_dynamic_keymap_macro_get_buffer:
        if (d[2] <= 28) {
            ftv_macro_get((d[0] << 8) | d[1], d[2], &d[3]);
        }
        break;
    case id_dynamic_keymap_macro_set_buffer:
        if (!vial_unlocked) { /* like vial-qmk: macros can type anything, so only after unlock */
            break;
        }
        if (d[2] <= 28) {
            ftv_macro_set((d[0] << 8) | d[1], d[2], &d[3]);
        }
        break;
    case id_dynamic_keymap_macro_reset:
        ftv_macro_reset();
        break;
    case id_lighting_get_value:
        if (!ftv_lighting_get(d)) {
            *cmd = id_unhandled;
        }
        break;
    case id_lighting_set_value:
        if (!ftv_lighting_set(d)) {
            *cmd = id_unhandled;
        }
        break;
    case id_lighting_save:
        break; /* ZMK stores the underglow state by itself */
    case id_dynamic_keymap_get_layer_count:
        d[0] = layer_count();
        break;
    case id_dynamic_keymap_get_buffer:
        if (d[2] <= 28) {
            buffer_io((d[0] << 8) | d[1], d[2], &d[3], false);
        }
        break;
    case id_dynamic_keymap_set_buffer:
        if (d[2] <= 28) {
            buffer_io((d[0] << 8) | d[1], d[2], &d[3], true);
        }
        break;
    case id_bootloader_jump:
        if (!vial_unlocked) {
            break;
        }
        bootloader_requested = true;
        break;
    case id_vial_prefix:
        handle_vial(data);
        break;
    default: /* lighting, eeprom reset, anything else */
        *cmd = id_unhandled;
        break;
    }
}

static bool reply_usb(const uint8_t *data) {
    memcpy(tx, data, EPSIZE);
    for (int i = 0; i < 10; i++) {
        int err = hid_int_ep_write(hid_dev, tx, EPSIZE, NULL);
        if (err != -EAGAIN) {
            return err == 0;
        }
        k_msleep(2);
    }
    return false;
}

static void rx_work_cb(struct k_work *work) {
    struct vial_request request;
    while (k_msgq_get(&vial_requests, &request, K_NO_WAIT) == 0) {
#if IS_ENABLED(CONFIG_FT_VIAL_BLE)
        bool allowed = ft_vial_ble_can_process(request.conn);
        if (ft_vial_ble_take_relock()) {
            vial_unlocked = IS_ENABLED(CONFIG_FT_VIAL_INSECURE);
            unlock_in_progress = 0;
        }
        if (!allowed) {
            if (request.conn) {
                ft_vial_ble_complete(request.conn);
                bt_conn_unref(request.conn);
            }
            continue;
        }
#endif
        bootloader_requested = false;
        handle(request.data);
        bool replied;
#if IS_ENABLED(CONFIG_FT_VIAL_BLE)
        if (request.conn) {
            replied = ft_vial_ble_reply(request.conn, request.sequence, request.data);
            ft_vial_ble_complete(request.conn);
            bt_conn_unref(request.conn);
        } else
#endif
        {
            replied = reply_usb(request.data);
        }
        if (bootloader_requested && replied) {
            k_msleep(100);
            sys_reboot(RST_UF2);
        }
    }
}

int ft_vial_submit(struct bt_conn *conn, uint8_t sequence, const uint8_t *data) {
    struct vial_request request = {.conn = conn, .sequence = sequence};
    memcpy(request.data, data, EPSIZE);
    int err = k_msgq_put(&vial_requests, &request, K_NO_WAIT);
    if (!err) {
        k_work_submit(&rx_work);
    }
    return err;
}

/* ---------------------------------------------------------------- USB HID */

static const uint8_t raw_hid_desc[] = {
    0x06, 0x60, 0xFF, /* Usage Page (0xFF60) */
    0x09, 0x61,       /* Usage (0x61) */
    0xA1, 0x01,       /* Collection (Application) */
    0x09, 0x62, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x95, EPSIZE, 0x75, 0x08, 0x81, 0x02, /* Input */
    0x09, 0x63, 0x15, 0x00, 0x26, 0xFF, 0x00, 0x95, EPSIZE, 0x75, 0x08, 0x91, 0x02, /* Output */
    0xC0,
};

static int set_report_cb(const struct device *dev, struct usb_setup_packet *setup, int32_t *len,
                         uint8_t **data) {
    if (*len >= EPSIZE) {
        return ft_vial_submit(NULL, 0, *data);
    }
    return 0;
}

static int get_report_cb(const struct device *dev, struct usb_setup_packet *setup, int32_t *len,
                         uint8_t **data) {
    *data = tx;
    *len = EPSIZE;
    return 0;
}

static const struct hid_ops ops = {
    .get_report = get_report_cb,
    .set_report = set_report_cb,
};

/* Keep the Vial serial number marker instead of the hardware ID */
uint8_t *usb_update_sn_string_descriptor(void) { return NULL; }

static int ft_vial_init(void) {
    k_work_init(&rx_work, rx_work_cb);
    k_work_init_delayable(&save_work, save_work_cb);
    hid_dev = device_get_binding("HID_1");
    if (hid_dev == NULL) {
        LOG_ERR("ft_vial: HID_1 not found (CONFIG_USB_HID_DEVICE_COUNT=2?)");
        return -ENODEV;
    }
    usb_hid_register_device(hid_dev, raw_hid_desc, sizeof(raw_hid_desc), &ops);
    return usb_hid_init(hid_dev);
}

SYS_INIT(ft_vial_init, APPLICATION, CONFIG_ZMK_USB_HID_INIT_PRIORITY);
