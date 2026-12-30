# ESP32-S3 + 2.0" ST7789 TFT SPI — Stickman Animation Collection

A growing collection of smooth, flicker-free procedural stickman animations for **ESP32-S3** and a **2.0" ST7789 (240×320) SPI TFT (GMT020-02-8P)** with optional **MAX98357A I2S** audio/voiceover.

Every animation lives in its own standalone Arduino sketch folder under `animations/` so nothing is ever overwritten.

---

## Saved Animations

| Animation | Folder | Highlights |
|---|---|---|
| **Jesus vs Satan** *(Cinematic Kung Fu + Voiceover)* | [`animations/jesus_vs_satan/`](animations/jesus_vs_satan/jesus_vs_satan.ino) | 6-act cinematic Kung Fu fight, 2.35:1 letterbox, volumetric god-rays, lightning, hit-stop, motion trails, live I2S SFX mixer + neural voiceover & subtitles |
| **Christmas Wonderland** *(Music-Box + Storyteller)* | [`animations/christmas_wonderland/`](animations/christmas_wonderland/christmas_wonderland.ino) | 6-scene cozy winter story: Northern Lights, snow cabin, snowman building, tree decorating, snowball play, Santa's sleigh & fireworks + live "Jingle Bells" music-box & voiceover |
| **Naija Christmas (Detty December)** *(Afrobeats + Naija Voice)* | [`animations/naija_christmas/`](animations/naija_christmas/naija_christmas.ino) | 6-scene Lagos Detty December celebration: yellow Danfo bus, Lekki-Ikoyi bridge, smoky Party Jollof, Zanku & Shaku Shaku dance, spraying Naira notes, Green-White-Green fireworks + live Afrobeats groove & `en-NG-AbeoNeural` Nigerian voiceover |
| **Tinubu Christmas Greeting** *(Illustrated Portrait + Lip-Sync)* | [`animations/tinubu_christmas_greeting/`](animations/tinubu_christmas_greeting/tinubu_christmas_greeting.ino) | Full 2D illustrated character (no stickmen!) with real-time audio-driven lip-sync, blinking eyes behind round glasses, embroidered Fila cap, Agbada robe, waving hand, Nigerian flag, podium & `en-NG-AbeoNeural` Christmas address |
| **Tinubu Real Photo Animation** *(Live Talking Real Photo)* | [`animations/tinubu_photo_animation/`](animations/tinubu_photo_animation/tinubu_photo_animation.ino) | Real 160×200 RGB565 official portrait animated live with audio-driven jaw/mouth movement, seamless real-skin eye blinking, breathing motion, waving Nigerian flag, Christmas tree & `en-NG-AbeoNeural` voiceover |
| **Tinubu Prayer "OUT!" (Video Sound)** *(77s Audio + Live Sync)* | [`animations/tinubu_prayer_out/`](animations/tinubu_prayer_out/tinubu_prayer_out.ino) | Full 77.4s mastered 16-bit PCM video sound (`huge_app` 3MB partition) synced to real-photo lip-sync, prayer eye-close, 7 `"OUT!!"` impact slams, raining Naira Bank Alert, Shawarma vs Garri gag, `"POVERTY DEPORTED!"` & `"AMEN!!"` fireworks |
| **Pastor Tinubu at the Altar (Portrait 240×320)** | [`animations/tinubu_pastor_altar/`](animations/tinubu_pastor_altar/tinubu_pastor_altar.ino) | Portrait-mode (`240×320`) Pastor Tinubu dressed in a Black Pastor Coat, White Clerical Collar & Purple/Gold Stole at an ornate Church Altar with stained-glass windows, golden cross, open Bible, preaching hands & mastered 77.4s 16-bit PCM audio |
| **Stickman Showcase** | [`animations/stickman_showcase/`](animations/stickman_showcase/stickman_showcase.ino) | 5-move procedural loop: Wave, Sprint, Parkour 360° Flip, Kick Combo, and Victory Dance |

> Press the ESP32-S3 **BOOT** button (`GPIO 0`) in any animation to skip to the next scene/move.

---

## Hardware Wiring

### Display: 2.0" ST7789 SPI TFT (GMT020-02-8P → ESP32-S3)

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

### Audio (Optional): MAX98357A I2S Amp → ESP32-S3

| MAX98357A Pin | ESP32-S3 Pin | Notes |
|---|---|---|
| `BCLK` | `GPIO 4` | I2S Bit Clock |
| `LRC` | `GPIO 5` | I2S Left/Right Clock (WS) |
| `DIN` | `GPIO 6` | I2S Data In |
| `VIN` | `5V` *(or `3.3V`)* | `5V` gives louder speaker output |
| `GND` | `GND` | Common ground |
| `SD` / `GAIN` | *(unconnected)* | Defaults to 9 dB mono mix |

---

## Arduino IDE Setup
1. Select **Tools → Board → ESP32S3 Dev Module** (`esp32` board package).
2. Install **`LovyanGFX`** (by *lovyan03*) from Library Manager.
3. Open any `.ino` sketch inside `animations/<name>/`, select your COM port, and click **Upload**.
