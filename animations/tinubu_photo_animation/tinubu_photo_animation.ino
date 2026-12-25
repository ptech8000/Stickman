/*
 * ESP32-S3 + 2.0" ST7789 (240x320) SPI TFT — REAL PHOTO ANIMATION (FULL 9-PART SHOW!)
 * "President Bola Ahmed Tinubu — Merry Christmas & Party Jollof Special"
 *
 * Full 9-Part Animated Christmas Show (Real Photo + Zero Stickmen):
 *  Parts 0-4: Real 160x200 RGB565 Talking Portrait with live audio-driven jaw lip-sync,
 *             seamless real-skin blinking, waving Nigerian flag, steaming Jollof pot & tree
 *  Part 5:    THE GREAT JOLLOF CONVOY — Danfo buses carrying steaming Jollof coolers to NASS!
 *  Part 6:    THE GRAND BANQUET — Smoky Jollof, chicken laps & dodo + "APPROVED BY THE HOUSE!"
 *  Part 7:    OWAMBE VICTORY DANCE — Real cropped smiling photo head on a dancing Agbada body
 *             with thumping speakers & raining green Naira notes!
 *  Part 8:    ABUJA FIREWORKS FINALE — Green-White-Green fireworks over the National Assembly!
 *
 * Audio (MAX98357A I2S on Core 0):
 *  - Parts 0-4: Nigerian English voiceover (en-NG-AbeoNeural) + soft Christmas chime underscore
 *  - Parts 5-8: Live synthesized Afrobeats Owambe groove!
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
#include "tinubu_photo_data.h"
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
#define CHIME_VOLUME   0.16f // Soft chime during speech
#define BEAT_VOLUME    0.34f // Afrobeats groove during post-speech scenes

#define TFT_SPI_MODE   0
#define TFT_INVERT     true
#define TFT_RGB_ORDER  false
#define SHOW_SUBTITLES 1
// ==============================================================

static constexpr int SCREEN_W  = 320;
static constexpr int SCREEN_H  = 240;
static constexpr int BANNER_Y  = 200;
static constexpr int TOTAL_PARTS = 9; // 5 speech parts + 4 bonus scenes!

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
  uint8_t kind; // 0 = firework/sparkle, 1 = green Naira note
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

static inline float smoothstep(float t) {
  t = clampf(t, 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

// ===================== LIVE I2S VOICEOVER + AFROBEATS GROOVE (CORE 0) =====================
static i2s_chan_handle_t i2sTxChan = nullptr;
static volatile int requestedClip = -1;
static volatile bool stopCurrentClip = false;
static volatile bool partyBeatMode = false; // false = chime underscore, true = Afrobeats groove!
static volatile float liveVoiceAmp = 0.0f;
static volatile float beatPulse = 0.0f;
static uint32_t audioRng = 0xCAFEBABE;

static inline float fastNoise() {
  audioRng = audioRng * 1664525u + 1013904223u;
  return ((int32_t)(audioRng >> 16) / 32768.0f) - 1.0f;
}

static const ChimeNote CHIME_NOTES[] = {
  {392.0f, 2}, {523.2f, 2}, {523.2f, 1}, {587.3f, 1}, {523.2f, 1}, {493.9f, 1},
  {440.0f, 2}, {440.0f, 2}, {440.0f, 2}, {587.3f, 2}, {587.3f, 1}, {659.2f, 1},
  {587.3f, 1}, {523.2f, 1}, {493.9f, 2}, {392.0f, 2}, {392.0f, 2}, {659.2f, 2},
  {659.2f, 1}, {698.5f, 1}, {659.2f, 1}, {587.3f, 1}, {523.2f, 2}, {440.0f, 2},
  {392.0f, 1}, {392.0f, 1}, {440.0f, 2}, {587.3f, 2}, {493.9f, 2}, {523.2f, 4}
};
static constexpr int CHIME_LEN = sizeof(CHIME_NOTES) / sizeof(CHIME_NOTES[0]);

// Afrobeats 16-step pattern for the 4 post-speech scenes
static const uint8_t KICK_PAT[16]   = {1,0,0,1, 0,0,1,0, 1,0,0,1, 0,0,1,0};
static const uint8_t RIM_PAT[16]    = {0,0,0,1, 0,0,1,0, 0,0,0,1, 0,1,0,0};
static const float   MARIMBA_F[16]  = {
  261.6f, 0, 329.6f, 392.0f, 0, 329.6f, 293.7f, 0,
  349.2f, 0, 392.0f, 440.0f, 0, 392.0f, 329.6f, 0
};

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
  if (clipIndex < 0 || clipIndex >= VOICE_CLIP_COUNT) {
    stopCurrentClip = true;
    requestedClip = -1;
    return;
  }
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

  const uint32_t stepSamples = (uint32_t)(VOICE_SAMPLE_RATE * 0.132f);
  uint32_t stepPos = 0;
  int stepIdx = 0;
  float kickPh = 0.0f, rimPh = 0.0f, marPh = 0.0f;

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
      bool party = partyBeatMode;

      for (int i = 0; i < 256; i++) {
        float mix = 0.0f;
        if (activeClip >= 0 && activeClip < VOICE_CLIP_COUNT) {
          if (clipPos < VOICE_CLIP_LENS[activeClip]) {
            float v = (decodeMuLaw(VOICE_CLIPS[activeClip][clipPos++]) / 32768.0f);
            sumAbs += fabsf(v);
            mix += v * VOICE_VOLUME;
            speaking = true;
          } else {
            activeClip = -1;
          }
        }

        if (!party) {
          const ChimeNote& n = CHIME_NOTES[noteIdx];
          uint32_t noteLen = n.beats * samplesPerUnit;
          float t = (float)noteSamplePos / (float)noteLen;
          float env = (t < 0.03f) ? (t / 0.03f) : expf(-t * 4.0f);
          ph1 += n.freq * invSr;
          ph2 += (n.freq * 2.0f) * invSr;
          if (ph1 > 6.2831853f) ph1 -= 6.2831853f;
          if (ph2 > 6.2831853f) ph2 -= 6.2831853f;
          float chime = (sinf(ph1) * 0.75f + sinf(ph2) * 0.25f) * env;
          mix += chime * CHIME_VOLUME * (speaking ? 0.40f : 1.0f);
          noteSamplePos++;
          if (noteSamplePos >= noteLen) {
            noteSamplePos = 0;
            noteIdx = (noteIdx + 1) % CHIME_LEN;
          }
        } else {
          // Live Afrobeats Owambe groove!
          float st = (float)stepPos / (float)stepSamples;
          float bm = 0.0f;
          if (KICK_PAT[stepIdx]) {
            float env = expf(-st * 7.0f);
            kickPh += lerpf(118.0f, 48.0f, st) * invSr;
            bm += sinf(kickPh) * env * 0.85f;
            if (stepPos < 400) beatPulse = 1.0f;
          }
          if (RIM_PAT[stepIdx]) {
            float env = expf(-st * 16.0f);
            rimPh += 720.0f * invSr;
            bm += (sinf(rimPh) * 0.5f + fastNoise() * 0.35f) * env * 0.42f;
          }
          bm += fastNoise() * expf(-st * 22.0f) * ((stepIdx % 2 == 0) ? 0.14f : 0.07f);
          if (MARIMBA_F[stepIdx] > 1.0f) {
            marPh += MARIMBA_F[stepIdx] * invSr;
            bm += sinf(marPh) * expf(-st * 5.2f) * 0.40f;
          }
          mix += bm * BEAT_VOLUME;
          stepPos++;
          if (stepPos >= stepSamples) {
            stepPos = 0;
            stepIdx = (stepIdx + 1) & 15;
            kickPh = rimPh = 0.0f;
          }
        }

        if (mix > 0.95f)  mix = 0.95f;
        if (mix < -0.95f) mix = -0.95f;
        pcmBuf[i] = (int16_t)(mix * 31000.0f);
      }

      liveVoiceAmp = clampf((sumAbs / 256.0f) * 4.8f, 0.0f, 1.0f);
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
    xTaskCreatePinnedToCore(audioTask, "photo_audio", 4096, nullptr, 2, nullptr, 0);
  }
}

// ===================== PARTICLES (FIREWORKS & NAIRA NOTES) =====================
static constexpr int MAX_SPARKS = 56;
Spark sparks[MAX_SPARKS];

void spawnSpark(float x, float y, float vx, float vy, float life, uint16_t col, uint8_t kind = 0) {
  for (int i = 0; i < MAX_SPARKS; i++) {
    if (sparks[i].life <= 0.0f) {
      sparks[i] = {x, y, vx, vy, life, life, col, kind};
      return;
    }
  }
}

void spawnFirework(float x, float y) {
  const uint16_t cols[4] = {
    tft.color565(0, 205, 95),
    tft.color565(255, 255, 255),
    tft.color565(255, 220, 75),
    tft.color565(40, 235, 130)
  };
  for (int i = 0; i < 18; i++) {
    float ang = (i * 6.28318f) / 18.0f;
    float spd = random(28, 78);
    spawnSpark(x, y, cosf(ang) * spd, sinf(ang) * spd, random(50, 95) / 100.0f, cols[i % 4], 0);
  }
}

void updateSparks(float dt, float globalTime) {
  for (int i = 0; i < MAX_SPARKS; i++) {
    if (sparks[i].life > 0.0f) {
      sparks[i].life -= dt;
      if (sparks[i].kind == 1) {
        sparks[i].x += (sparks[i].vx + sinf(globalTime * 6.0f + i) * 24.0f) * dt;
        sparks[i].y += sparks[i].vy * dt;
        if (sparks[i].y > BANNER_Y - 4) sparks[i].life = 0.0f;
      } else {
        sparks[i].x += sparks[i].vx * dt;
        sparks[i].y += sparks[i].vy * dt;
        sparks[i].vy += 52.0f * dt;
      }
    }
  }
}

void drawSparks() {
  for (int i = 0; i < MAX_SPARKS; i++) {
    if (sparks[i].life > 0.0f) {
      if (sparks[i].kind == 1) {
        int bx = (int)sparks[i].x, by = (int)sparks[i].y;
        canvas.fillRect(bx - 5, by - 3, 10, 6, tft.color565(0, 168, 82));
        canvas.drawRect(bx - 5, by - 3, 10, 6, tft.color565(225, 255, 235));
        canvas.fillRect(bx - 1, by - 2, 2, 4, tft.color565(255, 235, 130));
      } else {
        float r = clampf(sparks[i].life / sparks[i].maxLife, 0.0f, 1.0f);
        canvas.fillCircle((int)sparks[i].x, (int)sparks[i].y, (r > 0.45f) ? 2 : 1, sparks[i].color);
      }
    }
  }
}

// ===================== REAL PHOTO ANIMATOR (PARTS 0-4) =====================
void drawAnimatedRealPortrait(int px, int py, float mouthOpen, bool blinking) {
  canvas.setSwapBytes(true);
  canvas.pushImage(px, py, PHOTO_W, PHOTO_H, TINUBU_PHOTO);
  canvas.setSwapBytes(false);

  int shift = (int)roundf(mouthOpen * 6.5f);
  if (shift >= 1) {
    canvas.fillEllipse(px + 79, py + 104 + shift / 2, 14, shift / 2 + 2, tft.color565(36, 12, 14));
    canvas.fillRect(px + 70, py + 102, 18, 2, tft.color565(220, 210, 200));

    for (int sy = 124; sy >= 104; sy--) {
      float normY = (float)(sy - 104) / 20.0f;
      int halfW = (int)lerpf(19.0f, 12.0f, normY);
      int xStart = 79 - halfW;
      int xEnd   = 79 + halfW;
      int dy = py + sy + shift;
      if (dy >= 0 && dy < BANNER_Y) {
        const uint16_t* srcRow = &TINUBU_PHOTO[sy * PHOTO_W];
        for (int sx = xStart; sx <= xEnd; sx++) {
          canvas.drawPixel(px + sx, dy, srcRow[sx]);
        }
      }
    }
  }

  if (blinking) {
    for (int dy = 69; dy <= 74; dy++) {
      const uint16_t* lidRow = &TINUBU_PHOTO[66 * PHOTO_W];
      for (int sx = 57; sx <= 68; sx++)  canvas.drawPixel(px + sx, py + dy, lidRow[sx]);
      for (int sx = 90; sx <= 101; sx++) canvas.drawPixel(px + sx, py + dy, lidRow[sx]);
    }
    canvas.drawFastHLine(px + 58, py + 72, 10, tft.color565(45, 25, 18));
    canvas.drawFastHLine(px + 91, py + 72, 10, tft.color565(45, 25, 18));
  }
}

void drawFestiveSidePanels(float globalTime) {
  for (int y = 0; y < BANNER_Y; y += 5) {
    float v = (float)y / (float)BANNER_Y;
    uint16_t col = tft.color565((uint8_t)(6 + v * 10), (uint8_t)(30 + v * 34), (uint8_t)(24 + v * 22));
    canvas.fillRect(0,   y, 80, 5, col);
    canvas.fillRect(240, y, 80, 5, col);
  }

  // Left: Waving Nigerian Flag
  int poleX = 14, topY = 30;
  canvas.fillRect(poleX - 2, topY, 3, BANNER_Y - topY, tft.color565(225, 185, 65));
  canvas.fillCircle(poleX - 1, topY - 2, 3, tft.color565(255, 225, 95));
  uint16_t ngGreen = tft.color565(0, 152, 74);
  for (int x = 0; x < 51; x += 2) {
    float wave = sinf(globalTime * 4.0f - x * 0.14f) * (2.5f * ((float)x / 51.0f));
    uint16_t col = (x < 17 || x >= 34) ? ngGreen : TFT_WHITE;
    canvas.fillRect(poleX + 1 + x, topY + 6 + (int)wave, 2, 36, col);
  }

  // Steaming Party Jollof Pot below flag
  int jx = 40, jy = BANNER_Y - 12;
  canvas.fillRoundRect(jx - 16, jy - 16, 32, 16, 5, tft.color565(34, 36, 44));
  canvas.drawFastHLine(jx - 19, jy - 15, 38, tft.color565(150, 155, 165));
  canvas.fillEllipse(jx, jy - 16, 13, 4, tft.color565(235, 78, 25));
  canvas.fillCircle(jx - 4, jy - 17, 2, tft.color565(255, 155, 45));
  canvas.fillCircle(jx + 5, jy - 16, 2, tft.color565(255, 155, 45));
  for (int s = 0; s < 3; s++) {
    float st = fmodf(globalTime * 0.9f + s * 0.33f, 1.0f);
    int smx = jx - 6 + s * 6 + (int)(sinf(st * 6.0f) * 3.0f);
    int smy = jy - 22 - (int)(st * 22.0f);
    canvas.drawCircle(smx, smy, 2, tft.color565(200, 220, 210));
  }

  // Right: Twinkling Christmas Tree
  int tx = 280, ty = BANNER_Y - 2;
  uint16_t pDark  = tft.color565(12, 92, 46);
  uint16_t pLight = tft.color565(22, 132, 64);
  canvas.fillTriangle(tx - 32, ty,      tx, ty - 46, tx + 32, ty,      pDark);
  canvas.fillTriangle(tx - 26, ty - 26, tx, ty - 68, tx + 26, ty - 26, pLight);
  canvas.fillTriangle(tx - 18, ty - 48, tx, ty - 88, tx + 18, ty - 48, pDark);
  const int ox[6] = {-12, 10, -8, 12, -6, 6};
  const int oy[6] = {-14, -18, -36, -38, -56, -58};
  for (int i = 0; i < 6; i++) {
    bool lit = (((int)(globalTime * 4.0f) + i) % 2 == 0);
    uint16_t c = (i % 2 == 0)
      ? (lit ? tft.color565(255, 225, 75) : tft.color565(175, 135, 45))
      : (lit ? tft.color565(245, 55, 65)  : tft.color565(160, 35, 45));
    canvas.fillCircle(tx + ox[i], ty + oy[i], 3, c);
  }
  int sy = ty - 92;
  canvas.fillTriangle(tx, sy - 7, tx - 5, sy + 3, tx + 5, sy + 3, tft.color565(255, 235, 85));
  canvas.fillTriangle(tx, sy + 7, tx - 5, sy - 3, tx + 5, sy - 3, tft.color565(255, 235, 85));

  for (int i = 0; i < 10; i++) {
    int sx = (i < 5) ? (8 + (i * 15)) : (246 + ((i - 5) * 15));
    int sy2 = ((int)(globalTime * 22.0f + i * 37)) % (BANNER_Y - 10);
    canvas.fillCircle(sx, sy2, 1, tft.color565(255, 235, 145));
  }
}

// ===================== BONUS SCENE 6: GREAT JOLLOF CONVOY TO NASS =====================
void drawNationalAssemblyDome(int cx, int baseY, float globalTime, bool nightMode) {
  uint16_t domeCol = nightMode ? tft.color565(215, 225, 235) : tft.color565(240, 244, 248);
  uint16_t wingCol = nightMode ? tft.color565(165, 178, 195) : tft.color565(200, 212, 225);
  uint16_t winCol  = tft.color565(255, 218, 95);

  // Iconic Abuja National Assembly Dome + Twin Chambers
  canvas.fillEllipse(cx, baseY - 38, 34, 34, domeCol);
  canvas.fillRect(cx - 86, baseY - 36, 172, 36, wingCol);
  canvas.fillRect(cx - 38, baseY - 40, 76, 40, domeCol);
  // Warm glowing illuminated columns/windows
  for (int i = -72; i <= 72; i += 14) {
    canvas.fillRect(cx + i - 3, baseY - 26, 6, 16, winCol);
  }
  // Nigerian flag atop the National Assembly Dome
  canvas.drawFastVLine(cx, baseY - 84, 16, tft.color565(245, 215, 80));
  int fw = (int)(sinf(globalTime * 5.0f) * 2.0f);
  canvas.fillRect(cx + 1,  baseY - 84, 5, 8, tft.color565(0, 155, 75));
  canvas.fillRect(cx + 6,  baseY - 84 + fw / 2, 5, 8, TFT_WHITE);
  canvas.fillRect(cx + 11, baseY - 84 + fw, 5, 8, tft.color565(0, 155, 75));
}

void drawJollofDanfo(int bx, int by, float globalTime) {
  // Giant steaming Jollof cooler strapped on roof!
  canvas.fillRoundRect(bx + 14, by - 52, 42, 18, 4, tft.color565(225, 42, 42));
  canvas.fillRect(bx + 12, by - 54, 46, 4, TFT_WHITE);
  canvas.setTextSize(1);
  canvas.setTextColor(TFT_WHITE);
  canvas.setCursor(bx + 17, by - 46);
  canvas.print("JOLLOF");
  // Rising aroma steam from cooler
  for (int s = 0; s < 3; s++) {
    float st = fmodf(globalTime * 1.4f + s * 0.33f, 1.0f);
    canvas.drawCircle(bx + 22 + s * 12, by - 56 - (int)(st * 16), 2, tft.color565(230, 235, 240));
  }

  // Yellow Danfo Bus body + double black stripes
  canvas.fillRoundRect(bx, by - 34, 72, 28, 4, tft.color565(255, 200, 25));
  canvas.fillRect(bx, by - 16, 72, 3, TFT_BLACK);
  canvas.fillRect(bx, by - 11, 72, 2, TFT_BLACK);
  canvas.fillRect(bx + 8,  by - 30, 16, 11, tft.color565(45, 70, 105));
  canvas.fillRect(bx + 28, by - 30, 16, 11, tft.color565(45, 70, 105));
  canvas.fillRect(bx + 48, by - 30, 18, 11, tft.color565(65, 95, 130));
  // Headlight beam
  canvas.fillTriangle(bx + 72, by - 14, bx + 104, by - 22, bx + 104, by - 4, tft.color565(255, 235, 140));
  // Wheels
  canvas.fillCircle(bx + 16, by - 4, 6, TFT_BLACK);
  canvas.fillCircle(bx + 16, by - 4, 2, tft.color565(180, 180, 180));
  canvas.fillCircle(bx + 56, by - 4, 6, TFT_BLACK);
  canvas.fillCircle(bx + 56, by - 4, 2, tft.color565(180, 180, 180));
}

void drawSceneConvoy(float t, float globalTime) {
  for (int y = 0; y < 156; y += 6) {
    float v = (float)y / 156.0f;
    canvas.fillRect(0, y, SCREEN_W, 6, tft.color565((uint8_t)(18 + v * 75), (uint8_t)(24 + v * 48), (uint8_t)(62 + v * 35)));
  }
  drawNationalAssemblyDome(160, 156, globalTime, false);
  // Road
  canvas.fillRect(0, 156, SCREEN_W, BANNER_Y - 156, tft.color565(40, 42, 52));
  for (int x = 10; x < SCREEN_W; x += 36) {
    canvas.fillRect(x, 176, 18, 2, tft.color565(245, 205, 65));
  }

  // Two Jollof Danfo buses rolling in!
  float u = t / 5.5f;
  int b1 = (int)lerpf(-80.0f, 235.0f, u);
  int b2 = (int)lerpf(-200.0f, 115.0f, u);
  drawJollofDanfo(b1, 192, globalTime);
  drawJollofDanfo(b2, 192, globalTime);
}

// ===================== BONUS SCENE 7: GRAND JOLLOF BANQUET =====================
void drawJollofPlate(int cx, int cy, float bounce) {
  int y = cy - (int)(bounce * 5.0f);
  // White banquet plate
  canvas.fillEllipse(cx, y, 36, 12, TFT_WHITE);
  canvas.drawEllipse(cx, y, 36, 12, tft.color565(180, 190, 200));
  // Mound of smoky orange-red Party Jollof!
  canvas.fillEllipse(cx, y - 4, 28, 10, tft.color565(225, 68, 22));
  canvas.fillEllipse(cx, y - 8, 22, 8,  tft.color565(245, 92, 28));
  // Golden fried dodo (plantain slices)
  canvas.fillEllipse(cx - 16, y - 4, 6, 3, tft.color565(255, 195, 50));
  canvas.fillEllipse(cx - 10, y - 1, 6, 3, tft.color565(245, 175, 40));
  // Big roasted Chicken Lap!
  canvas.fillEllipse(cx + 10, y - 9, 12, 6, tft.color565(155, 72, 26));
  canvas.fillRect(cx + 18, y - 11, 9, 3, tft.color565(245, 240, 220));
  canvas.fillCircle(cx + 27, y - 10, 2, tft.color565(245, 240, 220));
}

void drawSceneBanquet(float t, float globalTime, float pulse) {
  for (int y = 0; y < 126; y += 6) {
    canvas.fillRect(0, y, SCREEN_W, 6, tft.color565(16, 48 + y / 4, 34));
  }
  // Festive bunting
  for (int i = 0; i < 16; i++) {
    uint16_t c = (i % 3 == 1) ? TFT_WHITE : tft.color565(0, 165, 82);
    canvas.fillTriangle(i * 20 + 2, 6, i * 20 + 18, 6, i * 20 + 10, 18, c);
  }
  // Banquet Table (Green-White-Green cloth!)
  canvas.fillRect(0, 118, SCREEN_W, BANNER_Y - 118, tft.color565(0, 125, 62));
  canvas.fillRect(0, 118, SCREEN_W, 8, TFT_WHITE);
  canvas.drawFastHLine(0, 126, SCREEN_W, tft.color565(255, 215, 70));

  // 3 Bouncing Plates of Party Jollof, Chicken & Dodo!
  drawJollofPlate(64,  156, pulse);
  drawJollofPlate(160, 162, pulse);
  drawJollofPlate(256, 156, pulse);

  // Rising steam across the banquet
  for (int i = 0; i < 6; i++) {
    float st = fmodf(globalTime * 0.9f + i * 0.17f, 1.0f);
    int sx = 54 + i * 42 + (int)(sinf(st * 6.0f) * 4.0f);
    int sy = 136 - (int)(st * 34.0f);
    canvas.drawCircle(sx, sy, 3, tft.color565(215, 230, 220));
  }

  // "APPROVED BY THE HOUSE!" official golden stamp slams down at t > 2.2s!
  if (t > 2.2f) {
    canvas.fillRoundRect(34, 42, 252, 42, 8, tft.color565(0, 95, 48));
    canvas.drawRoundRect(34, 42, 252, 42, 8, tft.color565(255, 225, 75));
    canvas.drawRoundRect(36, 44, 248, 38, 6, tft.color565(255, 225, 75));
    canvas.setTextSize(2);
    canvas.setTextColor(tft.color565(255, 245, 175));
    canvas.setCursor(46, 55);
    canvas.print("APPROVED BY NASS!");
  }
}

// ===================== BONUS SCENE 8: REAL-PHOTO-HEAD OWAMBE VICTORY DANCE =====================
// Crops the REAL smiling head from TINUBU_PHOTO (oval mask, 0.68x scale) onto a dancing Agbada body!
void drawRealHeadOval(int cx, int cy) {
  const int rx = 29;
  const int ry = 42;
  const float rx2 = (float)(rx * rx);
  const float ry2 = (float)(ry * ry);

  for (int dy = -ry; dy <= ry; dy++) {
    int py = cy + dy;
    if (py < 0 || py >= BANNER_Y) continue;
    int srcY = 66 + (int)(dy * 1.46f);
    if (srcY < 0 || srcY >= PHOTO_H) continue;
    const uint16_t* row = &TINUBU_PHOTO[srcY * PHOTO_W];
    float ny2 = (dy * dy) / ry2;
    for (int dx = -rx; dx <= rx; dx++) {
      if ((dx * dx) / rx2 + ny2 <= 1.0f) {
        int px = cx + dx;
        if (px >= 0 && px < SCREEN_W) {
          int srcX = 79 + (int)(dx * 1.46f);
          if (srcX >= 0 && srcX < PHOTO_W) {
            canvas.drawPixel(px, py, row[srcX]);
          }
        }
      }
    }
  }
}

void drawSpeakerBox(int sx, int sy, float pulse) {
  int b = (int)(pulse * 3.0f);
  canvas.fillRoundRect(sx - 18, sy - 64, 36, 64, 4, tft.color565(24, 28, 36));
  canvas.drawRoundRect(sx - 18, sy - 64, 36, 64, 4, tft.color565(0, 185, 92));
  canvas.fillCircle(sx, sy - 46, 8 + b / 2, tft.color565(55, 62, 74));
  canvas.fillCircle(sx, sy - 46, 3, tft.color565(255, 215, 70));
  canvas.fillCircle(sx, sy - 20, 13 + b, tft.color565(55, 62, 74));
  canvas.drawCircle(sx, sy - 20, 13 + b, tft.color565(0, 220, 105));
  canvas.fillCircle(sx, sy - 20, 5, tft.color565(255, 215, 70));
}

void drawSceneOwambeDance(float globalTime, float pulse) {
  // Vibrant Lagos party stage lights backdrop
  for (int y = 0; y < BANNER_Y; y += 6) {
    canvas.fillRect(0, y, SCREEN_W, 6, tft.color565(12 + y / 12, 22 + y / 8, 48 + y / 10));
  }
  // Sweeping party spotlight beams
  int sw = (int)(sinf(globalTime * 3.0f) * 45.0f);
  canvas.fillTriangle(40, 0, 75, 0, 150 + sw, BANNER_Y, tft.color565(35, 85, 70));
  canvas.fillTriangle(245, 0, 280, 0, 170 - sw, BANNER_Y, tft.color565(85, 75, 35));

  // Thumping Speakers left & right
  drawSpeakerBox(36,  BANNER_Y - 4, pulse);
  drawSpeakerBox(284, BANNER_Y - 4, pulse);

  // Full Dancing Sky-Blue & Gold Agbada Body!
  float dance = sinf(globalTime * 7.8f);
  float hop   = fabsf(cosf(globalTime * 7.8f)) * 9.0f;
  int cx = 160 + (int)(dance * 14.0f);
  int cy = 128 - (int)hop;

  uint16_t agbada = tft.color565(175, 205, 245);
  uint16_t trim   = tft.color565(65, 115, 210);
  uint16_t skin   = tft.color565(126, 78, 48);

  // Dancing shoes & trousers
  int footL = (int)(fmaxf(0.0f,  dance) * 10.0f);
  int footR = (int)(fmaxf(0.0f, -dance) * 10.0f);
  canvas.fillRoundRect(cx - 18, 172 - footL, 14, 24, 4, tft.color565(145, 178, 225));
  canvas.fillRoundRect(cx + 4,  172 - footR, 14, 24, 4, tft.color565(145, 178, 225));
  canvas.fillEllipse(cx - 12, 196 - footL, 9, 4, TFT_BLACK);
  canvas.fillEllipse(cx + 12, 196 - footR, 9, 4, TFT_BLACK);

  // Flowing dancing Agbada torso + raised dancing sleeves & hands!
  int armSwing = (int)(dance * 14.0f);
  canvas.fillTriangle(cx - 26, cy - 12, cx - 58, cy - 22 + armSwing, cx - 34, cy + 20, agbada);
  canvas.fillTriangle(cx + 26, cy - 12, cx + 58, cy - 22 - armSwing, cx + 34, cy + 20, agbada);
  canvas.fillCircle(cx - 58, cy - 24 + armSwing, 7, skin);
  canvas.fillCircle(cx + 58, cy - 24 - armSwing, 7, skin);

  canvas.fillRoundRect(cx - 32, cy - 16, 64, 62, 12, agbada);
  canvas.fillTriangle(cx - 14, cy - 16, cx + 14, cy - 16, cx, cy + 24, trim);
  canvas.drawLine(cx - 14, cy - 16, cx, cy + 24, tft.color565(255, 220, 75));
  canvas.drawLine(cx + 14, cy - 16, cx, cy + 24, tft.color565(255, 220, 75));

  // Real Smiling Cropped Head bobbing joyfully on top!
  drawRealHeadOval(cx + (int)(dance * 3.0f), cy - 52);

  // Spawn raining green Naira notes!
  if (random(0, 100) < 42) {
    spawnSpark(random(65, 255), -4, random(-16, 17), random(28, 52), 3.0f, tft.color565(0, 175, 85), 1);
  }
}

// ===================== BONUS SCENE 9: NATIONAL ASSEMBLY FIREWORKS FINALE =====================
void drawSceneFireworksFinale(float t, float globalTime, uint8_t& mask) {
  for (int y = 0; y < 164; y += 6) {
    canvas.fillRect(0, y, SCREEN_W, 6, tft.color565(6, 12 + y / 10, 28 + y / 8));
  }
  // Twinkling stars
  for (int i = 0; i < 16; i++) {
    int sx = (i * 43 + 13) % SCREEN_W;
    int sy = 10 + ((i * 23) % 85);
    canvas.drawPixel(sx, sy, tft.color565(255, 245, 195));
  }

  if (t > 0.3f && !(mask & 1)) { mask |= 1; spawnFirework(72,  48); }
  if (t > 1.3f && !(mask & 2)) { mask |= 2; spawnFirework(248, 44); }
  if (t > 2.4f && !(mask & 4)) { mask |= 4; spawnFirework(160, 38); }
  if (t > 3.6f && !(mask & 8)) { mask |= 8; spawnFirework(96,  62); }
  if (t > 4.6f && !(mask & 16)){ mask |= 16; spawnFirework(224, 58); }

  drawNationalAssemblyDome(160, BANNER_Y, globalTime, true);
  drawSparks();

  if (t > 0.8f) {
    canvas.fillRoundRect(34, 48, 252, 50, 8, tft.color565(0, 72, 38));
    canvas.drawRoundRect(34, 48, 252, 50, 8, tft.color565(255, 225, 80));
    canvas.setTextSize(2);
    canvas.setTextColor(tft.color565(255, 248, 200));
    canvas.setCursor(70, 56);
    canvas.print("MERRY CHRISTMAS");
    canvas.setTextSize(1);
    canvas.setTextColor(TFT_WHITE);
    canvas.setCursor(62, 80);
    canvas.print("& HAPPY NEW YEAR, NIGERIA 2026!");
  }
}

// ===================== 9-PART SEQUENCE TIMING & SUBTITLES =====================
const char* PART_SUBTITLES[TOTAL_PARTS] = {
  "Bring Jollof rice to the House of Assembly today!",
  "No watery rice o! Firewood Jollof + big chicken!",
  "Plate must full with meat, salad & plenty dodo!",
  "Senate & Governors don ready spoons for Jollof!",
  "Merry Christmas & Happy New Year, Nigeria!",
  "CONVOY ALERT: Smoky Jollof arriving at NASS!",
  "OFFICIAL VERDICT: Party Jollof 10/10 APPROVED!",
  "OWAMBE TIME! Gbe body eh! Merry Christmas!",
  "God bless Nigeria! Merry Christmas & Happy 2026!"
};

const float PART_DURATIONS[TOTAL_PARTS] = {
  8.2f, 6.7f, 7.3f, 7.2f, 7.4f, // Parts 0-4: Talking real photo
  5.5f, 5.5f, 6.2f, 6.0f        // Parts 5-8: 4 Bonus scenes!
};

int currentPart = 0;
float partTime = 0.0f;
float smoothMouth = 0.0f;
float blinkTimer = 2.6f;
bool isBlinking = false;
uint8_t fwMask = 0;

void nextPart() {
  currentPart = (currentPart + 1) % TOTAL_PARTS;
  partTime = 0.0f;
  fwMask = 0;
  partyBeatMode = (currentPart >= VOICE_CLIP_COUNT);
  if (currentPart < VOICE_CLIP_COUNT) {
    triggerVoiceover(currentPart);
  } else {
    triggerVoiceover(-1);
  }
}

void drawBroadcastBanner() {
  canvas.fillRect(0, BANNER_Y, SCREEN_W, SCREEN_H - BANNER_Y, tft.color565(0, 52, 28));
  canvas.fillRect(0, BANNER_Y, SCREEN_W, 3, tft.color565(255, 215, 70));

  canvas.fillRect(0, BANNER_Y + 3, 206, 13, tft.color565(0, 128, 62));
  canvas.setTextSize(1);
  canvas.setTextColor(tft.color565(255, 240, 170));
  canvas.setCursor(8, BANNER_Y + 6);
  canvas.print((currentPart < 5) ? "MERRY CHRISTMAS, NIGERIA!" : "NAIJA CHRISTMAS SPECIAL");

  canvas.fillRect(SCREEN_W - 34, BANNER_Y + 5, 9, 9, tft.color565(0, 155, 75));
  canvas.fillRect(SCREEN_W - 25, BANNER_Y + 5, 9, 9, TFT_WHITE);
  canvas.fillRect(SCREEN_W - 16, BANNER_Y + 5, 9, 9, tft.color565(0, 155, 75));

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
  partyBeatMode = false;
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

  beatPulse = fmaxf(0.0f, beatPulse - dt * 6.5f);
  updateSparks(dt, globalTime);

  if (currentPart < VOICE_CLIP_COUNT) {
    // === PARTS 0-4: REAL-PHOTO TALKING CHRISTMAS ADDRESS ===
    blinkTimer -= dt;
    if (blinkTimer <= 0.0f) {
      isBlinking = !isBlinking;
      blinkTimer = isBlinking ? 0.14f : (random(24, 42) / 10.0f);
    }
    smoothMouth = lerpf(smoothMouth, liveVoiceAmp, clampf(dt * 20.0f, 0.0f, 1.0f));

    if (partTime > 0.7f && !(fwMask & 1)) { fwMask |= 1; spawnFirework(42,  106); }
    if (partTime > 2.6f && !(fwMask & 2)) { fwMask |= 2; spawnFirework(278, 54);  }

    drawFestiveSidePanels(globalTime);
    drawSparks();

    int px = 80 + (int)(sinf(globalTime * 1.4f) * 1.5f);
    int py = (int)(sinf(globalTime * 2.4f) * 1.5f);
    drawAnimatedRealPortrait(px, py, smoothMouth, isBlinking);

    canvas.drawFastVLine(79,  0, BANNER_Y, tft.color565(245, 205, 70));
    canvas.drawFastVLine(240, 0, BANNER_Y, tft.color565(245, 205, 70));
    canvas.drawFastHLine(79,  0, 162,      tft.color565(245, 205, 70));
  } else if (currentPart == 5) {
    drawSceneConvoy(partTime, globalTime);
  } else if (currentPart == 6) {
    drawSceneBanquet(partTime, globalTime, beatPulse);
  } else if (currentPart == 7) {
    drawSceneOwambeDance(globalTime, beatPulse);
    drawSparks();
  } else {
    drawSceneFireworksFinale(partTime, globalTime, fwMask);
  }

  drawBroadcastBanner();
  canvas.pushSprite(0, 0);
}
