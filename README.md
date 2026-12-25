# ESP32-S3 + 2.0" ST7789 TFT SPI — Stickman Animation: Jesus vs Satan

A smooth, flicker-free, 60 FPS procedural stickman story animation (**Jesus vs Satan — Light Prevails**) for **ESP32-S3** and a **2.0" ST7789 (240×320) SPI TFT (GMT020-02-8P)** using **Arduino IDE** and **LovyanGFX**.

## Scenes (6-Part Choreographed Loop)
1. **THE STANDOFF** — Jesus (golden halo & light staff) faces Satan (horns, barbed tail & fiery trident).
2. **FIERY STRIKE** — Satan hurls a fireball; Jesus calmly blocks it with a golden light shield.
3. **LIGHT vs DARK** — Mid-arena clash with gold and crimson impact sparks & camera shake.
4. **SHADOW SURGE** — Satan summons dark flame pillars while Jesus rises above them gathering golden light.
5. **LIGHT PREVAILS** — A radiant beam and cross of light banishes Satan and turns the sky into a golden dawn.
6. **VICTORY OF LIGHT** — Peaceful golden dawn with floating light motes before looping.

Press the ESP32-S3 **BOOT** button (`GPIO 0`) anytime to skip to the next scene.

---

## Wiring (GMT020-02-8P → ESP32-S3)

| GMT020-02-8P Pin | ESP32-S3 Pin |
|---|---|
| `BL` | `GPIO 7` *(or `3.3V` directly)* |
| `CS` | `GPIO 10` |
| `DC` | `GPIO 9` |
| `RST` | `GPIO 8` |
| `SDA` | `GPIO 11` |
| `SCL` | `GPIO 12` |
| `VCC` | `3.3V` |
| `GND` | `GND` |

### Audio Wiring (MAX98357A I2S Amp → ESP32-S3)

| MAX98357A Pin | ESP32-S3 Pin | Notes |
|---|---|---|
| `BCLK` | `GPIO 4` | I2S Bit Clock |
| `LRC` | `GPIO 5` | I2S Left/Right Clock (WS) |
| `DIN` | `GPIO 6` | I2S Data In |
| `VIN` | `5V` (or `3.3V`) | `5V` gives louder speaker output |
| `GND` | `GND` | Common ground |
| `SD` / `GAIN` | *(unconnected)* | Defaults to 9 dB mono mix |

---

## Arduino IDE Setup
1. Select **Tools → Board → ESP32S3 Dev Module** (`esp32` board package).
2. Install **`LovyanGFX`** (by *lovyan03*) from Library Manager.
3. Open `esp32s3_stickman_tft/esp32s3_stickman_tft.ino`, pick your COM port, and click **Upload**.
