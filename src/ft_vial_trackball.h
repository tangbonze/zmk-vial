/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 FalbaTech */
/* FalbaTech ft_vial: runtime-configurable trackball processor and keymap actions. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <zmk/events/position_state_changed.h>

#define FTV_B_TRACKBALL "ftv_tb"

/* Layout options bit layout (occupies the lowest 24 bits when --trackball is enabled):
 *   [23:20] Auto-mouse layer (4 bits: 0=Default, 1=Off, 2..15=Layer 1..14)
 *   [19:16] Scroll layer (4 bits: 0=Default, 1=Off, 2..15=Layer 1..14)
 *   [15:12] Snipe layer (4 bits: 0=Default, 1=Off, 2..15=Layer 1..14)
 *   [11:9]  CPI preset (3 bits)
 *   [8:7]   Snipe preset (2 bits)
 *   [6:5]   Scroll speed preset (2 bits)
 *   [4:3]   Auto-mouse timeout preset (2 bits)
 *   [2]     Invert X (1 bit)
 *   [1]     Invert Y (1 bit)
 *   [0]     Swap X/Y (1 bit)
 */
#define FTV_TB_LO_BITS 24
#define FTV_TB_LO_MASK ((1U << FTV_TB_LO_BITS) - 1U)

bool ftv_tb_layout_present(void);

#if IS_ENABLED(CONFIG_FT_VIAL_TRACKBALL)
void ftv_trackball_apply_layout_options(uint32_t lo);
void ftv_trackball_reset(void);
void ftv_trackball_position_event(const struct zmk_position_state_changed *ev);
#else
static inline void ftv_trackball_apply_layout_options(uint32_t lo) { (void)lo; }
static inline void ftv_trackball_reset(void) {}
static inline void ftv_trackball_position_event(const struct zmk_position_state_changed *ev) { (void)ev; }
#endif
