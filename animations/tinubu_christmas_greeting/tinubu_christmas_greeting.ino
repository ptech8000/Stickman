/*
 * ESP32-S3 + 2.0" ST7789 (240x320) SPI TFT — ILLUSTRATED CHRISTMAS GREETING
 * "President Bola Ahmed Tinubu — Merry Christmas, Fellow Nigerians!"
 *
 * Full 2D Illustrated Character Animation (NO stickmen!):
 *  - Stylized illustrated upper-body portrait: shaded face, blinking eyes behind
 *    signature round glasses, embroidered Yoruba Fila cap, flowing white & gold
 *    Agbada robe, and warm waving illustrated hand
 *  - Real-time AUDIO-DRIVEN LIP-SYNC: mouth animates live from the spoken I2S
 *    audio envelope on Core 0!
 *  - Ceremonial Presidential Broadcast Stage: waving Nigerian Green-White-Green
 *    flag, twinkling Christmas tree, mahogany podium with dual mics & golden crest,
 *    festive bokeh & Green-White-Green fireworks
 *  - Live Core 0 I2S Audio (MAX98357A): Nigerian English voiceover (en-NG-AbeoNeural)
 *    with soft ceremonial chime underscore
 *
 * Press the ESP32-S3 BOOT button (GPIO 0) anytime to skip to the next part.
 *
 * TFT Wiring (GMT020-02-8P -> ESP32-S3):
 *   BL->7, CS->10, DC->9, RST->8, SDA->11, SCL->12, VCC->3.3V, GND->GND
 * Audio Wiring (MAX98357A I2S Amp -> ESP32-S3):
 *   BCLK->4, LRC->5, DIN->6, VIN->5V (or 3.3V), GND->GND
 */

#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <math.h>
#include "driver/i2s_std.h"
#include "voiceover_data.h"

// ===================== USER CONFIGURATION =====================
#define PIN_TFT_SCLK   12
#define PIN_TFT_MOSI   11
#define PIN_TFT_CS     10
#define PIN_TFT_DC     9
#define PIN_TFT_RST    8
#define PIN_TFT_BLK    7
#define PIN_BUTTON     0     // ESP32-S3 BOOT button (active LOW)

// MAX98357A I2S Amplifier Pins
#define PIN_I2S_BCLK   4
#define PIN_I2S_LRC    5
#define PIN_I2S_DOUT   6     // Connect to DIN on MAX98357A
#define VOICE_VOLUME   0.85f // 0.0f to 1.0f
#define CHIME_VOLUME   0.16f // Subtle festive underscore

#define TFT_SPI_MODE   0
#define TFT_INVERT     true
#define TFT_RGB_ORDER  false
#define SHOW_SUBTITLES 1
// ==============================================================

static constexpr int SCREEN_W  = 320;
static constexpr int SCREEN_H  = 240;
static constexpr int BANNER_Y  = 200;

class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 _panel_instance;
  lgfx::Bus_SPI      _bus_instance;

public:
  LGFX(void) {
    {
      auto cfg = _bus_instance.config();
      cfg.spi_host    = SPI2_HOST;
      cfg.spi_mode    = TFT_SPI_MODE;
      cfg.freq_write  = 27000000;
      cfg.freq_read   = 16000000;
      cfg.spi_3wire   = false;
      cfg.use_lock    = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk    = PIN_TFT_SCLK;
      cfg.pin_mosi    = PIN_TFT_MOSI;
      cfg.pin_miso    = -1;
      cfg.pin_dc      = PIN_TFT_DC;
      _bus_instance.config(cfg);
      _panel_instance.setBus(&_bus_instance);
    }

    {
      auto cfg = _panel_instance.config();
      cfg.pin_cs           = PIN_TFT_CS;
      cfg.pin_rst          = PIN_TFT_RST;
      cfg.pin_busy         = -1;
      cfg.panel_width      = 240;
      cfg.panel_height     = 320;
      cfg.offset_x         = 0;
      cfg.offset_y         = 0;
      cfg.offset_rotation  = 0;
      cfg.dummy_read_pixel = 8;
      cfg.dummy_read_bits  = 1;
      cfg.readable         = false;
      cfg.invert           = TFT_INVERT;
      cfg.rgb_order        = TFT_RGB_ORDER;
      cfg.dlen_16bit       = false;
      cfg.bus_shared       = false;
      _panel_instance.config(cfg);
    }

    setPanel(&_panel_instance);
  }
};

