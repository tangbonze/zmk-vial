# zmk-vial: use the Vial app with ZMK keyboards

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
| Key overrides | yes | 8 entries, layer mask, trigger/negative/suppressed mods, activation options |
| QMK settings | partial | Combo Term, Grave Escape, One Shot Keys (`&sk` timeout & tap-toggle), Tap Code Delay, Magic swaps/no-GUI (NKRO is compile-time in ZMK) |

Settings are stored on the keyboard and apply to both USB and Bluetooth typing. Stock Vial Web and stock Vial
desktop can configure the keyboard over USB. A BLE-capable Vial desktop build can also configure it
wirelessly when the firmware enables the optional GATT service. ZMK Studio can run alongside Vial.

Tested on nice!nano v2: Corne (Bluetooth split and wired TRRS split), Redox, plus a bare nice!nano.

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
- `--trackball`: append 10 trackball presets (24 bits of `layout_options`, including Auto-Mouse / Scroll / Snipe layer selection) to Vial's **Layout** tab and add `TB_*` actions to Keymap → **User**.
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

Build as usual. In Vial, select the keyboard.

### Optional Bluetooth configuration

Add `CONFIG_FT_VIAL_BLE=y` to the Bluetooth-capable central's configuration alongside the USB options above.
Keep the two USB HID interfaces and the Vial serial marker for stock Vial compatibility.

Pair the keyboard with the computer for typing, open the BLE-capable Vial desktop app, click **Connect Bluetooth**
and choose the keyboard. The encrypted GATT service uses the same commands and settings as USB. To go back to
USB editing, disconnect the Bluetooth session in the app first. Vial's physical unlock still applies to features
such as macro editing and the matrix tester.


## Trackball setup & compiling

Trackball configuration requires ZMK's pointing subsystem (`CONFIG_ZMK_POINTING=y`) and attaches `zmk,input-processor-ft-vial` to your trackball's `zmk,input-listener` on the central half (peripheral trackball events forwarded via `zmk,input-split` are also processed on the central half).

### 1. Generate the Vial definition with `--trackball`

```sh
python3 scripts/generate_ft_vial_keyboard.py my_tb path/to/vial.json path/to/keyboard.json LAYOUT none \
    --trackball --out <your zmk-config>/config/ft_vial
```

This adds:
- **Layout tab presets** (stored in Zephyr settings under `ft_vial/lo` and `ftv_tb/cfg`):
  - **Trackball Auto-Mouse Layer**: `Default` (uses Kconfig), `Off`, `Layer 1`–`Layer 14`
  - **Trackball Scroll Layer**: `Default` (uses Kconfig), `Off`, `Layer 1`–`Layer 14`
  - **Trackball Snipe Layer**: `Default` (uses Kconfig), `Off`, `Layer 1`–`Layer 14`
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

# Optional: layer indices for Auto-Mouse / Scroll / Snipe (<= 0 disables; also selectable at runtime in Vial's Layout tab)
CONFIG_FT_VIAL_TB_AUTOMOUSE_LAYER=1
CONFIG_FT_VIAL_TB_SCROLL_LAYER=-1
CONFIG_FT_VIAL_TB_SNIPE_LAYER=-1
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
| `CONFIG_FT_VIAL_KEY_OVERRIDE_COUNT` | 8 |
| `CONFIG_FT_VIAL_TAPPING_TERM_MS` | 200 |
| `CONFIG_FT_VIAL_ENCODER_TAP_MS` | 5 |
| `CONFIG_FT_VIAL_SAVE_DELAY_MS` | 1000 |
| `CONFIG_FT_VIAL_INSECURE` | n (Vial unlock required for macro editing, matrix tester, bootloader jump) |
| `CONFIG_FT_VIAL_TRACKBALL` | y when `ZMK_POINTING` & `zmk,input-processor-ft-vial` are enabled |
| `CONFIG_FT_VIAL_TB_DEFAULT_CPI_PCT` | 100 |
| `CONFIG_FT_VIAL_TB_SNIPE_PCT` | 25 |
| `CONFIG_FT_VIAL_TB_SCROLL_DIV` | 16 |
| `CONFIG_FT_VIAL_TB_AUTOMOUSE_LAYER` | -1 (disabled; set to layer index >= 1 to enable Auto-Mouse, or pick in Vial Layout tab) |
| `CONFIG_FT_VIAL_TB_SCROLL_LAYER` | -1 (disabled; set to layer index >= 1 to auto-enable Scroll mode on that layer, or pick in Vial Layout tab) |
| `CONFIG_FT_VIAL_TB_SNIPE_LAYER` | -1 (disabled; set to layer index >= 1 to auto-enable Snipe mode on that layer, or pick in Vial Layout tab) |
| `CONFIG_FT_VIAL_TB_AUTOMOUSE_TIMEOUT_MS` | 600 |
| `CONFIG_FT_VIAL_TB_AUTOMOUSE_IDLE_MS` | 250 |

## Notes

- **QMK Settings (`Magic → Enable N-key rollover`)**: Vial groups all 10 Magic toggles under a single QSID (`21`), so `Enable N-key rollover` appears in the **Magic** tab alongside the 9 key-swap / disable-GUI options. Toggling it in Vial has no effect on ZMK because HID rollover mode (`CONFIG_ZMK_HID_REPORT_TYPE_NKRO` vs `HKRO`) is fixed at compile time. Similarly, `Combo Term` applies to Vial dynamic combos, `Grave Escape` applies to `&gresc`, `One Shot Keys` applies to `&sk`, and `Tap Code Delay` applies to Vial macros; ZMK hold-tap parameters (`&mt`/`&lt`), Auto Shift, and Mouse Keys remain hidden in Vial unless configured in your `.keymap` / `.conf`.
- On the nRF52840, P0.09 and P0.10 (Pro Micro D10 / D16) are NFC pins. If your board uses them (backlight PWM,
  wired split UART...), add `&uicr { nfct-pins-as-gpios; };` to the shield.
- Wired split over TRRS works with ZMK's wired split transport, which needs **two** data wires (full-duplex UART).

## License

GPL-3.0-or-later, see [LICENSE](LICENSE). You may use, change and sell it; if you distribute a modified
version, you must publish your changes under the same license.
