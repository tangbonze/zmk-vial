# zmk-vial: use the Vial app with ZMK keyboards

[![Buy me a coffee](https://img.shields.io/badge/Buy%20me%20a%20coffee-PayPal-0070ba?logo=paypal&logoColor=white)](https://www.paypal.com/paypalme/falbatech)

A ZMK module that makes a wireless (or wired) ZMK keyboard speak the **Vial** protocol, so you can configure it
in the regular Vial app ([vial.rocks](https://vial.rocks) or [get.vial.today](https://get.vial.today)), the same
way as a QMK + Vial keyboard. No firmware rebuild for keymap changes.

| Vial tab | Works | Notes |
|---|---|---|
| Keymap | yes | all layers, basic keys, modifiers, MO / TG / TO / LT / MT / OSL / OSM, media, mouse (`&mkp`/`&mmv`/`&msc`), RGB, backlight, bootloader |
| Macros | yes | 16 macros, 1024 bytes (text, tap / down / up, delays) |
| Tap Dance | yes | 8 entries: tap, hold, double tap, tap + hold, own tapping term |
| Combos | yes | 8 entries, matched by keycode like QMK (50 ms window) |
| Lighting | yes | RGB underglow (`qmk_rgblight`) or single-colour backlight (`qmk_backlight`) |
| Matrix tester | yes | |
| Bluetooth keys | yes | in Keymap → **User**: BT 1-5, BT CLR, BT CLR ALL, BT next / prev, USB, BLE, USB/BLE |
| Encoders | yes | CW / CCW per layer via Vial (`vial_get_encoder` / `vial_set_encoder`) |
| Trackball | yes | `zmk,input-processor-ft-vial` + `&ftv_tb` + Layout presets + `&mkp`/`&mmv`/`&msc` (with `--trackball`) |
| Key overrides, QMK settings | no | |

Everything is stored in the keyboard (Zephyr settings) and works over Bluetooth afterwards. Editing in Vial needs a
USB data cable to the central (left) half. ZMK Studio keeps working alongside.

Tested on nice!nano v2: Corne (Bluetooth split and wired TRRS split), Redox, plus a bare nice!nano.

## Ready-to-flash firmware (no compiling)

For FalbaTech keyboards with nice!nano v2 there are ready `.uf2` files in
**[Releases](https://github.com/falbatech/zmk-vial/releases/latest)**, one zip per keyboard (both halves, solo
variants, settings reset, manuals). Flash: double-tap RESET, a **NICENANO** drive appears, copy the file.

| Keyboard | Zip in Releases | Notes |
|---|---|---|
| Redox FT | `falbatech-redox_ft-zmk-vial.zip` | split, solo left, solo right |
| Sofle FT | `falbatech-sofle_ft-zmk-vial.zip` | with / without encoders |
| ErgoDash FT A / B | `falbatech-ergodash_ft-zmk-vial.zip` | A (68 keys) and B (70 keys), split and solo |
| Atreus42 FT | `falbatech-atreus42_ft-zmk-vial.zip` | one piece |
| Atreus62 FT | `falbatech-atreus62_ft-zmk-vial.zip` | one piece |
| Corne FT | `falbatech-corne_ft-zmk-vial.zip` | Bluetooth split, plus wired TRRS split (needs a second data wire, see the zip) |
| Corne mini FT | `falbatech-corne_mini_ft-zmk-vial.zip` | |
| Lets Split FT | `falbatech-lets_split_ft-zmk-vial.zip` | |
| Minidox FT | `falbatech-minidox_ft-zmk-vial.zip` | |
| Zyra FT | `falbatech-zyra_ft-zmk-vial.zip` | home row mods, mouse keys (shown as ZMK in Vial) |

### Manuals (PDF, English and Polish)

Each manual shows **every layer of the factory layout** as a diagram, how to reach each layer, and how to use Vial (macros, tap dance, combos), Bluetooth and flashing.

| Keyboard | English | Polski |
|---|---|---|
| Redox FT | [Manual](docs/manuals/RedoxFT_ZMK_Vial_Manual_EN.pdf) | [Instrukcja](docs/manuals/RedoxFT_ZMK_Vial_Instrukcja_PL.pdf) |
| Redox FT solo (left / right) | [Manual](docs/manuals/RedoxFT_Solo_ZMK_Vial_Manual_EN.pdf) | [Instrukcja](docs/manuals/RedoxFT_Solo_ZMK_Vial_Instrukcja_PL.pdf) |
| Sofle FT | [Manual](docs/manuals/SofleFT_ZMK_Vial_Manual_EN.pdf) | [Instrukcja](docs/manuals/SofleFT_ZMK_Vial_Instrukcja_PL.pdf) |
| ErgoDash FT A | [Manual](docs/manuals/ErgoDashFT_A_ZMK_Vial_Manual_EN.pdf) | [Instrukcja](docs/manuals/ErgoDashFT_A_ZMK_Vial_Instrukcja_PL.pdf) |
| ErgoDash FT B | [Manual](docs/manuals/ErgoDashFT_B_ZMK_Vial_Manual_EN.pdf) | [Instrukcja](docs/manuals/ErgoDashFT_B_ZMK_Vial_Instrukcja_PL.pdf) |
| ErgoDash FT A solo | [Manual](docs/manuals/ErgoDashFT_A_Solo_ZMK_Vial_Manual_EN.pdf) | [Instrukcja](docs/manuals/ErgoDashFT_A_Solo_ZMK_Vial_Instrukcja_PL.pdf) |
| ErgoDash FT B solo | [Manual](docs/manuals/ErgoDashFT_B_Solo_ZMK_Vial_Manual_EN.pdf) | [Instrukcja](docs/manuals/ErgoDashFT_B_Solo_ZMK_Vial_Instrukcja_PL.pdf) |
| Atreus42 FT | [Manual](docs/manuals/Atreus42FT_ZMK_Vial_Manual_EN.pdf) | [Instrukcja](docs/manuals/Atreus42FT_ZMK_Vial_Instrukcja_PL.pdf) |
| Atreus62 FT | [Manual](docs/manuals/Atreus62FT_ZMK_Vial_Manual_EN.pdf) | [Instrukcja](docs/manuals/Atreus62FT_ZMK_Vial_Instrukcja_PL.pdf) |
| Corne FT | [Manual](docs/manuals/CorneFT_ZMK_Vial_Manual_EN.pdf) | [Instrukcja](docs/manuals/CorneFT_ZMK_Vial_Instrukcja_PL.pdf) |
| Corne mini FT | [Manual](docs/manuals/CorneMiniFT_ZMK_Vial_Manual_EN.pdf) | [Instrukcja](docs/manuals/CorneMiniFT_ZMK_Vial_Instrukcja_PL.pdf) |
| Lets Split FT | [Manual](docs/manuals/LetsSplitFT_ZMK_Vial_Manual_EN.pdf) | [Instrukcja](docs/manuals/LetsSplitFT_ZMK_Vial_Instrukcja_PL.pdf) |
| Minidox FT | [Manual](docs/manuals/MinidoxFT_ZMK_Vial_Manual_EN.pdf) | [Instrukcja](docs/manuals/MinidoxFT_ZMK_Vial_Instrukcja_PL.pdf) |
| Zyra FT | [Manual](docs/manuals/ZyraFT_ZMK_Vial_Manual_EN.pdf) | [Instrukcja](docs/manuals/ZyraFT_ZMK_Vial_Instrukcja_PL.pdf) |

## How it works

- A second USB HID interface (raw HID, usage page 0xFF60, 32-byte reports) like QMK's, and the Vial USB serial
  number marker, so the Vial app finds the keyboard.
- VIA protocol 9 / Vial protocol 6. Keymap reads and writes go through the ZMK runtime keymap (the storage ZMK
  Studio uses), saved one second after the last change.
- QMK keycodes are translated to ZMK behaviors and back. A binding Vial cannot show appears as **ZMK** (read only).
- Macros, tap dance, combos and encoders are small run-time engines in the module (ZMK defines its own at build time).
- Trackball settings work through an out-of-tree `zmk,input-processor-ft-vial` driver, `&ftv_tb` keymap actions, and persisted Vial `layout_options`.
- No ZMK core changes. Out-of-tree module only.

## Setup

### 1. Add the module to `config/west.yml`

```yaml
manifest:
  remotes:
    - name: zmkfirmware
      url-base: https://github.com/zmkfirmware
    - name: zmk-vial
      url-base: https://github.com/tangbonze
  projects:
    - name: zmk
      remote: zmkfirmware
      revision: main
      import: app/west.yml
    - name: zmk-vial
      remote: zmk-vial
      revision: main
  self:
    path: config
```

### 2. Generate the Vial data for your keyboard

You need your keyboard's Vial definition (`vial.json`, the file used by vial-qmk) and the QMK `keyboard.json` /
`info.json` with the layout. The ZMK key positions must follow the order of that QMK layout.

```sh
python3 scripts/generate_ft_vial_keyboard.py my_board path/to/vial.json path/to/keyboard.json LAYOUT rgblight \
    --out <your zmk-config>/config/ft_vial
```

- `LAYOUT`: the layout name in keyboard.json, or `-` for the first one.
- lighting: `rgblight` (RGB underglow), `backlight` (single-colour backlight) or `none`.
- `--no-encoders`: turn encoder items in `vial.json` into decals (use for encoder-less builds).
- `--trackball`: append 7 trackball presets (12 bits of `layout_options`) to Vial's **Layout** tab and add `TB_*` actions to Keymap → **User**.
- If a `config.h` with `VIAL_KEYBOARD_UID` / `VIAL_UNLOCK_COMBO_*` sits next to vial.json, the same UID and unlock
  keys are used, so `.vil` files move between your QMK and ZMK versions.

### 3. Config (`<shield>.conf`, central half only)

```ini
CONFIG_FT_VIAL=y
CONFIG_FT_VIAL_KEYBOARD="my_board"
CONFIG_ZMK_BEHAVIOR_LOCAL_IDS=y
CONFIG_ZMK_KEYMAP_SETTINGS_STORAGE=y
CONFIG_ZMK_KEYMAP_LAYER_REORDERING=y
CONFIG_USB_HID_DEVICE_COUNT=2
CONFIG_HID_INTERRUPT_EP_MPS=32
CONFIG_USB_DEVICE_SN="vial:f64c2b3c"
CONFIG_ZMK_BEHAVIORS_QUEUE_SIZE=512
# optional: no Vial unlock (macros can then be edited without holding the unlock keys)
# CONFIG_FT_VIAL_INSECURE=y
```

### 4. Keymap: add the macro / tap dance behaviors

Append to your `.keymap`:

```dts
/ { behaviors {
  ftv_mac: ftv_mac { compatible = "zmk,behavior-ft-vial-macro"; #binding-cells = <1>; };
  ftv_td: ftv_td { compatible = "zmk,behavior-ft-vial-tap-dance"; #binding-cells = <1>; };
}; };
/* keeps every behavior Vial can assign in the firmware (drop &rgb_ug or &bl if your board has none) */
/ { ft_vial_refs { refs = <&kp &mt &lt &mo &to &tog &sl &sk &trans &none &bt &out &bootloader &sys_reset
                           &caps_word &key_repeat &gresc &rgb_ug &ftv_mac &ftv_td>; }; };
```

Build as usual. In Vial: **Start Vial**, pick the keyboard.

## Trackball setup & compiling

Trackball configuration requires ZMK's pointing subsystem (`CONFIG_ZMK_POINTING=y`) and attaches `zmk,input-processor-ft-vial` to your trackball's `zmk,input-listener` on the central half (peripheral trackball events forwarded via `zmk,input-split` are also processed on the central half).

### 1. Generate the Vial definition with `--trackball`

```sh
python3 scripts/generate_ft_vial_keyboard.py my_tb path/to/vial.json path/to/keyboard.json LAYOUT none \
    --trackball --out <your zmk-config>/config/ft_vial
```

This adds:
- **Layout tab presets** (stored in Zephyr settings under `ft_vial/lo` and `ftv_tb/cfg`):
  - **Trackball CPI**: `100% (Default)`, `50%`, `75%`, `125%`, `150%`, `200%`, `250%`, `300%`
  - **Trackball Snipe**: `25% (Default)`, `12.5%`, `37.5%`, `50%`
  - **Trackball Scroll Speed**: `Normal (1/16)`, `Slow (1/32)`, `Fast (1/8)`, `Very Fast (1/4)`
  - **Trackball Auto-Mouse**: `Default (600ms)`, `Off`, `300ms`, `1000ms`
  - **Trackball Invert X** / **Trackball Invert Y** / **Trackball Swap X/Y**
- **Keymap → User actions** (`&ftv_tb`):
  `TB_SCROLL` (hold), `TB_SCROLL_TOG` (toggle), `TB_SNIPE` (hold), `TB_SNIPE_TOG` (toggle), `TB_CPI_UP`, `TB_CPI_DN`, `TB_CPI_RST`, `TB_INV_X`, `TB_INV_Y`, `TB_SWAP`, `TB_AM_TOG`.
- **Mouse keys** (`&mkp`, `&mmv`, `&msc`): `KC_BTN1`–`KC_BTN5`, cursor move, and wheel keys in Vial's **Mouse** tab.

### 2. Enable trackball Kconfig options (`<central_shield>.conf`)

```ini
CONFIG_ZMK_POINTING=y
CONFIG_FT_VIAL=y
CONFIG_FT_VIAL_KEYBOARD="my_tb"
CONFIG_FT_VIAL_TRACKBALL=y
CONFIG_ZMK_BEHAVIOR_LOCAL_IDS=y
CONFIG_ZMK_KEYMAP_SETTINGS_STORAGE=y
CONFIG_ZMK_KEYMAP_LAYER_REORDERING=y
CONFIG_USB_HID_DEVICE_COUNT=2
CONFIG_HID_INTERRUPT_EP_MPS=32
CONFIG_USB_DEVICE_SN="vial:f64c2b3c"
CONFIG_ZMK_BEHAVIORS_QUEUE_SIZE=512

# Optional: Auto-Mouse temporary layer index (<= 0 disables Auto-Mouse)
CONFIG_FT_VIAL_TB_AUTOMOUSE_LAYER=1
CONFIG_FT_VIAL_TB_AUTOMOUSE_TIMEOUT_MS=600
CONFIG_FT_VIAL_TB_AUTOMOUSE_IDLE_MS=250
```

> Note: `CONFIG_FT_VIAL_TRACKBALL` automatically defaults to `y` whenever `CONFIG_ZMK_POINTING=y` and a `zmk,input-processor-ft-vial` node is enabled in devicetree.

### 3. Wire the input processor and behaviors in `.keymap`

Add `<dt-bindings/zmk/pointing.h>` at the top of your `.keymap`, declare `ftv_tb_ip` and `ftv_tb`, keep `&mkp &mmv &msc &ftv_tb` in `ft_vial_refs`, and attach `&ftv_tb_ip` to your trackball's `input-listener` (for example `&trackball_listener`):

```dts
#include <dt-bindings/zmk/pointing.h>

/ {
    input_processors {
        ftv_tb_ip: ftv_tb_ip {
            compatible = "zmk,input-processor-ft-vial";
            #input-processor-cells = <0>;
        };
    };

    behaviors {
        ftv_mac: ftv_mac { compatible = "zmk,behavior-ft-vial-macro"; #binding-cells = <1>; };
        ftv_td: ftv_td { compatible = "zmk,behavior-ft-vial-tap-dance"; #binding-cells = <1>; };
        ftv_tb: ftv_tb { compatible = "zmk,behavior-ft-vial-trackball"; #binding-cells = <1>; };
    };

    ft_vial_refs {
        refs = <&kp &mt &lt &mo &to &tog &sl &sk &trans &none &bt &out &bootloader &sys_reset
                &caps_word &key_repeat &gresc &mkp &mmv &msc &ftv_mac &ftv_td &ftv_tb>;
    };
};

&trackball_listener {
    input-processors = <&ftv_tb_ip>;
};
```

### 4. Compile

Build via GitHub Actions (`build.yaml` with ZMK's `build-user-config.yml@main`) or locally with `west`:

```sh
west build -s zmk/app -b nice_nano//zmk -- \
    -DZMK_CONFIG=/path/to/your/config \
    -DSHIELD=<your_central_shield> \
    -DZMK_EXTRA_MODULES=/path/to/zmk-vial
```

(Pass `-DZMK_EXTRA_MODULES=...`, **not** `-DZEPHYR_EXTRA_MODULES=...`, so ZMK's built-in board/keymap modules stay included; see [`.github/workflows/ci.yml`](.github/workflows/ci.yml) for a complete working build example.)

## Options (Kconfig)

| Option | Default |
|---|---|
| `CONFIG_FT_VIAL_MACRO_COUNT` / `CONFIG_FT_VIAL_MACRO_BUFFER` | 16 / 1024 |
| `CONFIG_FT_VIAL_TAP_DANCE_COUNT` | 8 |
| `CONFIG_FT_VIAL_COMBO_COUNT` / `CONFIG_FT_VIAL_COMBO_TERM_MS` | 8 / 50 |
| `CONFIG_FT_VIAL_TAPPING_TERM_MS` | 200 |
| `CONFIG_FT_VIAL_ENCODER_TAP_MS` | 5 |
| `CONFIG_FT_VIAL_SAVE_DELAY_MS` | 1000 |
| `CONFIG_FT_VIAL_INSECURE` | n (Vial unlock required for macro editing, matrix tester, bootloader jump) |
| `CONFIG_FT_VIAL_TRACKBALL` | y when `ZMK_POINTING` & `zmk,input-processor-ft-vial` are enabled |
| `CONFIG_FT_VIAL_TB_DEFAULT_CPI_PCT` | 100 |
| `CONFIG_FT_VIAL_TB_SNIPE_PCT` | 25 |
| `CONFIG_FT_VIAL_TB_SCROLL_DIV` | 16 |
| `CONFIG_FT_VIAL_TB_AUTOMOUSE_LAYER` | -1 (disabled; set to layer index >= 1 to enable Auto-Mouse) |
| `CONFIG_FT_VIAL_TB_AUTOMOUSE_TIMEOUT_MS` | 600 |
| `CONFIG_FT_VIAL_TB_AUTOMOUSE_IDLE_MS` | 250 |

## Notes

- On the nRF52840, P0.09 and P0.10 (Pro Micro D10 / D16) are NFC pins. If your board uses them (backlight PWM,
  wired split UART...), add `&uicr { nfct-pins-as-gpios; };` to the shield.
- Wired split over TRRS works with ZMK's wired split transport, which needs **two** data wires (full-duplex UART).

The `keyboards/` folder holds the data for FalbaTech keyboards (Redox FT, Sofle FT, ErgoDash FT, Atreus42 FT,
Atreus62 FT, Corne FT, Corne mini FT, Lets Split FT, Minidox FT, Zyra FT) as examples.

## Support

If this saves you time, you can [buy me a coffee](https://www.paypal.com/paypalme/falbatech). Thank you!

Made by [FalbaTech](https://falbatech.click). Not affiliated with the Vial, VIA, QMK or ZMK projects; Vial is a
separate open source project by its authors.

## License

GPL-3.0-or-later, see [LICENSE](LICENSE). You may use, change and sell it; if you distribute a modified
version, you must publish your changes under the same license.
