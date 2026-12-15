/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 FalbaTech */
/* FalbaTech ft_vial: Vial-editable macros, tap dance, combos and RGB lighting for ZMK. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <zmk/event_manager.h>

/* Behavior device names (node names in the keymap's ft_vial behaviors block) */
#define FTV_B_MACRO "ftv_mac"
#define FTV_B_TAP_DANCE "ftv_td"

/* Macros: the Vial macro buffer (macros separated by 0) */
uint8_t ftv_macro_count(void);
uint16_t ftv_macro_buffer_size(void);
void ftv_macro_get(uint16_t offset, uint8_t size, uint8_t *out);
void ftv_macro_set(uint16_t offset, uint8_t size, const uint8_t *in);
void ftv_macro_reset(void);

/* Tap dance and combos: Vial entry layout (10 bytes each, little-endian uint16) */
uint8_t ftv_tap_dance_count(void);
uint8_t ftv_combo_count(void);
int ftv_tap_dance_get(uint8_t idx, uint8_t *out10);
int ftv_tap_dance_set(uint8_t idx, const uint8_t *in10);
int ftv_combo_get(uint8_t idx, uint8_t *out10);
int ftv_combo_set(uint8_t idx, const uint8_t *in10);

/* Called first for every position event (combos, tap dance interruption). Returns a ZMK_EV_* code. */
int ftv_dynamic_position_event(const zmk_event_t *eh);

/* Encoders: ZMK sensors (dir: 0 = CCW, 1 = CW, matching Vial protocol) */
uint16_t ftv_encoder_get(uint8_t layer, uint8_t idx, uint8_t dir);
void ftv_encoder_set(uint8_t layer, uint8_t idx, uint8_t dir, uint16_t kc);
void ftv_encoder_reset(void);
int ftv_dynamic_sensor_event(const zmk_event_t *eh);

/* VIA layout options (32-bit, persisted in settings) */
uint32_t ftv_layout_options_get(void);
void ftv_layout_options_set(uint32_t val);
void ftv_layout_options_reset(void);

/* VIA lighting (qmk_rgblight channel). Returns false if not handled. */
bool ftv_lighting_get(uint8_t *data);
bool ftv_lighting_set(const uint8_t *data);
