/*
 * ESP32-S3 + 2.0" ST7789 (240x320) SPI TFT — TINUBU REAL-PHOTO ANIMATION
 * Synchronized to the full 77.4-second comedy prayer audio track!
 *
 * IMPORTANT (Arduino IDE):
 *  - Tools -> Partition Scheme -> "Huge APP (3MB No OTA/1MB SPIFFS)"
 *    (Required to fit the full 77.4s 16 kHz audio track in 4MB flash!)
 *
 * Features:
 *  - Crisp 160x200 RGB565 real portrait with live audio-driven jaw lip-sync
 *    and seamless real-skin eye blinking (even closes eyes at "Close your eyes!")
 *  - Exact audio-clock visual choreography synced to every joke:
 *      * 7 giant "OUT!" impact slams with screen shake & lightning flash
 *      * Bank Alert "+N999,999,999!" & raining crisp green Naira bills
 *      * Sizzling Shawarma vs Garri gag
 *      * "POVERTY DEPORTED!" official stamp
 *      * Thunderous "AMEN!!" Green-White-Green fireworks finale
 *  - Press the ESP32-S3 BOOT button (GPIO 0) anytime to restart from 0:00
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

static constexpr int SCREEN_W = 320;
static constexpr int SCREEN_H = 240;
static constexpr int BANNER_Y = 200;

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
  const char* text;
};

// ===================== MATH HELPERS =====================
static inline float lerpf(float a, float b, float t) {
  return a + (b - a) * t;
}

static inline float clampf(float v, float lo, float hi) {
  return (v < lo) ? lo : ((v > hi) ? hi : v);
}

// ===================== CORE 0 I2S 16-BIT LINEAR PCM STREAMER =====================
static i2s_chan_handle_t i2sTxChan = nullptr;
static volatile size_t audioPlayPos = 0;
static volatile bool restartRequested = false;
static volatile float liveVoiceAmp = 0.0f;

void audioTask(void* param) {
  (void)param;
  // Interleaved stereo buffer (L = R) so MAX98357A (L+R)/2 mixer outputs full clean volume (+6dB!)
  static int16_t stereoBuf[512]; // 256 stereo frames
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
        stereoBuf[i * 2]     = out; // Left
        stereoBuf[i * 2 + 1] = out; // Right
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
    xTaskCreatePinnedToCore(audioTask, "video_audio", 4096, nullptr, 5, nullptr, 0);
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
    tft.color565(0, 215, 95),
    tft.color565(255, 255, 255),
    tft.color565(255, 220, 70),
    tft.color565(255, 95, 65)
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

// ===================== REALISTIC REAL-PHOTO FACIAL ANIMATOR =====================
// Uses smooth cosine-feathered pixel warping (no hard rectangular seams!) for:
//  1) Organic jaw & lower-lip opening synced to live speech amplitude
//  2) Smooth multi-frame eyelid blink (0.0 = open -> 1.0 = closed)
//  3) Subtle eyebrow lift when speaking with emphasis or shouting "OUT!"
//  4) Subtle moving specular glint on his round glasses as his head sways
static inline uint16_t blend565(uint16_t a, uint16_t b, uint8_t alpha) {
  // Fast 565 alpha blend (alpha 0..255: 0=a, 255=b)
  uint32_t ar = (a >> 11) & 0x1F, ag = (a >> 5) & 0x3F, ab = a & 0x1F;
  uint32_t br = (b >> 11) & 0x1F, bg = (b >> 5) & 0x3F, bb = b & 0x1F;
  uint32_t inv = 255 - alpha;
  uint32_t r = (ar * inv + br * alpha) >> 8;
  uint32_t g = (ag * inv + bg * alpha) >> 8;
  uint32_t bl = (ab * inv + bb * alpha) >> 8;
  return (uint16_t)((r << 11) | (g << 5) | bl);
}

void drawAnimatedRealPortrait(int px, int py, float mouthOpen, float blinkAmt, float browLift, float headSway) {
  // 1. Base crisp 160x200 RGB565 portrait
  canvas.setSwapBytes(true);
  canvas.pushImage(px, py, PHOTO_W, PHOTO_H, TINUBU_PHOTO);
  canvas.setSwapBytes(false);

  // 2. Subtle feathered eyebrow lift during vocal emphasis (x = 52..106, y = 54..66)
  float liftPx = browLift * 2.2f;
  if (liftPx > 0.25f) {
    for (int sy = 55; sy <= 66; sy++) {
      float wy = sinf(((float)(sy - 55) / 11.0f) * PI);
      int dy = py + sy;
      if (dy < 0 || dy >= BANNER_Y) continue;
      for (int sx = 53; sx <= 105; sx++) {
        float wx = sinf(((float)(sx - 53) / 52.0f) * PI);
        float disp = liftPx * wx * wy;
        int srcY = sy + (int)roundf(disp);
        if (srcY >= 0 && srcY < PHOTO_H) {
          canvas.drawPixel(px + sx, dy, TINUBU_PHOTO[srcY * PHOTO_W + sx]);
        }
      }
    }
  }

  // 3. Organic Cosine-Feathered Jaw & Mouth Warp (mouth line y=102, center x=79)
  float openPx = mouthOpen * 7.2f;
  if (openPx > 0.35f) {
    const int mouthCenterX = 79;
    const int mouthHalfW   = 25; // x = 54..104
    const int mouthTopY    = 102;
    const int jawBotY      = 134;

    // For each column across the mouth/jaw, compute smooth arch displacement
    for (int sx = mouthCenterX - mouthHalfW; sx <= mouthCenterX + mouthHalfW; sx++) {
      float nx = (float)(sx - mouthCenterX) / (float)mouthHalfW; // -1 .. +1
      float wx = cosf(nx * 1.5708f);
      wx = wx * wx; // Smooth bell curve: 1.0 at center, 0.0 at corners!
      float colOpen = openPx * wx;
      if (colOpen < 0.35f) continue;

      int cavityTop = mouthTopY;
      int cavityBot = mouthTopY + (int)roundf(colOpen);

      // Draw soft shaded mouth interior + subtle upper teeth edge
      for (int y = cavityTop; y <= cavityBot; y++) {
        int dy = py + y;
        if (dy < 0 || dy >= BANNER_Y) continue;
        uint16_t orig = TINUBU_PHOTO[y * PHOTO_W + sx];
        uint16_t innerCol;
        if (y == cavityTop && fabsf(nx) < 0.62f) {
          // Soft natural upper-teeth highlight right under upper lip
          innerCol = blend565(orig, tft.color565(215, 202, 188), (uint8_t)(wx * 185));
        } else {
          // Deep shaded throat interior with soft edge feathering
          uint16_t cavityDark = tft.color565(32, 11, 13);
          uint8_t a = (uint8_t)clampf(wx * 245.0f, 0.0f, 245.0f);
          innerCol = blend565(orig, cavityDark, a);
        }
        canvas.drawPixel(px + sx, dy, innerCol);
      }

      // Smoothly compress & shift the real lower lip & chin below the opening (no seam!)
      int lowerSpan = jawBotY - cavityBot;
      if (lowerSpan > 2) {
        for (int y = cavityBot + 1; y <= jawBotY; y++) {
          int dy = py + y;
          if (dy < 0 || dy >= BANNER_Y) continue;
          float u = (float)(y - cavityBot) / (float)lowerSpan; // 0 at lower lip -> 1 at bottom of chin
          // Map destination y smoothly back to source lower-lip..chin (103..134)
          int srcY = 103 + (int)roundf(u * (float)(jawBotY - 103));
          if (srcY < 0) srcY = 0;
          if (srcY >= PHOTO_H) srcY = PHOTO_H - 1;
          uint16_t warped = TINUBU_PHOTO[srcY * PHOTO_W + sx];
          uint16_t base   = TINUBU_PHOTO[y * PHOTO_W + sx];
          // Feather horizontally & toward bottom of chin so edges blend invisibly
          float fade = wx * (1.0f - u * 0.55f);
          canvas.drawPixel(px + sx, dy, blend565(base, warped, (uint8_t)(fade * 255.0f)));
        }
      }
    }
  }

  // 4. Smooth Multi-Stage Real-Skin Eye Blink (blinkAmt 0.0 = open .. 1.0 = closed)
  if (blinkAmt > 0.08f) {
    int lidRows = (int)roundf(blinkAmt * 6.0f); // 0..6 rows sweeping down smoothly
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

  // 5. Subtle moving specular glint on his round glasses lenses as head sways
  int glintShift = (int)roundf(headSway * 1.6f);
  canvas.drawPixel(px + 58 + glintShift, py + 66, tft.color565(245, 248, 255));
  canvas.drawPixel(px + 59 + glintShift, py + 65, tft.color565(210, 220, 235));
  canvas.drawPixel(px + 91 + glintShift, py + 66, tft.color565(245, 248, 255));
  canvas.drawPixel(px + 92 + glintShift, py + 65, tft.color565(210, 220, 235));
}

// ===================== SYNCED TIMELINE CUES & SIDE PROPS =====================
static const float OUT_TIMES[7] = { 10.3f, 14.6f, 18.0f, 24.0f, 32.0f, 36.0f, 41.0f };

static const CaptionCue CAPTIONS[] = {
  {  0.0f, "Close your eyes in prayers..." },
  {  3.0f, "Breaking the spirit of financial hypocrisy!" },
  {  7.0f, "Repeat after me: Spirit of poverty... OUT!" },
  { 12.0f, "Spirit of 'I'll do it tomorrow'... OUT!" },
  { 15.8f, "Spirit of womanizing... OUT!" },
  { 19.5f, "'It's not far, let me just trek it'... OUT!" },
  { 25.5f, "'Instead of shawarma, let me drink garri'... OUT!" },
  { 33.0f, "'Let me check my account balance first'... OUT!" },
  { 37.2f, "'1k transfer fee is too expensive'... OUT!" },
  { 42.2f, "I prophesy: Your bank account will OVERFLOW!" },
  { 48.0f, "An overflow that makes your calculator CRASH!" },
  { 53.0f, "No more trekking under the sun as exercise!" },
  { 56.5f, "No more garri when shawarma is calling you!" },
  { 62.2f, "Poverty is OFFICIALLY DEPORTED from you!" },
  { 69.0f, "Lift your voice and shout a thunderous AMEN!!" }
};
static constexpr int CAPTION_COUNT = sizeof(CAPTIONS) / sizeof(CAPTIONS[0]);

const char* getCaptionForTime(float t) {
  const char* cur = CAPTIONS[0].text;
  for (int i = 0; i < CAPTION_COUNT; i++) {
    if (t >= CAPTIONS[i].startSec) cur = CAPTIONS[i].text;
    else break;
  }
  return cur;
}

void drawSidePanels(float t, float globalTime, float flash) {
  // Deep royal-emerald & golden prayer glow backdrop
  for (int y = 0; y < BANNER_Y; y += 5) {
    float v = (float)y / (float)BANNER_Y;
    uint8_t r = (uint8_t)lerpf(10 + v * 18, 255, flash * 0.65f);
    uint8_t g = (uint8_t)lerpf(28 + v * 32, 235, flash * 0.65f);
    uint8_t b = (uint8_t)lerpf(24 + v * 28, 160, flash * 0.65f);
    uint16_t col = tft.color565(r, g, b);
    canvas.fillRect(0,   y, 80, 5, col);
    canvas.fillRect(240, y, 80, 5, col);
  }

  // Left top: Waving Nigerian Flag
  int poleX = 12, topY = 18;
  canvas.fillRect(poleX - 2, topY, 3, 92, tft.color565(225, 185, 65));
  uint16_t ngGreen = tft.color565(0, 152, 74);
  for (int x = 0; x < 51; x += 2) {
    float wave = sinf(globalTime * 4.2f - x * 0.14f) * (2.5f * ((float)x / 51.0f));
    uint16_t col = (x < 17 || x >= 34) ? ngGreen : TFT_WHITE;
    canvas.fillRect(poleX + 1 + x, topY + 4 + (int)wave, 2, 34, col);
  }

  // Contextual side graphics synced to the audio!
  if (t >= 42.0f && t < 53.0f) {
    // BANK ALERT & CALCULATOR CRASH!
    canvas.fillRoundRect(5, 118, 70, 54, 5, tft.color565(0, 95, 45));
    canvas.drawRoundRect(5, 118, 70, 54, 5, tft.color565(255, 225, 75));
    canvas.setTextSize(1);
    canvas.setTextColor(tft.color565(255, 230, 90));
    canvas.setCursor(10, 126); canvas.print("CREDIT!");
    canvas.setTextColor(TFT_WHITE);
    canvas.setCursor(10, 140); canvas.print("+999,999");
    canvas.setCursor(10, 154); canvas.print("OVERFLOW!");

    canvas.fillRoundRect(245, 118, 70, 54, 5, tft.color565(135, 25, 28));
    canvas.drawRoundRect(245, 118, 70, 54, 5, tft.color565(255, 215, 75));
    canvas.setTextColor(tft.color565(255, 235, 120));
    canvas.setCursor(252, 128); canvas.print("CALC ERR");
    canvas.setTextColor(TFT_WHITE);
    canvas.setCursor(254, 144); canvas.print("9999999!");
  } else if (t >= 53.0f && t < 62.5f) {
    // Sizzling Shawarma wrap on right, crossed-out garri on left!
    canvas.fillRoundRect(248, 126, 62, 22, 9, tft.color565(235, 195, 130));
    canvas.fillCircle(254, 137, 6, tft.color565(200, 65, 35));
    canvas.fillCircle(304, 137, 6, tft.color565(70, 175, 65));
    canvas.setTextSize(1);
    canvas.setTextColor(tft.color565(255, 240, 175));
    canvas.setCursor(252, 156); canvas.print("SHAWARMA!");

    // Crossed-out Garri bowl on left
    canvas.fillEllipse(40, 148, 22, 10, tft.color565(225, 215, 185));
    canvas.drawLine(20, 132, 60, 162, tft.color565(245, 45, 45));
    canvas.drawLine(60, 132, 20, 162, tft.color565(245, 45, 45));
    canvas.setCursor(16, 168); canvas.print("NO GARRI");
  } else if (t >= 62.5f) {
    // Golden rays & Amen glow
    canvas.fillRoundRect(245, 120, 70, 44, 5, tft.color565(0, 105, 52));
    canvas.drawRoundRect(245, 120, 70, 44, 5, tft.color565(255, 225, 75));
    canvas.setTextSize(1);
    canvas.setTextColor(tft.color565(255, 245, 180));
    canvas.setCursor(254, 130); canvas.print("POVERTY");
    canvas.setCursor(252, 144); canvas.print("DEPORTED!");
  } else {
    // Rising golden prayer sparks on right
    for (int i = 0; i < 8; i++) {
      int sx = 248 + (i * 9);
      int sy = BANNER_Y - (((int)(globalTime * 28.0f + i * 29)) % (BANNER_Y - 14));
      canvas.fillCircle(sx, sy, 2, tft.color565(255, 225, 105));
    }
  }
}

void drawBroadcastBanner(float t) {
  canvas.fillRect(0, BANNER_Y, SCREEN_W, SCREEN_H - BANNER_Y, tft.color565(0, 48, 26));
  canvas.fillRect(0, BANNER_Y, SCREEN_W, 3, tft.color565(255, 215, 70));

  canvas.fillRect(0, BANNER_Y + 3, 214, 13, tft.color565(0, 125, 60));
  canvas.setTextSize(1);
  canvas.setTextColor(tft.color565(255, 242, 175));
  canvas.setCursor(8, BANNER_Y + 6);
  canvas.print("BREAKING FINANCIAL HYPOCRISY!");

  // Mini progress bar inside right side of header strip
  int progW = (int)(clampf(t / 77.4f, 0.0f, 1.0f) * 62.0f);
  canvas.drawRect(248, BANNER_Y + 6, 64, 7, tft.color565(255, 220, 80));
  canvas.fillRect(249, BANNER_Y + 7, progW, 5, tft.color565(0, 220, 105));

#if SHOW_SUBTITLES
  const char* sub = getCaptionForTime(t);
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
float smoothMouth = 0.0f;
float smoothBrow = 0.0f;
float smoothBlink = 0.0f;
float smoothNod = 0.0f;
float blinkTimer = 2.5f;
bool isBlinking = false;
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
  tft.setRotation(1);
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

  // BOOT button restarts audio & animation from 0:00
  bool btn = digitalRead(PIN_BUTTON);
  if (lastBtnState == HIGH && btn == LOW) {
    restartRequested = true;
    outMask = amenMask = 0;
  }
  lastBtnState = btn;

  float t = (float)audioPlayPos / (float)AUDIO_SAMPLE_RATE;
  if (t < prevAudioSec - 5.0f) {
    // Audio looped back to start — reset one-shot triggers
    outMask = 0;
    amenMask = 0;
  }
  prevAudioSec = t;

  screenShake   = fmaxf(0.0f, screenShake - dt * 22.0f);
  impactFlash   = fmaxf(0.0f, impactFlash - dt * 3.8f);
  outStampTimer = fmaxf(0.0f, outStampTimer - dt);

  // Check all 7 "OUT!" shout triggers
  for (int i = 0; i < 7; i++) {
    if (t >= OUT_TIMES[i] && t < OUT_TIMES[i] + 1.0f && !(outMask & (1u << i))) {
      outMask |= (1u << i);
      outStampTimer = 0.95f;
      screenShake = 7.5f;
      impactFlash = 0.90f;
      spawnFirework(42,  95);
      spawnFirework(278, 95);
    }
  }

  // Bank account overflow -> rain crisp green Naira notes!
  if (t >= 43.0f && t <= 69.0f && random(0, 100) < 34) {
    spawnFx(random(10, SCREEN_W - 10), -4, random(-18, 19), random(26, 52), 3.2f, tft.color565(0, 175, 85), 1);
  }

  // Thunderous AMEN fireworks finale (69s - 77.4s)
  if (t >= 69.5f) {
    if (t > 70.0f && !(amenMask & 1)) { amenMask |= 1; spawnFirework(45,  55); screenShake = 5.0f; impactFlash = 0.7f; }
    if (t > 71.5f && !(amenMask & 2)) { amenMask |= 2; spawnFirework(275, 50); }
    if (t > 73.0f && !(amenMask & 4)) { amenMask |= 4; spawnFirework(40,  110); }
    if (t > 74.5f && !(amenMask & 8)) { amenMask |= 8; spawnFirework(280, 105); }
  }

  // Smooth multi-stage eye blink (also closes gently during "Close your eyes in prayers" 0.35s - 2.5s!)
  blinkTimer -= dt;
  if (blinkTimer <= 0.0f) {
    isBlinking = !isBlinking;
    blinkTimer = isBlinking ? 0.16f : (random(26, 44) / 10.0f);
  }
  float targetBlink = (isBlinking || (t > 0.35f && t < 2.5f)) ? 1.0f : 0.0f;
  smoothBlink = lerpf(smoothBlink, targetBlink, clampf(dt * 26.0f, 0.0f, 1.0f));

  // Responsive vocal mouth, eyebrow emphasis lift, and subtle head nod on loud words!
  smoothMouth = lerpf(smoothMouth, liveVoiceAmp, clampf(dt * 22.0f, 0.0f, 1.0f));
  float targetBrow = (outStampTimer > 0.0f) ? 1.0f : clampf((smoothMouth - 0.32f) * 1.4f, 0.0f, 0.85f);
  smoothBrow = lerpf(smoothBrow, targetBrow, clampf(dt * 12.0f, 0.0f, 1.0f));
  float targetNod = (outStampTimer > 0.4f) ? 3.5f : (smoothMouth * 2.2f);
  smoothNod = lerpf(smoothNod, targetNod, clampf(dt * 10.0f, 0.0f, 1.0f));
  updateFx(dt, globalTime);

  // ==================== RENDER FRAME ====================
  drawSidePanels(t, globalTime, impactFlash);

  float headSway = sinf(globalTime * 1.35f);
  int px = 80 + (int)roundf(headSway * 1.8f);
  int py = (int)roundf(sinf(globalTime * 2.2f) * 1.2f + smoothNod);
  drawAnimatedRealPortrait(px, py, smoothMouth, smoothBlink, smoothBrow, headSway);

  canvas.drawFastVLine(79,  0, BANNER_Y, tft.color565(245, 205, 70));
  canvas.drawFastVLine(240, 0, BANNER_Y, tft.color565(245, 205, 70));
  canvas.drawFastHLine(79,  0, 162,      tft.color565(245, 205, 70));

  drawFx();

  // Giant bold "OUT!" impact stamp when shouted!
  if (outStampTimer > 0.0f) {
    canvas.fillRoundRect(92, 146, 136, 40, 8, tft.color565(215, 28, 28));
    canvas.drawRoundRect(92, 146, 136, 40, 8, tft.color565(255, 230, 80));
    canvas.setTextSize(3);
    canvas.setTextColor(tft.color565(255, 245, 190));
    canvas.setCursor(116, 155);
    canvas.print("OUT!!");
  }

  // Thunderous AMEN banner at climax!
  if (t >= 71.0f) {
    canvas.fillRoundRect(82, 146, 156, 40, 8, tft.color565(0, 125, 60));
    canvas.drawRoundRect(82, 146, 156, 40, 8, tft.color565(255, 225, 80));
    canvas.setTextSize(3);
    canvas.setTextColor(tft.color565(255, 248, 200));
    canvas.setCursor(102, 155);
    canvas.print("AMEN!!");
  }

  drawBroadcastBanner(t);

  int sx = (screenShake > 0.3f) ? random(-(int)screenShake, (int)screenShake + 1) : 0;
  int sy = (screenShake > 0.3f) ? random(-(int)screenShake, (int)screenShake + 1) : 0;
  canvas.pushSprite(sx, sy);
}
