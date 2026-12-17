"""SPDX-License-Identifier: GPL-3.0-or-later. Copyright (c) 2026 FalbaTech.

Generate the per-keyboard data header for the ft_vial ZMK module.

usage: generate_ft_vial_keyboard.py <name> <vial.json> <keyboard.json> [layout] [lighting] [--no-encoders] [--trackball] [--out DIR]
(lighting: rgblight = ZMK RGB underglow shown on Vial's Lighting tab, none = no tab)

Writes <DIR>/<name>/ft_vial_keyboard.h (default DIR: this module's keyboards/; for your own board use
--out <your zmk-config>/config/ft_vial) with:
- the Vial definition (vial.json, minified, LZMA like vial-qmk), with the custom
  Bluetooth/output keycodes added and the QMK lighting menus removed (stage 1),
- the matrix (row, col) -> ZMK key position map; ZMK positions follow the QMK
  LAYOUT order (that is how all FalbaTech ZMK shields are generated),
- a stable 8-byte keyboard UID and the unlock keys (first two keys of the layout).
"""
import hashlib, json, lzma, re, sys
from pathlib import Path

MODULE = Path(__file__).resolve().parents[1]  # the module repo

# Order must match enum ft_vial_custom in src/ft_vial_keycodes.h
CUSTOM = [
    *[{"name": f"BT_SEL_{i}", "title": f"Bluetooth: profile {i + 1}", "shortName": f"BT {i + 1}"} for i in range(5)],
    {"name": "BT_CLR", "title": "Bluetooth: clear current profile", "shortName": "BT CLR"},
    {"name": "BT_CLR_ALL", "title": "Bluetooth: clear all profiles", "shortName": "BT CLR\nALL"},
    {"name": "BT_NXT", "title": "Bluetooth: next profile", "shortName": "BT next"},
    {"name": "BT_PRV", "title": "Bluetooth: previous profile", "shortName": "BT prev"},
    {"name": "OUT_USB", "title": "Send keys over USB", "shortName": "USB"},
    {"name": "OUT_BLE", "title": "Send keys over Bluetooth", "shortName": "BLE"},
    {"name": "OUT_TOG", "title": "Toggle USB / Bluetooth", "shortName": "USB/\nBLE"},
    {"name": "ZMK_OTHER", "title": "ZMK function not editable in Vial (use ZMK Studio)", "shortName": "ZMK"},
]

CUSTOM_TB = [
    {"name": "TB_SCROLL", "title": "Trackball: hold for scroll mode", "shortName": "TB\nSCRL"},
    {"name": "TB_SCROLL_TOG", "title": "Trackball: toggle scroll mode", "shortName": "TB\nSCRL T"},
    {"name": "TB_SNIPE", "title": "Trackball: hold for snipe (precision) mode", "shortName": "TB\nSNIPE"},
    {"name": "TB_SNIPE_TOG", "title": "Trackball: toggle snipe mode", "shortName": "TB\nSNIPE T"},
    {"name": "TB_CPI_UP", "title": "Trackball: increase CPI scale", "shortName": "TB\nCPI +"},
    {"name": "TB_CPI_DN", "title": "Trackball: decrease CPI scale", "shortName": "TB\nCPI -"},
    {"name": "TB_CPI_RST", "title": "Trackball: reset CPI scale to 100%", "shortName": "TB\nCPI RST"},
    {"name": "TB_INV_X", "title": "Trackball: toggle invert X", "shortName": "TB\nINV X"},
    {"name": "TB_INV_Y", "title": "Trackball: toggle invert Y", "shortName": "TB\nINV Y"},
    {"name": "TB_SWAP_XY", "title": "Trackball: toggle swap X/Y", "shortName": "TB\nSWAP"},
    {"name": "TB_AM_TOG", "title": "Trackball: toggle Auto-Mouse layer", "shortName": "TB\nAM TOG"},
]

CUSTOM_EXT_POWER = {
    "name": "EXT_POWER_TOG",
    "title": "External power: toggle",
    "shortName": "PWR",
}

# Appended to layouts.labels (lowest 24 bits of Vial layout_options, index 0 = default).
# The 3 layer fields sit above the original 12 bits so older 12-bit configs stay compatible.
_LAYER_CHOICES = ["Default", "Off"] + [f"Layer {i}" for i in range(1, 15)]
TRACKBALL_LABELS = [
    ["Trackball Auto-Mouse Layer", *_LAYER_CHOICES],
    ["Trackball Scroll Layer", *_LAYER_CHOICES],
    ["Trackball Snipe Layer", *_LAYER_CHOICES],
    ["Trackball CPI", "100% (Default)", "50%", "75%", "125%", "150%", "200%", "250%", "300%"],
    ["Trackball Snipe", "25% (Default)", "12.5%", "37.5%", "50%"],
    ["Trackball Scroll Speed", "Normal (1/16)", "Slow (1/32)", "Fast (1/8)", "Very Fast (1/4)"],
    ["Trackball Auto-Mouse", "Default (600ms)", "Off", "300ms", "1000ms"],
    "Trackball Invert X",
    "Trackball Invert Y",
    "Trackball Swap X/Y",
]