LGFX tft;
LGFX_Sprite canvas(&tft);

// ===================== TYPES (DECLARED BEFORE FUNCTIONS) =====================
struct Spark {
  float x, y;
  float vx, vy;
  float life, maxLife;
  uint16_t color;
};

struct ChimeNote {
  float freq;
  uint16_t beats;
};

// ===================== MATH HELPERS =====================
static inline float lerpf(float a, float b, float t) {
  return a + (b - a) * t;
}

static inline float clampf(float v, float lo, float hi) {
  return (v < lo) ? lo : ((v > hi) ? hi : v);
}

// ===================== LIVE I2S VOICEOVER + LIP-SYNC ENVELOPE (CORE 0) =====================
static i2s_chan_handle_t i2sTxChan = nullptr;
static volatile int requestedClip = -1;
static volatile bool stopCurrentClip = false;
static volatile float liveVoiceAmp = 0.0f; // 0.0..1.0 real-time speech amplitude for lip-sync!

// Soft festive "We Wish You a Merry Christmas" chime progression
static const ChimeNote CHIME_NOTES[] = {
  {392.0f, 2}, {523.2f, 2}, {523.2f, 1}, {587.3f, 1}, {523.2f, 1}, {493.9f, 1},
  {440.0f, 2}, {440.0f, 2}, {440.0f, 2}, {587.3f, 2}, {587.3f, 1}, {659.2f, 1},
  {587.3f, 1}, {523.2f, 1}, {493.9f, 2}, {392.0f, 2}, {392.0f, 2}, {659.2f, 2},
  {659.2f, 1}, {698.5f, 1}, {659.2f, 1}, {587.3f, 1}, {523.2f, 2}, {440.0f, 2},
  {392.0f, 1}, {392.0f, 1}, {440.0f, 2}, {587.3f, 2}, {493.9f, 2}, {523.2f, 4}
};
static constexpr int CHIME_LEN = sizeof(CHIME_NOTES) / sizeof(CHIME_NOTES[0]);

static inline int16_t decodeMuLaw(uint8_t u) {
  u = ~u;
  int sign = u & 0x80;
  int exp  = (u >> 4) & 0x07;
  int mant = u & 0x0F;
  int sample = ((mant << 3) + 0x84) << exp;
  sample -= 0x84;
  return (int16_t)(sign ? -sample : sample);
}

void triggerVoiceover(int clipIndex) {
  if (clipIndex < 0 || clipIndex >= 4) return;
  stopCurrentClip = true;
  requestedClip = clipIndex;
}

