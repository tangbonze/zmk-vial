/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 FalbaTech */
/* FalbaTech ft_vial: QMK Settings subset for ZMK (Combo Term, Grave Escape, OSK, Tap Delay, Magic). */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <zmk/event_manager.h>

/* Vial protocol 6 QMK settings handlers (supported QSIDs: 1, 2, 5, 6, 18, 21) */
void ftv_qs_query(uint16_t qsid_gt, uint8_t *out32);
int ftv_qs_get(uint16_t qsid, uint8_t *out, uint8_t maxsz);
int ftv_qs_set(uint16_t qsid, const uint8_t *in, uint8_t sz);
void ftv_qs_reset(void);

uint16_t ftv_qs_combo_term(void);
uint16_t ftv_qs_tap_code_delay(void);

/* Position-level proxies: Grave Escape (qsid 1) and One-Shot Keys (qsid 5, 6). */
int ftv_qs_position_event(const zmk_event_t *eh);

/* Keycode-level hooks: Magic key/mod remapping (qsid 21) and OSK completion (qsid 5, 6). */
int ftv_qs_magic_keycode_event(const zmk_event_t *eh);
int ftv_qs_osk_keycode_event(const zmk_event_t *eh, const struct zmk_listener *self);
