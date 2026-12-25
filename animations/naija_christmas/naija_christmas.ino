/*
 * ESP32-S3 + 2.0" ST7789 (240x320) SPI TFT — NAIJA CHRISTMAS (DETTY DECEMBER!)
 *
 * Authentic Naija Vibes 6-Scene Animated Short:
 *  1. DETTY DECEMBER   - Yellow Lagos Danfo bus cruises past Lekki-Ikoyi bridge under
 *                        palm trees & Green-White-Green Christmas bunting!
 *  2. PARTY JOLLOF     - Smoky iron pot of Party Jollof bubbling over firewood
 *  3. ZANKU & AFROBEATS- Thumping speaker stack + Zanku legwork & Shaku Shaku dance!
 *  4. OWAMBE SPRAYING  - Crisp green Naira notes raining down while dancing!
 *  5. BANGER FIREWORKS - Knockouts & Green-White-Green fireworks over Lagos skyline!
 *  6. MERRY XMAS NAIJA - Joyful celebration beside the Naija Christmas tree!
 *
 * Audio (MAX98357A I2S on Core 0):
 *  - Live synthesized Afrobeats groove (log-drum bass, shaker, warm marimba chords)
 *  - Authentic Nigerian English neural voiceover (en-NG-AbeoNeural)
 *
 * Press the ESP32-S3 BOOT button (GPIO 0) anytime to skip to the next scene.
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
#define VOICE_VOLUME   0.82f // 0.0f to 1.0f
#define BEAT_VOLUME    0.26f // Afrobeats background groove level

#define TFT_SPI_MODE   0
#define TFT_INVERT     true
#define TFT_RGB_ORDER  false
#define SHOW_SUBTITLES 1
// ==============================================================

static constexpr int SCREEN_W  = 320;
static constexpr int SCREEN_H  = 240;
static constexpr int GROUND_Y  = 190;
static constexpr int SUB_BAR_Y = 212;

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
struct Vec2 {
  float x;
  float y;
};

struct Pose {
  float x;
  float y;
  float facing;     // +1 right, -1 left
  float torsoLean;
  float headTilt;
  float lUpperArm, lForearm;
  float rUpperArm, rForearm;
  float lThigh, lShin;
  float rThigh, rShin;
};

struct FxParticle {
  float x, y;
  float vx, vy;
  float life, maxLife;
  float radius;
  uint16_t color;
  uint8_t kind; // 0 = circle spark/firework, 1 = falling green Naira bill, 2 = aroma steam
};

enum NaijaScene {
  NAIJA_DETTY_DEC = 0,
  NAIJA_JOLLOF,
  NAIJA_ZANKU,
  NAIJA_SPRAYING,
  NAIJA_BANGERS,
  NAIJA_FINALE,
  NAIJA_COUNT
};

// ===================== MATH HELPERS =====================
static inline float lerpf(float a, float b, float t) {
  return a + (b - a) * t;
}

static inline float clampf(float v, float lo, float hi) {
  return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static inline float smoothstep(float t) {
  t = clampf(t, 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

Pose lerpPose(const Pose& a, const Pose& b, float t) {
  Pose r;
  r.x         = lerpf(a.x,         b.x,         t);
  r.y         = lerpf(a.y,         b.y,         t);
  r.facing    = (t < 0.5f) ? a.facing : b.facing;
  r.torsoLean = lerpf(a.torsoLean, b.torsoLean, t);
  r.headTilt  = lerpf(a.headTilt,  b.headTilt,  t);
  r.lUpperArm = lerpf(a.lUpperArm, b.lUpperArm, t);
  r.lForearm  = lerpf(a.lForearm,  b.lForearm,  t);
  r.rUpperArm = lerpf(a.rUpperArm, b.rUpperArm, t);
  r.rForearm  = lerpf(a.rForearm,  b.rForearm,  t);
  r.lThigh    = lerpf(a.lThigh,    b.lThigh,    t);
  r.lShin     = lerpf(a.lShin,     b.lShin,     t);
  r.rThigh    = lerpf(a.rThigh,    b.rThigh,    t);
  r.rShin     = lerpf(a.rShin,     b.rShin,     t);
  return r;
}

// ===================== AFROBEATS GROOVE + NAIJA VOICEOVER (CORE 0) =====================
static i2s_chan_handle_t i2sTxChan = nullptr;
static volatile int requestedClip = -1;
static volatile bool stopCurrentClip = false;
static volatile float beatPulse = 0.0f; // Shared beat pulse for bouncing speakers!
static uint32_t audioRng = 0x98765432;

static inline float fastNoise() {
  audioRng = audioRng * 1664525u + 1013904223u;
  return ((int32_t)(audioRng >> 16) / 32768.0f) - 1.0f;
}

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
  if (clipIndex < 0 || clipIndex >= 6) return;
  stopCurrentClip = true;
  requestedClip = clipIndex;
}

// Classic 16-step Afrobeats / Amapiano pattern (~112 BPM)
static const uint8_t KICK_PAT[16]   = {1,0,0,1, 0,0,1,0, 1,0,0,1, 0,0,1,0}; // 3-3-2 bounce!
static const uint8_t RIM_PAT[16]    = {0,0,0,1, 0,0,1,0, 0,0,0,1, 0,1,0,0};
static const uint8_t SHAKER_PAT[16] = {1,1,1,1, 1,1,1,1, 1,1,1,1, 1,1,1,1};
static const float   MARIMBA_F[16]  = {
  261.6f, 0, 329.6f, 392.0f,  0, 329.6f, 293.7f, 0,
  349.2f, 0, 392.0f, 440.0f,  0, 392.0f, 329.6f, 0
};

void audioTask(void* param) {
  (void)param;
  static int16_t pcmBuf[256];
  int activeClip = -1;
  size_t clipPos = 0;

  const float invSr = 6.2831853f / (float)VOICE_SAMPLE_RATE;
  const uint32_t stepSamples = (uint32_t)(VOICE_SAMPLE_RATE * 0.134f); // ~112 BPM 16th note
  uint32_t stepPos = 0;
  int stepIdx = 0;

  float kickPh = 0.0f, marimbaPh = 0.0f, rimPh = 0.0f;
  float curMarimbaFreq = 261.6f;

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
      for (int i = 0; i < 256; i++) {
        float mix = 0.0f;
        bool speaking = false;

        if (activeClip >= 0 && activeClip < 6) {
          if (clipPos < VOICE_CLIP_LENS[activeClip]) {
            mix += (decodeMuLaw(VOICE_CLIPS[activeClip][clipPos++]) / 32768.0f) * VOICE_VOLUME;
            speaking = true;
          } else {
            activeClip = -1;
          }
        }

        // Synthesize Afrobeats log-drum kick + rimshot + shaker + warm marimba
        float st = (float)stepPos / (float)stepSamples;
        float beatMix = 0.0f;

        if (KICK_PAT[stepIdx]) {
          float env = expf(-st * 7.0f);
          float f = lerpf(115.0f, 48.0f, st);
          kickPh += f * invSr;
          beatMix += sinf(kickPh) * env * 0.85f;
          if (stepPos < 400) beatPulse = 1.0f;
        }
        if (RIM_PAT[stepIdx]) {
          float env = expf(-st * 16.0f);
          rimPh += 720.0f * invSr;
          beatMix += (sinf(rimPh) * 0.5f + fastNoise() * 0.35f) * env * 0.45f;
        }
        if (SHAKER_PAT[stepIdx]) {
          float env = expf(-st * 22.0f);
          float accent = (stepIdx % 2 == 0) ? 0.16f : 0.08f;
          beatMix += fastNoise() * env * accent;
        }
        if (MARIMBA_F[stepIdx] > 1.0f) {
          curMarimbaFreq = MARIMBA_F[stepIdx];
        }
        if (MARIMBA_F[stepIdx] > 1.0f) {
          float env = expf(-st * 5.5f);
          marimbaPh += curMarimbaFreq * invSr;
          beatMix += sinf(marimbaPh) * env * 0.38f;
        }

        float duck = speaking ? 0.42f : 1.0f;
        mix += beatMix * BEAT_VOLUME * duck;

        stepPos++;
        if (stepPos >= stepSamples) {
          stepPos = 0;
          stepIdx = (stepIdx + 1) & 15;
          kickPh = 0.0f;
          rimPh = 0.0f;
        }

        if (mix > 0.95f)  mix = 0.95f;
        if (mix < -0.95f) mix = -0.95f;
        pcmBuf[i] = (int16_t)(mix * 31000.0f);
      }

      size_t written = 0;
      i2s_channel_write(i2sTxChan, pcmBuf, sizeof(pcmBuf), &written, pdMS_TO_TICKS(60));
    } else {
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
    xTaskCreatePinnedToCore(audioTask, "afro_audio", 4096, nullptr, 2, nullptr, 0);
  }
}

// ===================== PARTICLES (NAIRA BILLS, JOLLOF STEAM, FIREWORKS) =====================
static constexpr int MAX_FX = 64;
FxParticle fx[MAX_FX];

void spawnFx(float x, float y, float vx, float vy, float life, float r, uint16_t col, uint8_t kind) {
  for (int i = 0; i < MAX_FX; i++) {
    if (fx[i].life <= 0.0f) {
      fx[i] = {x, y, vx, vy, life, life, r, col, kind};
      return;
    }
  }
}

void spawnNaijaFirework(float x, float y) {
  const uint16_t naijaCols[4] = {
    tft.color565(0, 195, 95),     // Naija Green
    tft.color565(255, 255, 255),  // Pure White
    tft.color565(255, 215, 65),   // Festive Gold
    tft.color565(0, 230, 120)     // Bright Emerald
  };
  for (int i = 0; i < 20; i++) {
    float ang = (i * 6.28318f) / 20.0f + random(-8, 9) * 0.01f;
    float spd = random(38, 95);
    spawnFx(x, y, cosf(ang) * spd, sinf(ang) * spd, random(55, 95) / 100.0f, 2.3f, naijaCols[i % 4], 0);
  }
}

void spawnNairaBill(float x, float y) {
  spawnFx(x, y, random(-22, 23), random(18, 42), 1.8f, 3.0f, tft.color565(0, 175, 85), 1);
}

void updateFx(float dt, float globalTime) {
  for (int i = 0; i < MAX_FX; i++) {
    if (fx[i].life > 0.0f) {
      fx[i].life -= dt;
      if (fx[i].kind == 1) {
        // Naira note fluttering down side-to-side!
        fx[i].x += (fx[i].vx + sinf(globalTime * 6.0f + i) * 28.0f) * dt;
        fx[i].y += fx[i].vy * dt;
        if (fx[i].y > GROUND_Y - 2) fx[i].life = 0.0f;
      } else if (fx[i].kind == 2) {
        // Rising Jollof aroma steam
        fx[i].x += sinf(globalTime * 4.0f + i) * 14.0f * dt;
        fx[i].y += fx[i].vy * dt;
      } else {
        // Fireworks sparks
        fx[i].x += fx[i].vx * dt;
        fx[i].y += fx[i].vy * dt;
        fx[i].vy += 75.0f * dt;
      }
    }
  }
}

void drawFx() {
  for (int i = 0; i < MAX_FX; i++) {
    if (fx[i].life > 0.0f) {
      if (fx[i].kind == 1) {
        // Crisp green Naira note rectangle with white center band
        int bx = (int)fx[i].x, by = (int)fx[i].y;
        canvas.fillRect(bx - 5, by - 3, 10, 6, tft.color565(0, 165, 82));
        canvas.drawRect(bx - 5, by - 3, 10, 6, tft.color565(225, 255, 235));
        canvas.fillRect(bx - 1, by - 2, 2, 4, tft.color565(255, 240, 150));
      } else if (fx[i].kind == 2) {
        float ratio = clampf(fx[i].life / fx[i].maxLife, 0.0f, 1.0f);
        canvas.drawCircle((int)fx[i].x, (int)fx[i].y, (int)(2 + (1.0f - ratio) * 5), tft.color565(210, 200, 190));
      } else {
        float ratio = clampf(fx[i].life / fx[i].maxLife, 0.0f, 1.0f);
        int r = (int)(fx[i].radius * ratio);
        if (r < 1) r = 1;
        canvas.fillCircle((int)fx[i].x, (int)fx[i].y, r, fx[i].color);
      }
    }
  }
}

// ===================== DRAWING HELPERS =====================
void drawCapsule(float x0, float y0, float x1, float y1, float r, uint16_t color) {
  float dx = x1 - x0;
  float dy = y1 - y0;
  float len = sqrtf(dx * dx + dy * dy);
  if (len < 0.5f) {
    canvas.fillCircle((int)x0, (int)y0, (int)r, color);
    return;
  }
  float nx = -dy / len * r;
  float ny =  dx / len * r;
  canvas.fillTriangle((int)(x0 + nx), (int)(y0 + ny), (int)(x0 - nx), (int)(y0 - ny), (int)(x1 - nx), (int)(y1 - ny), color);
  canvas.fillTriangle((int)(x0 + nx), (int)(y0 + ny), (int)(x1 - nx), (int)(y1 - ny), (int)(x1 + nx), (int)(y1 + ny), color);
  canvas.fillCircle((int)x0, (int)y0, (int)r, color);
  canvas.fillCircle((int)x1, (int)y1, (int)r, color);
}

// Swaying Lagos Palm Tree
void drawPalmTree(int px, int py, float globalTime, float phase) {
  float sway = sinf(globalTime * 1.8f + phase) * 5.0f;
  int topX = px + (int)(sway * 0.6f);
  int topY = py - 58;
  drawCapsule(px, py, px + sway * 0.3f, py - 30, 3.0f, tft.color565(82, 52, 34));
  drawCapsule(px + sway * 0.3f, py - 30, topX, topY, 2.2f, tft.color565(96, 62, 40));

  uint16_t leafCol = tft.color565(18, 118, 58);
  const float angles[5] = {-2.5f, -1.9f, -1.1f, -0.5f, 0.2f};
  for (int i = 0; i < 5; i++) {
    float a = angles[i] + sway * 0.02f;
    int lx = topX + (int)(cosf(a) * 24.0f);
    int ly = topY + (int)(sinf(a) * 18.0f) + 6;
    canvas.drawLine(topX, topY, lx, ly, leafCol);
    canvas.drawLine(topX, topY + 1, lx, ly + 2, leafCol);
  }
}

// Lagos Detty December Backdrop: Tropical Sunset/Night, Lekki-Ikoyi Bridge, Palm Trees & G-W-G Bunting
void drawLagosBackdrop(float globalTime) {
  // Warm tropical Lagos twilight gradient (deep violet-indigo -> warm sunset amber at horizon)
  for (int y = 0; y < GROUND_Y - 22; y += 6) {
    float v = (float)y / (float)(GROUND_Y - 22);
    uint8_t r = (uint8_t)(16 + v * 95);
    uint8_t g = (uint8_t)(14 + v * 46);
    uint8_t b = (uint8_t)(52 + v * 35);
    canvas.fillRect(0, y, SCREEN_W, 6, tft.color565(r, g, b));
  }

  // Twinkling Lagos night stars
  for (int i = 0; i < 14; i++) {
    int sx = (i * 43 + 11) % SCREEN_W;
    int sy = 22 + ((i * 19) % 62);
    if (((int)(globalTime * 3.0f + i)) % 3 != 0) {
      canvas.drawPixel(sx, sy, tft.color565(255, 240, 180));
    }
  }

  // Iconic Lekki-Ikoyi Cable-Stayed Bridge silhouette + glowing skyline!
  int waterY = GROUND_Y - 24;
  uint16_t bridgeCol = tft.color565(30, 26, 48);
  uint16_t cableCol  = tft.color565(255, 210, 95);
  // Central A-frame pylon
  canvas.fillTriangle(156, waterY, 160, waterY - 58, 164, waterY, bridgeCol);
  // Illuminated suspension cables
  for (int c = 1; c <= 5; c++) {
    canvas.drawLine(160, waterY - 52 + c * 5, 160 - c * 15, waterY, cableCol);
    canvas.drawLine(160, waterY - 52 + c * 5, 160 + c * 15, waterY, cableCol);
  }
  canvas.drawFastHLine(75, waterY, 170, tft.color565(255, 220, 100));

  // Lagos lagoon water shimmer
  canvas.fillRect(0, waterY, SCREEN_W, 24, tft.color565(18, 28, 56));
  for (int i = 0; i < 10; i++) {
    int wx = ((i * 37) + (int)(globalTime * 12.0f)) % SCREEN_W;
    int wy = waterY + 5 + (i % 3) * 6;
    canvas.drawFastHLine(wx, wy, 14, tft.color565(120, 110, 95));
  }

  // Swaying Palm Trees framing the street
  drawPalmTree(22,  GROUND_Y, globalTime, 0.0f);
  drawPalmTree(298, GROUND_Y, globalTime, 2.1f);

  // Nigerian Green-White-Green Christmas Bunting Flags across the top!
  uint16_t ngGreen = tft.color565(0, 155, 78);
  for (int i = 0; i < 16; i++) {
    int fx = i * 20;
    int sag = (int)(sinf((float)i / 15.0f * PI) * 8.0f);
    uint16_t col = (i % 3 == 1) ? TFT_WHITE : ngGreen;
    canvas.fillTriangle(fx + 2, 16 + sag, fx + 18, 16 + sag, fx + 10, 26 + sag, col);
  }

  // Lagos asphalt street + warm festive street glow
  canvas.fillRect(0, GROUND_Y, SCREEN_W, SUB_BAR_Y - GROUND_Y, tft.color565(34, 34, 44));
  canvas.drawFastHLine(0, GROUND_Y, SCREEN_W, tft.color565(255, 195, 75));
  for (int x = 10; x < SCREEN_W; x += 36) {
    canvas.fillRect(x, GROUND_Y + 9, 18, 2, tft.color565(235, 195, 65));
  }
}

// Iconic Yellow Lagos Danfo Minibus!
void drawDanfoBus(int bx, int by, float globalTime) {
  // Yellow body
  canvas.fillRoundRect(bx, by - 34, 72, 28, 4, tft.color565(255, 200, 25));
  // Iconic double black stripes
  canvas.fillRect(bx, by - 16, 72, 3, TFT_BLACK);
  canvas.fillRect(bx, by - 11, 72, 2, TFT_BLACK);
  // Windows
  canvas.fillRect(bx + 6,  by - 30, 16, 11, tft.color565(45, 65, 95));
  canvas.fillRect(bx + 26, by - 30, 18, 11, tft.color565(45, 65, 95));
  canvas.fillRect(bx + 48, by - 30, 18, 11, tft.color565(65, 95, 130));
  // Headlight beam
  canvas.fillTriangle(bx + 72, by - 14, bx + 105, by - 22, bx + 105, by - 4, tft.color565(255, 235, 140));
  canvas.fillCircle(bx + 71, by - 14, 2, TFT_WHITE);
  // Wheels
  canvas.fillCircle(bx + 16, by - 4, 6, TFT_BLACK);
  canvas.fillCircle(bx + 16, by - 4, 2, tft.color565(180, 180, 180));
  canvas.fillCircle(bx + 56, by - 4, 6, TFT_BLACK);
  canvas.fillCircle(bx + 56, by - 4, 2, tft.color565(180, 180, 180));
}

// Smoky Party Jollof Pot over glowing firewood!
void drawJollofPot(int px, int py, float globalTime) {
  // Firewood logs & flickering flames
  canvas.fillRect(px - 18, py - 4, 36, 4, tft.color565(98, 54, 28));
  int fh = 10 + (int)(sinf(globalTime * 18.0f) * 3.0f);
  canvas.fillTriangle(px - 12, py - 4, px - 4, py - 4 - fh, px + 4, py - 4, tft.color565(255, 85, 25));
  canvas.fillTriangle(px - 2,  py - 4, px + 6, py - 4 - fh, px + 14, py - 4, tft.color565(255, 190, 45));

  // Big black cast-iron party pot
  canvas.fillRoundRect(px - 18, py - 28, 36, 20, 6, tft.color565(35, 38, 46));
  canvas.drawFastHLine(px - 21, py - 27, 42, tft.color565(120, 125, 135));
  // Delicious orange-red Jollof rice peeking at top!
  canvas.fillEllipse(px, py - 28, 15, 4, tft.color565(235, 78, 28));
  canvas.fillCircle(px - 5, py - 29, 2, tft.color565(255, 140, 45));
  canvas.fillCircle(px + 6, py - 28, 2, tft.color565(255, 140, 45));
}

// Bouncing Street Afrobeats Speaker Stack
void drawSpeakerStack(int sx, int sy, float pulse) {
  int bump = (int)(pulse * 3.0f);
  canvas.fillRoundRect(sx - 16, sy - 54, 32, 54, 3, tft.color565(26, 28, 36));
  canvas.drawRoundRect(sx - 16, sy - 54, 32, 54, 3, tft.color565(0, 165, 82));
  // Top tweeter
  canvas.fillCircle(sx, sy - 41, 7 + bump / 2, tft.color565(55, 60, 72));
  canvas.fillCircle(sx, sy - 41, 3, tft.color565(255, 210, 65));
  // Bottom booming sub-woofer
  canvas.fillCircle(sx, sy - 17, 11 + bump, tft.color565(55, 60, 72));
  canvas.drawCircle(sx, sy - 17, 11 + bump, tft.color565(0, 215, 105));
  canvas.fillCircle(sx, sy - 17, 4, tft.color565(255, 210, 65));
}

// Green-White-Green Naija Christmas Tree
void drawNaijaTree(int tx, int ty, float globalTime) {
  canvas.fillRect(tx - 5, ty - 12, 10, 12, tft.color565(98, 56, 28));
  uint16_t ngGreen = tft.color565(0, 135, 68);
  uint16_t ltGreen = tft.color565(18, 172, 86);
  canvas.fillTriangle(tx - 30, ty - 10, tx, ty - 42, tx + 30, ty - 10, ngGreen);
  canvas.fillTriangle(tx - 24, ty - 30, tx, ty - 60, tx + 24, ty - 30, ltGreen);
  canvas.fillTriangle(tx - 16, ty - 48, tx, ty - 76, tx + 16, ty - 48, ngGreen);

  // Blinking White & Gold lights
  const int ox[6] = {-13, 10, -8, 12, -5, 6};
  const int oy[6] = {-18, -20, -34, -36, -50, -52};
  for (int i = 0; i < 6; i++) {
    bool on = (((int)(globalTime * 5.0f) + i) % 2 == 0);
    canvas.fillCircle(tx + ox[i], ty + oy[i], 2, on ? tft.color565(255, 230, 80) : TFT_WHITE);
  }
  // Golden Star
  int sy = ty - 80;
  canvas.fillTriangle(tx, sy - 7, tx - 5, sy + 3, tx + 5, sy + 3, tft.color565(255, 230, 70));
  canvas.fillTriangle(tx, sy + 7, tx - 5, sy - 3, tx + 5, sy - 3, tft.color565(255, 230, 70));
}

// Naija Stickman: isSister = false (Tunde in Green-White-Green Fila cap + shades)
//                 isSister = true  (Amaka in Gold/Crimson Gele headwrap!)
Vec2 drawNaijaStickman(const Pose& p, bool isSister, float globalTime) {
  const float torsoLen    = 25.0f;
  const float headRadius  = 7.8f;
  const float upperArmLen = 15.0f;
  const float forearmLen  = 14.0f;
  const float thighLen    = 18.0f;
  const float shinLen     = 17.0f;
  const float standHipY   = GROUND_Y - (thighLen + shinLen);
  const float f = p.facing;

  Vec2 hip = { p.x, standHipY - p.y };
  canvas.fillEllipse((int)hip.x, GROUND_Y + 2, 15, 3, tft.color565(18, 18, 26));

  Vec2 neck = { hip.x + f * sinf(p.torsoLean) * torsoLen, hip.y - cosf(p.torsoLean) * torsoLen };
  Vec2 shoulder = { hip.x + f * sinf(p.torsoLean) * (torsoLen - 3.0f), hip.y - cosf(p.torsoLean) * (torsoLen - 3.0f) };
  Vec2 head = { neck.x + f * sinf(p.torsoLean + p.headTilt) * (headRadius + 2.0f), neck.y - cosf(p.torsoLean + p.headTilt) * (headRadius + 2.0f) };

  Vec2 lElbow = { shoulder.x + f * sinf(p.lUpperArm) * upperArmLen, shoulder.y + cosf(p.lUpperArm) * upperArmLen };
  Vec2 lHand  = { lElbow.x   + f * sinf(p.lUpperArm + p.lForearm) * forearmLen, lElbow.y + cosf(p.lUpperArm + p.lForearm) * forearmLen };
  Vec2 rElbow = { shoulder.x + f * sinf(p.rUpperArm) * upperArmLen, shoulder.y + cosf(p.rUpperArm) * upperArmLen };
  Vec2 rHand  = { rElbow.x   + f * sinf(p.rUpperArm + p.rForearm) * forearmLen, rElbow.y + cosf(p.rUpperArm + p.rForearm) * forearmLen };

  Vec2 lKnee = { hip.x   + f * sinf(p.lThigh) * thighLen, hip.y   + cosf(p.lThigh) * thighLen };
  Vec2 lFoot = { lKnee.x + f * sinf(p.lThigh + p.lShin) * shinLen, lKnee.y + cosf(p.lThigh + p.lShin) * shinLen };
  Vec2 rKnee = { hip.x   + f * sinf(p.rThigh) * thighLen, hip.y   + cosf(p.rThigh) * thighLen };
  Vec2 rFoot = { rKnee.x + f * sinf(p.rThigh + p.rShin) * shinLen, rKnee.y + cosf(p.rThigh + p.rShin) * shinLen };

  uint16_t colBack  = isSister ? tft.color565(215, 165, 55) : tft.color565(180, 225, 195);
  uint16_t colFront = isSister ? tft.color565(255, 220, 85) : tft.color565(255, 255, 255);
  uint16_t ngGreen  = tft.color565(0, 175, 85);

  // Back limbs
  drawCapsule(hip.x, hip.y, lKnee.x, lKnee.y, 2.4f, colBack);
  drawCapsule(lKnee.x, lKnee.y, lFoot.x, lFoot.y, 2.1f, colBack);
  drawCapsule(shoulder.x, shoulder.y, lElbow.x, lElbow.y, 2.1f, colBack);
  drawCapsule(lElbow.x, lElbow.y, lHand.x, lHand.y, 1.9f, colBack);

  // Torso (Agbada green-white accent or Festive Ankara gold/red trim) & Head
  drawCapsule(hip.x, hip.y, neck.x, neck.y, 3.2f, isSister ? tft.color565(225, 45, 70) : ngGreen);
  canvas.fillCircle((int)head.x, (int)head.y, (int)headRadius, colFront);

  int hx = (int)head.x, hy = (int)head.y;
  if (!isSister) {
    // Tunde: Cool dark Detty December shades + Green-White-Green Fila Cap!
    canvas.fillRect(hx + (int)(f * 1) - 3, hy - 2, 7, 3, TFT_BLACK);
    canvas.fillRoundRect(hx - 8, hy - 12, 15, 6, 2, ngGreen);
    canvas.fillRect(hx - 6, hy - 9, 11, 2, TFT_WHITE);
  } else {
    // Amaka: Vibrant Gold & Crimson Gele (traditional Naija headwrap)!
    canvas.fillEllipse(hx - (int)(f * 2), hy - 8, 10, 6, tft.color565(235, 42, 68));
    canvas.drawEllipse(hx - (int)(f * 2), hy - 8, 9, 5, tft.color565(255, 215, 70));
    canvas.fillCircle(hx + (int)(f * 3), hy - 1, 1, TFT_BLACK);
  }

  // Front limbs
  drawCapsule(hip.x, hip.y, rKnee.x, rKnee.y, 2.6f, colFront);
  drawCapsule(rKnee.x, rKnee.y, rFoot.x, rFoot.y, 2.2f, colFront);
  drawCapsule(shoulder.x, shoulder.y, rElbow.x, rElbow.y, 2.2f, colFront);
  drawCapsule(rElbow.x, rElbow.y, rHand.x, rHand.y, 2.0f, colFront);

  return rHand;
}

// ===================== NAIJA DANCE & SCENE CHOREOGRAPHY =====================
const char* NAIJA_TITLES[NAIJA_COUNT] = {
  "DETTY DECEMBER - LAGOS",
  "SMOKY PARTY JOLLOF!",
  "ZANKU & AFROBEATS!",
  "OWAMBE - SPRAY AM!",
  "NAIJA BANGER FIREWORKS!",
  "MERRY CHRISTMAS NAIJA!"
};

const char* NAIJA_SUBTITLES[NAIJA_COUNT] = {
  "E choke! Detty December don land for Lagos!",
  "No Christmas complete without smoky Party Jollof!",
  "DJ turn up the Afrobeats! Gbe body eh!",
  "Oya spray am! Enjoyment full ground for Naija!",
  "Light up the bangers! Green, white, green in the sky!",
  "Compliments of the season! Merry Christmas Naija!"
};

const float NAIJA_DURATIONS[NAIJA_COUNT] = {
  6.4f,  // DETTY DEC (audio 5.81s)
  5.4f,  // JOLLOF    (audio 4.71s)
  5.8f,  // ZANKU     (audio 4.90s)
  5.0f,  // SPRAYING  (audio 3.88s)
  5.8f,  // BANGERS   (audio 5.11s)
  7.4f   // FINALE    (audio 6.66s)
};

NaijaScene currentScene = NAIJA_DETTY_DEC;
float sceneTime = 0.0f;
uint8_t fxMask = 0;

Pose dispTunde, dispAmaka;

static inline bool triggerOnce(uint8_t bit) {
  if (fxMask & (1u << bit)) return false;
  fxMask |= (1u << bit);
  return true;
}

void nextScene() {
  currentScene = (NaijaScene)((currentScene + 1) % NAIJA_COUNT);
  sceneTime = 0.0f;
  fxMask = 0;
  triggerVoiceover((int)currentScene);
}

// Iconic Zanku / Shaku Shaku Afrobeats Dance Pose!
Pose makeZankuPose(float x, float f, float t, float phase) {
  float b = t * 7.6f + phase; // Synced to ~112 BPM Afrobeats bounce!
  float s = sinf(b);
  float c = cosf(b * 2.0f);
  return {
    x + s * 8.0f,
    fabsf(c) * 8.0f,
    f,
    0.18f + s * 0.14f,
    -s * 0.18f,
    // Shaku Shaku crossed arms & rhythmic shoulder pump
    0.75f + s * 0.75f,  1.15f + c * 0.35f,
    1.15f - s * 0.75f,  1.15f - c * 0.35f,
    // Zanku high knee-kick legwork!
    -0.35f + fmaxf(0.0f,  s) * 1.15f, -0.35f - fmaxf(0.0f,  s) * 0.85f,
     0.35f + fmaxf(0.0f, -s) * 1.15f, -0.35f - fmaxf(0.0f, -s) * 0.85f
  };
}

void drawNaijaHUD() {
  // Festive Nigerian Green bottom subtitle bar
  canvas.fillRect(0, SUB_BAR_Y, SCREEN_W, SCREEN_H - SUB_BAR_Y, tft.color565(0, 56, 32));
  canvas.drawFastHLine(0, SUB_BAR_Y, SCREEN_W, tft.color565(255, 220, 75));

  // Top title pill
  const char* title = NAIJA_TITLES[currentScene];
  int tw = (int)strlen(title) * 6;
  canvas.fillRoundRect((SCREEN_W - tw) / 2 - 8, 2, tw + 16, 13, 4, tft.color565(0, 68, 36));
  canvas.setTextSize(1);
  canvas.setTextColor(tft.color565(255, 240, 175));
  canvas.setCursor((SCREEN_W - tw) / 2, 5);
  canvas.print(title);

#if SHOW_SUBTITLES
  const char* sub = NAIJA_SUBTITLES[currentScene];
  int sw = (int)strlen(sub) * 6;
  int sx = (SCREEN_W - sw) / 2;
  if (sx < 4) sx = 4;
  canvas.setTextColor(TFT_WHITE);
  canvas.setCursor(sx, SUB_BAR_Y + 10);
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

  dispTunde = makeZankuPose(110.0f, 1.0f, 0.0f, 0.0f);
  dispAmaka = makeZankuPose(210.0f, -1.0f, 0.0f, 1.2f);

  initAudioI2S();
  triggerVoiceover((int)currentScene);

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
    nextScene();
  }
  lastBtnState = btn;

  sceneTime += dt;
  if (sceneTime >= NAIJA_DURATIONS[currentScene]) {
    nextScene();
  }

  beatPulse = fmaxf(0.0f, beatPulse - dt * 6.5f);
  updateFx(dt, globalTime);

  Pose tgtTunde = makeZankuPose(115.0f, 1.0f, globalTime, 0.0f);
  Pose tgtAmaka = makeZankuPose(205.0f, -1.0f, globalTime, 1.5f);
  bool showDanfo = false;
  int danfoX = -80;
  bool showJollof = false;
  bool showSpeakers = false;
  bool showTree = false;

  // ==================== 6 NAIJA SCENES ====================
  if (currentScene == NAIJA_DETTY_DEC) {
    showDanfo = true;
    showTree = true;
    float u = sceneTime / NAIJA_DURATIONS[NAIJA_DETTY_DEC];
    danfoX = (int)lerpf(-85.0f, 340.0f, u);
    tgtTunde = makeZankuPose(102.0f, 1.0f, globalTime, 0.0f);
    tgtAmaka = makeZankuPose(182.0f, -1.0f, globalTime, 1.2f);
  } else if (currentScene == NAIJA_JOLLOF) {
    showJollof = true;
    // Both gather around the smoky Party Jollof pot, stirring & vibing!
    float stir = sinf(globalTime * 6.0f);
    tgtTunde = { 114.0f, 0.0f, 1.0f, 0.24f, 0.08f, 0.4f, 0.8f, 1.15f + stir * 0.35f, 0.55f, -0.25f, -0.1f, 0.25f, -0.1f };
    tgtAmaka = { 206.0f, 0.0f, -1.0f, 0.20f, 0.05f, 0.3f, 0.7f, 1.10f - stir * 0.35f, 0.65f, -0.25f, -0.1f, 0.25f, -0.1f };
    if (random(0, 100) < 35) {
      spawnFx(160 + random(-10, 11), GROUND_Y - 32, 0, -24, 1.1f, 3.0f, TFT_WHITE, 2);
    }
  } else if (currentScene == NAIJA_ZANKU) {
    showSpeakers = true;
    // Full-energy Zanku & Shaku Shaku Afrobeats dance floor!
    tgtTunde = makeZankuPose(118.0f, 1.0f, globalTime, 0.0f);
    tgtAmaka = makeZankuPose(202.0f, -1.0f, globalTime, 1.57f);
  } else if (currentScene == NAIJA_SPRAYING) {
    showSpeakers = true;
    // Amaka dances center stage while Tunde sprays crisp green Naira bills!
    float sprayArm = sinf(globalTime * 11.0f) * 0.4f;
    tgtTunde = { 102.0f, 0.0f, 1.0f, 0.14f, 0.0f, 0.6f, 0.9f, 1.85f + sprayArm, 0.35f, -0.22f, -0.08f, 0.28f, -0.12f };
    tgtAmaka = makeZankuPose(188.0f, -1.0f, globalTime, 0.0f);
    if (random(0, 100) < 38) {
      spawnNairaBill(160.0f + random(-25, 35), 95.0f + random(-10, 15));
    }
  } else if (currentScene == NAIJA_BANGERS) {
    showTree = true;
    // Jumping & cheering as Green-White-Green fireworks light up Lagos!
    float hop1 = fabsf(sinf(globalTime * 6.5f)) * 14.0f;
    float hop2 = fabsf(cosf(globalTime * 6.5f)) * 14.0f;
    tgtTunde = { 96.0f,  hop1, 1.0f, -0.06f, -0.25f, -2.3f, 0.25f, 2.3f, 0.25f, -0.22f, -0.15f, 0.22f, -0.15f };
    tgtAmaka = { 176.0f, hop2, -1.0f, -0.06f, -0.25f, -2.3f, 0.25f, 2.3f, 0.25f, -0.22f, -0.15f, 0.22f, -0.15f };

    if (sceneTime > 0.4f && triggerOnce(0)) spawnNaijaFirework(85,  64);
    if (sceneTime > 1.5f && triggerOnce(1)) spawnNaijaFirework(230, 56);
    if (sceneTime > 2.8f && triggerOnce(2)) spawnNaijaFirework(158, 50);
    if (sceneTime > 4.0f && triggerOnce(3)) spawnNaijaFirework(110, 68);
    if (sceneTime > 4.9f && triggerOnce(4)) spawnNaijaFirework(215, 62);
  } else if (currentScene == NAIJA_FINALE) {
    showTree = true;
    showSpeakers = true;
    tgtTunde = makeZankuPose(108.0f, 1.0f, globalTime, 0.0f);
    tgtAmaka = makeZankuPose(182.0f, -1.0f, globalTime, 1.4f);

    if (sceneTime > 0.6f && triggerOnce(0)) spawnNaijaFirework(95,  60);
    if (sceneTime > 2.2f && triggerOnce(1)) spawnNaijaFirework(220, 56);
    if (sceneTime > 4.0f && triggerOnce(2)) spawnNaijaFirework(155, 52);
    if (sceneTime > 5.6f && triggerOnce(3)) spawnNaijaFirework(125, 66);
  }

  float blend = clampf(dt * 14.0f, 0.0f, 1.0f);
  dispTunde = lerpPose(dispTunde, tgtTunde, blend);
  dispAmaka = lerpPose(dispAmaka, tgtAmaka, blend);

  // ==================== RENDER FRAME ====================
  drawLagosBackdrop(globalTime);

  if (showDanfo)    drawDanfoBus(danfoX, GROUND_Y - 2, globalTime);
  if (showTree)     drawNaijaTree(258, GROUND_Y + 2, globalTime);
  if (showSpeakers) drawSpeakerStack(48, GROUND_Y + 2, beatPulse);
  if (showJollof)   drawJollofPot(160, GROUND_Y + 2, globalTime);

  drawNaijaStickman(dispTunde, false, globalTime);
  drawNaijaStickman(dispAmaka, true,  globalTime);

  drawFx();

  if (currentScene == NAIJA_FINALE && sceneTime > 0.8f) {
    canvas.fillRoundRect(30, 32, 260, 28, 7, tft.color565(0, 120, 60));
    canvas.drawRoundRect(30, 32, 260, 28, 7, tft.color565(255, 225, 85));
    canvas.setTextSize(2);
    canvas.setTextColor(TFT_WHITE);
    canvas.setCursor(40, 39);
    canvas.print("MERRY XMAS NAIJA!");
  }

  drawNaijaHUD();
  canvas.pushSprite(0, 0);
}