void audioTask(void* param) {
  (void)param;
  static int16_t pcmBuf[256];
  int activeClip = -1;
  size_t clipPos = 0;

  int noteIdx = 0;
  uint32_t noteSamplePos = 0;
  float ph1 = 0.0f, ph2 = 0.0f;
  const float invSr = 6.2831853f / (float)VOICE_SAMPLE_RATE;
  const uint32_t samplesPerUnit = (uint32_t)(VOICE_SAMPLE_RATE * 0.28f);

  for (;;) {
    if (requestedClip >= 0) {
      activeClip = requestedClip;
      requestedClip = -1;
      stopCurrentClip = false;
      clipPos = 0;
    }
    if (stopCurrentClip) {
      activeClip = -1;
      stopCurrentClip = false;
    }

    if (i2sTxChan != nullptr) {
      float sumAbs = 0.0f;
      bool speaking = false;

      for (int i = 0; i < 256; i++) {
        float mix = 0.0f;

        if (activeClip >= 0 && activeClip < 4) {
          if (clipPos < VOICE_CLIP_LENS[activeClip]) {
            float v = (decodeMuLaw(VOICE_CLIPS[activeClip][clipPos++]) / 32768.0f);
            sumAbs += fabsf(v);
            mix += v * VOICE_VOLUME;
            speaking = true;
          } else {
            activeClip = -1;
          }
        }

        // Warm festive chime underscore (ducked while speaking)
        const ChimeNote& n = CHIME_NOTES[noteIdx];
        uint32_t noteLen = n.beats * samplesPerUnit;
        float t = (float)noteSamplePos / (float)noteLen;
        float env = (t < 0.03f) ? (t / 0.03f) : expf(-t * 4.0f);
        ph1 += n.freq * invSr;
        ph2 += (n.freq * 2.0f) * invSr;
        if (ph1 > 6.2831853f) ph1 -= 6.2831853f;
        if (ph2 > 6.2831853f) ph2 -= 6.2831853f;
        float chime = (sinf(ph1) * 0.75f + sinf(ph2) * 0.25f) * env;
        mix += chime * CHIME_VOLUME * (speaking ? 0.42f : 1.0f);

        noteSamplePos++;
        if (noteSamplePos >= noteLen) {
          noteSamplePos = 0;
          noteIdx = (noteIdx + 1) % CHIME_LEN;
        }

        if (mix > 0.95f)  mix = 0.95f;
        if (mix < -0.95f) mix = -0.95f;
        pcmBuf[i] = (int16_t)(mix * 31000.0f);
      }

      // Compute smooth real-time lip-sync amplitude (0.0 .. 1.0)
      float avg = (sumAbs / 256.0f) * 4.5f;
      liveVoiceAmp = clampf(avg, 0.0f, 1.0f);

      size_t written = 0;
      i2s_channel_write(i2sTxChan, pcmBuf, sizeof(pcmBuf), &written, pdMS_TO_TICKS(60));
    } else {
      liveVoiceAmp = 0.0f;
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }
}

void initAudioI2S() {
  i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan_cfg.auto_clear = true;
  if (i2s_new_channel(&chan_cfg, &i2sTxChan, nullptr) != ESP_OK) return;

  i2s_std_config_t std_cfg = {
    .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(VOICE_SAMPLE_RATE),
    .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
    .gpio_cfg = {
      .mclk = I2S_GPIO_UNUSED,
      .bclk = (gpio_num_t)PIN_I2S_BCLK,
      .ws   = (gpio_num_t)PIN_I2S_LRC,
      .dout = (gpio_num_t)PIN_I2S_DOUT,
      .din  = I2S_GPIO_UNUSED,
      .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
    },
  };

  if (i2s_channel_init_std_mode(i2sTxChan, &std_cfg) == ESP_OK) {
    i2s_channel_enable(i2sTxChan);
    xTaskCreatePinnedToCore(audioTask, "pres_audio", 4096, nullptr, 2, nullptr, 0);
  }
}

// ===================== FESTIVE FIREWORKS / SPARKLES =====================
static constexpr int MAX_SPARKS = 48;
Spark sparks[MAX_SPARKS];

void spawnSpark(float x, float y, float vx, float vy, float life, uint16_t col) {
  for (int i = 0; i < MAX_SPARKS; i++) {
    if (sparks[i].life <= 0.0f) {
      sparks[i] = {x, y, vx, vy, life, life, col};
      return;
    }
  }
}

void spawnFirework(float x, float y) {
  const uint16_t cols[3] = {
    tft.color565(0, 200, 95),    // Nigerian Green
    tft.color565(255, 255, 255), // White
    tft.color565(255, 220, 75)   // Gold
  };
  for (int i = 0; i < 16; i++) {
    float ang = (i * 6.28318f) / 16.0f;
    float spd = random(28, 70);
    spawnSpark(x, y, cosf(ang) * spd, sinf(ang) * spd, random(50, 90) / 100.0f, cols[i % 3]);
  }
}

void updateSparks(float dt) {
  for (int i = 0; i < MAX_SPARKS; i++) {
    if (sparks[i].life > 0.0f) {
      sparks[i].life -= dt;
      sparks[i].x += sparks[i].vx * dt;
      sparks[i].y += sparks[i].vy * dt;
      sparks[i].vy += 55.0f * dt;
    }
  }
}

void drawSparks() {
  for (int i = 0; i < MAX_SPARKS; i++) {
    if (sparks[i].life > 0.0f) {
      float r = clampf(sparks[i].life / sparks[i].maxLife, 0.0f, 1.0f);
      canvas.fillCircle((int)sparks[i].x, (int)sparks[i].y, (r > 0.5f) ? 2 : 1, sparks[i].color);
    }
  }
}

// ===================== CEREMONIAL BACKDROP, FLAG, TREE & PODIUM =====================
void drawCeremonialHall(float globalTime) {
  // Deep presidential emerald-to-midnight ceremonial gradient
  for (int y = 0; y < BANNER_Y; y += 5) {
    float v = (float)y / (float)BANNER_Y;
    uint8_t r = (uint8_t)(8 + v * 14);
    uint8_t g = (uint8_t)(28 + v * 32);
    uint8_t b = (uint8_t)(26 + v * 26);
    canvas.fillRect(0, y, SCREEN_W, 5, tft.color565(r, g, b));
  }

  // Warm ceremonial arched golden drapery pillars on left & right
  canvas.fillRect(0, 0, 18, BANNER_Y, tft.color565(0, 58, 34));
  canvas.fillRect(SCREEN_W - 18, 0, 18, BANNER_Y, tft.color565(0, 58, 34));
  canvas.drawFastVLine(18, 0, BANNER_Y, tft.color565(220, 180, 70));
  canvas.drawFastVLine(SCREEN_W - 19, 0, BANNER_Y, tft.color565(220, 180, 70));

  // Soft warm Christmas bokeh lights in background
  for (int i = 0; i < 12; i++) {
    int bx = 30 + ((i * 53) % 260);
    int by = 18 + ((i * 31) % 95);
    float glow = 0.5f + 0.5f * sinf(globalTime * 2.2f + i);
    uint16_t col = (i % 2 == 0)
      ? tft.color565((uint8_t)(120 + glow * 90), (uint8_t)(100 + glow * 75), 35)
      : tft.color565(30, (uint8_t)(110 + glow * 80), 65);
    canvas.fillCircle(bx, by, (i % 3 == 0) ? 4 : 3, col);
  }
}

// Animated Waving Nigerian Flag (Green - White - Green) on golden pole
void drawWavingNigerianFlag(int poleX, int topY, float globalTime) {
  // Golden flagpole & finial ball
  canvas.fillRect(poleX - 2, topY, 4, BANNER_Y - topY, tft.color565(225, 185, 65));
  canvas.fillCircle(poleX, topY - 2, 4, tft.color565(255, 225, 95));

  const int flagW = 54;
  const int flagH = 38;
  uint16_t ngGreen = tft.color565(0, 148, 72);
  for (int x = 0; x < flagW; x += 2) {
    float wave = sinf(globalTime * 3.8f - x * 0.14f) * (2.5f * ((float)x / flagW));
    uint16_t col = (x < 18 || x >= 36) ? ngGreen : TFT_WHITE;
    canvas.fillRect(poleX + 2 + x, topY + 6 + (int)wave, 2, flagH, col);
  }
}

// Twinkling Christmas Tree on right side of stage
void drawStageChristmasTree(int tx, int ty, float globalTime) {
  uint16_t pDark  = tft.color565(12, 88, 44);
  uint16_t pLight = tft.color565(22, 122, 60);
  canvas.fillTriangle(tx - 34, ty,      tx, ty - 48, tx + 34, ty,      pDark);
  canvas.fillTriangle(tx - 28, ty - 26, tx, ty - 70, tx + 28, ty - 26, pLight);
  canvas.fillTriangle(tx - 20, ty - 50, tx, ty - 92, tx + 20, ty - 50, pDark);

  // Twinkling gold & red ornaments
  const int ox[7] = {-14, 12, -8, 14, -10, 8, 0};
  const int oy[7] = {-14, -18, -36, -38, -56, -60, -74};
  for (int i = 0; i < 7; i++) {
    bool lit = (((int)(globalTime * 4.0f) + i) % 2 == 0);
    uint16_t c = (i % 2 == 0)
      ? (lit ? tft.color565(255, 225, 75) : tft.color565(180, 140, 45))
      : (lit ? tft.color565(245, 55, 65) : tft.color565(165, 35, 45));
    canvas.fillCircle(tx + ox[i], ty + oy[i], 3, c);
  }
  // Golden Star on top
  int sy = ty - 96;
  canvas.fillTriangle(tx, sy - 7, tx - 5, sy + 3, tx + 5, sy + 3, tft.color565(255, 235, 85));
  canvas.fillTriangle(tx, sy + 7, tx - 5, sy - 3, tx + 5, sy - 3, tft.color565(255, 235, 85));
}

// ===================== ILLUSTRATED PORTRAIT OF PRESIDENT TINUBU =====================
// Drawn with layered filled shapes, shading, Agbada embroidery, Fila cap, round glasses,
// blinking eyes, real-time lip-sync mouth, and an animated waving illustrated hand!
void drawIllustratedTinubu(int cx, int baseY, float globalTime, float mouthOpen, float waveAmount, bool blinking) {
  float breathe = sinf(globalTime * 2.2f) * 1.5f;
  float headNod = sinf(globalTime * 3.0f) * (1.2f + mouthOpen * 2.0f);
  int y = baseY + (int)breathe;

  // Color palette
  uint16_t skinBase  = tft.color565(126, 78, 48);
  uint16_t skinDark  = tft.color565(94, 54, 32);
  uint16_t skinLight = tft.color565(154, 102, 68);
  uint16_t robeWhite = tft.color565(244, 246, 250);
  uint16_t robeShade = tft.color565(205, 212, 224);
  uint16_t ngGreen   = tft.color565(0, 142, 70);
  uint16_t gold      = tft.color565(242, 198, 65);
  uint16_t capDark   = tft.color565(18, 52, 42);

  // 1. Flowing White Presidential Agbada Shoulders & Torso
  canvas.fillEllipse(cx, y + 48, 56, 44, robeShade);
  canvas.fillEllipse(cx, y + 44, 52, 40, robeWhite);
  // Agbada draped shoulder folds
  canvas.drawLine(cx - 34, y + 12, cx - 44, y + 58, robeShade);
  canvas.drawLine(cx + 34, y + 12, cx + 44, y + 58, robeShade);
  // Rich Nigerian Emerald & Gold V-neck Agbada embroidery
  canvas.fillTriangle(cx - 18, y + 8, cx + 18, y + 8, cx, y + 42, ngGreen);
  canvas.drawLine(cx - 18, y + 8, cx, y + 42, gold);
  canvas.drawLine(cx + 18, y + 8, cx, y + 42, gold);
  canvas.fillRect(cx - 3, y + 14, 6, 36, gold);
  canvas.fillCircle(cx, y + 26, 5, gold);
  canvas.fillCircle(cx, y + 26, 2, ngGreen);

  // 2. Animated Waving Right Hand & Forearm (illustrated palm & fingers, NOT stick lines!)
  if (waveAmount > 0.05f) {
    float waveSwing = sinf(globalTime * 7.5f) * 10.0f * waveAmount;
    int elbowX = cx + 48;
    int elbowY = y + 36;
    int wristX = cx + 62 + (int)(waveSwing * 0.6f);
    int wristY = y + 6 - (int)(waveAmount * 18.0f);

    // Wide draped Agbada sleeve
    canvas.fillTriangle(cx + 36, y + 14, elbowX + 10, elbowY + 12, wristX - 6, wristY + 10, robeWhite);
    canvas.drawLine(cx + 36, y + 14, wristX - 6, wristY + 10, robeShade);
    canvas.drawLine(wristX - 7, wristY + 8, wristX + 5, wristY + 12, gold); // gold cuff trim

    // Illustrated Palm & 4 Fingers + Thumb
    int hx = wristX + (int)(waveSwing * 0.35f);
    int hy = wristY - 6;
    canvas.fillEllipse(hx, hy, 8, 10, skinBase);
    canvas.fillEllipse(hx - 2, hy, 5, 7, skinLight);
    // Fingers
    canvas.fillRoundRect(hx - 7, hy - 18, 3, 12, 1, skinBase);
    canvas.fillRoundRect(hx - 3, hy - 20, 3, 13, 1, skinBase);
    canvas.fillRoundRect(hx + 1, hy - 19, 3, 12, 1, skinBase);
    canvas.fillRoundRect(hx + 5, hy - 16, 3, 10, 1, skinBase);
    // Thumb
    canvas.fillRoundRect(hx - 11, hy - 6, 5, 8, 2, skinBase);
  }

  // 3. Neck
  canvas.fillRect(cx - 11, y - 4, 22, 16, skinDark);

  // 4. Illustrated Head, Ears & Facial Contour
  int headY = y - 28 + (int)headNod;
  // Ears
  canvas.fillEllipse(cx - 24, headY + 2, 5, 9, skinDark);
  canvas.fillEllipse(cx + 24, headY + 2, 5, 9, skinDark);
  // Head oval with warm shading
  canvas.fillEllipse(cx, headY, 24, 29, skinDark);
  canvas.fillEllipse(cx, headY - 1, 22, 27, skinBase);
  // Subtle forehead & cheek highlights
  canvas.fillEllipse(cx - 9, headY + 6, 6, 5, skinLight);
  canvas.fillEllipse(cx + 9, headY + 6, 6, 5, skinLight);

  // Short neat grey-flecked chin/jaw beard accent
  canvas.drawEllipse(cx, headY + 16, 16, 10, tft.color565(75, 58, 48));

  // 5. Iconic Embroidered Yoruba Fila Cap (with signature broken-shackle/infinity motif!)
  int capY = headY - 22;
  canvas.fillRoundRect(cx - 24, capY - 14, 48, 22, 7, capDark);
  canvas.drawRoundRect(cx - 24, capY - 14, 48, 22, 7, gold);
  // Signature gold infinity / broken-shackle emblem centered on the Fila cap
  canvas.drawCircle(cx - 5, capY - 3, 5, gold);
  canvas.drawCircle(cx + 5, capY - 3, 5, gold);
  canvas.drawFastHLine(cx - 18, capY + 5, 36, gold);

  // 6. Expressive Eyebrows & Blinking Eyes
  int eyeY = headY - 2;
  int browLift = (int)(mouthOpen * 2.5f);
  canvas.drawFastHLine(cx - 15, eyeY - 9 - browLift, 10, tft.color565(45, 30, 22));
  canvas.drawFastHLine(cx + 5,  eyeY - 9 - browLift, 10, tft.color565(45, 30, 22));

  if (blinking) {
    canvas.drawFastHLine(cx - 14, eyeY, 8, TFT_BLACK);
    canvas.drawFastHLine(cx + 6,  eyeY, 8, TFT_BLACK);
  } else {
    canvas.fillEllipse(cx - 10, eyeY, 5, 3, TFT_WHITE);
    canvas.fillEllipse(cx + 10, eyeY, 5, 3, TFT_WHITE);
    canvas.fillCircle(cx - 10, eyeY, 2, TFT_BLACK);
    canvas.fillCircle(cx + 10, eyeY, 2, TFT_BLACK);
  }

  // 7. Signature Round Dark-Framed Glasses (with bridge & subtle lens glint)
  canvas.drawCircle(cx - 10, eyeY, 8, TFT_BLACK);
  canvas.drawCircle(cx - 10, eyeY, 7, tft.color565(55, 55, 65));
  canvas.drawCircle(cx + 10, eyeY, 8, TFT_BLACK);
  canvas.drawCircle(cx + 10, eyeY, 7, tft.color565(55, 55, 65));
  canvas.drawFastHLine(cx - 2, eyeY, 5, TFT_BLACK); // bridge
  canvas.drawLine(cx - 23, eyeY - 1, cx - 18, eyeY, TFT_BLACK);
  canvas.drawLine(cx + 18, eyeY,     cx + 23, eyeY - 1, TFT_BLACK);
  // Subtle white lens glint
  canvas.drawPixel(cx - 13, eyeY - 3, TFT_WHITE);
  canvas.drawPixel(cx + 7,  eyeY - 3, TFT_WHITE);

  // 8. Nose
  canvas.fillEllipse(cx, headY + 7, 4, 3, skinDark);

  // 9. Audio-Driven Lip-Sync Mouth (warm smile when quiet, opens naturally while speaking!)
  int mouthY = headY + 16;
  int openH = (int)(mouthOpen * 7.5f);
  if (openH < 2) {
    // Warm presidential smile
    canvas.drawLine(cx - 8, mouthY - 1, cx - 3, mouthY + 2, tft.color565(55, 22, 18));
    canvas.drawLine(cx - 3, mouthY + 2, cx + 3, mouthY + 2, tft.color565(55, 22, 18));
    canvas.drawLine(cx + 3, mouthY + 2, cx + 8, mouthY - 1, tft.color565(55, 22, 18));
  } else {
    // Speaking mouth with teeth highlight
    canvas.fillEllipse(cx, mouthY + 1, 8, openH, tft.color565(70, 18, 22));
    canvas.fillRect(cx - 5, mouthY - openH + 2, 10, 2, TFT_WHITE);
    canvas.drawEllipse(cx, mouthY + 1, 8, openH, tft.color565(95, 42, 34));
  }
}

// Mahogany Presidential Podium with Golden Crest & Dual Microphones
void drawPresidentialPodium(int cx, int topY) {
  // Dual gooseneck microphones reaching up toward speaker
  canvas.drawLine(cx - 36, topY + 2, cx - 24, topY - 16, tft.color565(75, 78, 86));
  canvas.fillCircle(cx - 23, topY - 17, 3, tft.color565(35, 38, 44));
  canvas.drawLine(cx + 36, topY + 2, cx + 24, topY - 16, tft.color565(75, 78, 86));
  canvas.fillCircle(cx + 23, topY - 17, 3, tft.color565(35, 38, 44));

  // Mahogany podium body + gold trim
  canvas.fillRoundRect(cx - 52, topY, 104, BANNER_Y - topY, 4, tft.color565(84, 38, 22));
  canvas.fillRect(cx - 56, topY, 112, 6, tft.color565(112, 54, 30));
  canvas.drawFastHLine(cx - 56, topY + 6, 112, tft.color565(245, 205, 75));

  // Stylized Presidential Coat of Arms Seal (Green shield + Golden Eagle/Wreath)
  int sy = topY + 24;
  canvas.fillCircle(cx, sy, 13, tft.color565(0, 128, 62));
  canvas.drawCircle(cx, sy, 13, tft.color565(255, 220, 80));
  canvas.drawCircle(cx, sy, 11, tft.color565(255, 220, 80));
  // Stylized Y-river & golden eagle crest
  canvas.drawLine(cx - 5, sy - 5, cx, sy + 1, TFT_WHITE);
  canvas.drawLine(cx + 5, sy - 5, cx, sy + 1, TFT_WHITE);
  canvas.drawLine(cx, sy + 1, cx, sy + 8, TFT_WHITE);
  canvas.fillTriangle(cx - 7, sy - 8, cx, sy - 13, cx + 7, sy - 8, tft.color565(255, 215, 65));
}

// ===================== BROADCAST SPEECH SEQUENCE =====================
const char* PART_SUBTITLES[4] = {
  "Fellow Nigerians, I wish you a joyous Merry Christmas!",
  "May this season bring love, unity & blessings to all.",
  "Let us celebrate with gratitude, kindness & harmony.",
  "Merry Christmas & Happy New Year! God bless Nigeria!"
};

const float PART_DURATIONS[4] = {
  7.0f,  // Part 0 (audio 6.39s)
  6.5f,  // Part 1 (audio 5.91s)
  5.9f,  // Part 2 (audio 5.24s)
  6.8f   // Part 3 (audio 5.51s + fireworks finale)
};

int currentPart = 0;
float partTime = 0.0f;
float smoothMouth = 0.0f;
float blinkTimer = 2.5f;
bool isBlinking = false;
uint8_t fwMask = 0;

void nextPart() {
  currentPart = (currentPart + 1) % 4;
  partTime = 0.0f;
  fwMask = 0;
  triggerVoiceover(currentPart);
}

void drawBroadcastBanner() {
  // Official Festive Broadcast Lower-Third Banner
  canvas.fillRect(0, BANNER_Y, SCREEN_W, SCREEN_H - BANNER_Y, tft.color565(0, 52, 28));
  canvas.fillRect(0, BANNER_Y, SCREEN_W, 3, tft.color565(255, 215, 70));

  // Header strip
  canvas.fillRect(0, BANNER_Y + 3, 196, 13, tft.color565(0, 128, 62));
  canvas.setTextSize(1);
  canvas.setTextColor(tft.color565(255, 240, 170));
  canvas.setCursor(8, BANNER_Y + 6);
  canvas.print("MERRY CHRISTMAS, NIGERIA!");

  // Nigerian mini-flag icon in corner
  canvas.fillRect(SCREEN_W - 34, BANNER_Y + 5, 9,  9, tft.color565(0, 155, 75));
  canvas.fillRect(SCREEN_W - 25, BANNER_Y + 5, 9,  9, TFT_WHITE);
  canvas.fillRect(SCREEN_W - 16, BANNER_Y + 5, 9,  9, tft.color565(0, 155, 75));

#if SHOW_SUBTITLES
  const char* sub = PART_SUBTITLES[currentPart];
  int sw = (int)strlen(sub) * 6;
  int sx = (SCREEN_W - sw) / 2;
  if (sx < 4) sx = 4;
  canvas.setTextColor(TFT_WHITE);
  canvas.setCursor(sx, BANNER_Y + 23);
  canvas.print(sub);
#endif
}

// ===================== ARDUINO SETUP & LOOP =====================
unsigned long lastMicros = 0;
bool lastBtnState = HIGH;

void setup() {
  Serial.begin(115200);

  if (PIN_TFT_BLK >= 0) {
    pinMode(PIN_TFT_BLK, OUTPUT);
    digitalWrite(PIN_TFT_BLK, HIGH);
  }
  pinMode(PIN_BUTTON, INPUT_PULLUP);

  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);

  canvas.setColorDepth(16);
  if (!canvas.createSprite(SCREEN_W, SCREEN_H)) {
    canvas.setColorDepth(8);
    canvas.createSprite(SCREEN_W, SCREEN_H);
  }

  initAudioI2S();
  triggerVoiceover(currentPart);

  lastMicros = micros();
}

