/*
 * ESP32-S3 + 2.0" ST7789 (240x320 PORTRAIT) SPI TFT — PASTOR TINUBU AT THE ALTAR (STUDIO DESIGN)
 * Synchronized to the full 77.4-second mastered 16-bit linear PCM audio track!
 *
 * IMPORTANT (Arduino IDE):
 *  - Tools -> Partition Scheme -> "Huge APP (3MB No OTA/1MB SPIFFS)"
 *
 * Studio Design Upgrades:
 *  - Crisp Cathedral Sanctuary: arched stained-glass windows, fluted gold-trimmed
 *    columns, flickering sanctuary candle sconces, beveled 3D golden cross & sunbeams
 *  - Clean silhouette-masked Real Photo Head with zero background artifacts,
 *    cosine-feathered jaw lip-sync, multi-stage blinks, brow lift & glasses glint
 *  - Tailored Black Pastor Suit Coat, notched satin lapels, crisp White Clerical
 *    Collar, Royal Purple & Gold Stole, and context-aware preaching gestures
 *    (prayer posture -> dynamic "OUT!!" sweep -> wide blessing -> triumphant "AMEN!!")
 *  - Detailed carved mahogany Church Altar / Pulpit with open Bible + red ribbon
 *    bookmark, velvet antependium, dual gooseneck mics & glowing "LIVE" lower-third
 *
 * Press the ESP32-S3 BOOT button (GPIO 0) anytime to restart from 0:00.
 */

#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <math.h>
#include "driver/i2s_std.h"
#include "tinubu_photo_data.h"
#include "video_audio_data.h"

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
#define AUDIO_VOLUME   0.88f // 0.0f to 1.0f

#define TFT_SPI_MODE   0
#define TFT_INVERT     true
#define TFT_RGB_ORDER  false
#define SHOW_SUBTITLES 1
// ==============================================================

static constexpr int SCREEN_W = 240;
static constexpr int SCREEN_H = 320;
static constexpr int BANNER_Y = 272;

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
struct FxItem {
  float x, y;
  float vx, vy;
  float life, maxLife;
  uint16_t color;
  uint8_t kind; // 0 = firework/spark, 1 = green Naira note, 2 = gold coin
};

struct ShockRing {
  float x, y;
  float r, maxR;
  float life, maxLife;
  uint16_t color;
};

struct CaptionCue {
  float startSec;
  const char* line1;
  const char* line2;
};

// ===================== MATH & COLOR HELPERS =====================
static inline float lerpf(float a, float b, float t) {
  return a + (b - a) * t;
}

