/*
 * ESP32-S3 + 2.0" ST7789 (240x320 PORTRAIT) SPI TFT — PASTOR TINUBU AT THE ALTAR
 * Synchronized to the full 77.4-second mastered 16-bit PCM comedy prayer audio!
 *
 * IMPORTANT (Arduino IDE):
 *  - Tools -> Partition Scheme -> "Huge APP (3MB No OTA/1MB SPIFFS)"
 *
 * Features:
 *  - PORTRAIT MODE (240x320, rotation 0) for full vertical sanctuary & pulpit framing!
 *  - Real-Photo Head cleanly masked onto a Black Pastor Coat, crisp White Clerical
 *    Collar, Royal Purple & Gold Pastor Stole, and animated preaching hands!
 *  - Ornate Church Sanctuary Altar: glowing stained-glass windows, radiant golden
 *    Cross, carved wooden pulpit with golden drapery, open Bible & gooseneck mic
 *  - Realistic facial animation: cosine-feathered jaw warp, smooth multi-stage eye
 *    blinks, vocal eyebrow lift, emphasis head nods & moving glasses lens glint
 *  - Exact audio-clock cues: 7 giant "OUT!!" slams, raining Naira bills + Bank Alert,
 *    Shawarma vs Garri, "POVERTY DEPORTED!" & thunderous "AMEN!!" fireworks!
 *
 * Press the ESP32-S3 BOOT button (GPIO 0) anytime to restart from 0:00.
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

// PORTRAIT 240x320 layout!
static constexpr int SCREEN_W = 240;
static constexpr int SCREEN_H = 320;
static constexpr int BANNER_Y = 274;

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
  uint8_t kind; // 0 = firework/spark, 1 = green Naira note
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

// ===================== PARTICLES (NAIRA BILLS & FIREWORKS) =====================
static constexpr int MAX_FX = 56;
FxItem fx[MAX_FX];

void spawnFx(float x, float y, float vx, float vy, float life, uint16_t col, uint8_t kind = 0) {
  for (int i = 0; i < MAX_FX; i++) {
    if (fx[i].life <= 0.0f) {
      fx[i] = {x, y, vx, vy, life, life, col, kind};
      return;
    }
  }
}

void spawnFirework(float x, float y) {
  const uint16_t cols[4] = {
    tft.color565(255, 220, 70),
    tft.color565(255, 255, 255),
    tft.color565(0, 215, 95),
    tft.color565(255, 115, 65)
  };
  for (int i = 0; i < 18; i++) {
    float ang = (i * 6.28318f) / 18.0f;
    float spd = random(30, 82);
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
        fx[i].vy += 55.0f * dt;
      }
    }
  }
}

void drawFx() {
  for (int i = 0; i < MAX_FX; i++) {
    if (fx[i].life > 0.0f) {
      if (fx[i].kind == 1) {
        int bx = (int)fx[i].x, by = (int)fx[i].y;
        canvas.fillRect(bx - 5, by - 3, 10, 6, tft.color565(0, 168, 82));
        canvas.drawRect(bx - 5, by - 3, 10, 6, tft.color565(225, 255, 235));
        canvas.fillRect(bx - 1, by - 2, 2, 4, tft.color565(255, 235, 130));
      } else {
        float r = clampf(fx[i].life / fx[i].maxLife, 0.0f, 1.0f);
        canvas.fillCircle((int)fx[i].x, (int)fx[i].y, (r > 0.45f) ? 2 : 1, fx[i].color);
      }
    }
  }
}

// ===================== CHURCH SANCTUARY & STAINED GLASS BACKDROP =====================
void drawStainedGlassWindow(int cx, int topY, int w, int h, float glow) {
  int halfW = w / 2;
  uint16_t frameCol = tft.color565(180, 145, 58);
  uint16_t pane1 = tft.color565((uint8_t)(75 + glow * 40), (uint8_t)(30 + glow * 25), (uint8_t)(115 + glow * 35));
  uint16_t pane2 = tft.color565((uint8_t)(165 + glow * 60), (uint8_t)(120 + glow * 55), (uint8_t)(35 + glow * 20));
  uint16_t pane3 = tft.color565((uint8_t)(35 + glow * 20), (uint8_t)(95 + glow * 45), (uint8_t)(145 + glow * 35));

  // Arched top + tall stained glass body
  canvas.fillCircle(cx, topY + halfW, halfW, pane2);
  canvas.fillRect(cx - halfW, topY + halfW, w, h - halfW, pane1);
  // Colored diamond mosaic panes
  canvas.fillTriangle(cx, topY + 14, cx - halfW + 4, topY + h / 2, cx + halfW - 4, topY + h / 2, pane3);
  canvas.fillTriangle(cx, topY + h - 8, cx - halfW + 4, topY + h / 2, cx + halfW - 4, topY + h / 2, pane2);
  // Golden Gothic mullions
  canvas.drawCircle(cx, topY + halfW, halfW, frameCol);
  canvas.drawRect(cx - halfW, topY + halfW, w, h - halfW, frameCol);
  canvas.drawFastVLine(cx, topY + 4, h - 4, frameCol);
  canvas.drawFastHLine(cx - halfW, topY + h / 2, w, frameCol);
}

void drawChurchSanctuary(float globalTime, float flash, float voiceAmp) {
  // Deep royal burgundy-to-midnight cathedral sanctuary gradient
  for (int y = 0; y < BANNER_Y; y += 6) {
    float v = (float)y / (float)BANNER_Y;
    uint8_t r = (uint8_t)lerpf(22 + v * 28, 255, flash * 0.65f);
    uint8_t g = (uint8_t)lerpf(12 + v * 16, 240, flash * 0.65f);
    uint8_t b = (uint8_t)lerpf(38 + v * 28, 170, flash * 0.65f);
    canvas.fillRect(0, y, SCREEN_W, 6, tft.color565(r, g, b));
  }

  // Volumetric heavenly golden light rays streaming from top-center
  float rayPulse = 0.5f + 0.5f * sinf(globalTime * 2.0f) + voiceAmp * 0.3f;
  uint16_t rayCol = tft.color565(
    (uint8_t)clampf(62 + rayPulse * 28, 0, 255),
    (uint8_t)clampf(48 + rayPulse * 24, 0, 255),
    (uint8_t)clampf(36 + rayPulse * 14, 0, 255)
  );
  canvas.fillTriangle(100, 0, 140, 0, 28,  BANNER_Y, rayCol);
  canvas.fillTriangle(105, 0, 135, 0, 212, BANNER_Y, rayCol);

  // Twin Glowing Stained-Glass Cathedral Windows flanking the Pastor!
  float glow = 0.4f + 0.4f * sinf(globalTime * 1.8f) + voiceAmp * 0.25f;
  drawStainedGlassWindow(32,  26, 44, 132, glow);
  drawStainedGlassWindow(208, 26, 44, 132, glow);

  // Radiant Golden Cross centered high above the Pastor's head!
  int cx = 120, cy = 18;
  uint16_t gold = tft.color565(255, 222, 85);
  canvas.drawCircle(cx, cy + 4, 16 + (int)(voiceAmp * 4.0f), tft.color565(130, 102, 42));
  canvas.fillRect(cx - 3, cy - 10, 6, 32, gold);
  canvas.fillRect(cx - 12, cy - 2, 24, 6, gold);
  canvas.fillRect(cx - 1, cy - 8, 2, 28, tft.color565(255, 252, 215));
  canvas.fillRect(cx - 10, cy,    20, 2, tft.color565(255, 252, 215));

  // Sanctuary royal purple velvet curtains on far edges
  canvas.fillRect(0, 0, 8, BANNER_Y, tft.color565(58, 16, 62));
  canvas.fillRect(SCREEN_W - 8, 0, 8, BANNER_Y, tft.color565(58, 16, 62));
  canvas.drawFastVLine(8, 0, BANNER_Y, tft.color565(215, 175, 65));
  canvas.drawFastVLine(SCREEN_W - 9, 0, BANNER_Y, tft.color565(215, 175, 65));
}

// ===================== PASTOR COAT, CLERICAL COLLAR, STOLE & PREACHING HANDS =====================
void drawPastorCoatAndHands(int cx, int shoulderY, float globalTime, float preachLift, float voiceAmp) {
  uint16_t coatDark  = tft.color565(16, 18, 24);
  uint16_t coatMid   = tft.color565(30, 34, 44);
  uint16_t coatEdge  = tft.color565(52, 58, 72);
  uint16_t purple    = tft.color565(112, 24, 128);
  uint16_t purpleHi  = tft.color565(148, 38, 168);
  uint16_t gold      = tft.color565(245, 205, 72);
  uint16_t skinBase  = tft.color565(126, 78, 48);
  uint16_t skinLight = tft.color565(152, 102, 68);

  // 1. Broad Black Pastor Suit Coat & Shoulders
  canvas.fillEllipse(cx, shoulderY + 34, 72, 42, coatDark);
  canvas.fillRect(cx - 72, shoulderY + 32, 144, 54, coatDark);
  // Subtle suit lapel sheen & shoulder tailoring
  canvas.fillTriangle(cx - 26, shoulderY + 2, cx - 54, shoulderY + 12, cx - 22, shoulderY + 62, coatMid);
  canvas.fillTriangle(cx + 26, shoulderY + 2, cx + 54, shoulderY + 12, cx + 22, shoulderY + 62, coatMid);
  canvas.drawLine(cx - 26, shoulderY + 2, cx - 10, shoulderY + 56, coatEdge);
  canvas.drawLine(cx + 26, shoulderY + 2, cx + 10, shoulderY + 56, coatEdge);

  // 2. Royal Purple & Gold Embroidered Pastor Stole draped over both shoulders!
  canvas.fillRect(cx - 32, shoulderY + 4, 16, 68, purple);
  canvas.fillRect(cx + 16, shoulderY + 4, 16, 68, purple);
  canvas.drawRect(cx - 32, shoulderY + 4, 16, 68, gold);
  canvas.drawRect(cx + 16, shoulderY + 4, 16, 68, gold);
  // Mini golden crosses embroidered on the Pastor Stole
  for (int side = -1; side <= 1; side += 2) {
    int sx = cx + side * 24;
    int sy = shoulderY + 28;
    canvas.fillRect(sx - 1, sy - 6, 3, 13, gold);
    canvas.fillRect(sx - 5, sy - 2, 11, 3, gold);
    // Fringed gold hem
    canvas.drawFastHLine(sx - 7, shoulderY + 50, 15, purpleHi);
  }

  // 3. Crisp White Pastor Clerical Collar!
  canvas.fillRoundRect(cx - 18, shoulderY - 4, 36, 14, 4, coatDark);
  canvas.fillRoundRect(cx - 10, shoulderY - 1, 20, 9, 2, TFT_WHITE);
  canvas.drawFastHLine(cx - 18, shoulderY + 9, 36, coatEdge);

  // 4. Gold Pocket Square & Coat Buttons
  canvas.fillTriangle(cx + 38, shoulderY + 34, cx + 52, shoulderY + 34, cx + 45, shoulderY + 25, TFT_WHITE);
  canvas.fillCircle(cx, shoulderY + 38, 3, gold);
  canvas.fillCircle(cx, shoulderY + 54, 3, gold);

  // 5. Animated Preaching Hands! (Raise passionately on "OUT!!" & "AMEN!!" + gesture while speaking)
  float gesture = sinf(globalTime * 5.2f) * (5.0f + voiceAmp * 8.0f);
  int liftY = (int)(preachLift * 34.0f + voiceAmp * 10.0f);

  // Right preaching hand (viewer's right)
  int rx = cx + 66 + (int)(sinf(globalTime * 4.0f) * 4.0f);
  int ry = shoulderY + 42 - liftY + (int)(gesture * 0.5f);
  canvas.fillTriangle(cx + 50, shoulderY + 22, cx + 70, shoulderY + 48, rx - 4, ry + 12, coatDark);
  canvas.fillRect(rx - 7, ry + 6, 14, 4, TFT_WHITE); // crisp white shirt cuff
  canvas.fillEllipse(rx, ry, 8, 10, skinBase);
  canvas.fillEllipse(rx - 2, ry, 5, 6, skinLight);
  canvas.fillRoundRect(rx - 6, ry - 15, 3, 10, 1, skinBase);
  canvas.fillRoundRect(rx - 2, ry - 17, 3, 11, 1, skinBase);
  canvas.fillRoundRect(rx + 2, ry - 16, 3, 10, 1, skinBase);
  canvas.fillRoundRect(rx + 6, ry - 13, 3, 8,  1, skinBase);

  // Left hand holding a small open Bible / raising on "AMEN!!"
  int lx = cx - 66 - (int)(sinf(globalTime * 3.5f) * 3.0f);
  int ly = shoulderY + 44 - (int)(preachLift * 28.0f) - (int)(gesture * 0.4f);
  canvas.fillTriangle(cx - 50, shoulderY + 22, cx - 70, shoulderY + 48, lx + 4, ly + 12, coatDark);
  canvas.fillRect(lx - 7, ly + 6, 14, 4, TFT_WHITE);
  canvas.fillEllipse(lx, ly, 8, 10, skinBase);
  canvas.fillRoundRect(lx - 7, ly - 14, 3, 9, 1, skinBase);
  canvas.fillRoundRect(lx - 3, ly - 16, 3, 10, 1, skinBase);
  canvas.fillRoundRect(lx + 1, ly - 15, 3, 10, 1, skinBase);
  canvas.fillRoundRect(lx + 5, ly - 12, 3, 8, 1, skinBase);
}

// ===================== REAL PHOTO HEAD MASKED ONTO PASTOR COAT =====================
// Draws ONLY his real photo head, Fila cap & neck (transparent background cutout!)
// with full cosine-feathered jaw lip-sync, smooth eye blinks, brow lift & glasses glint!
void drawMaskedRealHead(int px, int py, float mouthOpen, float blinkAmt, float browLift, float headSway) {
  // 1. Draw the masked real head & Fila cap (y = 2..132, x = 35..125)
  const float cx = 79.5f;
  const float cy = 68.0f;
  const float rx2 = 45.0f * 45.0f;
  const float ry2 = 65.0f * 65.0f;

  for (int sy = 2; sy <= 132; sy++) {
    int dy = py + sy;
    if (dy < 0 || dy >= BANNER_Y) continue;
    const uint16_t* row = &TINUBU_PHOTO[sy * PHOTO_W];
    float ny2 = ((sy - cy) * (sy - cy)) / ry2;

    for (int sx = 35; sx <= 125; sx++) {
      // Mask out left flag strip & outer corners
      if (sx < 41 && sy < 68) continue;
      if (sy > 118 && (sx < 54 || sx > 105)) continue;
      float nx2 = ((sx - cx) * (sx - cx)) / rx2;
      if (nx2 + ny2 > 1.0f) continue;

      uint16_t col = row[sx];
      // Skip pure-white studio background pixels around outer silhouette
      uint8_t r5 = (col >> 11) & 0x1F;
      uint8_t g6 = (col >> 5)  & 0x3F;
      uint8_t b5 =  col        & 0x1F;
      if ((nx2 + ny2 > 0.42f) && r5 >= 28 && g6 >= 56 && b5 >= 28) continue;

      canvas.drawPixel(px + sx, dy, col);
    }
  }

  // 2. Subtle feathered eyebrow lift during emphasis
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
    const int jawBotY      = 131;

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

// ===================== ORNATE WOODEN CHURCH ALTAR / PULPIT =====================
void drawChurchAltarPulpit(int cx, int topY) {
  uint16_t woodDark = tft.color565(72, 34, 18);
  uint16_t woodMid  = tft.color565(104, 52, 26);
  uint16_t gold     = tft.color565(245, 205, 72);
  uint16_t cloth    = tft.color565(112, 22, 126);

  // Preacher's gooseneck microphone reaching up from the altar
  canvas.drawLine(cx - 38, topY + 2, cx - 22, topY - 20, tft.color565(80, 84, 92));
  canvas.fillCircle(cx - 21, topY - 21, 3, tft.color565(30, 32, 38));

  // Open Holy Bible resting on top of the lectern!
  canvas.fillTriangle(cx - 28, topY, cx, topY - 6, cx, topY + 4, tft.color565(248, 244, 228));
  canvas.fillTriangle(cx + 28, topY, cx, topY - 6, cx, topY + 4, tft.color565(235, 228, 208));
  canvas.drawLine(cx - 28, topY, cx, topY + 4, tft.color565(120, 40, 30));
  canvas.drawLine(cx + 28, topY, cx, topY + 4, tft.color565(120, 40, 30));

  // Carved Mahogany Altar / Pulpit Body
  canvas.fillRoundRect(cx - 64, topY + 2, 128, BANNER_Y - topY, 4, woodDark);
  canvas.fillRect(cx - 72, topY + 2, 144, 8, woodMid);
  canvas.drawFastHLine(cx - 72, topY + 10, 144, gold);

  // Royal Purple Altar Scarf / Antependium with Golden Cross & Fringe
  canvas.fillRect(cx - 28, topY + 11, 56, 48, cloth);
  canvas.drawRect(cx - 28, topY + 11, 56, 48, gold);
  // Embroidered Gold Cross on Altar
  canvas.fillRect(cx - 3, topY + 19, 6, 28, gold);
  canvas.fillRect(cx - 12, topY + 27, 24, 6, gold);
  // Gold fringe tassels at bottom of altar cloth
  for (int x = cx - 26; x <= cx + 26; x += 4) {
    canvas.drawFastVLine(x, topY + 59, 4, gold);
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

void drawPortraitBanner(float t) {
  canvas.fillRect(0, BANNER_Y, SCREEN_W, SCREEN_H - BANNER_Y, tft.color565(28, 12, 34));
  canvas.fillRect(0, BANNER_Y, SCREEN_W, 3, tft.color565(245, 205, 72));

  // Header + progress bar
  canvas.setTextSize(1);
  canvas.setTextColor(tft.color565(255, 232, 145));
  canvas.setCursor(8, BANNER_Y + 6);
  canvas.print("PASTOR TINUBU LIVE");

  int progW = (int)(clampf(t / 77.4f, 0.0f, 1.0f) * 86.0f);
  canvas.drawRect(144, BANNER_Y + 6, 88, 7, tft.color565(245, 205, 72));
  canvas.fillRect(145, BANNER_Y + 7, progW, 5, tft.color565(0, 215, 95));

#if SHOW_SUBTITLES
  const CaptionCue& c = getCaptionForTime(t);
  canvas.setTextColor(TFT_WHITE);
  int w1 = (int)strlen(c.line1) * 6;
  canvas.setCursor(max(4, (SCREEN_W - w1) / 2), BANNER_Y + 19);
  canvas.print(c.line1);
  if (c.line2[0] != '\0') {
    int w2 = (int)strlen(c.line2) * 6;
    canvas.setTextColor(tft.color565(255, 235, 130));
    canvas.setCursor(max(4, (SCREEN_W - w2) / 2), BANNER_Y + 32);
    canvas.print(c.line2);
  }
#endif
}

// ===================== ARDUINO SETUP & LOOP =====================
unsigned long lastMicros = 0;
bool lastBtnState = HIGH;
float smoothMouth = 0.0f;
float smoothBrow  = 0.0f;
float smoothBlink = 0.0f;
float smoothNod   = 0.0f;
float smoothPreach = 0.0f;
float blinkTimer  = 2.5f;
bool isBlinking   = false;
float screenShake = 0.0f;
float impactFlash = 0.0f;
float outStampTimer = 0.0f;
uint8_t outMask = 0;
uint8_t amenMask = 0;
float prevAudioSec = 0.0f;

void setup() {
  Serial.begin(115200);

  if (PIN_TFT_BLK >= 0) {
    pinMode(PIN_TFT_BLK, OUTPUT);
    digitalWrite(PIN_TFT_BLK, HIGH);
  }
  pinMode(PIN_BUTTON, INPUT_PULLUP);

  tft.init();
  tft.setRotation(0); // PORTRAIT 240x320!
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
      impactFlash = 0.90f;
      spawnFirework(44,  90);
      spawnFirework(196, 90);
    }
  }

  // Bank overflow -> raining crisp green Naira bills!
  if (t >= 43.0f && t <= 69.0f && random(0, 100) < 38) {
    spawnFx(random(12, SCREEN_W - 12), -4, random(-18, 19), random(28, 56), 3.4f, tft.color565(0, 175, 85), 1);
  }

  // Thunderous AMEN fireworks finale
  if (t >= 69.5f) {
    if (t > 70.0f && !(amenMask & 1)) { amenMask |= 1; spawnFirework(52,  65); screenShake = 5.0f; impactFlash = 0.7f; }
    if (t > 71.5f && !(amenMask & 2)) { amenMask |= 2; spawnFirework(188, 60); }
    if (t > 73.0f && !(amenMask & 4)) { amenMask |= 4; spawnFirework(120, 46); }
    if (t > 74.5f && !(amenMask & 8)) { amenMask |= 8; spawnFirework(60,  110); }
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

  // Raise preaching hands enthusiastically on "OUT!!" & "AMEN!!"
  float targetPreach = (outStampTimer > 0.0f || t >= 69.0f) ? 1.0f : (smoothMouth * 0.45f);
  smoothPreach = lerpf(smoothPreach, targetPreach, clampf(dt * 9.0f, 0.0f, 1.0f));

  updateFx(dt, globalTime);

  // ==================== RENDER PORTRAIT FRAME (240x320) ====================
  drawChurchSanctuary(globalTime, impactFlash, smoothMouth);

  float headSway = sinf(globalTime * 1.35f);
  int cx = 120 + (int)roundf(headSway * 1.8f);
  int bodyY = 166 + (int)roundf(sinf(globalTime * 2.2f) * 1.2f);

  // 1. Pastor Coat, Purple/Gold Stole, White Clerical Collar & Preaching Hands
  drawPastorCoatAndHands(cx, bodyY, globalTime, smoothPreach, smoothMouth);

  // 2. Masked Real Photo Head positioned smoothly onto the Clerical Collar
  int headPx = cx - 80;
  int headPy = 36 + (int)roundf(sinf(globalTime * 2.2f) * 1.2f + smoothNod);
  drawMaskedRealHead(headPx, headPy, smoothMouth, smoothBlink, smoothBrow, headSway);

  // 3. Ornate Wooden Church Altar / Pulpit in front
  drawChurchAltarPulpit(120, 210);

  // 4. Contextual Floating Pop-up Badges (Bank Overflow / Poverty Deported)
  if (t >= 43.0f && t < 53.0f) {
    canvas.fillRoundRect(42, 42, 156, 22, 6, tft.color565(0, 108, 52));
    canvas.drawRoundRect(42, 42, 156, 22, 6, tft.color565(255, 225, 75));
    canvas.setTextSize(1);
    canvas.setTextColor(tft.color565(255, 245, 175));
    canvas.setCursor(52, 49);
    canvas.print("ALERT: +N999,999,999!");
  } else if (t >= 62.5f && t < 69.0f) {
    canvas.fillRoundRect(44, 42, 152, 22, 6, tft.color565(0, 108, 52));
    canvas.drawRoundRect(44, 42, 152, 22, 6, tft.color565(255, 225, 75));
    canvas.setTextSize(1);
    canvas.setTextColor(tft.color565(255, 245, 175));
    canvas.setCursor(58, 49);
    canvas.print("POVERTY DEPORTED!!");
  }

  drawFx();

  // Giant bold "OUT!!" stamp over the pulpit!
  if (outStampTimer > 0.0f) {
    canvas.fillRoundRect(52, 222, 136, 40, 8, tft.color565(215, 28, 28));
    canvas.drawRoundRect(52, 222, 136, 40, 8, tft.color565(255, 230, 80));
    canvas.setTextSize(3);
    canvas.setTextColor(tft.color565(255, 245, 190));
    canvas.setCursor(76, 231);
    canvas.print("OUT!!");
  }

  // Thunderous AMEN banner at climax!
  if (t >= 71.0f) {
    canvas.fillRoundRect(42, 222, 156, 40, 8, tft.color565(0, 125, 60));
    canvas.drawRoundRect(42, 222, 156, 40, 8, tft.color565(255, 225, 80));
    canvas.setTextSize(3);
    canvas.setTextColor(tft.color565(255, 248, 200));
    canvas.setCursor(62, 231);
    canvas.print("AMEN!!");
  }

  drawPortraitBanner(t);

  int sx = (screenShake > 0.3f) ? random(-(int)screenShake, (int)screenShake + 1) : 0;
  int sy = (screenShake > 0.3f) ? random(-(int)screenShake, (int)screenShake + 1) : 0;
  canvas.pushSprite(sx, sy);
}
