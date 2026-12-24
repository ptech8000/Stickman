# ESP32-S3 + 2.0" ST7789 TFT SPI — Procedural Stickman Animation

A smooth, flicker-free, 60 FPS procedural stickman animation for **ESP32-S3** and a **2.0" ST7789 (240×320) SPI TFT** display using **Arduino IDE** and **LovyanGFX**.

## Features
- **Double-buffered DMA rendering** (`LGFX_Sprite`) for zero flicker
- **Articulated 2D stickman** with rounded limbs, flowing headband, ground shadow, dust puffs, and impact sparks
- **5-move choreographed loop** with smooth pose transitions:
  1. **Wave**
  2. **Sprint** (with scrolling parallax mountains & speed lines)
  3. **Parkour 360° Front Flip**
  4. **Martial Arts Punch + High Kick Combo**
  5. **Victory Dance**
- **Interactive**: Press the onboard **BOOT** button (`GPIO 0`) to jump to the next animation anytime.

---

## Wiring (ESP32-S3 → 2.0" ST7789 SPI TFT)

| 2.0" TFT Pin | ESP32-S3 Pin | Notes |
|---|---|---|
| **VCC** | `3.3V` | Do not connect to 5V unless your module has a 5V regulator |
| **GND** | `GND` | Common ground |
| **SCL / SCK** | `GPIO 12` | Hardware SPI Clock |
| **SDA / MOSI** | `GPIO 11` | Hardware SPI Data |
| **RES / RST** | `GPIO 8` | Display Reset |
| **DC / RS** | `GPIO 9` | Data / Command |
| **CS** | `GPIO 10` | Chip Select *(if your module has no CS pin, see Troubleshooting)* |
| **BLK / BL** | `GPIO 7` | Backlight *(or connect directly to `3.3V`)* |

> You can remap any pin at the top of `esp32s3_stickman_tft/esp32s3_stickman_tft.ino`.

---

## Arduino IDE Setup

1. **Install ESP32 Board Support**:
   - In Arduino IDE → **Boards Manager**, install **esp32** by Espressif Systems.
   - Select **Tools → Board → ESP32S3 Dev Module** (or your specific ESP32-S3 board).
2. **Install Library**:
   - Open **Library Manager** (`Ctrl+Shift+I`), search for **`LovyanGFX`** (by *lovyan03*), and click **Install**.
3. **Upload**:
   - Open `esp32s3_stickman_tft/esp32s3_stickman_tft.ino`.
   - Select your COM port and click **Upload**.

---

## Troubleshooting

- **Blank / white screen & module has no `CS` pin**:
  - Set `#define PIN_TFT_CS -1` and `#define TFT_SPI_MODE 3` at the top of the `.ino` sketch.
- **Colors look inverted (black looks white)**:
  - Set `#define TFT_INVERT false`.
- **Red and blue are swapped**:
  - Set `#define TFT_RGB_ORDER true`.
- **Upside down display**:
  - Change `tft.setRotation(1);` to `tft.setRotation(3);` in `setup()`.
