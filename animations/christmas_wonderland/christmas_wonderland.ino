/*
 * ESP32-S3 + 2.0" ST7789 (240x320) SPI TFT — CHRISTMAS WONDERLAND
 *
 * A warm, cozy, 6-scene animated Christmas short film (totally different from
 * the battle series!):
 *  1. SNOWY EVE          - Santa-hat stickman strolls past a glowing cabin under Northern Lights
 *  2. BUILDING A SNOWMAN - Rolling & stacking a cheerful snowman with scarf, carrot nose & top hat
 *  3. TRIMMING THE TREE  - Stickman & Elf friend decorate the tree and crown it with a golden star
 *  4. SNOWBALL PLAY      - Playful snowball toss with powdery snow bursts & ducking laughs
 *  5. SANTA'S SLEIGH     - Santa & Rudolph soar across the moonlit sky dropping parachuting gifts
 *  6. MERRY CHRISTMAS    - Festive fireworks & joyful celebration dance beside the glowing tree!
 *
 * Audio (MAX98357A I2S on Core 0):
 *  - Gentle synthesized music-box "Jingle Bells" melody (auto-ducked during speech)
 *  - Warm neural Christmas storyteller voiceover (en-US-JennyNeural)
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
#define VOICE_VOLUME   0.80f // 0.0f to 1.0f
#define MUSIC_VOLUME   0.22f // Gentle background music-box level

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

struct Snowflake {
  float x, y;
  float speed;
  float swayPhase;
  uint8_t size;
};

struct Sparkle {
  float x, y;
  float vx, vy;
  float life, maxLife;
  float radius;
  uint16_t color;
  bool gravity;
};

struct Note {
  float freq;
  uint16_t beats; // in eighth-notes
};

enum XmasScene {
  XMAS_SNOWY_EVE = 0,
  XMAS_SNOWMAN,
  XMAS_TREE,
  XMAS_SNOWBALL,
  XMAS_SLEIGH,
  XMAS_FINALE,
  XMAS_COUNT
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

// ===================== MUSIC-BOX + VOICEOVER I2S ENGINE (CORE 0) =====================
static i2s_chan_handle_t i2sTxChan = nullptr;
static volatile int requestedClip = -1;
static volatile bool stopCurrentClip = false;

// Gentle "Jingle Bells" chorus in C major (music-box chime frequencies)
static const Note JINGLE_MELODY[] = {
  {659.25f, 2}, {659.25f, 2}, {659.25f, 4},
  {659.25f, 2}, {659.25f, 2}, {659.25f, 4},
  {659.25f, 2}, {783.99f, 2}, {523.25f, 3}, {587.33f, 1}, {659.25f, 6}, {0.0f, 2},
  {698.46f, 2}, {698.46f, 2}, {698.46f, 3}, {698.46f, 1},
  {698.46f, 2}, {659.25f, 2}, {659.25f, 2}, {659.25f, 1}, {659.25f, 1},
  {659.25f, 2}, {587.33f, 2}, {587.33f, 2}, {659.25f, 2}, {587.33f, 4}, {783.99f, 4},
  {659.25f, 2}, {659.25f, 2}, {659.25f, 4},
  {659.25f, 2}, {659.25f, 2}, {659.25f, 4},
  {659.25f, 2}, {783.99f, 2}, {523.25f, 3}, {587.33f, 1}, {659.25f, 6}, {0.0f, 2},
  {698.46f, 2}, {698.46f, 2}, {698.46f, 3}, {698.46f, 1},
  {698.46f, 2}, {659.25f, 2}, {659.25f, 2}, {659.25f, 1}, {659.25f, 1},
  {783.99f, 2}, {783.99f, 2}, {698.46f, 2}, {587.33f, 2}, {523.25f, 6}, {0.0f, 2}
};
static constexpr int MELODY_LEN = sizeof(JINGLE_MELODY) / sizeof(JINGLE_MELODY[0]);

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

void audioTask(void* param) {
  (void)param;
  static int16_t pcmBuf[256];
  int activeClip = -1;
  size_t clipPos = 0;

  int noteIdx = 0;
  uint32_t noteSamplePos = 0;
  float phase1 = 0.0f, phase2 = 0.0f;
  const float invSr = 6.2831853f / (float)VOICE_SAMPLE_RATE;
  const uint32_t samplesPerEighth = (uint32_t)(VOICE_SAMPLE_RATE * 0.21f);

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

        // Gentle twinkling music-box melody (ducked softly when narrator speaks)
        const Note& n = JINGLE_MELODY[noteIdx];
        uint32_t noteLen = n.beats * samplesPerEighth;
        if (n.freq > 1.0f) {
          float t = (float)noteSamplePos / (float)noteLen;
          float env = (t < 0.02f) ? (t / 0.02f) : expf(-t * 4.5f);
          phase1 += n.freq * invSr;
          phase2 += (n.freq * 2.0f) * invSr;
          if (phase1 > 6.2831853f) phase1 -= 6.2831853f;
          if (phase2 > 6.2831853f) phase2 -= 6.2831853f;
          float bell = (sinf(phase1) * 0.72f + sinf(phase2) * 0.28f) * env;
          float duck = speaking ? 0.45f : 1.0f;
          mix += bell * MUSIC_VOLUME * duck;
        }
        noteSamplePos++;
        if (noteSamplePos >= noteLen) {
          noteSamplePos = 0;
          noteIdx = (noteIdx + 1) % MELODY_LEN;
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
    xTaskCreatePinnedToCore(audioTask, "xmas_audio", 4096, nullptr, 2, nullptr, 0);
  }
}

// ===================== SNOWFLAKES & SPARKLES / FIREWORKS =====================
static constexpr int NUM_SNOWFLAKES = 54;
static constexpr int MAX_SPARKLES   = 64;
Snowflake snow[NUM_SNOWFLAKES];
Sparkle   sparkles[MAX_SPARKLES];

void initSnow() {
  for (int i = 0; i < NUM_SNOWFLAKES; i++) {
    snow[i].x = random(0, SCREEN_W);
    snow[i].y = random(0, SUB_BAR_Y);
    snow[i].size = (i < 16) ? 2 : 1;
    snow[i].speed = (snow[i].size == 2) ? random(24, 42) : random(12, 24);
    snow[i].swayPhase = random(0, 628) / 100.0f;
  }
}

void updateSnow(float dt, float globalTime) {
  for (int i = 0; i < NUM_SNOWFLAKES; i++) {
    snow[i].y += snow[i].speed * dt;
    snow[i].x += sinf(globalTime * 1.4f + snow[i].swayPhase) * 12.0f * dt;
    if (snow[i].y > SUB_BAR_Y - 2) {
      snow[i].y = -2.0f;
      snow[i].x = random(0, SCREEN_W);
    }
    if (snow[i].x < 0) snow[i].x += SCREEN_W;
    if (snow[i].x >= SCREEN_W) snow[i].x -= SCREEN_W;
  }
}

void drawSnow() {
  for (int i = 0; i < NUM_SNOWFLAKES; i++) {
    uint16_t col = (snow[i].size == 2) ? tft.color565(250, 252, 255) : tft.color565(190, 215, 240);
    if (snow[i].size == 2) {
      canvas.fillCircle((int)snow[i].x, (int)snow[i].y, 1, col);
    } else {
      canvas.drawPixel((int)snow[i].x, (int)snow[i].y, col);
    }
  }
}

void spawnSparkle(float x, float y, float vx, float vy, float life, float r, uint16_t col, bool grav = true) {
  for (int i = 0; i < MAX_SPARKLES; i++) {
    if (sparkles[i].life <= 0.0f) {
      sparkles[i] = {x, y, vx, vy, life, life, r, col, grav};
      return;
    }
  }
}

void spawnFirework(float x, float y) {
  const uint16_t palette[5] = {
    tft.color565(255, 70, 90),
    tft.color565(255, 225, 75),
    tft.color565(80, 245, 165),
    tft.color565(105, 195, 255),
    tft.color565(255, 130, 235)
  };
  uint16_t col1 = palette[random(0, 5)];
  uint16_t col2 = tft.color565(255, 250, 220);
  for (int i = 0; i < 18; i++) {
    float ang = (i * 6.28318f) / 18.0f + random(-10, 11) * 0.01f;
    float spd = random(35, 85);
    spawnSparkle(x, y, cosf(ang) * spd, sinf(ang) * spd, random(55, 95) / 100.0f, 2.2f, (i % 3 == 0) ? col2 : col1, true);
  }
}

void spawnSnowPuff(float x, float y, int count) {
  for (int i = 0; i < count; i++) {
    float ang = random(0, 360) * 0.0174533f;
    float spd = random(20, 75);
    spawnSparkle(x, y, cosf(ang) * spd, sinf(ang) * spd - 15.0f, random(25, 55) / 100.0f, random(2, 4), tft.color565(240, 248, 255), true);
  }
}

void updateSparkles(float dt) {
  for (int i = 0; i < MAX_SPARKLES; i++) {
    if (sparkles[i].life > 0.0f) {
      sparkles[i].life -= dt;
      sparkles[i].x += sparkles[i].vx * dt;
      sparkles[i].y += sparkles[i].vy * dt;
      if (sparkles[i].gravity) sparkles[i].vy += 75.0f * dt;
    }
  }
}

void drawSparkles() {
  for (int i = 0; i < MAX_SPARKLES; i++) {
    if (sparkles[i].life > 0.0f) {
      float ratio = clampf(sparkles[i].life / sparkles[i].maxLife, 0.0f, 1.0f);
      int r = (int)(sparkles[i].radius * ratio);
      if (r < 1) r = 1;
      canvas.fillCircle((int)sparkles[i].x, (int)sparkles[i].y, r, sparkles[i].color);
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

// Cozy winter backdrop: starry sky, Aurora Borealis, crescent moon, cabin, snow hills
void drawWinterBackground(float globalTime) {
  // Smooth winter night gradient
  for (int y = 0; y < GROUND_Y; y += 6) {
    float v = (float)y / (float)GROUND_Y;
    uint8_t r = (uint8_t)(8 + v * 16);
    uint8_t g = (uint8_t)(16 + v * 28);
    uint8_t b = (uint8_t)(42 + v * 48);
    canvas.fillRect(0, y, SCREEN_W, 6, tft.color565(r, g, b));
  }

  // Shimmering Aurora Borealis ribbons across upper sky
  for (int x = 0; x < SCREEN_W; x += 8) {
    float w1 = sinf(x * 0.025f + globalTime * 0.9f) * 12.0f;
    float w2 = cosf(x * 0.018f - globalTime * 0.6f) * 9.0f;
    int ay = (int)(38 + w1 + w2);
    canvas.fillRect(x, ay,     8, 7, tft.color565(22, 95, 95));
    canvas.fillRect(x, ay + 6, 8, 6, tft.color565(30, 130, 105));
    canvas.fillRect(x, ay + 11, 8, 4, tft.color565(18, 72, 85));
  }

  // Twinkling stars
  for (int i = 0; i < 18; i++) {
    int sx = (i * 41 + 17) % SCREEN_W;
    int sy = 10 + ((i * 23) % 85);
    if (((int)(globalTime * 2.5f + i)) % 4 != 0) {
      canvas.drawPixel(sx, sy, tft.color565(255, 250, 215));
    }
  }

  // Glowing Crescent Moon (top-right)
  int mx = 270, my = 42;
  canvas.fillCircle(mx, my, 18, tft.color565(36, 52, 86));
  canvas.fillCircle(mx, my, 13, tft.color565(255, 245, 195));
  canvas.fillCircle(mx + 6, my - 3, 12, tft.color565(14, 24, 54));

  // Distant snowy pine hills
  canvas.fillEllipse(70,  GROUND_Y + 12, 115, 42, tft.color565(175, 198, 224));
  canvas.fillEllipse(245, GROUND_Y + 14, 125, 46, tft.color565(192, 214, 236));

  // Cozy Wooden Cabin on far-left hill
  int cx = 22, cy = 148;
  // Chimney + gently rising smoke puffs
  canvas.fillRect(cx + 32, cy - 16, 7, 16, tft.color565(115, 58, 45));
  for (int s = 0; s < 3; s++) {
    float st = fmodf(globalTime * 0.6f + s * 0.33f, 1.0f);
    int smx = cx + 35 + (int)(sinf(st * 5.0f) * 5.0f + st * 10.0f);
    int smy = cy - 18 - (int)(st * 26.0f);
    canvas.fillCircle(smx, smy, (int)(3 + st * 3), tft.color565(140, 158, 180));
  }
  // Cabin body & snow-topped roof
  canvas.fillRect(cx, cy, 44, 30, tft.color565(102, 56, 36));
  canvas.fillTriangle(cx - 6, cy + 2, cx + 22, cy - 18, cx + 50, cy + 2, tft.color565(235, 245, 255));
  // Warm glowing paned window
  canvas.fillRect(cx + 10, cy + 8, 14, 12, tft.color565(255, 215, 85));
  canvas.drawFastHLine(cx + 10, cy + 14, 14, tft.color565(102, 56, 36));
  canvas.drawFastVLine(cx + 17, cy + 8,  12, tft.color565(102, 56, 36));
  // Door
  canvas.fillRect(cx + 29, cy + 12, 10, 18, tft.color565(72, 38, 22));

  // Foreground snow blanket
  canvas.fillRect(0, GROUND_Y - 4, SCREEN_W, SUB_BAR_Y - (GROUND_Y - 4), tft.color565(225, 238, 252));
  canvas.drawFastHLine(0, GROUND_Y - 4, SCREEN_W, tft.color565(250, 254, 255));
}

// Draw a festive Christmas Tree (litProgress: 0 = plain pine, 1 = full twinkling ornaments + star)
void drawChristmasTree(int tx, int ty, float litProgress, float globalTime) {
  // Trunk
  canvas.fillRect(tx - 6, ty - 14, 12, 16, tft.color565(105, 62, 32));

  // 3 lush layered pine tiers
  uint16_t darkPine  = tft.color565(18, 92, 48);
  uint16_t lightPine = tft.color565(28, 128, 64);
  canvas.fillTriangle(tx - 34, ty - 12, tx, ty - 48, tx + 34, ty - 12, darkPine);
  canvas.fillTriangle(tx - 28, ty - 34, tx, ty - 68, tx + 28, ty - 34, lightPine);
  canvas.fillTriangle(tx - 20, ty - 54, tx, ty - 86, tx + 20, ty - 54, darkPine);

  // Twinkling colorful ornaments
  if (litProgress > 0.1f) {
    const int ox[8] = {-16, 12, -8, 18, -12, 8, -4, 10};
    const int oy[8] = {-20, -22, -36, -34, -48, -50, -64, -62};
    const uint16_t cols[4] = {
      tft.color565(255, 55, 65),
      tft.color565(255, 220, 60),
      tft.color565(70, 195, 255),
      tft.color565(255, 105, 210)
    };
    int count = (int)(litProgress * 8.0f);
    for (int i = 0; i < count; i++) {
      bool bright = (((int)(globalTime * 4.0f) + i) % 2 == 0);
      uint16_t c = bright ? cols[i % 4] : tft.color565(180, 140, 90);
      canvas.fillCircle(tx + ox[i], ty + oy[i], 3, c);
    }
  }

  // Shining Golden Star on top
  if (litProgress >= 0.95f) {
    int sy = ty - 90;
    float pulse = 0.5f + 0.5f * sinf(globalTime * 6.0f);
    canvas.drawCircle(tx, sy, (int)(9 + pulse * 3), tft.color565(255, 225, 95));
    canvas.fillTriangle(tx, sy - 8, tx - 6, sy + 4, tx + 6, sy + 4, tft.color565(255, 235, 85));
    canvas.fillTriangle(tx, sy + 8, tx - 6, sy - 4, tx + 6, sy - 4, tft.color565(255, 235, 85));
    canvas.fillCircle(tx, sy, 3, tft.color565(255, 255, 225));
  }
}

// Draw a cheerful Snowman built progressively (buildStage: 0.0 -> 1.0)
void drawSnowman(int sx, int sy, float buildStage) {
  if (buildStage <= 0.05f) return;
  uint16_t snowCol = tft.color565(245, 250, 255);
  uint16_t rimCol  = tft.color565(175, 200, 225);

  // Base snowball
  canvas.fillCircle(sx, sy - 11, 13, snowCol);
  canvas.drawCircle(sx, sy - 11, 13, rimCol);

  // Middle snowball + buttons
  if (buildStage > 0.35f) {
    canvas.fillCircle(sx, sy - 29, 10, snowCol);
    canvas.drawCircle(sx, sy - 29, 10, rimCol);
    canvas.fillCircle(sx, sy - 31, 1, TFT_BLACK);
    canvas.fillCircle(sx, sy - 26, 1, TFT_BLACK);
    // Stick arms
    canvas.drawLine(sx - 9, sy - 29, sx - 21, sy - 36, tft.color565(110, 68, 36));
    canvas.drawLine(sx + 9, sy - 29, sx + 21, sy - 36, tft.color565(110, 68, 36));
  }

  // Head + cozy red scarf + carrot nose + top hat!
  if (buildStage > 0.68f) {
    canvas.fillCircle(sx, sy - 43, 7, snowCol);
    canvas.drawCircle(sx, sy - 43, 7, rimCol);
    // Red scarf
    canvas.fillRect(sx - 7, sy - 37, 14, 3, tft.color565(225, 42, 52));
    canvas.fillRect(sx + 3, sy - 36, 3, 9, tft.color565(225, 42, 52));
    // Eyes & carrot nose
    canvas.fillCircle(sx - 2, sy - 45, 1, TFT_BLACK);
    canvas.fillCircle(sx + 2, sy - 45, 1, TFT_BLACK);
    canvas.fillTriangle(sx, sy - 43, sx, sy - 41, sx + 8, sy - 42, tft.color565(255, 135, 30));
    // Top hat
    canvas.fillRect(sx - 8, sy - 51, 16, 2, tft.color565(30, 32, 42));
    canvas.fillRect(sx - 5, sy - 59, 10, 8, tft.color565(30, 32, 42));
    canvas.fillRect(sx - 5, sy - 53, 10, 2, tft.color565(225, 42, 52));
  }
}

void drawGiftBox(int gx, int gy, uint16_t boxCol, uint16_t ribbonCol, bool parachute) {
  if (parachute) {
    canvas.fillEllipse(gx, gy - 16, 10, 6, tft.color565(255, 245, 225));
    canvas.drawLine(gx - 8, gy - 14, gx - 4, gy - 6, tft.color565(200, 210, 225));
    canvas.drawLine(gx + 8, gy - 14, gx + 4, gy - 6, tft.color565(200, 210, 225));
  }
  canvas.fillRect(gx - 6, gy - 6, 12, 10, boxCol);
  canvas.fillRect(gx - 1, gy - 6, 2, 10, ribbonCol);
  canvas.fillRect(gx - 6, gy - 2, 12, 2, ribbonCol);
}

// Santa's Sleigh & Rudolph flying across the moonlit sky
void drawSantaSleigh(int sx, int sy, float globalTime) {
  // Sleigh body
  canvas.fillRoundRect(sx - 18, sy - 6, 26, 11, 3, tft.color565(215, 35, 45));
  canvas.drawFastHLine(sx - 20, sy + 7, 30, tft.color565(255, 215, 75));
  canvas.drawLine(sx + 10, sy + 7, sx + 14, sy + 3, tft.color565(255, 215, 75));
  // Santa silhouette + white pom-pom hat
  canvas.fillCircle(sx - 4, sy - 10, 5, tft.color565(255, 220, 195));
  canvas.fillTriangle(sx - 9, sy - 12, sx - 4, sy - 20, sx + 1, sy - 12, tft.color565(235, 38, 48));
  canvas.fillCircle(sx - 4, sy - 20, 2, TFT_WHITE);
  // Gift sack
  canvas.fillCircle(sx - 13, sy - 9, 6, tft.color565(145, 90, 45));

  // Reins + Rudolph leading!
  int rx = sx + 30;
  int ry = sy - 2 + (int)(sinf(globalTime * 10.0f) * 3.0f);
  canvas.drawLine(sx + 8, sy - 2, rx - 4, ry, tft.color565(255, 220, 120));
  // Reindeer body, legs, antlers & glowing red nose
  canvas.fillEllipse(rx, ry, 8, 4, tft.color565(145, 88, 48));
  canvas.fillCircle(rx + 8, ry - 4, 4, tft.color565(145, 88, 48));
  canvas.drawLine(rx + 7, ry - 8, rx + 5, ry - 13, tft.color565(200, 165, 115));
  canvas.drawLine(rx + 9, ry - 8, rx + 11, ry - 13, tft.color565(200, 165, 115));
  canvas.fillCircle(rx + 12, ry - 4, 2, tft.color565(255, 45, 45)); // Rudolph's red nose!
}

// Cozy Stickman in Santa Hat (isElf = false) or Green Elf Hat (isElf = true)
Vec2 drawChristmasStickman(const Pose& p, bool isElf, float globalTime) {
  const float torsoLen    = 24.0f;
  const float headRadius  = 7.5f;
  const float upperArmLen = 14.0f;
  const float forearmLen  = 13.0f;
  const float thighLen    = 17.0f;
  const float shinLen     = 16.0f;
  const float standHipY   = GROUND_Y - (thighLen + shinLen);
  const float f = p.facing;

  Vec2 hip = { p.x, standHipY - p.y };

  // Soft snow shadow
  canvas.fillEllipse((int)hip.x, GROUND_Y + 1, 14, 3, tft.color565(170, 195, 220));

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

  uint16_t colBody  = tft.color565(30, 38, 56);
  uint16_t colBack  = tft.color565(65, 78, 102);
  uint16_t colHat   = isElf ? tft.color565(32, 168, 72) : tft.color565(228, 38, 48);
  uint16_t colScarf = isElf ? tft.color565(255, 205, 50) : tft.color565(228, 38, 48);

  // Back limbs
  drawCapsule(hip.x, hip.y, lKnee.x, lKnee.y, 2.3f, colBack);
  drawCapsule(lKnee.x, lKnee.y, lFoot.x, lFoot.y, 2.0f, colBack);
  drawCapsule(shoulder.x, shoulder.y, lElbow.x, lElbow.y, 2.0f, colBack);
  drawCapsule(lElbow.x, lElbow.y, lHand.x, lHand.y, 1.8f, colBack);

  // Flowing winter scarf tail
  float sw = sinf(globalTime * 5.0f) * 3.0f;
  drawCapsule(neck.x, neck.y + 1, neck.x - f * 12.0f, neck.y + 6.0f + sw, 2.0f, colScarf);

  // Torso & Head
  drawCapsule(hip.x, hip.y, neck.x, neck.y, 2.8f, colBody);
  canvas.fillCircle((int)head.x, (int)head.y, (int)headRadius, colBody);
  // Happy eye
  canvas.fillCircle((int)(head.x + f * 3.0f), (int)(head.y - 1.0f), 1, TFT_WHITE);

  // Cozy Santa / Elf Hat with bouncing pom-pom!
  int hx = (int)head.x;
  int hy = (int)(head.y - headRadius + 1);
  float pomBounce = sinf(globalTime * 7.0f) * 1.5f;
  canvas.fillTriangle(hx - 7, hy, hx + 7, hy, hx - (int)(f * 5), hy - 12, colHat);
  canvas.fillRoundRect(hx - 8, hy - 2, 16, 4, 2, TFT_WHITE);
  canvas.fillCircle(hx - (int)(f * 5), (int)(hy - 12 + pomBounce), 2, TFT_WHITE);

  // Front limbs
  drawCapsule(hip.x, hip.y, rKnee.x, rKnee.y, 2.5f, colBody);
  drawCapsule(rKnee.x, rKnee.y, rFoot.x, rFoot.y, 2.1f, colBody);
  drawCapsule(shoulder.x, shoulder.y, rElbow.x, rElbow.y, 2.1f, colBody);
  drawCapsule(rElbow.x, rElbow.y, rHand.x, rHand.y, 1.9f, colBody);

  return rHand;
}

// ===================== CHRISTMAS SCENE CHOREOGRAPHY =====================
const char* XMAS_TITLES[XMAS_COUNT] = {
  "SNOWY CHRISTMAS EVE",
  "BUILDING A SNOWMAN",
  "TRIMMING THE TREE",
  "WINTER SNOWBALL PLAY",
  "SANTA'S SLEIGH",
  "MERRY CHRISTMAS!"
};

const char* XMAS_SUBTITLES[XMAS_COUNT] = {
  "Softly falls the snow on a magical Christmas Eve.",
  "With laughter and cheer, a friendly snowman comes to life!",
  "Twinkling lights and a shining star crown the Christmas tree.",
  "Joyful snowballs fly through the crisp winter air!",
  "Look up! Santa's sleigh glides across the moonlit sky!",
  "Wishing you warmth, joy, and a very Merry Christmas!"
};

const float XMAS_DURATIONS[XMAS_COUNT] = {
  4.6f,  // SNOWY EVE
  5.0f,  // SNOWMAN
  5.2f,  // TREE
  4.8f,  // SNOWBALL
  5.4f,  // SLEIGH
  5.6f   // FINALE
};

XmasScene currentScene = XMAS_SNOWY_EVE;
float sceneTime = 0.0f;
uint8_t fxMask = 0;

Pose dispHero, dispElf;

static inline bool triggerOnce(uint8_t bit) {
  if (fxMask & (1u << bit)) return false;
  fxMask |= (1u << bit);
  return true;
}

void nextScene() {
  currentScene = (XmasScene)((currentScene + 1) % XMAS_COUNT);
  sceneTime = 0.0f;
  fxMask = 0;
  triggerVoiceover((int)currentScene);
}

Pose makeWalkPose(float x, float f, float phase) {
  float s = sinf(phase);
  return {
    x, fabsf(cosf(phase)) * 3.0f, f, 0.08f, 0.0f,
    -s * 0.45f, 0.45f,  s * 0.45f, 0.45f,
     s * 0.55f, -0.20f, -s * 0.55f, -0.20f
  };
}

Pose makeWavePose(float x, float f, float t) {
  return {
    x, sinf(t * 3.0f) * 1.5f, f, -0.04f, sinf(t * 2.5f) * 0.12f,
    -0.25f, 0.30f,  2.45f, 0.45f + sinf(t * 9.0f) * 0.45f,
    -0.22f, -0.05f, 0.22f, -0.05f
  };
}

Pose makeDancePose(float x, float f, float t, float offset) {
  float s = sinf(t * 7.0f + offset);
  float c = cosf(t * 14.0f + offset);
  return {
    x + s * 6.0f, fabsf(c) * 7.0f, f, s * 0.16f, -s * 0.20f,
    -0.9f - s * 0.9f, 0.8f,  0.9f - s * 0.9f, 0.8f,
    -0.30f - s * 0.2f, -0.25f, 0.30f - s * 0.2f, -0.25f
  };
}

void drawFestiveHUD() {
  // Subtle festive dark-evergreen subtitle bar at bottom
  canvas.fillRect(0, SUB_BAR_Y, SCREEN_W, SCREEN_H - SUB_BAR_Y, tft.color565(12, 28, 24));
  canvas.drawFastHLine(0, SUB_BAR_Y, SCREEN_W, tft.color565(245, 205, 85));

  // Soft scene label top-left
  const char* title = XMAS_TITLES[currentScene];
  canvas.setTextSize(1);
  canvas.setTextColor(tft.color565(255, 235, 165));
  canvas.setCursor(10, 8);
  canvas.print(title);

#if SHOW_SUBTITLES
  const char* sub = XMAS_SUBTITLES[currentScene];
  int sw = (int)strlen(sub) * 6;
  int sx = (SCREEN_W - sw) / 2;
  if (sx < 4) sx = 4;
  canvas.setTextColor(tft.color565(255, 250, 235));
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

  initSnow();
  dispHero = makeWalkPose(60.0f, 1.0f, 0.0f);
  dispElf  = makeWavePose(260.0f, -1.0f, 0.0f);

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
  if (sceneTime >= XMAS_DURATIONS[currentScene]) {
    nextScene();
  }

  updateSnow(dt, globalTime);
  updateSparkles(dt);

  Pose tgtHero = makeWavePose(110.0f, 1.0f, globalTime);
  Pose tgtElf  = makeWavePose(230.0f, -1.0f, globalTime);
  bool showElf = false;
  float snowmanBuild = 0.0f;
  float treeLit = 0.0f;
  bool showSnowball = false;
  float sbX = 0.0f, sbY = 0.0f;
  bool showSleigh = false;
  int sleighX = -40, sleighY = 54;
  bool showGifts = false;
  float giftDrop = 1.0f;

  // ==================== 6 CHRISTMAS SCENES ====================
  if (currentScene == XMAS_SNOWY_EVE) {
    float u = smoothstep(sceneTime / 2.6f);
    if (u < 0.95f) {
      tgtHero = makeWalkPose(lerpf(55.0f, 128.0f, u), 1.0f, sceneTime * 7.0f);
    } else {
      tgtHero = makeWavePose(128.0f, 1.0f, globalTime);
    }
    treeLit = 0.0f;
  } else if (currentScene == XMAS_SNOWMAN) {
    snowmanBuild = smoothstep((sceneTime - 0.5f) / 3.2f);
    if (sceneTime < 3.6f) {
      // Stacking motions
      float reach = sinf(sceneTime * 5.0f) * 0.5f + 0.5f;
      tgtHero = {
        118.0f, 0.0f, 1.0f, 0.16f, -0.05f,
        0.5f, 0.8f,  1.2f + reach * 0.6f, 0.4f,
        -0.25f, -0.10f, 0.28f, -0.18f
      };
      if (sceneTime > 1.6f && triggerOnce(0)) spawnSnowPuff(164, GROUND_Y - 28, 12);
      if (sceneTime > 2.9f && triggerOnce(1)) spawnSnowPuff(164, GROUND_Y - 45, 14);
    } else {
      tgtHero = makeDancePose(115.0f, 1.0f, globalTime, 0.0f);
    }
  } else if (currentScene == XMAS_TREE) {
    showElf = true;
    snowmanBuild = 1.0f;
    treeLit = smoothstep((sceneTime - 0.6f) / 3.2f);

    if (sceneTime < 3.5f) {
      // Hero & Elf happily reach up to decorate the tree
      float hop = fabsf(sinf(sceneTime * 4.5f)) * 12.0f;
      tgtHero = {
        204.0f, hop, 1.0f, -0.05f, -0.15f,
        0.4f, 0.5f,  2.4f, 0.3f,
        -0.22f, -0.1f, 0.22f, -0.1f
      };
      tgtElf = {
        282.0f, fabsf(cosf(sceneTime * 4.5f)) * 10.0f, -1.0f, -0.05f, -0.15f,
        0.4f, 0.5f,  2.3f, 0.3f,
        -0.22f, -0.1f, 0.22f, -0.1f
      };
    } else {
      if (triggerOnce(0)) spawnFirework(244, GROUND_Y - 90);
      tgtHero = makeDancePose(200.0f, 1.0f, globalTime, 0.0f);
      tgtElf  = makeDancePose(284.0f, -1.0f, globalTime, 1.5f);
    }
  } else if (currentScene == XMAS_SNOWBALL) {
    showElf = true;
    snowmanBuild = 1.0f;
    treeLit = 1.0f;

    // Friendly back-and-forth snowball toss!
    if (sceneTime < 2.2f) {
      float u = sceneTime / 2.2f;
      tgtHero = { 96.0f, 0.0f, 1.0f, 0.22f, 0.0f, -0.3f, 0.5f, 1.6f, 0.2f, -0.25f, -0.1f, 0.30f, -0.15f };
      // Elf ducks playfully!
      float duck = (u > 0.55f) ? sinf(clampf((u - 0.55f) / 0.45f, 0.0f, 1.0f) * PI) : 0.0f;
      tgtElf = { 210.0f, -duck * 16.0f, -1.0f, duck * 0.4f, 0.0f, 0.5f, 1.0f, 0.8f, 1.0f, -0.3f, -duck, 0.3f, -duck };
      if (u > 0.15f && u < 0.85f) {
        float su = (u - 0.15f) / 0.70f;
        showSnowball = true;
        sbX = lerpf(112.0f, 206.0f, su);
        sbY = 148.0f - 4.0f * su * (1.0f - su) * 34.0f;
      }
      if (u >= 0.85f && triggerOnce(0)) spawnSnowPuff(206, 148, 14);
    } else {
      float u = (sceneTime - 2.2f) / 2.6f;
      tgtElf = { 210.0f, 0.0f, -1.0f, 0.22f, 0.0f, -0.3f, 0.5f, 1.6f, 0.2f, -0.25f, -0.1f, 0.30f, -0.15f };
      float duck = (u > 0.5f) ? sinf(clampf((u - 0.5f) / 0.45f, 0.0f, 1.0f) * PI) : 0.0f;
      tgtHero = { 96.0f, -duck * 16.0f, 1.0f, duck * 0.4f, 0.0f, 0.5f, 1.0f, 0.8f, 1.0f, -0.3f, -duck, 0.3f, -duck };
      if (u > 0.15f && u < 0.82f) {
        float su = (u - 0.15f) / 0.67f;
        showSnowball = true;
        sbX = lerpf(194.0f, 100.0f, su);
        sbY = 148.0f - 4.0f * su * (1.0f - su) * 34.0f;
      }
      if (u >= 0.82f && triggerOnce(1)) spawnSnowPuff(100, 148, 14);
    }
  } else if (currentScene == XMAS_SLEIGH) {
    showElf = true;
    snowmanBuild = 1.0f;
    treeLit = 1.0f;
    showSleigh = true;
    showGifts = true;

    float u = sceneTime / XMAS_DURATIONS[XMAS_SLEIGH];
    sleighX = (int)lerpf(-45.0f, 360.0f, u);
    sleighY = (int)(54.0f + sinf(u * 6.28f) * 8.0f);
    giftDrop = clampf((u - 0.35f) / 0.50f, 0.0f, 1.0f);

    if (random(0, 100) < 55) {
      spawnSparkle(sleighX - 18, sleighY + random(-4, 5), -20, random(-10, 10), 0.45f, 2.0f, tft.color565(255, 235, 120), false);
    }

    // Both look up & point excitedly at Santa!
    tgtHero = { 104.0f, fabsf(sinf(globalTime * 5.0f)) * 4.0f, 1.0f, -0.15f, -0.35f, -0.2f, 0.4f, 2.5f, 0.1f, -0.2f, -0.05f, 0.2f, -0.05f };
    tgtElf  = { 196.0f, fabsf(cosf(globalTime * 5.0f)) * 4.0f, -1.0f, -0.15f, -0.35f, -0.2f, 0.4f, 2.5f, 0.1f, -0.2f, -0.05f, 0.2f, -0.05f };
  } else if (currentScene == XMAS_FINALE) {
    showElf = true;
    snowmanBuild = 1.0f;
    treeLit = 1.0f;
    showGifts = true;
    giftDrop = 1.0f;

    tgtHero = makeDancePose(102.0f, 1.0f, globalTime, 0.0f);
    tgtElf  = makeDancePose(194.0f, -1.0f, globalTime, 1.4f);

    if (sceneTime > 0.5f && triggerOnce(0)) spawnFirework(90,  58);
    if (sceneTime > 1.8f && triggerOnce(1)) spawnFirework(225, 52);
    if (sceneTime > 3.2f && triggerOnce(2)) spawnFirework(155, 48);
    if (sceneTime > 4.4f && triggerOnce(3)) spawnFirework(115, 62);
  }

  float blend = clampf(dt * 14.0f, 0.0f, 1.0f);
  dispHero = lerpPose(dispHero, tgtHero, blend);
  dispElf  = lerpPose(dispElf,  tgtElf,  blend);

  // ==================== RENDER FRAME ====================
  drawWinterBackground(globalTime);
  drawChristmasTree(246, GROUND_Y + 2, treeLit, globalTime);
  drawSnowman(164, GROUND_Y + 2, snowmanBuild);

  if (showSleigh) {
    drawSantaSleigh(sleighX, sleighY, globalTime);
  }

  if (showGifts && giftDrop > 0.01f) {
    bool para = (giftDrop < 0.98f);
    int gy1 = (int)lerpf(65.0f, (float)(GROUND_Y - 2), giftDrop);
    int gy2 = (int)lerpf(55.0f, (float)(GROUND_Y - 2), clampf(giftDrop * 1.1f, 0.0f, 1.0f));
    drawGiftBox(228, gy1, tft.color565(230, 42, 52), tft.color565(255, 225, 70), para);
    drawGiftBox(262, gy2, tft.color565(45, 140, 240), tft.color565(255, 250, 220), para);
  }

  drawChristmasStickman(dispHero, false, globalTime);
  if (showElf) {
    drawChristmasStickman(dispElf, true, globalTime);
  }

  if (showSnowball) {
    canvas.fillCircle((int)sbX, (int)sbY, 4, TFT_WHITE);
    canvas.drawCircle((int)sbX, (int)sbY, 4, tft.color565(180, 210, 240));
  }

  drawSnow();
  drawSparkles();

  // Warm Merry Christmas banner in Finale
  if (currentScene == XMAS_FINALE && sceneTime > 0.7f) {
    canvas.fillRoundRect(54, 24, 212, 28, 7, tft.color565(165, 26, 36));
    canvas.drawRoundRect(54, 24, 212, 28, 7, tft.color565(255, 225, 95));
    canvas.setTextSize(2);
    canvas.setTextColor(tft.color565(255, 248, 210));
    canvas.setCursor(66, 31);
    canvas.print("MERRY CHRISTMAS!");
  }

  drawFestiveHUD();
  canvas.pushSprite(0, 0);
}
