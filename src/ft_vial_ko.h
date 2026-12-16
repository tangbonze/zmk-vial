/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 FalbaTech */
/* FalbaTech ft_vial: Vial-editable Key Overrides for ZMK. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <zmk/event_manager.h>

uint8_t ftv_ko_count(void);
int ftv_ko_get(uint8_t idx, uint8_t *out10);
int ftv_ko_set(uint8_t idx, const uint8_t *in10);
void ftv_ko_reset(void);
bool ftv_ko_is_dispatching(void);

/* Called for every zmk_keycode_state_changed before hid_listener. Returns a ZMK_EV_* code. */
int ftv_ko_keycode_event(const zmk_event_t *eh);