void loop() {
  unsigned long now = micros();
  float dt = (now - lastMicros) / 1000000.0f;
  lastMicros = now;
  dt = clampf(dt, 0.001f, 0.05f);
  float globalTime = millis() / 1000.0f;

  bool btn = digitalRead(PIN_BUTTON);
  if (lastBtnState == HIGH && btn == LOW) {
    nextPart();
  }
  lastBtnState = btn;

  partTime += dt;
  if (partTime >= PART_DURATIONS[currentPart]) {
    nextPart();
  }

  // Natural eye blink timer (blinks every ~3.2 seconds for 0.14s)
  blinkTimer -= dt;
  if (blinkTimer <= 0.0f) {
    if (!isBlinking) {
      isBlinking = true;
      blinkTimer = 0.14f;
    } else {
      isBlinking = false;
      blinkTimer = random(24, 42) / 10.0f;
    }
  }

  // Smooth real-time lip-sync from Core 0 audio envelope
  smoothMouth = lerpf(smoothMouth, liveVoiceAmp, clampf(dt * 18.0f, 0.0f, 1.0f));

  // Wave warmly in Part 0 (opening greeting) and Part 3 (closing Merry Christmas!)
  float targetWave = (currentPart == 0 || currentPart == 3) ? 1.0f : 0.0f;
  static float waveAmt = 1.0f;
  waveAmt = lerpf(waveAmt, targetWave, clampf(dt * 4.5f, 0.0f, 1.0f));

  // Festive Green-White-Green fireworks in Part 0 & Part 3!
  if (currentPart == 0 || currentPart == 3) {
    if (partTime > 0.8f && !(fwMask & 1)) { fwMask |= 1; spawnFirework(78,  46); }
    if (partTime > 2.4f && !(fwMask & 2)) { fwMask |= 2; spawnFirework(240, 42); }
    if (partTime > 4.2f && !(fwMask & 4)) { fwMask |= 4; spawnFirework(110, 38); }
  }

  updateSparks(dt);

  // ==================== RENDER FRAME ====================
  drawCeremonialHall(globalTime);
  drawSparks();
  drawWavingNigerianFlag(32, 42, globalTime);
  drawStageChristmasTree(274, BANNER_Y, globalTime);

  // Center-stage illustrated character + Presidential Podium
  drawIllustratedTinubu(160, 114, globalTime, smoothMouth, waveAmt, isBlinking);
  drawPresidentialPodium(160, 158);

  // Top festive badge
  canvas.fillRoundRect(82, 6, 156, 16, 5, tft.color565(0, 84, 44));
  canvas.drawRoundRect(82, 6, 156, 16, 5, tft.color565(255, 220, 80));
  canvas.setTextSize(1);
  canvas.setTextColor(tft.color565(255, 245, 195));
  canvas.setCursor(92, 10);
  canvas.print("SEASON'S GREETINGS 2026");

  drawBroadcastBanner();
  canvas.pushSprite(0, 0);
}