def main(name, vial_json, keyboard_json, layout=None, lighting='none', out_dir=None, no_encoders=False, trackball=False):
    vial = json.loads(Path(vial_json).read_text())
    board = json.loads(Path(keyboard_json).read_text())
    layouts = board['layouts']
    order = [tuple(k['matrix']) for k in (layouts[layout] if layout and layout != '-' else next(iter(layouts.values())))['layout']]
    rows, cols = vial['matrix']['rows'], vial['matrix']['cols']
    assert all(r < rows and c < cols for r, c in order), 'layout outside the Vial matrix'

    vial.pop('menus', None)
    vial.pop('lighting', None)
    if lighting == 'rgblight':
        vial['lighting'] = 'qmk_rgblight'
    elif lighting == 'backlight':
        vial['lighting'] = 'qmk_backlight'
    encoder_indices = set()
    for row in vial['layouts']['keymap']:
        if not isinstance(row, list):
            continue
        i = 0
        while i < len(row):
            it = row[i]
            if isinstance(it, str) and len(it.split('\n')) > 9 and it.split('\n')[9] == 'e':
                if no_encoders:
                    if i > 0 and isinstance(row[i - 1], dict):
                        row[i - 1]['d'] = True
                    else:
                        row.insert(i, {'d': True})
                        i += 1
                else:
                    enc_id = it.split('\n')[0].split(',')[0].strip()
                    if enc_id.isdigit():
                        encoder_indices.add(int(enc_id))
            i += 1
    encoder_count = (max(encoder_indices) + 1) if encoder_indices else 0
    vial['customKeycodes'] = CUSTOM + (CUSTOM_TB if trackball else []) + [CUSTOM_EXT_POWER]
    if trackball:
        labels = vial['layouts'].setdefault('labels', [])
        labels.extend(TRACKBALL_LABELS)
    blob = lzma.compress(json.dumps(vial, separators=(',', ':')).encode())

    pos = [-1] * (rows * cols)
    for i, (r, c) in enumerate(order):
        pos[r * cols + c] = i
    # Same UID and unlock keys as the QMK Vial firmware (config.h next to vial.json), so .vil files
    # move between the wired and wireless versions. The last UID wins (the #else default variant).
    cfg = Path(vial_json).with_name('config.h')
    text = cfg.read_text() if cfg.exists() else ''
    uids = re.findall(r'VIAL_KEYBOARD_UID\s*\{([^}]*)\}', text)
    uid = bytes(int(x, 16) for x in uids[-1].split(',')) if uids else hashlib.sha256(f'falbatech-ft-vial-{name}'.encode()).digest()[:8]
    ur = re.search(r'VIAL_UNLOCK_COMBO_ROWS\s*\{([^}]*)\}', text)
    uc = re.search(r'VIAL_UNLOCK_COMBO_COLS\s*\{([^}]*)\}', text)
    if ur and uc:
        rr, cc = [int(x) for x in ur[1].split(',')], [int(x) for x in uc[1].split(',')]
        (r0, r1), (c0, c1) = rr[:2], cc[:2]
    else:
        (r0, c0), (r1, c1) = order[0], order[1]

    def arr(values, per=16):
        values = list(values)
        return ',\n    '.join(', '.join(values[i:i + per]) for i in range(0, len(values), per))

    out = Path(out_dir or MODULE / 'keyboards') / name / 'ft_vial_keyboard.h'
    out.parent.mkdir(parents=True, exist_ok=True)
    tb_define = '#define FTV_TB_LAYOUT_PRESENT 1\n' if trackball else ''
    out.write_text(
        f'/* Generated by scripts/generate_ft_vial_keyboard.py from {Path(vial_json).name} ({Path(vial_json).parent.name}). Do not edit. */\n'
        '#pragma once\n#include <stdint.h>\n\n'
        f'#define FTV_ROWS {rows}\n#define FTV_COLS {cols}\n#define FTV_KEY_COUNT {len(order)}\n'
        f'#define FTV_ENCODER_COUNT {encoder_count}\n'
        f'{tb_define}'
        f'#define FTV_UNLOCK_ROW0 {r0}\n#define FTV_UNLOCK_COL0 {c0}\n'
        f'#define FTV_UNLOCK_ROW1 {r1}\n#define FTV_UNLOCK_COL1 {c1}\n'
        f'#define FTV_KEYBOARD_UID {{{", ".join(f"0x{b:02X}" for b in uid)}}}\n\n'
        f'static const int16_t ftv_matrix_to_pos[FTV_ROWS * FTV_COLS] = {{\n    {arr(map(str, pos))}\n}};\n\n'
        f'static const uint8_t ftv_keyboard_definition[] = {{\n    {arr((f"0x{b:02X}" for b in blob), 16)}\n}};\n')
    print(f'{out}: {len(order)} keys, matrix {rows}x{cols}, definition {len(blob)} bytes')


if __name__ == '__main__':
    args = sys.argv[1:]
    out = None
    no_encoders = False
    trackball = False
    if '--no-encoders' in args:
        args.remove('--no-encoders')
        no_encoders = True
    if '--trackball' in args:
        args.remove('--trackball')
        trackball = True
    if '--out' in args:
        i = args.index('--out')
        out = args[i + 1]
        del args[i:i + 2]
    main(*args, out_dir=out, no_encoders=no_encoders, trackball=trackball)
