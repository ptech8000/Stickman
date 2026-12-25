/*
 * ESP32-S3 + 2.0" ST7789 (240x320) SPI TFT — CINEMATIC KUNG FU: JESUS vs SATAN (v2)
 *
 * Animation Quality Upgrades:
 *  - Fluid damped pose blending (zero jerky snapping between moves & acts!)
 *  - True martial arts combat physics: anticipation, parry/block guards, hit recoil,
 *    slide-back dust clouds, landing squash & dust bursts, and hit-stop freeze-frames
 *  - 3-frame fading motion-blur afterimages + radial anime impact speed-lines
 *  - Chi-charged glowing fists/feet during strikes & heroic tapered proportions
 *  - Live Core 0 I2S Audio Mixer: 16 kHz neural voiceover + real-time SFX
 *
 * Press the ESP32-S3 BOOT button (GPIO 0) anytime to skip to the next act.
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
#define VOICE_VOLUME   0.78f // 0.0f to 1.0f
#define SFX_VOLUME     0.72f // 0.0f to 1.0f

#define TFT_SPI_MODE   0
#define TFT_INVERT     true
#define TFT_RGB_ORDER  false
#define SHOW_FPS       0
#define SHOW_SUBTITLES 1
// ==============================================================

static constexpr int SCREEN_W   = 320;
static constexpr int SCREEN_H   = 240;
static constexpr int BAR_TOP_H  = 22;
static constexpr int BAR_BOT_Y  = 208;
static constexpr int GROUND_Y   = 188;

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
  float facing;     // +1.0f = right, -1.0f = left
  float bodyRot;
  float torsoLean;
  float headTilt;
  float lUpperArm, lForearm;
  float rUpperArm, rForearm;
  float lThigh, lShin;
  float rThigh, rShin;
};

struct Particle {
  float x, y;
  float vx, vy;
  float life, maxLife;
  float radius;
  uint16_t color;
  bool antiGravity;
};

struct Shockwave {
  float x, y;
  float radius, maxRadius;
  float life, maxLife;
  uint16_t color;
};

struct StrikeArc {
  float cx, cy;
  float radius;
  float startAng, endAng;
  float life, maxLife;
  uint16_t color;
};

enum SceneId {
  SCENE_STANDOFF = 0,
  SCENE_FIREBALL,
  SCENE_KUNGFU_CLASH,
  SCENE_SURGE,
  SCENE_BEAM_VICTORY,
  SCENE_PEACE,
  SCENE_COUNT
};

enum SfxType {
  SFX_NONE = 0,
  SFX_WHOOSH,
  SFX_PUNCH,
  SFX_CLASH,
  SFX_SHIELD,
  SFX_THUNDER,
  SFX_BEAM
};

struct SfxVoice {
  volatile uint8_t type;
  uint32_t pos;
  uint32_t len;
  float phase1;
  float phase2;
  float lpState;
};

// ===================== MATH & COLOR HELPERS =====================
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

static inline float easeOutBack(float t) {
  t = clampf(t, 0.0f, 1.0f);
  float c1 = 1.4f;
  float c3 = c1 + 1.0f;
  float u = t - 1.0f;
  return 1.0f + c3 * u * u * u + c1 * u * u;
}

uint16_t lerpColor565(uint8_t r1, uint8_t g1, uint8_t b1,
                      uint8_t r2, uint8_t g2, uint8_t b2, float t) {
  t = clampf(t, 0.0f, 1.0f);
  return tft.color565(
    (uint8_t)lerpf(r1, r2, t),
    (uint8_t)lerpf(g1, g2, t),
    (uint8_t)lerpf(b1, b2, t)
  );
}

Pose lerpPose(const Pose& a, const Pose& b, float t) {
  Pose r;
  r.x         = lerpf(a.x,         b.x,         t);
  r.y         = lerpf(a.y,         b.y,         t);
  r.facing    = (t < 0.5f) ? a.facing : b.facing;
  // Avoid unwinding 2*PI flip resets backwards
  if (fabsf(b.bodyRot - a.bodyRot) > 3.0f) {
    r.bodyRot = b.bodyRot;
  } else {
    r.bodyRot = lerpf(a.bodyRot, b.bodyRot, t);
  }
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

Vec2 rotatePoint(Vec2 p, Vec2 origin, float angle) {
  if (fabsf(angle) < 0.0001f) return p;
  float c = cosf(angle);
  float s = sinf(angle);
  float lx = p.x - origin.x;
  float ly = p.y - origin.y;
  return { origin.x + lx * c - ly * s, origin.y + lx * s + ly * c };
}

// ===================== LIVE I2S VOICEOVER + SFX MIXER (CORE 0) =====================
static i2s_chan_handle_t i2sTxChan = nullptr;
static volatile int requestedClip = -1;
static volatile bool stopCurrentClip = false;

static constexpr int MAX_SFX_VOICES = 4;
static SfxVoice sfxVoices[MAX_SFX_VOICES];
static uint32_t rngState = 0x12345678;

static inline float fastNoise() {
  rngState = rngState * 1664525u + 1013904223u;
  return ((int32_t)(rngState >> 16) / 32768.0f) - 1.0f;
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

void triggerSfx(uint8_t type) {
  uint32_t durSamples = 3200;
  switch (type) {
    case SFX_WHOOSH:  durSamples = 2800;  break;
    case SFX_PUNCH:   durSamples = 3200;  break;
    case SFX_CLASH:   durSamples = 6400;  break;
    case SFX_SHIELD:  durSamples = 8000;  break;
    case SFX_THUNDER: durSamples = 14000; break;
    case SFX_BEAM:    durSamples = 28000; break;
    default: return;
  }
  int slot = 0;
  for (int i = 0; i < MAX_SFX_VOICES; i++) {
    if (sfxVoices[i].type == SFX_NONE) { slot = i; break; }
  }
  sfxVoices[slot].type = SFX_NONE;
  sfxVoices[slot].pos = 0;
  sfxVoices[slot].len = durSamples;
  sfxVoices[slot].phase1 = 0.0f;
  sfxVoices[slot].phase2 = 0.0f;
  sfxVoices[slot].lpState = 0.0f;
  sfxVoices[slot].type = type;
}

static inline float renderSfxSample(SfxVoice& v) {
  if (v.type == SFX_NONE) return 0.0f;
  if (v.pos >= v.len) {
    v.type = SFX_NONE;
    return 0.0f;
  }
  float t = (float)v.pos / (float)v.len;
  float out = 0.0f;
  const float invSr = 6.2831853f / (float)VOICE_SAMPLE_RATE;

  switch (v.type) {
    case SFX_WHOOSH: {
      float env = sinf(t * 3.14159f);
      float n = fastNoise();
      float alpha = 0.15f + 0.35f * sinf(t * 3.14159f);
      v.lpState += alpha * (n - v.lpState);
      out = (n - v.lpState) * env * 0.55f;
      break;
    }
    case SFX_PUNCH: {
      float env = expf(-t * 9.5f);
      float freq = lerpf(165.0f, 42.0f, t);
      v.phase1 += freq * invSr;
      float thump = sinf(v.phase1) * env * 0.95f;
      float snap = (t < 0.12f) ? fastNoise() * (1.0f - t / 0.12f) * 0.65f : 0.0f;
      out = thump + snap;
      break;
    }
    case SFX_CLASH: {
      float env = expf(-t * 5.2f);
      v.phase1 += 920.0f * invSr;
      v.phase2 += 1480.0f * invSr;
      float ring = (sinf(v.phase1) * 0.5f + sinf(v.phase2) * 0.5f) * env * 0.65f;
      float hit = (t < 0.08f) ? fastNoise() * (1.0f - t / 0.08f) * 0.7f : 0.0f;
      out = ring + hit;
      break;
    }
    case SFX_SHIELD: {
      float env = expf(-t * 4.2f);
      v.phase1 += 587.0f * invSr;
      v.phase2 += 880.0f * invSr;
      float chime = (sinf(v.phase1) * 0.55f + sinf(v.phase2) * 0.45f) * env * 0.75f;
      float burst = (t < 0.15f) ? fastNoise() * (1.0f - t / 0.15f) * 0.45f : 0.0f;
      out = chime + burst;
      break;
    }
    case SFX_THUNDER: {
      float env = (t < 0.06f) ? (t / 0.06f) : expf(-(t - 0.06f) * 3.2f);
      float n = fastNoise();
      v.lpState += 0.06f * (n - v.lpState);
      float crack = (t < 0.09f) ? n * (1.0f - t / 0.09f) * 0.45f : 0.0f;
      out = (v.lpState * 1.9f + crack) * env * 0.85f;
      break;
    }
    case SFX_BEAM: {
      float env = (t < 0.12f) ? (t / 0.12f) : ((t > 0.78f) ? (1.0f - (t - 0.78f) / 0.22f) : 1.0f);
      float freq = lerpf(190.0f, 440.0f, t * 0.6f);
      v.phase1 += freq * invSr;
      v.phase2 += (freq * 1.5f) * invSr;
      float hum = (sinf(v.phase1) * 0.55f + sinf(v.phase2) * 0.35f + sinf(v.phase1 * 2.0f) * 0.2f);
      float shimmer = fastNoise() * 0.12f;
      out = (hum + shimmer) * env * 0.65f;
      break;
    }
  }
  v.pos++;
  return out;
}

void audioTask(void* param) {
  (void)param;
  static int16_t pcmBuf[256];
  int activeClip = -1;
  size_t clipPos = 0;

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

    bool anyAudio = (activeClip >= 0);
    if (!anyAudio) {
      for (int i = 0; i < MAX_SFX_VOICES; i++) {
        if (sfxVoices[i].type != SFX_NONE) { anyAudio = true; break; }
      }
    }

    if (anyAudio && i2sTxChan != nullptr) {
      for (int i = 0; i < 256; i++) {
        float mix = 0.0f;
        if (activeClip >= 0 && activeClip < 6) {
          if (clipPos < VOICE_CLIP_LENS[activeClip]) {
            mix += (decodeMuLaw(VOICE_CLIPS[activeClip][clipPos++]) / 32768.0f) * VOICE_VOLUME;
          } else {
            activeClip = -1;
          }
        }
        for (int v = 0; v < MAX_SFX_VOICES; v++) {
          if (sfxVoices[v].type != SFX_NONE) {
            mix += renderSfxSample(sfxVoices[v]) * SFX_VOLUME;
          }
        }
        if (mix > 0.95f)  mix = 0.95f;
        if (mix < -0.95f) mix = -0.95f;
        pcmBuf[i] = (int16_t)(mix * 32000.0f);
      }
      size_t written = 0;
      i2s_channel_write(i2sTxChan, pcmBuf, sizeof(pcmBuf), &written, pdMS_TO_TICKS(50));
    } else {
      vTaskDelay(pdMS_TO_TICKS(8));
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
    xTaskCreatePinnedToCore(audioTask, "audio_mixer", 4096, nullptr, 2, nullptr, 0);
  }
}

// ===================== VISUAL FX (PARTICLES, DUST, SHOCKWAVES, STRIKE ARCS) =====================
static constexpr int MAX_PARTICLES  = 72;
static constexpr int MAX_SHOCKWAVES = 6;
static constexpr int MAX_ARCS       = 5;
Particle  particles[MAX_PARTICLES];
Shockwave shockwaves[MAX_SHOCKWAVES];
StrikeArc strikeArcs[MAX_ARCS];

void spawnParticle(float x, float y, float vx, float vy, float life, float r, uint16_t col, bool antiG = false) {
  for (int i = 0; i < MAX_PARTICLES; i++) {
    if (particles[i].life <= 0.0f) {
      particles[i] = {x, y, vx, vy, life, life, r, col, antiG};
      return;
    }
  }
}

void spawnBurst(float x, float y, int count, uint16_t col1, uint16_t col2, float speed = 115.0f, bool antiG = false) {
  for (int i = 0; i < count; i++) {
    float ang = random(0, 360) * 0.0174533f;
    float spd = random(30, 100) * (speed / 100.0f);
    float life = random(24, 64) / 100.0f;
    float r = random(2, 5);
    spawnParticle(x, y, cosf(ang) * spd, sinf(ang) * spd, life, r, (i % 2 == 0) ? col1 : col2, antiG);
  }
}

void spawnDustPuff(float x, float y, int count, float dirBias = 0.0f) {
  for (int i = 0; i < count; i++) {
    float vx = dirBias + random(-35, 36);
    float vy = -random(12, 42);
    float life = random(25, 50) / 100.0f;
    float r = random(2, 5);
    spawnParticle(x + random(-6, 7), y - 2, vx, vy, life, r, tft.color565(135, 130, 145), true);
  }
}

void spawnShockwave(float x, float y, float maxR, float life, uint16_t col) {
  for (int i = 0; i < MAX_SHOCKWAVES; i++) {
    if (shockwaves[i].life <= 0.0f) {
      shockwaves[i] = {x, y, 4.0f, maxR, life, life, col};
      return;
    }
  }
}

void spawnStrikeArc(float cx, float cy, float radius, float startAng, float endAng, float life, uint16_t col) {
  for (int i = 0; i < MAX_ARCS; i++) {
    if (strikeArcs[i].life <= 0.0f) {
      strikeArcs[i] = {cx, cy, radius, startAng, endAng, life, life, col};
      return;
    }
  }
}

void updateFX(float dt) {
  for (int i = 0; i < MAX_PARTICLES; i++) {
    if (particles[i].life > 0.0f) {
      particles[i].life -= dt;
      particles[i].x += particles[i].vx * dt;
      particles[i].y += particles[i].vy * dt;
      particles[i].vy += (particles[i].antiGravity ? -35.0f : 115.0f) * dt;
    }
  }
  for (int i = 0; i < MAX_SHOCKWAVES; i++) {
    if (shockwaves[i].life > 0.0f) {
      shockwaves[i].life -= dt;
      float u = 1.0f - clampf(shockwaves[i].life / shockwaves[i].maxLife, 0.0f, 1.0f);
      shockwaves[i].radius = lerpf(4.0f, shockwaves[i].maxRadius, 1.0f - (1.0f - u) * (1.0f - u));
    }
  }
  for (int i = 0; i < MAX_ARCS; i++) {
    if (strikeArcs[i].life > 0.0f) {
      strikeArcs[i].life -= dt;
    }
  }
}

void drawFX(float cameraX) {
  for (int i = 0; i < MAX_ARCS; i++) {
    if (strikeArcs[i].life > 0.0f) {
      float cx = strikeArcs[i].cx - cameraX;
      float cy = strikeArcs[i].cy;
      float r  = strikeArcs[i].radius;
      const int steps = 8;
      for (int s = 0; s < steps; s++) {
        float t0 = (float)s / steps;
        float t1 = (float)(s + 1) / steps;
        float a0 = lerpf(strikeArcs[i].startAng, strikeArcs[i].endAng, t0);
        float a1 = lerpf(strikeArcs[i].startAng, strikeArcs[i].endAng, t1);
        float thick = 2.0f + sinf(t1 * PI) * 6.5f; // Tapered crescent blade!
        int x0 = (int)(cx + cosf(a0) * r),           y0 = (int)(cy + sinf(a0) * r);
        int x1 = (int)(cx + cosf(a1) * r),           y1 = (int)(cy + sinf(a1) * r);
        int x2 = (int)(cx + cosf(a1) * (r - thick)), y2 = (int)(cy + sinf(a1) * (r - thick));
        canvas.fillTriangle(x0, y0, x1, y1, x2, y2, strikeArcs[i].color);
      }
    }
  }
  for (int i = 0; i < MAX_SHOCKWAVES; i++) {
    if (shockwaves[i].life > 0.0f) {
      int sx = (int)(shockwaves[i].x - cameraX);
      int sy = (int)shockwaves[i].y;
      int r  = (int)shockwaves[i].radius;
      canvas.drawCircle(sx, sy, r, shockwaves[i].color);
      if (r > 3) canvas.drawCircle(sx, sy, r - 2, shockwaves[i].color);
    }
  }
  for (int i = 0; i < MAX_PARTICLES; i++) {
    if (particles[i].life > 0.0f) {
      float ratio = clampf(particles[i].life / particles[i].maxLife, 0.0f, 1.0f);
      int r = (int)(particles[i].radius * ratio);
      if (r < 1) r = 1;
      canvas.fillCircle((int)(particles[i].x - cameraX), (int)particles[i].y, r, particles[i].color);
    }
  }
}

// Radial anime action lines radiating from heavy impact points
void drawActionLines(float ix, float iy, float intensity) {
  if (intensity < 0.15f) return;
  uint16_t lineCol = tft.color565(255, 245, 200);
  for (int i = 0; i < 12; i++) {
    float ang = (i * 0.5236f) + (intensity * 0.4f);
    int r0 = (int)(26 + (1.0f - intensity) * 20);
    int r1 = 155;
    int x0 = (int)(ix + cosf(ang) * r0), y0 = (int)(iy + sinf(ang) * r0);
    int x1 = (int)(ix + cosf(ang) * r1), y1 = (int)(iy + sinf(ang) * r1);
    canvas.drawLine(x0, y0, x1, y1, lineCol);
  }
}

// ===================== DRAWING HELPERS =====================
void drawTaperedLimb(float x0, float y0, float x1, float y1, float r0, float r1, uint16_t color) {
  float dx = x1 - x0;
  float dy = y1 - y0;
  float len = sqrtf(dx * dx + dy * dy);
  if (len < 0.5f) {
    canvas.fillCircle((int)x0, (int)y0, (int)r0, color);
    return;
  }
  float nx = -dy / len;
  float ny =  dx / len;
  int ax = (int)roundf(x0 + nx * r0), ay = (int)roundf(y0 + ny * r0);
  int bx = (int)roundf(x0 - nx * r0), by = (int)roundf(y0 - ny * r0);
  int cx = (int)roundf(x1 - nx * r1), cy = (int)roundf(y1 - ny * r1);
  int dxp = (int)roundf(x1 + nx * r1), dyp = (int)roundf(y1 + ny * r1);

  canvas.fillTriangle(ax, ay, bx, by, cx, cy, color);
  canvas.fillTriangle(ax, ay, cx, cy, dxp, dyp, color);
  canvas.fillCircle((int)roundf(x0), (int)roundf(y0), (int)roundf(r0), color);
  canvas.fillCircle((int)roundf(x1), (int)roundf(y1), (int)roundf(r1), color);
}

void drawLightningBolt(int x0, int y0, int x1, int y1, uint16_t coreCol, uint16_t glowCol) {
  const int segs = 6;
  int px = x0, py = y0;
  for (int i = 1; i <= segs; i++) {
    float t = (float)i / segs;
    int nx = (int)lerpf(x0, x1, t) + ((i < segs) ? random(-14, 15) : 0);
    int ny = (int)lerpf(y0, y1, t);
    canvas.drawLine(px - 1, py, nx - 1, ny, glowCol);
    canvas.drawLine(px + 1, py, nx + 1, ny, glowCol);
    canvas.drawLine(px, py, nx, ny, coreCol);
    if (i == 3) {
      canvas.drawLine(nx, ny, nx + random(-18, 19), ny + 22, glowCol);
    }
    px = nx; py = ny;
  }
}

// ghostLevel: 0 = solid hero, 1 = near ghost, 2 = faint far ghost
Vec2 drawCharacter(const Pose& p, bool isJesus, float globalTime, float cameraX, int ghostLevel = 0, bool chiGlow = false) {
  const float torsoLen    = 30.0f;
  const float headRadius  = 9.0f;
  const float upperArmLen = 18.0f;
  const float forearmLen  = 17.5f;
  const float thighLen    = 22.5f;
  const float shinLen     = 21.5f;
  const float standHipY   = GROUND_Y - (thighLen + shinLen) + 3.0f;
  const float f = p.facing;

  Vec2 hip = { p.x - cameraX, standHipY - p.y };

  if (ghostLevel == 0) {
    float sScale = clampf(1.0f - (p.y / 100.0f), 0.30f, 1.05f);
    canvas.fillEllipse((int)hip.x, GROUND_Y + 4, (int)(22 * sScale), (int)(4 * sScale), tft.color565(8, 8, 14));
    uint16_t floorGlow = isJesus ? tft.color565(125, 105, 45) : tft.color565(120, 22, 20);
    canvas.drawFastHLine((int)(hip.x - 16 * sScale), GROUND_Y, (int)(32 * sScale), floorGlow);
  }

  Vec2 neck = {
    hip.x + f * sinf(p.torsoLean) * torsoLen,
    hip.y - cosf(p.torsoLean) * torsoLen
  };
  Vec2 shoulder = {
    hip.x + f * sinf(p.torsoLean) * (torsoLen - 4.0f),
    hip.y - cosf(p.torsoLean) * (torsoLen - 4.0f)
  };
  Vec2 head = {
    neck.x + f * sinf(p.torsoLean + p.headTilt) * (headRadius + 2.5f),
    neck.y - cosf(p.torsoLean + p.headTilt) * (headRadius + 2.5f)
  };

  float lArmA = p.lUpperArm;
  Vec2 lElbow = { shoulder.x + f * sinf(lArmA) * upperArmLen, shoulder.y + cosf(lArmA) * upperArmLen };
  Vec2 lHand  = { lElbow.x   + f * sinf(lArmA + p.lForearm) * forearmLen, lElbow.y + cosf(lArmA + p.lForearm) * forearmLen };

  float rArmA = p.rUpperArm;
  Vec2 rElbow = { shoulder.x + f * sinf(rArmA) * upperArmLen, shoulder.y + cosf(rArmA) * upperArmLen };
  Vec2 rHand  = { rElbow.x   + f * sinf(rArmA + p.rForearm) * forearmLen, rElbow.y + cosf(rArmA + p.rForearm) * forearmLen };

  float lLegA = p.lThigh;
  Vec2 lKnee = { hip.x   + f * sinf(lLegA) * thighLen, hip.y   + cosf(lLegA) * thighLen };
  Vec2 lFoot = { lKnee.x + f * sinf(lLegA + p.lShin) * shinLen, lKnee.y + cosf(lLegA + p.lShin) * shinLen };

  float rLegA = p.rThigh;
  Vec2 rKnee = { hip.x   + f * sinf(rLegA) * thighLen, hip.y   + cosf(rLegA) * thighLen };
  Vec2 rFoot = { rKnee.x + f * sinf(rLegA + p.rShin) * shinLen, rKnee.y + cosf(rLegA + p.rShin) * shinLen };

  neck     = rotatePoint(neck,     hip, p.bodyRot);
  shoulder = rotatePoint(shoulder, hip, p.bodyRot);
  head     = rotatePoint(head,     hip, p.bodyRot);
  lElbow   = rotatePoint(lElbow,   hip, p.bodyRot);
  lHand    = rotatePoint(lHand,    hip, p.bodyRot);
  rElbow   = rotatePoint(rElbow,   hip, p.bodyRot);
  rHand    = rotatePoint(rHand,    hip, p.bodyRot);
  lKnee    = rotatePoint(lKnee,    hip, p.bodyRot);
  lFoot    = rotatePoint(lFoot,    hip, p.bodyRot);
  rKnee    = rotatePoint(rKnee,    hip, p.bodyRot);
  rFoot    = rotatePoint(rFoot,    hip, p.bodyRot);

  if (ghostLevel > 0) {
    uint16_t gCol = isJesus
      ? ((ghostLevel == 1) ? tft.color565(125, 130, 155) : tft.color565(65, 70, 92))
      : ((ghostLevel == 1) ? tft.color565(135, 30, 35)   : tft.color565(72, 16, 22));
    drawTaperedLimb(hip.x, hip.y, neck.x, neck.y, 2.5f, 3.0f, gCol);
    canvas.fillCircle((int)head.x, (int)head.y, (int)(headRadius - 1), gCol);
    drawTaperedLimb(hip.x, hip.y, rKnee.x, rKnee.y, 2.4f, 2.0f, gCol);
    drawTaperedLimb(rKnee.x, rKnee.y, rFoot.x, rFoot.y, 2.0f, 1.5f, gCol);
    drawTaperedLimb(shoulder.x, shoulder.y, rElbow.x, rElbow.y, 2.2f, 1.8f, gCol);
    drawTaperedLimb(rElbow.x, rElbow.y, rHand.x, rHand.y, 1.8f, 1.4f, gCol);
    return rHand;
  }

  if (isJesus) {
    uint16_t colBack  = tft.color565(192, 210, 236);
    uint16_t colFront = tft.color565(255, 255, 255);
    uint16_t colGold  = tft.color565(255, 218, 72);
    uint16_t colSash  = tft.color565(220, 48, 60);

    float pulse = 0.5f + 0.5f * sinf(globalTime * 4.5f);
    canvas.drawCircle((int)head.x, (int)head.y, (int)(headRadius + 12 + pulse * 3), tft.color565(68, 60, 35));
    canvas.drawCircle((int)head.x, (int)head.y, (int)(headRadius + 6 + pulse * 2),  tft.color565(140, 120, 52));

    // Dynamic sash reacting to movement
    float w1 = sinf(globalTime * 7.0f) * 5.0f;
    float w2 = sinf(globalTime * 7.0f - 1.3f) * 7.0f;
    Vec2 sashMid = { hip.x - f * 15.0f, hip.y + 8.0f + w1 * 0.5f };
    Vec2 sashEnd = { hip.x - f * 29.0f, hip.y + 18.0f + w2 };
    drawTaperedLimb(shoulder.x, shoulder.y + 4, hip.x, hip.y, 2.4f, 2.0f, colSash);
    drawTaperedLimb(hip.x, hip.y, sashMid.x, sashMid.y, 2.3f, 1.9f, colSash);
    drawTaperedLimb(sashMid.x, sashMid.y, sashEnd.x, sashEnd.y, 1.9f, 1.2f, colSash);

    // Back limbs (tapered for sleek martial-arts silhouette)
    drawTaperedLimb(hip.x, hip.y, lKnee.x, lKnee.y, 3.3f, 2.7f, colBack);
    drawTaperedLimb(lKnee.x, lKnee.y, lFoot.x, lFoot.y, 2.7f, 2.1f, colBack);
    drawTaperedLimb(shoulder.x, shoulder.y, lElbow.x, lElbow.y, 2.8f, 2.3f, colBack);
    drawTaperedLimb(lElbow.x, lElbow.y, lHand.x, lHand.y, 2.3f, 1.9f, colBack);

    // Torso (broad shoulders tapering to waist) & Head
    drawTaperedLimb(hip.x, hip.y, neck.x, neck.y, 3.2f, 4.3f, colFront);
    canvas.fillCircle((int)head.x, (int)head.y, (int)headRadius, colFront);
    // Subtle calm golden eye glint
    canvas.fillCircle((int)(head.x + f * 3.5f), (int)(head.y - 1.0f), 1, tft.color565(255, 220, 80));

    // Double-ring golden halo
    int hx = (int)head.x;
    int hy = (int)(head.y - headRadius - 6 - pulse * 1.5f);
    canvas.drawEllipse(hx, hy, 13, 3, colGold);
    canvas.drawEllipse(hx, hy - 1, 11, 3, tft.color565(255, 248, 195));

    // Front limbs
    drawTaperedLimb(hip.x, hip.y, rKnee.x, rKnee.y, 3.5f, 2.9f, colFront);
    drawTaperedLimb(rKnee.x, rKnee.y, rFoot.x, rFoot.y, 2.9f, 2.2f, colFront);
    drawTaperedLimb(shoulder.x, shoulder.y, rElbow.x, rElbow.y, 3.0f, 2.5f, colFront);
    drawTaperedLimb(rElbow.x, rElbow.y, rHand.x, rHand.y, 2.5f, 2.0f, colFront);

    // Golden Chi-charge glow on striking fist & foot!
    if (chiGlow) {
      canvas.fillCircle((int)rHand.x, (int)rHand.y, 5, colGold);
      canvas.fillCircle((int)rHand.x, (int)rHand.y, 2, tft.color565(255, 255, 235));
      canvas.fillCircle((int)rFoot.x, (int)rFoot.y, 5, colGold);
      canvas.fillCircle((int)rFoot.x, (int)rFoot.y, 2, tft.color565(255, 255, 235));
    }
  } else {
    uint16_t colBack  = tft.color565(135, 18, 28);
    uint16_t colFront = tft.color565(235, 38, 44);
    uint16_t colHorn  = tft.color565(255, 125, 35);
    uint16_t colEmber = tft.color565(255, 205, 65);

    // Ragged shadow wing silhouette
    float wingFlap = sinf(globalTime * 6.5f) * 5.5f;
    Vec2 wTop = { shoulder.x - f * 24.0f, shoulder.y - 14.0f + wingFlap };
    Vec2 wBot = { hip.x - f * 18.0f, hip.y + 8.0f + wingFlap * 0.4f };
    canvas.fillTriangle((int)shoulder.x, (int)shoulder.y, (int)wTop.x, (int)wTop.y, (int)wBot.x, (int)wBot.y, tft.color565(70, 10, 18));

    // Barbed waving tail
    float tailWave = sinf(globalTime * 8.5f) * 6.5f;
    Vec2 t1 = { hip.x - f * 12.0f, hip.y + 4.0f + tailWave * 0.4f };
    Vec2 t2 = { hip.x - f * 25.0f, hip.y - 4.0f + tailWave };
    drawTaperedLimb(hip.x, hip.y, t1.x, t1.y, 2.0f, 1.6f, colBack);
    drawTaperedLimb(t1.x, t1.y, t2.x, t2.y, 1.6f, 1.2f, colFront);
    canvas.fillTriangle((int)t2.x, (int)t2.y - 4,
                        (int)t2.x, (int)t2.y + 4,
                        (int)(t2.x - f * 7.0f), (int)t2.y, colHorn);

    // Back limbs
    drawTaperedLimb(hip.x, hip.y, lKnee.x, lKnee.y, 3.3f, 2.7f, colBack);
    drawTaperedLimb(lKnee.x, lKnee.y, lFoot.x, lFoot.y, 2.7f, 2.1f, colBack);
    drawTaperedLimb(shoulder.x, shoulder.y, lElbow.x, lElbow.y, 2.8f, 2.3f, colBack);
    drawTaperedLimb(lElbow.x, lElbow.y, lHand.x, lHand.y, 2.3f, 1.9f, colBack);

    // Torso & Head
    drawTaperedLimb(hip.x, hip.y, neck.x, neck.y, 3.2f, 4.4f, colFront);
    canvas.fillCircle((int)head.x, (int)head.y, (int)headRadius, colFront);
    // Fierce glowing ember eye
    canvas.drawLine((int)(head.x + f * 2.0f), (int)(head.y - 2.0f),
                    (int)(head.x + f * 5.0f), (int)(head.y - 1.0f), colEmber);

    // Horns
    drawTaperedLimb(head.x - 4.0f, head.y - headRadius + 1.0f, head.x - 10.0f, head.y - headRadius - 9.0f, 2.0f, 1.0f, colHorn);
    drawTaperedLimb(head.x + 4.0f, head.y - headRadius + 1.0f, head.x + 10.0f, head.y - headRadius - 9.0f, 2.0f, 1.0f, colHorn);

    // Front limbs
    drawTaperedLimb(hip.x, hip.y, rKnee.x, rKnee.y, 3.5f, 2.9f, colFront);
    drawTaperedLimb(rKnee.x, rKnee.y, rFoot.x, rFoot.y, 2.9f, 2.2f, colFront);
    drawTaperedLimb(shoulder.x, shoulder.y, rElbow.x, rElbow.y, 3.0f, 2.5f, colFront);
    drawTaperedLimb(rElbow.x, rElbow.y, rHand.x, rHand.y, 2.5f, 2.0f, colFront);

    if (chiGlow) {
      canvas.fillCircle((int)rHand.x, (int)rHand.y, 5, colHorn);
      canvas.fillCircle((int)rHand.x, (int)rHand.y, 2, colEmber);
      canvas.fillCircle((int)rFoot.x, (int)rFoot.y, 5, colHorn);
      canvas.fillCircle((int)rFoot.x, (int)rFoot.y, 2, colEmber);
    }
  }

  return rHand;
}

// ===================== KUNG FU POSE LIBRARY =====================
Pose makeGuardPose(float x, float f, float breath) {
  return {
    x, -5.0f + breath, f, 0.0f, 0.14f, -0.06f,
    0.45f, 1.45f,  1.05f, 1.15f,
   -0.46f, -0.22f, 0.50f, -0.45f
  };
}

Pose makeBlockPose(float x, float f) {
  // Crossed-arm Kung Fu defensive parry leaning back against impact!
  return {
    x, -9.0f, f, 0.0f, -0.22f, 0.10f,
    0.95f, 1.55f,  1.15f, 1.45f,
   -0.62f, -0.25f, 0.58f, -0.68f
  };
}

Pose makeRecoilPose(float x, float f) {
  // Hit stagger / chest knocked back!
  return {
    x, -6.0f, f, 0.0f, -0.42f, -0.25f,
   -0.55f, 0.85f,  0.35f, 0.65f,
   -0.55f, -0.20f, 0.45f, -0.35f
  };
}

Pose makeCrouchLandPose(float x, float f) {
  // Low superhero / martial arts squash landing!
  return {
    x, -18.0f, f, 0.0f, 0.36f, -0.15f,
   -0.65f, 0.55f,  0.85f, 0.45f,
   -0.78f, -1.25f, 0.88f, -1.45f
  };
}

Pose makePunchPose(float x, float f) {
  return {
    x, -4.0f, f, 0.0f, 0.32f, -0.10f,
   -0.45f, 1.68f,  1.58f, 0.04f,
   -0.54f, -0.18f, 0.60f, -0.48f
  };
}

Pose makeHighKickPose(float x, float f) {
  return {
    x, 3.0f, f, 0.0f, -0.50f, 0.16f,
   -0.78f, 0.95f,  0.35f, 1.25f,
   -0.14f, -0.10f, 2.26f, -0.04f
  };
}

Pose makeLowSweepPose(float x, float f) {
  return {
    x, -20.0f, f, 0.0f, -0.44f, 0.10f,
   -0.85f, 0.35f,  0.65f, 0.55f,
   -0.95f, -1.45f, 1.58f, -0.04f
  };
}

Pose makeFlyingKickPose(float x, float y, float f) {
  return {
    x, y, f, 0.0f, -0.36f, 0.12f,
   -0.88f, 0.75f,  0.75f, 0.85f,
    0.98f, -1.78f, 1.82f, -0.04f
  };
}

Pose makeFlipPose(float x, float y, float f, float spin) {
  return {
    x, y, f, spin, 0.52f, 0.25f,
    0.75f, 1.32f,  0.85f, 1.38f,
    1.38f, -1.92f, 1.28f, -1.86f
  };
}

// ===================== SCENE CHOREOGRAPHY =====================
const char* SCENE_TITLES[SCENE_COUNT] = {
  "ACT I  -  THE STANDOFF",
  "ACT II  -  FIERY STRIKE",
  "ACT III  -  KUNG FU CLASH",
  "ACT IV  -  SHADOW SURGE",
  "ACT V  -  LIGHT PREVAILS",
  "FINALE  -  DAWN OF PEACE"
};

const char* SCENE_SUBTITLES[SCENE_COUNT] = {
  "In the shadow of darkness, light stands unshaken.",
  "Fury strikes with fire, yet faith shields the soul.",
  "Shadow and light collide in the heart of the storm.",
  "Darkness rises from below, as light ascends above.",
  "One blinding ray of truth shatters the night forever!",
  "Peace returns. The light has prevailed."
};

const float SCENE_DURATIONS[SCENE_COUNT] = {
  4.0f,  // STANDOFF
  4.6f,  // FIREBALL
  6.4f,  // KUNGFU CLASH (extended fluid martial arts duel!)
  4.2f,  // SURGE
  4.6f,  // BEAM VICTORY
  4.4f   // PEACE
};

SceneId currentScene = SCENE_STANDOFF;
float sceneTime = 0.0f;
float dawnFactor = 0.0f;
float screenShake = 0.0f;
float impactFlash = 0.0f;
float impactX = 160.0f, impactY = 120.0f;
float hitStopTimer = 0.0f;
float camX = 0.0f;
float lightningTimer = 0.0f;
uint16_t fxMask = 0; // Up to 16 one-shot triggers per scene

// Fluid smoothed display poses + 2-slot ghost trail history
Pose displayJesus, displaySatan;
Pose jesusTrail[2], satanTrail[2];
int trailTick = 0;

static inline bool triggerOnce(uint8_t bit) {
  if (fxMask & (1u << bit)) return false;
  fxMask |= (1u << bit);
  return true;
}

void nextScene() {
  currentScene = (SceneId)((currentScene + 1) % SCENE_COUNT);
  sceneTime = 0.0f;
  fxMask = 0;
  triggerVoiceover((int)currentScene);
}

// ===================== CINEMATIC BACKGROUND & OVERLAYS =====================
void drawCinematicBackdrop(float dawn, float globalTime, float cameraX) {
  for (int y = BAR_TOP_H; y < GROUND_Y; y += 4) {
    float v = (float)(y - BAR_TOP_H) / (float)(GROUND_Y - BAR_TOP_H);

    uint8_t lR = (uint8_t)lerpf(10 + v * 28,  45 + v * 165, dawn);
    uint8_t lG = (uint8_t)lerpf(18 + v * 36,  82 + v * 125, dawn);
    uint8_t lB = (uint8_t)lerpf(46 + v * 52, 138 + v * 45,  dawn);

    uint8_t mR = (uint8_t)lerpf(22 + v * 42,  65 + v * 155, dawn);
    uint8_t mG = (uint8_t)lerpf(14 + v * 22,  86 + v * 115, dawn);
    uint8_t mB = (uint8_t)lerpf(30 + v * 28, 128 + v * 40,  dawn);

    uint8_t rR = (uint8_t)lerpf(32 + v * 75,  78 + v * 145, dawn);
    uint8_t rG = (uint8_t)lerpf(8  + v * 16,  88 + v * 105, dawn);
    uint8_t rB = (uint8_t)lerpf(14 + v * 14, 120 + v * 35,  dawn);

    if (impactFlash > 0.02f) {
      lR = (uint8_t)lerpf(lR, 255, impactFlash * 0.72f);
      lG = (uint8_t)lerpf(lG, 245, impactFlash * 0.72f);
      lB = (uint8_t)lerpf(lB, 210, impactFlash * 0.72f);
      mR = (uint8_t)lerpf(mR, 255, impactFlash * 0.72f);
      mG = (uint8_t)lerpf(mG, 240, impactFlash * 0.72f);
      mB = (uint8_t)lerpf(mB, 200, impactFlash * 0.72f);
      rR = (uint8_t)lerpf(rR, 255, impactFlash * 0.72f);
      rG = (uint8_t)lerpf(rG, 235, impactFlash * 0.72f);
      rB = (uint8_t)lerpf(rB, 195, impactFlash * 0.72f);
    }

    int split1 = 112 - (int)(cameraX * 0.3f);
    int split2 = 208 - (int)(cameraX * 0.3f);
    canvas.fillRect(0,      y, split1,           4, tft.color565(lR, lG, lB));
    canvas.fillRect(split1, y, split2 - split1,  4, tft.color565(mR, mG, mB));
    canvas.fillRect(split2, y, SCREEN_W - split2, 4, tft.color565(rR, rG, rB));
  }

  // Volumetric Golden God-Rays
  uint16_t rayCol = lerpColor565(42, 56, 86, 255, 222, 130, 0.35f + dawn * 0.55f);
  int rayShift = (int)(sinf(globalTime * 0.7f) * 8.0f - cameraX * 0.2f);
  canvas.fillTriangle(12 + rayShift, BAR_TOP_H, 48 + rayShift, BAR_TOP_H, 118 + rayShift, GROUND_Y, rayCol);
  canvas.fillTriangle(64 + rayShift, BAR_TOP_H, 92 + rayShift, BAR_TOP_H, 178 + rayShift, GROUND_Y, rayCol);
  if (dawn > 0.25f) {
    canvas.fillTriangle(120 + rayShift, BAR_TOP_H, 165 + rayShift, BAR_TOP_H, 275 + rayShift, GROUND_Y, rayCol);
  }

  // Rising Golden Sun
  if (dawn > 0.12f) {
    int sunX = 88 - (int)(cameraX * 0.25f);
    int sunY = (int)lerpf(GROUND_Y + 12, 84, dawn);
    int sunR = (int)(14 + dawn * 24);
    canvas.fillCircle(sunX, sunY, sunR + 12, tft.color565(210, 170, 80));
    canvas.fillCircle(sunX, sunY, sunR,      tft.color565(255, 232, 135));
    canvas.fillCircle(sunX, sunY, sunR / 2,  tft.color565(255, 254, 230));
  }

  // Forked Crimson Lightning
  if (dawn < 0.35f && lightningTimer > 0.0f) {
    int lx = 248 - (int)(cameraX * 0.4f);
    drawLightningBolt(lx, BAR_TOP_H, lx + random(-24, 25), GROUND_Y - 30,
                      tft.color565(255, 230, 200), tft.color565(255, 65, 55));
  }

  // Parallax Mountain Silhouettes
  int farShift  = (int)(cameraX * 0.25f);
  int nearShift = (int)(cameraX * 0.55f);
  uint16_t farL  = lerpColor565(18, 28, 52, 62, 82, 112, dawn);
  uint16_t farR  = lerpColor565(48, 16, 22, 72, 84, 110, dawn);
  uint16_t nearL = lerpColor565(12, 18, 34, 34, 48, 68, dawn);
  uint16_t nearR = lerpColor565(28, 10, 16, 38, 50, 68, dawn);

  canvas.fillTriangle(-20 - farShift, GROUND_Y,  65 - farShift, 118, 155 - farShift, GROUND_Y, farL);
  canvas.fillTriangle(125 - farShift, GROUND_Y, 210 - farShift, 126, 295 - farShift, GROUND_Y, farR);
  canvas.fillTriangle(220 - farShift, GROUND_Y, 290 - farShift, 112, 360 - farShift, GROUND_Y, farR);
  canvas.fillTriangle(-30 - nearShift, GROUND_Y,  45 - nearShift, 146, 125 - nearShift, GROUND_Y, nearL);
  canvas.fillTriangle(195 - nearShift, GROUND_Y, 265 - nearShift, 142, 355 - nearShift, GROUND_Y, nearR);

  // Ground Plane + Rim Light
  uint16_t groundTop = lerpColor565(22, 18, 28, 42, 52, 64, dawn);
  uint16_t groundBot = lerpColor565(10, 10, 16, 18, 24, 32, dawn);
  canvas.fillRect(0, GROUND_Y,      SCREEN_W, 10, groundTop);
  canvas.fillRect(0, GROUND_Y + 10, SCREEN_W, BAR_BOT_Y - (GROUND_Y + 10), groundBot);
  canvas.drawFastHLine(0, GROUND_Y, SCREEN_W, lerpColor565(185, 140, 105, 255, 230, 130, dawn));
}

void drawCinemaBarsAndText(float fps, float fadeBlack) {
  canvas.fillRect(0, 0, SCREEN_W, BAR_TOP_H, TFT_BLACK);
  canvas.fillRect(0, BAR_BOT_Y, SCREEN_W, SCREEN_H - BAR_BOT_Y, TFT_BLACK);
  canvas.drawFastHLine(0, BAR_TOP_H, SCREEN_W, tft.color565(75, 62, 34));
  canvas.drawFastHLine(0, BAR_BOT_Y - 1, SCREEN_W, tft.color565(75, 62, 34));

  const char* title = SCENE_TITLES[currentScene];
  int tw = (int)strlen(title) * 6;
  canvas.setTextSize(1);
  canvas.setTextColor(tft.color565(220, 195, 130));
  canvas.setCursor((SCREEN_W - tw) / 2, 7);
  canvas.print(title);

#if SHOW_FPS
  canvas.setTextColor(tft.color565(110, 210, 150));
  canvas.setCursor(SCREEN_W - 44, 7);
  canvas.printf("%2.0ffps", fps);
#endif

#if SHOW_SUBTITLES
  const char* sub = SCENE_SUBTITLES[currentScene];
  int sw = (int)strlen(sub) * 6;
  int sx = (SCREEN_W - sw) / 2;
  if (sx < 4) sx = 4;
  canvas.setTextColor(tft.color565(250, 245, 225));
  canvas.setCursor(sx, BAR_BOT_Y + 12);
  canvas.print(sub);
#endif

  if (fadeBlack > 0.05f) {
    int barGrow = (int)(fadeBlack * 95.0f);
    canvas.fillRect(0, BAR_TOP_H, SCREEN_W, barGrow, TFT_BLACK);
    canvas.fillRect(0, BAR_BOT_Y - barGrow, SCREEN_W, barGrow, TFT_BLACK);
  }
}

// ===================== MAIN ARDUINO SETUP & LOOP =====================
unsigned long lastMicros = 0;
float smoothFps = 60.0f;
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

  displayJesus = makeGuardPose(26.0f, 1.0f, 0.0f);
  displaySatan = makeGuardPose(294.0f, -1.0f, 0.0f);
  jesusTrail[0] = jesusTrail[1] = displayJesus;
  satanTrail[0] = satanTrail[1] = displaySatan;

  initAudioI2S();
  triggerVoiceover((int)currentScene);

  lastMicros = micros();
}

void loop() {
  unsigned long now = micros();
  float dt = (now - lastMicros) / 1000000.0f;
  lastMicros = now;
  dt = clampf(dt, 0.001f, 0.05f);
  smoothFps = lerpf(smoothFps, 1.0f / dt, 0.08f);
  float globalTime = millis() / 1000.0f;

  bool btn = digitalRead(PIN_BUTTON);
  if (lastBtnState == HIGH && btn == LOW) {
    nextScene();
  }
  lastBtnState = btn;

  // Hit-stop freeze-frame on heavy Kung Fu impacts
  float animDt = dt;
  if (hitStopTimer > 0.0f) {
    hitStopTimer -= dt;
    animDt = 0.0f;
  }

  sceneTime += animDt;
  if (sceneTime >= SCENE_DURATIONS[currentScene]) {
    nextScene();
  }

  screenShake    = fmaxf(0.0f, screenShake - dt * 19.0f);
  impactFlash    = fmaxf(0.0f, impactFlash - dt * 4.4f);
  lightningTimer = fmaxf(0.0f, lightningTimer - dt);

  if (dawnFactor < 0.3f && lightningTimer <= 0.0f && random(0, 1000) < 10) {
    lightningTimer = 0.14f;
  }

  if (random(0, 100) < 28) {
    if (dawnFactor > 0.45f || random(0, 2) == 0) {
      spawnParticle(random(10, 175), GROUND_Y - random(0, 40),
                    random(-6, 12), random(-22, -8), 1.0f, 1.8f, tft.color565(255, 238, 150), true);
    } else {
      spawnParticle(random(185, 315), GROUND_Y - random(0, 20),
                    random(-14, 6), random(-32, -12), 0.85f, 1.8f, tft.color565(255, 85, 35), true);
    }
  }

  // Target dawn & dynamic camera pan
  float targetDawn = 0.0f, targetCamX = 0.0f;
  if (currentScene == SCENE_FIREBALL)          targetCamX = (sceneTime < 1.5f) ? 10.0f : -8.0f;
  else if (currentScene == SCENE_KUNGFU_CLASH) targetCamX = sinf(sceneTime * 2.0f) * 9.0f;
  else if (currentScene == SCENE_SURGE)        targetCamX = 8.0f;
  else if (currentScene == SCENE_BEAM_VICTORY) {
    targetDawn = smoothstep((sceneTime - 1.1f) / 2.2f);
    targetCamX = (sceneTime > 0.8f) ? 12.0f : -6.0f;
  } else if (currentScene == SCENE_PEACE) {
    targetDawn = 1.0f;
  }
  dawnFactor = lerpf(dawnFactor, targetDawn, clampf(dt * 3.5f, 0.0f, 1.0f));
  camX       = lerpf(camX,       targetCamX, clampf(dt * 3.5f, 0.0f, 1.0f));

  float breath = sinf(globalTime * 3.5f) * 1.5f;
  Pose targetJesus = makeGuardPose(80.0f,  1.0f, breath);
  Pose targetSatan = makeGuardPose(240.0f, -1.0f, breath);

  bool showSatan = true;
  bool showGhostJesus = false, showGhostSatan = false;
  bool chiJesus = false, chiSatan = false;
  bool showShield = false, showFireball = false, showBeam = false, showDarkPillars = false;
  float fireballX = 210.0f, fireballY = 138.0f;
  float beamProgress = 0.0f, pillarHeight = 0.0f;

  // ==================== 6-ACT KUNG FU CHOREOGRAPHY (v2) ====================
  if (currentScene == SCENE_STANDOFF) {
    float u = smoothstep(sceneTime / 1.05f);
    targetJesus = makeGuardPose(lerpf(26.0f, 80.0f, u), 1.0f, breath);
    targetSatan = makeGuardPose(lerpf(294.0f, 240.0f, u), -1.0f, breath);
    if (u < 0.8f && random(0, 100) < 35) {
      spawnDustPuff(targetJesus.x - 10, GROUND_Y, 1, -18.0f);
      spawnDustPuff(targetSatan.x + 10, GROUND_Y, 1,  18.0f);
    }

    if (sceneTime > 1.4f && sceneTime < 2.25f) {
      float k = sinf(clampf((sceneTime - 1.4f) / 0.85f, 0.0f, 1.0f) * PI);
      targetSatan = lerpPose(makeGuardPose(240.0f, -1.0f, 0), makeHighKickPose(232.0f, -1.0f), k);
      chiSatan = (k > 0.4f);
      if (sceneTime > 1.68f && triggerOnce(0)) {
        triggerSfx(SFX_THUNDER);
        spawnStrikeArc(226, 126, 28, 2.1f, 4.2f, 0.24f, tft.color565(255, 90, 40));
        spawnBurst(216, 122, 14, tft.color565(255, 130, 35), tft.color565(255, 40, 40), 85.0f, true);
        lightningTimer = 0.20f;
      }
    }
  } else if (currentScene == SCENE_FIREBALL) {
    if (sceneTime < 0.8f) {
      float u = smoothstep(sceneTime / 0.8f);
      targetSatan = lerpPose(makeGuardPose(240.0f, -1.0f, 0), makeHighKickPose(228.0f, -1.0f), u);
      chiSatan = (u > 0.5f);
      if (sceneTime > 0.55f && triggerOnce(0)) {
        triggerSfx(SFX_WHOOSH);
        spawnStrikeArc(224, 130, 28, 2.1f, 4.1f, 0.22f, tft.color565(255, 110, 40));
      }
    } else if (sceneTime < 2.35f) {
      float u = (sceneTime - 0.8f) / 1.55f;
      targetSatan = makeGuardPose(236.0f, -1.0f, breath);

      if (u < 0.55f) {
        float fu = u / 0.55f;
        float arc = 4.0f * fu * (1.0f - fu);
        targetJesus = makeFlipPose(lerpf(80.0f, 102.0f, fu), arc * 58.0f, 1.0f, smoothstep(fu) * 2.0f * PI);
        showGhostJesus = true;
        if (triggerOnce(1)) {
          triggerSfx(SFX_WHOOSH);
          spawnDustPuff(80.0f, GROUND_Y, 6, -15.0f);
        }
      } else {
        if (triggerOnce(3)) spawnDustPuff(102.0f, GROUND_Y, 8, 0.0f);
        targetJesus = makePunchPose(102.0f, 1.0f);
        chiJesus = true;
        showShield = true;
      }

      showFireball = true;
      fireballX = lerpf(214.0f, 132.0f, u);
      fireballY = 138.0f + sinf(u * 14.0f) * 4.0f;
      if (random(0, 100) < 60) {
        spawnParticle(fireballX + 8, fireballY + random(-5, 6), random(15, 45), random(-22, 22), 0.30f, 2.6f, tft.color565(255, 120, 30), true);
      }
    } else {
      targetJesus = makePunchPose(102.0f, 1.0f);
      chiJesus = true;
      showShield = (sceneTime < 3.4f);
      if (triggerOnce(2)) {
        triggerSfx(SFX_SHIELD);
        spawnBurst(132.0f, 138.0f, 30, tft.color565(255, 235, 110), tft.color565(255, 85, 30), 155.0f, false);
        spawnShockwave(132.0f, 138.0f, 48.0f, 0.42f, tft.color565(255, 225, 110));
        impactX = 132.0f; impactY = 138.0f;
        screenShake = 6.0f;
        impactFlash = 0.80f;
        hitStopTimer = 0.065f;
      }
    }
  } else if (currentScene == SCENE_KUNGFU_CLASH) {
    // === FLUID 6.4s KUNG FU DUEL WITH BLOCKS, RECOILS & DUST ===
    // 0.00 - 0.70s: Explosive Dash in with dust clouds
    // 0.70 - 1.35s: Satan Punch -> Jesus X-Block & Slide-Back
    // 1.35 - 2.00s: Jesus Counter Palm -> Satan Hit Recoil & Slide-Back!
    // 2.00 - 2.95s: Satan Low Sweep -> Jesus 360° Flip Over & Crouch Landing
    // 2.95 - 3.95s: Dual High Roundhouse Kick Clash (Hit-stop + Action Lines!)
    // 3.95 - 5.15s: Mid-Air Flying Dragon Kick Collision (BIG Hit-stop!)
    // 5.15 - 6.40s: Synchronized Backflip Separation + Superhero Crouch Land
    if (sceneTime < 0.70f) {
      float u = smoothstep(sceneTime / 0.70f);
      float run = sinf(sceneTime * 22.0f);
      targetJesus = makeGuardPose(lerpf(80.0f, 136.0f, u), 1.0f, 0);
      targetSatan = makeGuardPose(lerpf(240.0f, 184.0f, u), -1.0f, 0);
      targetJesus.lThigh =  run * 0.75f; targetJesus.rThigh = -run * 0.75f; targetJesus.torsoLean = 0.35f;
      targetSatan.lThigh =  run * 0.75f; targetSatan.rThigh = -run * 0.75f; targetSatan.torsoLean = 0.35f;
      showGhostJesus = showGhostSatan = true;
      if (triggerOnce(0)) {
        triggerSfx(SFX_WHOOSH);
        spawnDustPuff(85.0f, GROUND_Y, 6, -25.0f);
        spawnDustPuff(235.0f, GROUND_Y, 6, 25.0f);
      }
    } else if (sceneTime < 1.35f) {
      // Satan lunges with fiery strike -> Jesus X-blocks & slides back slightly
      float u = (sceneTime - 0.70f) / 0.65f;
      float s = sinf(u * PI);
      targetSatan = lerpPose(makeGuardPose(184.0f, -1.0f, 0), makePunchPose(170.0f, -1.0f), s);
      targetJesus = lerpPose(makeGuardPose(136.0f, 1.0f, 0),  makeBlockPose(126.0f, 1.0f),  s);
      chiSatan = (s > 0.4f);
      if (u > 0.35f && triggerOnce(1)) {
        triggerSfx(SFX_PUNCH);
        spawnBurst(150, 132, 18, tft.color565(255, 110, 40), tft.color565(255, 240, 160), 125.0f);
        spawnStrikeArc(164, 132, 24, 2.3f, 4.0f, 0.18f, tft.color565(255, 80, 45));
        spawnDustPuff(126, GROUND_Y, 5, -30.0f);
        screenShake = 4.0f;
      }
    } else if (sceneTime < 2.00f) {
      // Jesus snaps back with golden counter-palm -> Satan recoils & slides!
      float u = (sceneTime - 1.35f) / 0.65f;
      float s = sinf(u * PI);
      targetJesus = lerpPose(makeGuardPose(130.0f, 1.0f, 0), makePunchPose(148.0f, 1.0f),  s);
      targetSatan = lerpPose(makeGuardPose(180.0f, -1.0f, 0), makeRecoilPose(196.0f, -1.0f), s);
      chiJesus = (s > 0.4f);
      showGhostJesus = (s > 0.5f);
      if (u > 0.35f && triggerOnce(2)) {
        triggerSfx(SFX_PUNCH);
        triggerSfx(SFX_SHIELD);
        spawnBurst(170, 130, 22, tft.color565(255, 245, 160), tft.color565(255, 200, 70), 135.0f);
        spawnStrikeArc(156, 130, 26, -0.9f, 0.9f, 0.20f, tft.color565(255, 240, 130));
        spawnShockwave(170, 130, 36.0f, 0.30f, tft.color565(255, 235, 140));
        spawnDustPuff(196, GROUND_Y, 7, 35.0f);
        impactX = 170; impactY = 130;
        screenShake = 5.0f;
        impactFlash = 0.55f;
        hitStopTimer = 0.055f;
      }
    } else if (sceneTime < 2.95f) {
      // Satan recovers into Low Sweep -> Jesus flips 360° high over it!
      float u = (sceneTime - 2.00f) / 0.95f;
      targetSatan = lerpPose(makeGuardPose(184.0f, -1.0f, 0), makeLowSweepPose(170.0f, -1.0f), sinf(u * PI));
      float arc = 4.0f * u * (1.0f - u);
      targetJesus = makeFlipPose(lerpf(134.0f, 126.0f, u), arc * 68.0f, 1.0f, smoothstep(u) * 2.0f * PI);
      showGhostJesus = true;
      chiSatan = (u > 0.2f && u < 0.8f);
      if (triggerOnce(3)) {
        triggerSfx(SFX_WHOOSH);
        spawnDustPuff(134, GROUND_Y, 6, -15.0f);
        spawnStrikeArc(160, 174, 26, 2.5f, 3.8f, 0.26f, tft.color565(255, 70, 40));
      }
    } else if (sceneTime < 3.95f) {
      // Dual High Roundhouse Kick Clash!
      float u = (sceneTime - 2.95f) / 1.00f;
      if (triggerOnce(4)) spawnDustPuff(126, GROUND_Y, 6, 0.0f);
      float k = sinf(u * PI);
      targetJesus = lerpPose(makeGuardPose(128.0f, 1.0f, 0), makeHighKickPose(142.0f, 1.0f), k);
      targetSatan = lerpPose(makeGuardPose(192.0f, -1.0f, 0), makeHighKickPose(178.0f, -1.0f), k);
      chiJesus = chiSatan = (k > 0.45f);
      if (u > 0.42f && triggerOnce(5)) {
        triggerSfx(SFX_CLASH);
        spawnBurst(160, 118, 26, tft.color565(255, 245, 150), tft.color565(255, 65, 45), 150.0f);
        spawnShockwave(160, 118, 48.0f, 0.36f, tft.color565(255, 245, 190));
        spawnStrikeArc(148, 120, 30, -1.2f, 0.6f, 0.22f, tft.color565(255, 240, 130));
        spawnStrikeArc(172, 120, 30, 2.5f, 4.3f, 0.22f, tft.color565(255, 75, 45));
        impactX = 160; impactY = 118;
        screenShake = 6.0f;
        impactFlash = 0.80f;
        hitStopTimer = 0.07f;
      }
    } else if (sceneTime < 5.15f) {
      // Mid-Air Flying Dragon Kick Collision!
      float u = (sceneTime - 3.95f) / 1.20f;
      float arc = 4.0f * u * (1.0f - u);
      float meet = sinf(u * PI);
      targetJesus = makeFlyingKickPose(lerpf(124.0f, 146.0f, meet), arc * 54.0f, 1.0f);
      targetSatan = makeFlyingKickPose(lerpf(196.0f, 174.0f, meet), arc * 54.0f, -1.0f);
      showGhostJesus = showGhostSatan = true;
      chiJesus = chiSatan = true;
      if (u > 0.44f && triggerOnce(6)) {
        triggerSfx(SFX_CLASH);
        triggerSfx(SFX_PUNCH);
        spawnBurst(160, 94, 34, tft.color565(255, 252, 200), tft.color565(255, 85, 35), 165.0f);
        spawnShockwave(160, 94, 58.0f, 0.45f, tft.color565(255, 250, 210));
        impactX = 160; impactY = 94;
        screenShake = 7.5f;
        impactFlash = 0.95f;
        lightningTimer = 0.18f;
        hitStopTimer = 0.09f;
      }
    } else {
      // Acrobatic backflip separation into low superhero crouch landing!
      float u = (sceneTime - 5.15f) / 1.25f;
      if (u < 0.72f) {
        float fu = smoothstep(u / 0.72f);
        float arc = 4.0f * fu * (1.0f - fu);
        targetJesus = makeFlipPose(lerpf(132.0f, 84.0f, fu), arc * 44.0f, 1.0f, -fu * 2.0f * PI);
        targetSatan = makeFlipPose(lerpf(188.0f, 238.0f, fu), arc * 44.0f, -1.0f, fu * 2.0f * PI);
        showGhostJesus = showGhostSatan = true;
        if (triggerOnce(7)) triggerSfx(SFX_WHOOSH);
      } else {
        float lu = smoothstep((u - 0.72f) / 0.28f);
        targetJesus = lerpPose(makeCrouchLandPose(84.0f, 1.0f), makeGuardPose(84.0f, 1.0f, breath), lu);
        targetSatan = lerpPose(makeCrouchLandPose(238.0f, -1.0f), makeGuardPose(238.0f, -1.0f, breath), lu);
        if (triggerOnce(8)) {
          spawnDustPuff(84.0f, GROUND_Y, 8, -10.0f);
          spawnDustPuff(238.0f, GROUND_Y, 8, 10.0f);
        }
      }
    }
  } else if (currentScene == SCENE_SURGE) {
    targetJesus = makeGuardPose(84.0f, 1.0f, breath);
    targetSatan = makeGuardPose(238.0f, -1.0f, breath);

    if (sceneTime < 0.95f) {
      float u = smoothstep(sceneTime / 0.95f);
      targetSatan = lerpPose(makeGuardPose(238.0f, -1.0f, 0), makeHighKickPose(234.0f, -1.0f), u);
      targetSatan.y = 4.0f * u * (1.0f - u) * 20.0f;
    } else {
      targetSatan = makeLowSweepPose(234.0f, -1.0f);
      chiSatan = true;
      showDarkPillars = true;
      pillarHeight = smoothstep((sceneTime - 0.95f) / 0.55f) * 58.0f;
      if (triggerOnce(0)) {
        triggerSfx(SFX_THUNDER);
        spawnBurst(212.0f, GROUND_Y, 24, tft.color565(255, 95, 30), tft.color565(210, 20, 30), 110.0f, true);
        spawnShockwave(212.0f, GROUND_Y - 4, 44.0f, 0.45f, tft.color565(255, 80, 35));
        spawnDustPuff(234.0f, GROUND_Y, 8, 0.0f);
        screenShake = 5.0f;
        lightningTimer = 0.22f;
      }
    }

    float rise = smoothstep((sceneTime - 0.75f) / 2.2f);
    targetJesus.x = 84.0f;
    targetJesus.y = lerpf(0.0f, 40.0f, rise);
    targetJesus.lUpperArm = lerpf(0.45f, -1.35f, rise);
    targetJesus.lForearm  = lerpf(1.45f, -0.15f, rise);
    targetJesus.rUpperArm = lerpf(1.05f,  1.35f, rise);
    targetJesus.rForearm  = lerpf(1.15f,  0.15f, rise);
    targetJesus.lThigh    = lerpf(-0.46f, -0.18f, rise);
    targetJesus.rThigh    = lerpf( 0.50f,  0.75f, rise);
    targetJesus.rShin     = lerpf(-0.45f, -1.35f, rise);
    chiJesus = (rise > 0.35f);

    if (rise > 0.2f && random(0, 100) < 48) {
      spawnParticle(targetJesus.x + random(-24, 25), GROUND_Y - targetJesus.y - 26 + random(-18, 18),
                    random(-12, 13), random(-32, -10), 0.65f, 2.2f, tft.color565(255, 240, 140), true);
    }
  } else if (currentScene == SCENE_BEAM_VICTORY) {
    targetJesus.x = 84.0f;
    targetJesus.y = lerpf(40.0f, 26.0f, smoothstep(sceneTime / 2.0f));
    float aim = smoothstep(sceneTime / 0.65f);
    targetJesus.torsoLean = lerpf(0.05f, 0.28f, aim);
    targetJesus.lUpperArm = lerpf(-1.35f, 1.40f, aim);
    targetJesus.lForearm  = 0.10f;
    targetJesus.rUpperArm = lerpf(1.35f,  1.56f, aim);
    targetJesus.rForearm  = 0.06f;
    chiJesus = true;

    if (sceneTime >= 0.75f) {
      showBeam = true;
      beamProgress = clampf((sceneTime - 0.75f) / 0.38f, 0.0f, 1.0f);

      if (triggerOnce(0)) {
        triggerSfx(SFX_BEAM);
        spawnBurst(116.0f, GROUND_Y - targetJesus.y - 46, 30, tft.color565(255, 255, 230), tft.color565(255, 215, 70), 145.0f, true);
        spawnShockwave(116.0f, GROUND_Y - targetJesus.y - 46, 60.0f, 0.52f, tft.color565(255, 245, 180));
        impactX = 116.0f; impactY = GROUND_Y - targetJesus.y - 46;
        screenShake = 6.5f;
        impactFlash = 0.95f;
        hitStopTimer = 0.075f;
      }

      float knock = smoothstep((sceneTime - 0.95f) / 1.85f);
      targetSatan = makeFlipPose(lerpf(238.0f, 395.0f, knock), sinf(knock * PI) * 38.0f, -1.0f, knock * 5.2f);
      showGhostSatan = (knock > 0.05f && knock < 0.85f);

      if (knock < 0.85f && random(0, 100) < 60) {
        spawnParticle(targetSatan.x - 10, GROUND_Y - targetSatan.y - 42, random(-30, 55), random(-45, 20), 0.52f, 3.0f, tft.color565(255, 100, 45), true);
      }
      if (targetSatan.x > 360.0f) showSatan = false;
    }
  } else if (currentScene == SCENE_PEACE) {
    showSatan = false;
    float land = smoothstep(sceneTime / 1.25f);
    targetJesus = {
      lerpf(84.0f, 160.0f, land),
      lerpf(26.0f, 0.0f, land),
      1.0f, 0.0f, 0.0f, 0.0f,
      lerpf(1.40f, -0.95f, land), lerpf(0.10f, 0.45f, land),
      lerpf(1.56f,  0.95f, land), lerpf(0.06f, 0.45f, land),
      -0.22f, -0.05f, 0.22f, -0.05f
    };
    if (random(0, 100) < 42) {
      spawnParticle(random(20, SCREEN_W - 20), GROUND_Y - random(0, 26),
                    random(-8, 9), random(-26, -10), 1.15f, 2.2f, tft.color565(255, 242, 165), true);
    }
  }

  // Fluid pose damping (eliminates snapping between moves while keeping flips crisp!)
  float blendRate = clampf(animDt * 22.0f, 0.0f, 1.0f);
  if (animDt > 0.0f) {
    displayJesus = lerpPose(displayJesus, targetJesus, blendRate);
    displaySatan = lerpPose(displaySatan, targetSatan, blendRate);
  }

  updateFX(dt);

  // ==================== RENDER FRAME ====================
  drawCinematicBackdrop(dawnFactor, globalTime, camX);

  // Radial anime speed-lines on peak impacts
  if (impactFlash > 0.25f) {
    drawActionLines(impactX - camX, impactY, impactFlash);
  }

  if (showDarkPillars) {
    for (int i = 0; i < 3; i++) {
      int px = 152 + i * 32 - (int)camX;
      int h = (int)(pillarHeight * (0.75f + 0.25f * sinf(globalTime * 15.0f + i * 2.0f)));
      canvas.fillTriangle(px - 11, GROUND_Y, px, GROUND_Y - h, px + 11, GROUND_Y, tft.color565(215, 38, 32));
      canvas.fillTriangle(px - 5,  GROUND_Y, px, GROUND_Y - (int)(h * 0.65f), px + 5, GROUND_Y, tft.color565(255, 185, 50));
      canvas.fillEllipse(px, GROUND_Y + 3, 12, 3, tft.color565(140, 35, 20));
    }
  }

  // 2-layer fading motion-blur afterimages
  if (showGhostJesus) {
    drawCharacter(jesusTrail[1], true,  globalTime, camX, 2, false);
    drawCharacter(jesusTrail[0], true,  globalTime, camX, 1, false);
  }
  if (showGhostSatan && showSatan) {
    drawCharacter(satanTrail[1], false, globalTime, camX, 2, false);
    drawCharacter(satanTrail[0], false, globalTime, camX, 1, false);
  }

  Vec2 jesusHand = drawCharacter(displayJesus, true, globalTime, camX, 0, chiJesus);
  if (showSatan) {
    drawCharacter(displaySatan, false, globalTime, camX, 0, chiSatan);
  }

  if (showShield) {
    int sx = (int)(jesusHand.x + 12);
    int sy = (int)(jesusHand.y + 4);
    canvas.drawEllipse(sx, sy, 12, 36, tft.color565(190, 155, 50));
    canvas.drawEllipse(sx, sy, 10, 34, tft.color565(255, 220, 75));
    canvas.drawEllipse(sx + 1, sy, 8, 30, tft.color565(255, 252, 210));
    canvas.fillEllipse(sx, GROUND_Y + 3, 14, 3, tft.color565(160, 130, 50));
  }

  if (showFireball) {
    int fx = (int)(fireballX - camX);
    int fy = (int)fireballY;
    canvas.fillCircle(fx, fy, 15, tft.color565(135, 25, 18));
    canvas.fillCircle(fx, fy, 11, tft.color565(235, 55, 25));
    canvas.fillCircle(fx, fy, 7,  tft.color565(255, 155, 40));
    canvas.fillCircle(fx, fy, 3,  tft.color565(255, 248, 180));
    canvas.fillEllipse(fx, GROUND_Y + 3, 15, 3, tft.color565(145, 40, 20));
  }

  if (showBeam) {
    int bx = (int)jesusHand.x + 4;
    int by = (int)jesusHand.y;
    int bw = (int)((SCREEN_W - bx + 20) * beamProgress);
    int flicker = (int)(sinf(globalTime * 35.0f) * 3.0f);
    canvas.fillRect(bx, by - 20 - flicker, bw, 40 + flicker * 2, tft.color565(220, 165, 45));
    canvas.fillRect(bx, by - 13 - flicker, bw, 26 + flicker * 2, tft.color565(255, 220, 85));
    canvas.fillRect(bx, by - 7,            bw, 14,               tft.color565(255, 248, 195));
    canvas.fillRect(bx, by - 3,            bw, 6,                tft.color565(255, 255, 255));
    canvas.fillCircle(bx, by, 18 + flicker, tft.color565(255, 242, 175));
    canvas.fillRect(bx - 3, by - 28, 6, 56, tft.color565(255, 255, 235));
    canvas.fillRect(bx - 18, by - 3, 36, 6, tft.color565(255, 255, 235));
    canvas.fillRect(bx, GROUND_Y, bw, 3, tft.color565(255, 235, 130));
  }

  drawFX(camX);

  if (currentScene == SCENE_PEACE && sceneTime > 1.1f) {
    canvas.setTextSize(2);
    canvas.setTextColor(tft.color565(45, 35, 15));
    canvas.setCursor(77, 51);
    canvas.print("LIGHT PREVAILS");
    canvas.setTextColor(tft.color565(255, 248, 200));
    canvas.setCursor(76, 50);
    canvas.print("LIGHT PREVAILS");
  }

  float fadeBlack = 0.0f;
  if (currentScene == SCENE_PEACE && sceneTime > SCENE_DURATIONS[SCENE_PEACE] - 0.55f) {
    fadeBlack = (sceneTime - (SCENE_DURATIONS[SCENE_PEACE] - 0.55f)) / 0.55f;
  } else if (currentScene == SCENE_STANDOFF && sceneTime < 0.45f) {
    fadeBlack = 1.0f - (sceneTime / 0.45f);
  }

  drawCinemaBarsAndText(smoothFps, fadeBlack);

  // Update 2-frame motion trail ring buffer
  if (hitStopTimer <= 0.0f) {
    trailTick++;
    if (trailTick >= 2) {
      trailTick = 0;
      jesusTrail[1] = jesusTrail[0];
      jesusTrail[0] = displayJesus;
      satanTrail[1] = satanTrail[0];
      satanTrail[0] = displaySatan;
    }
  }

  int shakeX = (screenShake > 0.3f) ? random(-(int)screenShake, (int)screenShake + 1) : 0;
  int shakeY = (screenShake > 0.3f) ? random(-(int)screenShake, (int)screenShake + 1) : 0;
  canvas.pushSprite(shakeX, shakeY);
}