static inline float clampf(float v, float lo, float hi) {
  return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static inline uint16_t blend565(uint16_t a, uint16_t b, uint8_t alpha) {
  uint32_t ar = (a >> 11) & 0x1F, ag = (a >> 5) & 0x3F, ab = a & 0x1F;
  uint32_t br = (b >> 11) & 0x1F, bg = (b >> 5) & 0x3F, bb = b & 0x1F;
  uint32_t inv = 255 - alpha;
  return (uint16_t)((((ar * inv + br * alpha) >> 8) << 11) |
                    (((ag * inv + bg * alpha) >> 8) << 5)  |
                    ((ab * inv + bb * alpha) >> 8));
}

// ===================== CORE 0 I2S 16-BIT LINEAR PCM STREAMER =====================
static i2s_chan_handle_t i2sTxChan = nullptr;
static volatile size_t audioPlayPos = 0;
static volatile bool restartRequested = false;
static volatile float liveVoiceAmp = 0.0f;

void audioTask(void* param) {
  (void)param;
  static int16_t stereoBuf[512]; // 256 stereo frames (L=R for full MAX98357A output)
  size_t pos = 0;

  for (;;) {
    if (restartRequested) {
      pos = 0;
      restartRequested = false;
    }

    if (i2sTxChan != nullptr) {
      uint32_t sumAbs = 0;
      for (int i = 0; i < 256; i++) {
        if (pos >= AUDIO_DATA_LEN) pos = 0;
        int32_t s = (int32_t)(VIDEO_AUDIO_PCM[pos++] * AUDIO_VOLUME);
        if (s > 32767)  s = 32767;
        if (s < -32768) s = -32768;
        int16_t out = (int16_t)s;
        sumAbs += (uint32_t)(out < 0 ? -out : out);
        stereoBuf[i * 2]     = out;
        stereoBuf[i * 2 + 1] = out;
      }
      audioPlayPos = pos;
      liveVoiceAmp = clampf(((float)sumAbs / (256.0f * 32768.0f)) * 4.2f, 0.0f, 1.0f);

      size_t written = 0;
      i2s_channel_write(i2sTxChan, stereoBuf, sizeof(stereoBuf), &written, pdMS_TO_TICKS(100));
    } else {
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }
}

void initAudioI2S() {
  i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan_cfg.dma_desc_num  = 8;
  chan_cfg.dma_frame_num = 256;
  chan_cfg.auto_clear    = true;
  if (i2s_new_channel(&chan_cfg, &i2sTxChan, nullptr) != ESP_OK) return;

  i2s_std_config_t std_cfg = {
    .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SAMPLE_RATE),
    .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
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
    xTaskCreatePinnedToCore(audioTask, "pastor_audio", 4096, nullptr, 5, nullptr, 0);
  }
}

// ===================== PARTICLES & SHOCKWAVE RINGS =====================
static constexpr int MAX_FX    = 60;
static constexpr int MAX_RINGS = 4;
FxItem    fx[MAX_FX];
ShockRing rings[MAX_RINGS];

void spawnFx(float x, float y, float vx, float vy, float life, uint16_t col, uint8_t kind = 0) {
  for (int i = 0; i < MAX_FX; i++) {
    if (fx[i].life <= 0.0f) {
      fx[i] = {x, y, vx, vy, life, life, col, kind};
      return;
    }
  }
}

void spawnRing(float x, float y, float maxR, float life, uint16_t col) {
  for (int i = 0; i < MAX_RINGS; i++) {
    if (rings[i].life <= 0.0f) {
      rings[i] = {x, y, 6.0f, maxR, life, life, col};
      return;
    }
  }
}

void spawnFirework(float x, float y) {
  const uint16_t cols[4] = {
    tft.color565(255, 224, 72),
    tft.color565(255, 255, 255),
    tft.color565(0, 215, 95),
    tft.color565(255, 118, 65)
  };
  for (int i = 0; i < 18; i++) {
    float ang = (i * 6.28318f) / 18.0f;
    float spd = random(30, 84);
    spawnFx(x, y, cosf(ang) * spd, sinf(ang) * spd, random(48, 90) / 100.0f, cols[i % 4], 0);
  }
}

void updateFx(float dt, float globalTime) {
  for (int i = 0; i < MAX_FX; i++) {
    if (fx[i].life > 0.0f) {
      fx[i].life -= dt;
      if (fx[i].kind == 1) {
        fx[i].x += (fx[i].vx + sinf(globalTime * 6.0f + i) * 24.0f) * dt;
        fx[i].y += fx[i].vy * dt;
        if (fx[i].y > BANNER_Y - 4) fx[i].life = 0.0f;
      } else {
        fx[i].x += fx[i].vx * dt;
        fx[i].y += fx[i].vy * dt;
        fx[i].vy += 58.0f * dt;
      }
    }
  }
  for (int i = 0; i < MAX_RINGS; i++) {
    if (rings[i].life > 0.0f) {
      rings[i].life -= dt;
      float u = 1.0f - clampf(rings[i].life / rings[i].maxLife, 0.0f, 1.0f);
      rings[i].r = lerpf(6.0f, rings[i].maxR, 1.0f - (1.0f - u) * (1.0f - u));
    }
  }
}

void drawFx() {
  for (int i = 0; i < MAX_RINGS; i++) {
    if (rings[i].life > 0.0f) {
      int r = (int)rings[i].r;
      canvas.drawCircle((int)rings[i].x, (int)rings[i].y, r, rings[i].color);
      if (r > 3) canvas.drawCircle((int)rings[i].x, (int)rings[i].y, r - 2, rings[i].color);
    }
  }
  for (int i = 0; i < MAX_FX; i++) {
    if (fx[i].life > 0.0f) {
      if (fx[i].kind == 1) {
        int bx = (int)fx[i].x, by = (int)fx[i].y;
        canvas.fillRect(bx - 6, by - 3, 12, 6, tft.color565(0, 168, 82));
        canvas.drawRect(bx - 6, by - 3, 12, 6, tft.color565(225, 255, 235));
        canvas.fillRect(bx - 1, by - 2, 2, 4, tft.color565(255, 235, 130));
      } else if (fx[i].kind == 2) {
        canvas.fillCircle((int)fx[i].x, (int)fx[i].y, 3, tft.color565(255, 215, 60));
        canvas.drawCircle((int)fx[i].x, (int)fx[i].y, 3, tft.color565(255, 250, 195));
      } else {
        float r = clampf(fx[i].life / fx[i].maxLife, 0.0f, 1.0f);
        canvas.fillCircle((int)fx[i].x, (int)fx[i].y, (r > 0.45f) ? 2 : 1, fx[i].color);
      }
    }
  }
}

// ===================== STUDIO CATHEDRAL SANCTUARY BACKDROP =====================
void drawStainedGlass(int cx, int topY, int w, int h, float glow) {
  int hw = w / 2;
  uint16_t gold  = tft.color565(205, 165, 62);
  uint16_t darkF = tft.color565(42, 28, 24);
  uint16_t pPurp = tft.color565((uint8_t)(68 + glow * 35), (uint8_t)(24 + glow * 20), (uint8_t)(112 + glow * 38));
  uint16_t pGold = tft.color565((uint8_t)(175 + glow * 62), (uint8_t)(128 + glow * 55), (uint8_t)(32 + glow * 20));
  uint16_t pBlue = tft.color565((uint8_t)(28 + glow * 20), (uint8_t)(88 + glow * 42), (uint8_t)(148 + glow * 38));

  // Outer recessed arch shadow
  canvas.fillCircle(cx, topY + hw, hw + 2, darkF);
  canvas.fillRect(cx - hw - 2, topY + hw, w + 4, h - hw + 2, darkF);

  // Colored glass mosaic
  canvas.fillCircle(cx, topY + hw, hw, pGold);
  canvas.fillRect(cx - hw, topY + hw, w, h - hw, pPurp);
  canvas.fillTriangle(cx, topY + 12, cx - hw + 3, topY + h / 2, cx + hw - 3, topY + h / 2, pBlue);
  canvas.fillTriangle(cx, topY + h - 8, cx - hw + 3, topY + h / 2, cx + hw - 3, topY + h / 2, pGold);
  // Rose window medallion in arch
  canvas.fillCircle(cx, topY + hw, hw / 2, pBlue);
  canvas.drawCircle(cx, topY + hw, hw / 2, gold);

  // Gothic mullions
  canvas.drawCircle(cx, topY + hw, hw, gold);
  canvas.drawRect(cx - hw, topY + hw, w, h - hw, gold);
  canvas.drawFastVLine(cx, topY + 4, h - 4, gold);
  canvas.drawFastHLine(cx - hw, topY + h / 2, w, gold);
}

void drawCandleSconce(int x, int y, float globalTime, float phase) {
  // Brass wall sconce + flickering warm candle flame
  canvas.fillRect(x - 4, y + 6, 8, 3, tft.color565(205, 165, 58));
  canvas.fillRect(x - 2, y - 4, 4, 10, tft.color565(245, 238, 215));
  int flick = (int)(sinf(globalTime * 16.0f + phase) * 1.5f);
  canvas.fillCircle(x, y - 8, 7, tft.color565(92, 62, 24));
  canvas.fillTriangle(x - 3, y - 5, x + flick, y - 13, x + 3, y - 5, tft.color565(255, 165, 35));
  canvas.fillCircle(x, y - 7, 2, tft.color565(255, 250, 200));
}

void drawChurchSanctuary(float globalTime, float flash, float voiceAmp) {
  // Smooth royal cathedral gradient
  for (int y = 0; y < BANNER_Y; y += 4) {
    float v = (float)y / (float)BANNER_Y;
    uint8_t r = (uint8_t)lerpf(18 + v * 34, 255, flash * 0.65f);
    uint8_t g = (uint8_t)lerpf(10 + v * 18, 242, flash * 0.65f);
    uint8_t b = (uint8_t)lerpf(36 + v * 32, 175, flash * 0.65f);
    canvas.fillRect(0, y, SCREEN_W, 4, tft.color565(r, g, b));
  }

  // Soft golden sanctuary arch behind the Pastor
  canvas.drawCircle(120, 128, 74, tft.color565(88, 66, 36));
  canvas.drawCircle(120, 128, 72, tft.color565(145, 112, 48));

  // Volumetric heavenly sunbeams streaming down from the Cross
  float rayPulse = 0.5f + 0.5f * sinf(globalTime * 2.1f) + voiceAmp * 0.35f;
  uint16_t rayCol = tft.color565(
    (uint8_t)clampf(66 + rayPulse * 30, 0, 255),
    (uint8_t)clampf(50 + rayPulse * 24, 0, 255),
    (uint8_t)clampf(36 + rayPulse * 14, 0, 255)
  );
  canvas.fillTriangle(102, 0, 138, 0, 22,  BANNER_Y, rayCol);
  canvas.fillTriangle(108, 0, 132, 0, 218, BANNER_Y, rayCol);

  // Twin Stained-Glass Cathedral Windows
  float glow = 0.45f + 0.35f * sinf(globalTime * 1.9f) + voiceAmp * 0.25f;
  drawStainedGlass(34,  24, 42, 130, glow);
  drawStainedGlass(206, 24, 42, 130, glow);

  // Fluted Marble & Gold Sanctuary Columns framing the altar
  for (int side = 0; side < 2; side++) {
    int colX = (side == 0) ? 0 : (SCREEN_W - 11);
    canvas.fillRect(colX, 0, 11, BANNER_Y, tft.color565(58, 22, 66));
    canvas.drawFastVLine((side == 0) ? 10 : (SCREEN_W - 11), 0, BANNER_Y, tft.color565(220, 180, 68));
    canvas.drawFastVLine((side == 0) ? 8  : (SCREEN_W - 9),  0, BANNER_Y, tft.color565(120, 88, 36));
  }

  // Flickering Sanctuary Candle Sconces
  drawCandleSconce(24,  176, globalTime, 0.0f);
  drawCandleSconce(216, 176, globalTime, 2.3f);

  // Beveled 3D Golden Cross centered high above the Pastor!
  int cx = 120, cy = 18;
  uint16_t goldHi  = tft.color565(255, 246, 180);
  uint16_t goldMid = tft.color565(245, 205, 68);
  uint16_t goldShd = tft.color565(168, 125, 36);
  canvas.drawCircle(cx, cy + 4, 17 + (int)(voiceAmp * 4.5f), tft.color565(138, 108, 42));
  canvas.fillRect(cx - 4, cy - 10, 8, 32, goldShd);
  canvas.fillRect(cx - 13, cy - 2, 26, 8, goldShd);
  canvas.fillRect(cx - 3, cy - 10, 6, 30, goldMid);
  canvas.fillRect(cx - 12, cy - 2, 24, 6, goldMid);
  canvas.drawFastVLine(cx - 1, cy - 8, 26, goldHi);
  canvas.drawFastHLine(cx - 10, cy,    20, goldHi);

  // Gently drifting golden cathedral dust motes
  for (int i = 0; i < 9; i++) {
    int mx = 22 + ((i * 27 + (int)(sinf(globalTime + i) * 6)) % 196);
    int my = BANNER_Y - (((int)(globalTime * 18.0f + i * 33)) % (BANNER_Y - 12));
    canvas.drawPixel(mx, my, tft.color565(255, 235, 145));
  }
}

// ===================== TAILORED PASTOR COAT, COLLAR, STOLE & EXPRESSIVE HANDS =====================
void drawHand(int hx, int hy, bool flipX, uint16_t skinBase, uint16_t skinLight, uint16_t skinDark) {
  int s = flipX ? -1 : 1;
  // Shaded palm + articulated fingers + thumb
  canvas.fillEllipse(hx, hy, 8, 10, skinDark);
  canvas.fillEllipse(hx - s, hy - 1, 7, 9, skinBase);
  canvas.fillEllipse(hx - s * 2, hy - 2, 4, 5, skinLight);
  canvas.fillRoundRect(hx - 6, hy - 15, 3, 10, 1, skinBase);
  canvas.fillRoundRect(hx - 2, hy - 18, 3, 12, 1, skinBase);
  canvas.fillRoundRect(hx + 2, hy - 17, 3, 11, 1, skinBase);
  canvas.fillRoundRect(hx + 5, hy - 13, 3, 9,  1, skinDark);
  canvas.fillRoundRect(hx - s * 10 - (flipX ? 0 : 1), hy - 5, 5, 7, 2, skinBase);
}

void drawPastorCoatAndHands(int cx, int shoulderY, float globalTime, float preachLift, float prayerMode, float voiceAmp) {
  uint16_t coatDark  = tft.color565(14, 16, 22);
  uint16_t coatMid   = tft.color565(28, 32, 42);
  uint16_t coatSatin = tft.color565(46, 52, 68);
  uint16_t purple    = tft.color565(106, 20, 124);
  uint16_t purpleHi  = tft.color565(142, 34, 164);
  uint16_t gold      = tft.color565(245, 205, 72);
  uint16_t skinBase  = tft.color565(126, 78, 48);
  uint16_t skinLight = tft.color565(154, 104, 70);
  uint16_t skinDark  = tft.color565(92, 52, 30);

  // Soft 3D silhouette shadow behind Pastor's coat
  canvas.fillEllipse(cx + 3, shoulderY + 36, 74, 44, tft.color565(14, 8, 22));

  // 1. Tailored Black Pastor Suit Coat & Structured Shoulders
  canvas.fillEllipse(cx, shoulderY + 34, 72, 42, coatDark);
  canvas.fillRect(cx - 72, shoulderY + 32, 144, 56, coatDark);

  // Notched Satin Lapels with subtle highlights
  canvas.fillTriangle(cx - 24, shoulderY + 2, cx - 52, shoulderY + 14, cx - 18, shoulderY + 62, coatMid);
  canvas.fillTriangle(cx + 24, shoulderY + 2, cx + 52, shoulderY + 14, cx + 18, shoulderY + 62, coatMid);
  canvas.drawLine(cx - 24, shoulderY + 2, cx - 8, shoulderY + 56, coatSatin);
  canvas.drawLine(cx + 24, shoulderY + 2, cx + 8, shoulderY + 56, coatSatin);

  // 2. Royal Purple & Gold Embroidered Pastor Stole
  canvas.fillRect(cx - 33, shoulderY + 3, 16, 68, purple);
  canvas.fillRect(cx + 17, shoulderY + 3, 16, 68, purple);
  canvas.drawRect(cx - 33, shoulderY + 3, 16, 68, gold);
  canvas.drawRect(cx + 17, shoulderY + 3, 16, 68, gold);
  for (int side = -1; side <= 1; side += 2) {
    int sx = cx + side * 25;
    int sy = shoulderY + 26;
    canvas.fillRect(sx - 1, sy - 6, 3, 13, gold);
    canvas.fillRect(sx - 5, sy - 2, 11, 3, gold);
    canvas.drawFastHLine(sx - 6, shoulderY + 46, 13, purpleHi);
  }

  // 3. Crisp White Pastor Clerical Collar snug around neck
  canvas.fillRoundRect(cx - 21, shoulderY - 5, 42, 15, 5, coatDark);
  canvas.drawRoundRect(cx - 21, shoulderY - 5, 42, 15, 5, coatSatin);
  canvas.fillRoundRect(cx - 11, shoulderY - 2, 22, 9, 2, TFT_WHITE);
  canvas.drawFastHLine(cx - 11, shoulderY + 6, 22, tft.color565(205, 212, 224));

  // Gold lapel cross pin, pocket square & coat buttons
  canvas.fillTriangle(cx + 38, shoulderY + 34, cx + 52, shoulderY + 34, cx + 45, shoulderY + 24, TFT_WHITE);
  canvas.fillCircle(cx, shoulderY + 36, 3, gold);
  canvas.fillCircle(cx, shoulderY + 52, 3, gold);

  // 4. Context-Aware Animated Preaching Hands!
  float gest = sinf(globalTime * 5.0f) * (4.0f + voiceAmp * 8.0f);
  int rx, ry, lx, ly;

  if (prayerMode > 0.5f) {
    // Serene prayer posture: hands raised together near chest
    rx = cx + 22; ry = shoulderY + 28;
    lx = cx - 22; ly = shoulderY + 28;
  } else {
    // Dynamic preaching gestures (hands sweep higher on "OUT!!" & "AMEN!!")
    int lift = (int)(preachLift * 36.0f + voiceAmp * 11.0f);
    rx = cx + 66 + (int)(preachLift * 8.0f + sinf(globalTime * 4.2f) * 4.0f);
    ry = shoulderY + 40 - lift + (int)(gest * 0.5f);
    lx = cx - 66 - (int)(preachLift * 6.0f + sinf(globalTime * 3.6f) * 3.0f);
    ly = shoulderY + 42 - (int)(preachLift * 30.0f) - (int)(gest * 0.4f);
  }

  // Sleeves + crisp white shirt cuffs + gold cufflinks
  canvas.fillTriangle(cx + 48, shoulderY + 20, cx + 70, shoulderY + 48, rx - 4, ry + 11, coatDark);
  canvas.fillRect(rx - 7, ry + 6, 14, 4, TFT_WHITE);
  canvas.fillCircle(rx + 4, ry + 8, 1, gold);
  drawHand(rx, ry, false, skinBase, skinLight, skinDark);

  canvas.fillTriangle(cx - 48, shoulderY + 20, cx - 70, shoulderY + 48, lx + 4, ly + 11, coatDark);
  canvas.fillRect(lx - 7, ly + 6, 14, 4, TFT_WHITE);
  canvas.fillCircle(lx - 4, ly + 8, 1, gold);
  drawHand(lx, ly, true, skinBase, skinLight, skinDark);
}

// ===================== CLEAN SILHOUETTE-MASKED REAL PHOTO HEAD =====================
void drawMaskedRealHead(int px, int py, float mouthOpen, float blinkAmt, float browLift, float headSway) {
  const float cx  = 79.5f;
  const float cy  = 67.5f;
  const float rx2 = 43.0f * 43.0f;
  const float ry2 = 63.0f * 63.0f;

  // 1. Clean head & Fila cap cutout (removes white backdrop & left flag cleanly!)
  for (int sy = 2; sy <= 130; sy++) {
    int dy = py + sy;
    if (dy < 0 || dy >= BANNER_Y) continue;
    const uint16_t* row = &TINUBU_PHOTO[sy * PHOTO_W];
    float ny2 = ((sy - cy) * (sy - cy)) / ry2;

    for (int sx = 37; sx <= 123; sx++) {
      // Trim left flag & lower sky-blue collar corners cleanly
      if (sx < 43 && sy < 72) continue;
      if (sy > 116 && (sx < 56 || sx > 103)) continue;
      if (sy > 124 && (sx < 62 || sx > 97)) continue;

      float nx2 = ((sx - cx) * (sx - cx)) / rx2;
      float d2 = nx2 + ny2;
      if (d2 > 1.0f) continue;

      uint16_t col = row[sx];
      uint8_t r5 = (col >> 11) & 0x1F;
      uint8_t g6 = (col >> 5)  & 0x3F;
      uint8_t b5 =  col        & 0x1F;

      // Reject pure-white studio backdrop & bluish Agbada pixels near outer boundary
      if (d2 > 0.38f && r5 >= 26 && g6 >= 52 && b5 >= 26) continue;
      if (sy > 115 && b5 > r5 + 3) continue; // Trim any sky-blue Agbada collar pixels!

      canvas.drawPixel(px + sx, dy, col);
    }
  }

  // 2. Subtle feathered eyebrow lift during vocal emphasis
  float liftPx = browLift * 2.2f;
  if (liftPx > 0.25f) {
    for (int sy = 55; sy <= 66; sy++) {
      float wy = sinf(((float)(sy - 55) / 11.0f) * PI);
      int dy = py + sy;
      if (dy < 0 || dy >= BANNER_Y) continue;
      for (int sx = 53; sx <= 105; sx++) {
        float wx = sinf(((float)(sx - 53) / 52.0f) * PI);
        int srcY = sy + (int)roundf(liftPx * wx * wy);
        if (srcY >= 0 && srcY < PHOTO_H) {
          canvas.drawPixel(px + sx, dy, TINUBU_PHOTO[srcY * PHOTO_W + sx]);
        }
      }
    }
  }

  // 3. Organic Cosine-Feathered Jaw & Mouth Warp
  float openPx = mouthOpen * 7.2f;
  if (openPx > 0.35f) {
    const int mouthCenterX = 79;
    const int mouthHalfW   = 25;
    const int mouthTopY    = 102;
    const int jawBotY      = 129;

    for (int sx = mouthCenterX - mouthHalfW; sx <= mouthCenterX + mouthHalfW; sx++) {
      float nx = (float)(sx - mouthCenterX) / (float)mouthHalfW;
      float wx = cosf(nx * 1.5708f);
      wx = wx * wx;
      float colOpen = openPx * wx;
      if (colOpen < 0.35f) continue;

      int cavityTop = mouthTopY;
      int cavityBot = mouthTopY + (int)roundf(colOpen);

      for (int y = cavityTop; y <= cavityBot; y++) {
        int dy = py + y;
        if (dy < 0 || dy >= BANNER_Y) continue;
        uint16_t orig = TINUBU_PHOTO[y * PHOTO_W + sx];
        uint16_t innerCol;
        if (y == cavityTop && fabsf(nx) < 0.62f) {
          innerCol = blend565(orig, tft.color565(215, 202, 188), (uint8_t)(wx * 185));
        } else {
          uint8_t a = (uint8_t)clampf(wx * 245.0f, 0.0f, 245.0f);
          innerCol = blend565(orig, tft.color565(32, 11, 13), a);
        }
        canvas.drawPixel(px + sx, dy, innerCol);
      }

      int lowerSpan = jawBotY - cavityBot;
      if (lowerSpan > 2) {
        for (int y = cavityBot + 1; y <= jawBotY; y++) {
          int dy = py + y;
          if (dy < 0 || dy >= BANNER_Y) continue;
          float u = (float)(y - cavityBot) / (float)lowerSpan;
          int srcY = 103 + (int)roundf(u * (float)(jawBotY - 103));
          if (srcY < 0) srcY = 0;
          if (srcY >= PHOTO_H) srcY = PHOTO_H - 1;
          uint16_t warped = TINUBU_PHOTO[srcY * PHOTO_W + sx];
          uint16_t base   = TINUBU_PHOTO[y * PHOTO_W + sx];
          float fade = wx * (1.0f - u * 0.55f);
          canvas.drawPixel(px + sx, dy, blend565(base, warped, (uint8_t)(fade * 255.0f)));
        }
      }
    }
  }

  // 4. Smooth Multi-Stage Real-Skin Eye Blink
  if (blinkAmt > 0.08f) {
    int lidRows = (int)roundf(blinkAmt * 6.0f);
    const uint16_t* lidRow = &TINUBU_PHOTO[66 * PHOTO_W];
    for (int r = 0; r < lidRows; r++) {
      int dy = py + 68 + r;
      if (dy < 0 || dy >= BANNER_Y) continue;
      for (int sx = 57; sx <= 68; sx++)  canvas.drawPixel(px + sx, dy, lidRow[sx]);
      for (int sx = 90; sx <= 101; sx++) canvas.drawPixel(px + sx, dy, lidRow[sx]);
    }
    if (lidRows >= 4) {
      int creaseY = py + 68 + lidRows - 1;
      if (creaseY >= 0 && creaseY < BANNER_Y) {
        canvas.drawFastHLine(px + 58, creaseY, 10, tft.color565(48, 28, 20));
        canvas.drawFastHLine(px + 91, creaseY, 10, tft.color565(48, 28, 20));
      }
    }
  }

  // 5. Moving Glasses Specular Glint
  int gs = (int)roundf(headSway * 1.6f);
  canvas.drawPixel(px + 58 + gs, py + 66, tft.color565(245, 248, 255));
  canvas.drawPixel(px + 91 + gs, py + 66, tft.color565(245, 248, 255));
}

// ===================== ORNATE CARVED CHURCH ALTAR / PULPIT =====================
void drawChurchAltarPulpit(int cx, int topY, float globalTime) {
  uint16_t woodDark = tft.color565(64, 28, 14);
  uint16_t woodMid  = tft.color565(98, 48, 24);
  uint16_t woodHi   = tft.color565(132, 70, 36);
  uint16_t gold     = tft.color565(245, 205, 72);
  uint16_t cloth    = tft.color565(106, 20, 122);

  // Dual preacher gooseneck microphones with subtle red "ON AIR" ring
  canvas.drawLine(cx - 42, topY + 2, cx - 26, topY - 19, tft.color565(82, 86, 96));
  canvas.fillCircle(cx - 25, topY - 20, 3, tft.color565(28, 30, 36));
  canvas.drawPixel(cx - 25, topY - 17, tft.color565(240, 45, 45));

  canvas.drawLine(cx + 42, topY + 2, cx + 26, topY - 19, tft.color565(82, 86, 96));
  canvas.fillCircle(cx + 25, topY - 20, 3, tft.color565(28, 30, 36));

  // Open Holy Bible with angled pages & crimson ribbon bookmark!
  canvas.fillTriangle(cx - 30, topY, cx, topY - 7, cx, topY + 4, tft.color565(250, 245, 230));
  canvas.fillTriangle(cx + 30, topY, cx, topY - 7, cx, topY + 4, tft.color565(234, 226, 205));
  canvas.drawLine(cx - 30, topY, cx, topY + 4, tft.color565(115, 36, 26));
  canvas.drawLine(cx + 30, topY, cx, topY + 4, tft.color565(115, 36, 26));
  canvas.drawFastVLine(cx, topY - 6, 10, tft.color565(180, 165, 140));
  canvas.drawLine(cx + 2, topY + 2, cx + 6, topY + 12, tft.color565(225, 38, 45)); // red bookmark!

  // Carved Mahogany Pulpit Body with paneled trim
  canvas.fillRoundRect(cx - 68, topY + 2, 136, BANNER_Y - topY, 4, woodDark);
  canvas.drawRect(cx - 62, topY + 14, 26, 44, woodMid);
  canvas.drawRect(cx + 36, topY + 14, 26, 44, woodMid);
  // Top brass-trimmed reading ledge
  canvas.fillRect(cx - 76, topY + 2, 152, 8, woodMid);
  canvas.drawFastHLine(cx - 76, topY + 2, 152, woodHi);
  canvas.drawFastHLine(cx - 76, topY + 10, 152, gold);

  // Royal Purple Velvet Antependium with Beveled Gold Cross & Fringe
  canvas.fillRect(cx - 30, topY + 11, 60, 46, cloth);
  canvas.drawRect(cx - 30, topY + 11, 60, 46, gold);
  canvas.fillRect(cx - 3, topY + 18, 6, 28, gold);
  canvas.fillRect(cx - 12, topY + 26, 24, 6, gold);
  canvas.drawFastVLine(cx - 1, topY + 20, 24, tft.color565(255, 250, 200));
  for (int x = cx - 28; x <= cx + 28; x += 4) {
    canvas.drawFastVLine(x, topY + 57, 4, gold);
  }
}

// ===================== SYNCED PORTRAIT CAPTIONS & CUES =====================
static const float OUT_TIMES[7] = { 10.3f, 14.6f, 18.0f, 24.0f, 32.0f, 36.0f, 41.0f };

static const CaptionCue CAPTIONS[] = {
  {  0.0f, "Close your eyes in prayers...",       "" },
  {  3.0f, "Breaking the spirit of",              "financial hypocrisy today!" },
  {  7.0f, "Repeat after me:",                    "Spirit of poverty... OUT!!" },
  { 12.0f, "Spirit of 'I'll do it tomorrow'",     "OUT!!" },
  { 15.8f, "Spirit of womanizing...",             "OUT!!" },
  { 19.5f, "'It's not far, let me trek it'",      "OUT!!" },
  { 25.5f, "'Instead of shawarma, drink garri'",  "OUT!!" },
  { 33.0f, "'Let me check account balance'",      "OUT!!" },
  { 37.2f, "'1k transfer fee too expensive'",     "OUT!!" },
  { 42.2f, "I prophesy: Your bank account",       "will experience OVERFLOW!" },
  { 48.0f, "An overflow that will make",          "your calculator CRASH!" },
  { 53.0f, "No more trekking under the sun",      "in the name of exercise!" },
  { 56.5f, "No more garri & groundnut when",      "SHAWARMA is calling you!" },
  { 62.2f, "If I be your President, poverty",     "is OFFICIALLY DEPORTED!" },
  { 69.0f, "Lift your voice and shout a",         "thunderous AMEN!!" }
};
static constexpr int CAPTION_COUNT = sizeof(CAPTIONS) / sizeof(CAPTIONS[0]);

const CaptionCue& getCaptionForTime(float t) {
  int idx = 0;
  for (int i = 0; i < CAPTION_COUNT; i++) {
    if (t >= CAPTIONS[i].startSec) idx = i;
    else break;
  }
  return CAPTIONS[idx];
}

void drawPortraitBanner(float t, float globalTime) {
  canvas.fillRect(0, BANNER_Y, SCREEN_W, SCREEN_H - BANNER_Y, tft.color565(22, 10, 28));
  canvas.fillRect(0, BANNER_Y, SCREEN_W, 3, tft.color565(245, 205, 72));

  // Pulsing red LIVE dot + Broadcast Header + Progress Bar
  bool dotOn = (((int)(globalTime * 2.5f)) % 2 == 0);
  canvas.fillCircle(10, BANNER_Y + 10, 3, dotOn ? tft.color565(245, 42, 42) : tft.color565(120, 20, 20));
  canvas.setTextSize(1);
  canvas.setTextColor(tft.color565(255, 232, 145));
  canvas.setCursor(18, BANNER_Y + 7);
  canvas.print("PASTOR TINUBU LIVE");

  int progW = (int)(clampf(t / 77.4f, 0.0f, 1.0f) * 86.0f);
  canvas.drawRect(144, BANNER_Y + 7, 88, 7, tft.color565(245, 205, 72));
  canvas.fillRect(145, BANNER_Y + 8, progW, 5, tft.color565(0, 215, 95));

#if SHOW_SUBTITLES
  const CaptionCue& c = getCaptionForTime(t);
  int w1 = (int)strlen(c.line1) * 6;
  int x1 = max(4, (SCREEN_W - w1) / 2);
  canvas.setTextColor(TFT_BLACK);
  canvas.setCursor(x1 + 1, BANNER_Y + 21); canvas.print(c.line1);
  canvas.setTextColor(TFT_WHITE);
  canvas.setCursor(x1,     BANNER_Y + 20); canvas.print(c.line1);

  if (c.line2[0] != '\0') {
    int w2 = (int)strlen(c.line2) * 6;
    int x2 = max(4, (SCREEN_W - w2) / 2);
    canvas.setTextColor(TFT_BLACK);
    canvas.setCursor(x2 + 1, BANNER_Y + 34); canvas.print(c.line2);
    canvas.setTextColor(tft.color565(255, 235, 130));
    canvas.setCursor(x2,     BANNER_Y + 33); canvas.print(c.line2);
  }
#endif
}

// ===================== ARDUINO SETUP & LOOP =====================
unsigned long lastMicros = 0;
bool lastBtnState = HIGH;
float smoothMouth  = 0.0f;
float smoothBrow   = 0.0f;
float smoothBlink  = 0.0f;
float smoothNod    = 0.0f;
float smoothPreach = 0.0f;
float smoothPrayer = 0.0f;
float blinkTimer   = 2.5f;
bool isBlinking    = false;
float screenShake  = 0.0f;
float impactFlash  = 0.0f;
float outStampTimer = 0.0f;
uint8_t outMask    = 0;
uint8_t amenMask   = 0;
float prevAudioSec = 0.0f;

void setup() {
  Serial.begin(115200);

  if (PIN_TFT_BLK >= 0) {
    pinMode(PIN_TFT_BLK, OUTPUT);
    digitalWrite(PIN_TFT_BLK, HIGH);
  }
  pinMode(PIN_BUTTON, INPUT_PULLUP);

  tft.init();
  tft.setRotation(0); // PORTRAIT 240x320
  tft.fillScreen(TFT_BLACK);

  canvas.setColorDepth(16);
  if (!canvas.createSprite(SCREEN_W, SCREEN_H)) {
    canvas.setColorDepth(8);
    canvas.createSprite(SCREEN_W, SCREEN_H);
  }

  initAudioI2S();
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
    restartRequested = true;
    outMask = amenMask = 0;
  }
  lastBtnState = btn;

  float t = (float)audioPlayPos / (float)AUDIO_SAMPLE_RATE;
  if (t < prevAudioSec - 5.0f) {
    outMask = 0;
    amenMask = 0;
  }
  prevAudioSec = t;

  screenShake   = fmaxf(0.0f, screenShake - dt * 22.0f);
  impactFlash   = fmaxf(0.0f, impactFlash - dt * 3.8f);
  outStampTimer = fmaxf(0.0f, outStampTimer - dt);

  for (int i = 0; i < 7; i++) {
    if (t >= OUT_TIMES[i] && t < OUT_TIMES[i] + 1.0f && !(outMask & (1u << i))) {
      outMask |= (1u << i);
      outStampTimer = 0.95f;
      screenShake = 7.5f;
      impactFlash = 0.88f;
      spawnRing(120, 128, 95.0f, 0.45f, tft.color565(255, 225, 85));
      spawnFirework(44,  92);
      spawnFirework(196, 92);
    }
  }

  // Bank overflow -> raining crisp green Naira bills & gold coins!
  if (t >= 43.0f && t <= 69.0f && random(0, 100) < 42) {
    uint8_t k = (random(0, 4) == 0) ? 2 : 1;
    spawnFx(random(14, SCREEN_W - 14), -4, random(-18, 19), random(28, 56), 3.4f, tft.color565(0, 175, 85), k);
  }

  // Thunderous AMEN fireworks finale
  if (t >= 69.5f) {
    if (t > 70.0f && !(amenMask & 1)) { amenMask |= 1; spawnFirework(50,  62); spawnRing(120, 120, 105.0f, 0.5f, tft.color565(255, 235, 110)); screenShake = 5.0f; impactFlash = 0.7f; }
    if (t > 71.5f && !(amenMask & 2)) { amenMask |= 2; spawnFirework(190, 58); }
    if (t > 73.0f && !(amenMask & 4)) { amenMask |= 4; spawnFirework(120, 44); }
    if (t > 74.5f && !(amenMask & 8)) { amenMask |= 8; spawnFirework(60,  108); }
  }

  blinkTimer -= dt;
  if (blinkTimer <= 0.0f) {
    isBlinking = !isBlinking;
    blinkTimer = isBlinking ? 0.16f : (random(26, 44) / 10.0f);
  }
  float targetBlink = (isBlinking || (t > 0.35f && t < 2.5f)) ? 1.0f : 0.0f;
  smoothBlink = lerpf(smoothBlink, targetBlink, clampf(dt * 26.0f, 0.0f, 1.0f));

  smoothMouth = lerpf(smoothMouth, liveVoiceAmp, clampf(dt * 22.0f, 0.0f, 1.0f));
  float targetBrow = (outStampTimer > 0.0f) ? 1.0f : clampf((smoothMouth - 0.32f) * 1.4f, 0.0f, 0.85f);
  smoothBrow = lerpf(smoothBrow, targetBrow, clampf(dt * 12.0f, 0.0f, 1.0f));
  float targetNod = (outStampTimer > 0.4f) ? 3.5f : (smoothMouth * 2.2f);
  smoothNod = lerpf(smoothNod, targetNod, clampf(dt * 10.0f, 0.0f, 1.0f));

  float targetPreach = (outStampTimer > 0.0f || t >= 69.0f) ? 1.0f : (smoothMouth * 0.45f);
  smoothPreach = lerpf(smoothPreach, targetPreach, clampf(dt * 9.0f, 0.0f, 1.0f));
  float targetPrayer = (t < 3.2f) ? 1.0f : 0.0f;
  smoothPrayer = lerpf(smoothPrayer, targetPrayer, clampf(dt * 6.0f, 0.0f, 1.0f));

  updateFx(dt, globalTime);

  // ==================== RENDER STUDIO PORTRAIT FRAME (240x320) ====================
  drawChurchSanctuary(globalTime, impactFlash, smoothMouth);

  float headSway = sinf(globalTime * 1.35f);
  int cx = 120 + (int)roundf(headSway * 1.8f);
  int bodyY = 166 + (int)roundf(sinf(globalTime * 2.2f) * 1.2f);

  // 1. Tailored Pastor Coat, Clerical Collar, Purple/Gold Stole & Preaching Hands
  drawPastorCoatAndHands(cx, bodyY, globalTime, smoothPreach, smoothPrayer, smoothMouth);

  // 2. Clean Silhouette-Masked Real Photo Head seated naturally on the Clerical Collar
  int headPx = cx - 80;
  int headPy = 38 + (int)roundf(sinf(globalTime * 2.2f) * 1.2f + smoothNod);
  drawMaskedRealHead(headPx, headPy, smoothMouth, smoothBlink, smoothBrow, headSway);

  // 3. Ornate Carved Church Altar / Pulpit in front
  drawChurchAltarPulpit(120, 208, globalTime);

  // 4. Contextual Floating Badges (Bank Credit Alert / Shawarma / Poverty Deported)
  if (t >= 43.0f && t < 53.0f) {
    canvas.fillRoundRect(34, 42, 172, 24, 6, tft.color565(0, 108, 52));
    canvas.drawRoundRect(34, 42, 172, 24, 6, tft.color565(255, 225, 75));
    canvas.setTextSize(1);
    canvas.setTextColor(tft.color565(255, 245, 175));
    canvas.setCursor(44, 50);
    canvas.print("CREDIT ALERT +N999,999!");
  } else if (t >= 56.5f && t < 62.5f) {
    // Sizzling Shawarma badge
    canvas.fillRoundRect(52, 42, 136, 24, 6, tft.color565(135, 58, 22));
    canvas.drawRoundRect(52, 42, 136, 24, 6, tft.color565(255, 215, 85));
    canvas.setTextSize(1);
    canvas.setTextColor(tft.color565(255, 245, 195));
    canvas.setCursor(64, 50);
    canvas.print("SHAWARMA CALLING!!");
  } else if (t >= 62.5f && t < 69.0f) {
    canvas.fillRoundRect(42, 42, 156, 24, 6, tft.color565(0, 108, 52));
    canvas.drawRoundRect(42, 42, 156, 24, 6, tft.color565(255, 225, 75));
    canvas.setTextSize(1);
    canvas.setTextColor(tft.color565(255, 245, 175));
    canvas.setCursor(58, 50);
    canvas.print("POVERTY DEPORTED!!");
  }

  drawFx();

  // Giant bold "OUT!!" stamp over the pulpit!
  if (outStampTimer > 0.0f) {
    canvas.fillRoundRect(52, 220, 136, 40, 8, tft.color565(215, 24, 24));
    canvas.drawRoundRect(52, 220, 136, 40, 8, tft.color565(255, 230, 80));
    canvas.setTextSize(3);
    canvas.setTextColor(tft.color565(255, 245, 190));
    canvas.setCursor(76, 229);
    canvas.print("OUT!!");
  }

  // Thunderous AMEN banner at climax!
  if (t >= 71.0f) {
    canvas.fillRoundRect(42, 220, 156, 40, 8, tft.color565(0, 125, 60));
    canvas.drawRoundRect(42, 220, 156, 40, 8, tft.color565(255, 225, 80));
    canvas.setTextSize(3);
    canvas.setTextColor(tft.color565(255, 248, 200));
    canvas.setCursor(62, 229);
    canvas.print("AMEN!!");
  }

  drawPortraitBanner(t, globalTime);

  int sx = (screenShake > 0.3f) ? random(-(int)screenShake, (int)screenShake + 1) : 0;
  int sy = (screenShake > 0.3f) ? random(-(int)screenShake, (int)screenShake + 1) : 0;
  canvas.pushSprite(sx, sy);
}
