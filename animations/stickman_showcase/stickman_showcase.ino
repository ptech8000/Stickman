/*
 * ESP32-S3 + 2.0" ST7789 (240x320) SPI TFT — Procedural Stickman Animation
 *
 * Features:
 *  - Smooth 60 FPS flicker-free double-buffered rendering (LGFX_Sprite)
 *  - Articulated 2D stickman with rounded limbs, flowing headband, shadow & dust FX
 *  - Choreographed action loop: Wave -> Sprint -> Parkour Flip -> Martial Arts -> Dance
 *  - Press the ESP32-S3 BOOT button (GPIO 0) to skip to the next animation anytime
 *
 * Library required (Arduino IDE Library Manager):
 *  - LovyanGFX (by lovyan03)
 *
 * Default Wiring (ESP32-S3 -> 2.0" ST7789 SPI TFT):
 *  - 3.3V    -> VCC
 *  - GND     -> GND
 *  - GPIO 12 -> SCL / SCK
 *  - GPIO 11 -> SDA / MOSI
 *  - GPIO 8  -> RES / RST
 *  - GPIO 9  -> DC  / RS
 *  - GPIO 10 -> CS  (if your board has no CS pin, set PIN_TFT_CS to -1 and spi_mode to 3)
 *  - GPIO 7  -> BLK / BL (backlight)
 */

#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <math.h>

// ===================== USER CONFIGURATION =====================
#define PIN_TFT_SCLK  12
#define PIN_TFT_MOSI  11
#define PIN_TFT_CS    10   // Set to -1 if your display has no CS pin
#define PIN_TFT_DC    9
#define PIN_TFT_RST   8
#define PIN_TFT_BLK   7    // Set to -1 if BLK is wired directly to 3.3V
#define PIN_BUTTON    0    // ESP32-S3 onboard BOOT button (active LOW)

#define TFT_SPI_MODE  0    // Change to 3 if your module has NO CS pin
#define TFT_INVERT    true // Set to false if colors look inverted
#define TFT_RGB_ORDER false // Set to true if red and blue are swapped
#define SHOW_HUD      1    // Set to 0 to hide the action label & FPS overlay
// ==============================================================

static constexpr int SCREEN_W = 320;
static constexpr int SCREEN_H = 240;
static constexpr int GROUND_Y = 200;

class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 _panel_instance;
  lgfx::Bus_SPI      _bus_instance;

public:
  LGFX(void) {
    {
      auto cfg = _bus_instance.config();
      cfg.spi_host    = SPI2_HOST;
      cfg.spi_mode    = TFT_SPI_MODE;
      cfg.freq_write  = 27000000; // 27 MHz (rock-solid on jumper wires)
      cfg.freq_read   = 16000000;
      cfg.spi_3wire   = false;    // Standard 4-wire SPI (SCLK + MOSI + DC + CS)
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

// ===================== MATH & POSE STRUCTS =====================
struct Vec2 {
  float x;
  float y;
};

// Joint angles in radians (0 = straight down, positive = forward/right, negative = back/left)
struct Pose {
  float hipX;        // Offset from center X
  float hipY;        // Height above ground (0 = standing hip height)
  float bodyRot;     // Whole-body rotation around hip (for flips!)
  float torsoLean;   // Torso lean angle (0 = upright, + = leaning right)
  float headTilt;    // Extra head tilt

  float lUpperArm, lForearm;
  float rUpperArm, rForearm;
  float lThigh, lShin;
  float rThigh, rShin;
};

enum ActionState {
  ACTION_WAVE = 0,
  ACTION_RUN,
  ACTION_FLIP,
  ACTION_MARTIAL_ARTS,
  ACTION_DANCE,
  ACTION_COUNT
};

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
  r.hipX      = lerpf(a.hipX,      b.hipX,      t);
  r.hipY      = lerpf(a.hipY,      b.hipY,      t);
  r.bodyRot   = lerpf(a.bodyRot,   b.bodyRot,   t);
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

// ===================== PARTICLES (DUST & SPARKS) =====================
struct Particle {
  float x, y;
  float vx, vy;
  float life, maxLife;
  float radius;
  uint16_t color;
};

static constexpr int MAX_PARTICLES = 28;
Particle particles[MAX_PARTICLES];

void spawnParticle(float x, float y, float vx, float vy, float life, float radius, uint16_t color) {
  for (int i = 0; i < MAX_PARTICLES; i++) {
    if (particles[i].life <= 0.0f) {
      particles[i] = {x, y, vx, vy, life, life, radius, color};
      return;
    }
  }
}

void spawnDustBurst(float x, float y, int count, float dirBias = 0.0f) {
  for (int i = 0; i < count; i++) {
    float vx = dirBias + (random(-45, 46) * 0.8f);
    float vy = -random(15, 55) * 0.7f;
    float life = random(25, 55) / 100.0f;
    float r = random(2, 5);
    spawnParticle(x, y, vx, vy, life, r, tft.color565(180, 195, 215));
  }
}

void spawnImpactSparks(float x, float y, int count) {
  for (int i = 0; i < count; i++) {
    float ang = random(0, 360) * 0.0174533f;
    float spd = random(50, 130);
    float life = random(18, 38) / 100.0f;
    uint16_t col = (i % 2 == 0) ? tft.color565(255, 220, 80) : tft.color565(255, 110, 60);
    spawnParticle(x, y, cosf(ang) * spd, sinf(ang) * spd, life, 2.5f, col);
  }
}

void updateParticles(float dt, float worldSpeed) {
  for (int i = 0; i < MAX_PARTICLES; i++) {
    if (particles[i].life > 0.0f) {
      particles[i].life -= dt;
      particles[i].x += (particles[i].vx - worldSpeed) * dt;
      particles[i].y += particles[i].vy * dt;
      particles[i].vy += 90.0f * dt; // subtle gravity
    }
  }
}

void drawParticles() {
  for (int i = 0; i < MAX_PARTICLES; i++) {
    if (particles[i].life > 0.0f) {
      float ratio = clampf(particles[i].life / particles[i].maxLife, 0.0f, 1.0f);
      int r = (int)(particles[i].radius * ratio);
      if (r < 1) r = 1;
      canvas.fillCircle((int)particles[i].x, (int)particles[i].y, r, particles[i].color);
    }
  }
}

// ===================== DRAWING HELPERS =====================
// Draws a smooth rounded capsule segment (thick line with rounded endcaps)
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

  int ax = (int)roundf(x0 + nx), ay = (int)roundf(y0 + ny);
  int bx = (int)roundf(x0 - nx), by = (int)roundf(y0 - ny);
  int cx = (int)roundf(x1 - nx), cy = (int)roundf(y1 - ny);
  int dxp = (int)roundf(x1 + nx), dyp = (int)roundf(y1 + ny);

  canvas.fillTriangle(ax, ay, bx, by, cx, cy, color);
  canvas.fillTriangle(ax, ay, cx, cy, dxp, dyp, color);
  canvas.fillCircle((int)roundf(x0), (int)roundf(y0), (int)roundf(r), color);
  canvas.fillCircle((int)roundf(x1), (int)roundf(y1), (int)roundf(r), color);
}

// Rotate a local point around the hip by bodyRot
Vec2 rotatePoint(Vec2 p, Vec2 origin, float angle) {
  if (fabsf(angle) < 0.0001f) return p;
  float c = cosf(angle);
  float s = sinf(angle);
  float lx = p.x - origin.x;
  float ly = p.y - origin.y;
  return { origin.x + lx * c - ly * s, origin.y + lx * s + ly * c };
}

// ===================== ANIMATION STATES =====================
const char* ACTION_NAMES[ACTION_COUNT] = {
  "WAVE",
  "SPRINT",
  "PARKOUR FLIP",
  "KICK COMBO",
  "VICTORY DANCE"
};

const float ACTION_DURATIONS[ACTION_COUNT] = {
  3.2f,  // WAVE
  4.0f,  // SPRINT
  3.2f,  // PARKOUR FLIP
  4.2f,  // KICK COMBO
  4.0f   // VICTORY DANCE
};

ActionState currentAction = ACTION_WAVE;
float stateTime = 0.0f;
float worldScroll = 0.0f;
float currentWorldSpeed = 0.0f;
bool flipDustSpawned = false;
bool landDustSpawned = false;
bool kickSparkSpawned = false;
float stepTimer = 0.0f;

// Pose generators for each action
Pose computeWavePose(float t) {
  float breath = sinf(t * 3.0f) * 2.0f;
  float wave = sinf(t * 10.0f) * 0.45f;
  Pose p = {};
  p.hipX      = 0.0f;
  p.hipY      = breath;
  p.bodyRot   = 0.0f;
  p.torsoLean = -0.05f + sinf(t * 2.5f) * 0.04f;
  p.headTilt  = sinf(t * 2.5f) * 0.12f;

  // Left arm relaxed
  p.lUpperArm = -0.22f;
  p.lForearm  = 0.25f;
  // Right arm raised high and waving
  p.rUpperArm = 2.45f;
  p.rForearm  = 0.45f + wave;

  // Relaxed stance
  p.lThigh = -0.22f;
  p.lShin  = -0.05f;
  p.rThigh =  0.22f;
  p.rShin  = -0.05f;
  return p;
}

Pose computeRunPose(float t) {
  float freq = 11.5f;
  float phase = t * freq;
  float s = sinf(phase);
  float c = cosf(phase);

  Pose p = {};
  p.hipX      = sinf(t * 1.8f) * 14.0f;
  p.hipY      = fabsf(c) * 10.0f - 4.0f; // vertical bounce
  p.bodyRot   = 0.0f;
  p.torsoLean = 0.28f + fabsf(s) * 0.05f;
  p.headTilt  = -0.10f;

  // Legs: opposite phase with natural knee bend on recovery
  p.rThigh =  s * 0.85f + 0.10f;
  p.rShin  = -fmaxf(0.0f, -c) * 1.25f - 0.15f;

  p.lThigh = -s * 0.85f + 0.10f;
  p.lShin  = -fmaxf(0.0f,  c) * 1.25f - 0.15f;

  // Arms: opposite to legs, elbows bent
  p.rUpperArm = -s * 0.80f - 0.05f;
  p.rForearm  =  1.15f + fmaxf(0.0f, -s) * 0.45f;

  p.lUpperArm =  s * 0.80f - 0.05f;
  p.lForearm  =  1.15f + fmaxf(0.0f,  s) * 0.45f;

  return p;
}

Pose computeFlipPose(float t) {
  // 0.0 - 0.8s: run-up
  // 0.8 - 1.15s: crouch anticipation
  // 1.15 - 2.35s: mid-air 360 front tuck flip
  // 2.35 - 2.75s: superhero landing crouch
  // 2.75 - 3.2s: rise to proud stance
  Pose p = {};

  if (t < 0.8f) {
    p = computeRunPose(t);
    p.hipX = lerpf(-30.0f, 0.0f, t / 0.8f);
    return p;
  } else if (t < 1.15f) {
    float u = smoothstep((t - 0.8f) / 0.35f);
    Pose crouch = {0, -18.0f, 0, 0.45f, -0.2f, -0.7f, 0.6f, -0.6f, 0.5f, 0.85f, -1.55f, 0.75f, -1.45f};
    return lerpPose(computeRunPose(0.8f), crouch, u);
  } else if (t < 2.35f) {
    float u = (t - 1.15f) / 1.20f; // 0..1 in air
    float arc = 4.0f * u * (1.0f - u); // parabolic arc 0 -> 1 -> 0
    float spin = smoothstep(u) * (2.0f * PI);

    p.hipX      = 0.0f;
    p.hipY      = arc * 88.0f - 6.0f;
    p.bodyRot   = spin;
    p.torsoLean = 0.55f;
    p.headTilt  = 0.3f;

    // Tucked somersault limbs
    p.lUpperArm =  0.75f;
    p.lForearm  =  1.25f;
    p.rUpperArm =  0.90f;
    p.rForearm  =  1.35f;
    p.lThigh    =  1.40f;
    p.lShin     = -1.95f;
    p.rThigh    =  1.25f;
    p.rShin     = -1.85f;
    return p;
  } else if (t < 2.75f) {
    float u = smoothstep((t - 2.35f) / 0.40f);
    Pose land = {0, -16.0f, 0, 0.40f, -0.15f, -0.85f, 0.4f, 0.95f, 0.35f, 0.80f, -1.45f, -0.45f, -0.55f};
    Pose stand = {0, 0.0f, 0, 0.05f, 0.0f, -0.25f, 0.3f, 0.25f, 0.3f, -0.22f, -0.05f, 0.22f, -0.05f};
    return lerpPose(land, stand, u * 0.4f);
  } else {
    float u = smoothstep((t - 2.75f) / 0.45f);
    Pose land = {0, -10.0f, 0, 0.25f, -0.1f, -0.6f, 0.35f, 0.7f, 0.3f, 0.5f, -0.9f, -0.25f, -0.35f};
    Pose proud = {0, 2.0f, 0, -0.08f, -0.05f, -0.45f, 0.8f, 0.45f, 0.8f, -0.24f, -0.05f, 0.24f, -0.05f};
    return lerpPose(land, proud, u);
  }
}

Pose computeMartialArtsPose(float t) {
  // Guard -> Jab -> Cross -> High Roundhouse Kick -> Guard
  Pose guard = {
    -12.0f, -6.0f + sinf(t * 6.0f) * 2.0f, 0.0f, 0.14f, -0.05f,
     0.45f, 1.45f,   // left guard
     0.85f, 1.35f,   // right guard
    -0.42f, -0.25f,  // back leg
     0.48f, -0.42f   // front leg
  };

  Pose jab = {
    -4.0f, -5.0f, 0.0f, 0.25f, -0.08f,
    -0.35f, 1.55f,
     1.52f, 0.05f,   // right straight punch!
    -0.45f, -0.20f,
     0.52f, -0.40f
  };

  Pose kickWind = {
    -10.0f, -4.0f, 0.0f, -0.22f, 0.05f,
    -0.45f, 1.25f,
     0.35f, 1.35f,
    -0.12f, -0.15f,
     1.35f, -1.65f   // chambered knee
  };

  Pose highKick = {
     6.0f, 2.0f, 0.0f, -0.48f, 0.15f,
    -0.75f, 0.90f,
     0.20f, 1.25f,
    -0.15f, -0.10f,
     2.15f, -0.05f   // high extended kick!
  };

  if (t < 0.7f) {
    return guard;
  } else if (t < 1.15f) {
    float u = smoothstep((t - 0.7f) / 0.22f);
    if (t > 0.92f) u = 1.0f - smoothstep((t - 0.92f) / 0.23f);
    return lerpPose(guard, jab, u);
  } else if (t < 1.65f) {
    float u = smoothstep((t - 1.15f) / 0.22f);
    if (t > 1.37f) u = 1.0f - smoothstep((t - 1.37f) / 0.28f);
    return lerpPose(guard, jab, u);
  } else if (t < 2.05f) {
    float u = smoothstep((t - 1.65f) / 0.40f);
    return lerpPose(guard, kickWind, u);
  } else if (t < 2.95f) {
    float u = smoothstep((t - 2.05f) / 0.22f);
    if (t > 2.60f) u = 1.0f - smoothstep((t - 2.60f) / 0.35f);
    return lerpPose(kickWind, highKick, u);
  } else {
    float u = smoothstep((t - 2.95f) / 0.50f);
    return lerpPose(kickWind, guard, u);
  }
}

Pose computeDancePose(float t) {
  float beat = t * 7.5f;
  float s = sinf(beat);
  float c = cosf(beat * 2.0f);

  Pose p = {};
  p.hipX      = s * 16.0f;
  p.hipY      = -fabsf(c) * 10.0f;
  p.bodyRot   = 0.0f;
  p.torsoLean = s * 0.22f;
  p.headTilt  = -s * 0.25f;

  // Alternating disco / groove arms
  p.lUpperArm = -0.8f - s * 1.1f;
  p.lForearm  =  0.9f + c * 0.4f;
  p.rUpperArm =  0.8f - s * 1.1f;
  p.rForearm  =  0.9f - c * 0.4f;

  // Bouncy knee groove
  p.lThigh = -0.35f - s * 0.25f;
  p.lShin  = -0.35f - fabsf(c) * 0.35f;
  p.rThigh =  0.35f - s * 0.25f;
  p.rShin  = -0.35f - fabsf(c) * 0.35f;
  return p;
}

Pose getActionPose(ActionState action, float t) {
  switch (action) {
    case ACTION_WAVE:         return computeWavePose(t);
    case ACTION_RUN:          return computeRunPose(t);
    case ACTION_FLIP:         return computeFlipPose(t);
    case ACTION_MARTIAL_ARTS: return computeMartialArtsPose(t);
    case ACTION_DANCE:        return computeDancePose(t);
    default:                  return computeWavePose(t);
  }
}

// ===================== SCENE & STICKMAN RENDERER =====================
void drawBackground(float scroll) {
  // Deep twilight sky gradient (banded for speed)
  const uint16_t skyCols[4] = {
    tft.color565(12, 18, 36),
    tft.color565(18, 28, 54),
    tft.color565(26, 40, 74),
    tft.color565(34, 52, 88)
  };
  for (int i = 0; i < 4; i++) {
    canvas.fillRect(0, i * 50, SCREEN_W, 50, skyCols[i]);
  }

  // Distant parallax mountains
  uint16_t mtnCol = tft.color565(22, 34, 62);
  int mOffset = ((int)(scroll * 0.2f)) % 160;
  for (int x = -160; x < SCREEN_W + 160; x += 160) {
    int bx = x - mOffset;
    canvas.fillTriangle(bx, GROUND_Y, bx + 80, 128, bx + 160, GROUND_Y, mtnCol);
    canvas.fillTriangle(bx + 60, GROUND_Y, bx + 125, 145, bx + 190, GROUND_Y, tft.color565(28, 42, 74));
  }

  // Ground plane
  canvas.fillRect(0, GROUND_Y, SCREEN_W, SCREEN_H - GROUND_Y, tft.color565(18, 24, 38));
  canvas.drawFastHLine(0, GROUND_Y, SCREEN_W, tft.color565(75, 190, 255));
  canvas.drawFastHLine(0, GROUND_Y + 1, SCREEN_W, tft.color565(35, 95, 140));

  // Scrolling ground perspective ticks
  uint16_t tickCol = tft.color565(42, 62, 92);
  int gOffset = ((int)scroll) % 32;
  for (int x = -32; x < SCREEN_W + 32; x += 32) {
    int tx = x - gOffset;
    canvas.drawLine(tx, GROUND_Y + 2, tx - 14, SCREEN_H, tickCol);
  }

  // Speed lines when sprinting
  if (currentWorldSpeed > 120.0f) {
    uint16_t speedCol = tft.color565(65, 95, 145);
    for (int i = 0; i < 5; i++) {
      int lx = SCREEN_W - (((int)(scroll * 2.6f) + i * 97) % (SCREEN_W + 80));
      int ly = 36 + i * 30;
      canvas.drawFastHLine(lx, ly, 36 + (i % 3) * 14, speedCol);
    }
  }
}

void drawStickman(const Pose& pose, float globalTime) {
  // Skeleton proportions (pixels)
  const float torsoLen    = 36.0f;
  const float headRadius  = 11.0f;
  const float upperArmLen = 21.0f;
  const float forearmLen  = 20.0f;
  const float thighLen    = 25.0f;
  const float shinLen     = 24.0f;
  const float standHipY   = GROUND_Y - (thighLen + shinLen) + 2.0f;

  Vec2 hip = {
    SCREEN_W * 0.5f + pose.hipX,
    standHipY - pose.hipY
  };

  // Ground shadow (shrinks as stickman jumps higher)
  float heightScale = clampf(1.0f - (pose.hipY / 130.0f), 0.35f, 1.1f);
  canvas.fillEllipse((int)hip.x, GROUND_Y + 4, (int)(26 * heightScale), (int)(5 * heightScale), tft.color565(8, 12, 22));

  // Compute local joints relative to hip, then apply bodyRot
  Vec2 neck = {
    hip.x + sinf(pose.torsoLean) * torsoLen,
    hip.y - cosf(pose.torsoLean) * torsoLen
  };
  Vec2 shoulder = {
    hip.x + sinf(pose.torsoLean) * (torsoLen - 4.0f),
    hip.y - cosf(pose.torsoLean) * (torsoLen - 4.0f)
  };
  Vec2 head = {
    neck.x + sinf(pose.torsoLean + pose.headTilt) * (headRadius + 3.0f),
    neck.y - cosf(pose.torsoLean + pose.headTilt) * (headRadius + 3.0f)
  };

  // Left arm (back)
  float lArmA = pose.lUpperArm;
  Vec2 lElbow = { shoulder.x + sinf(lArmA) * upperArmLen, shoulder.y + cosf(lArmA) * upperArmLen };
  Vec2 lHand  = { lElbow.x   + sinf(lArmA + pose.lForearm) * forearmLen, lElbow.y + cosf(lArmA + pose.lForearm) * forearmLen };

  // Right arm (front)
  float rArmA = pose.rUpperArm;
  Vec2 rElbow = { shoulder.x + sinf(rArmA) * upperArmLen, shoulder.y + cosf(rArmA) * upperArmLen };
  Vec2 rHand  = { rElbow.x   + sinf(rArmA + pose.rForearm) * forearmLen, rElbow.y + cosf(rArmA + pose.rForearm) * forearmLen };

  // Left leg (back)
  float lLegA = pose.lThigh;
  Vec2 lKnee = { hip.x   + sinf(lLegA) * thighLen, hip.y   + cosf(lLegA) * thighLen };
  Vec2 lFoot = { lKnee.x + sinf(lLegA + pose.lShin) * shinLen, lKnee.y + cosf(lLegA + pose.lShin) * shinLen };

  // Right leg (front)
  float rLegA = pose.rThigh;
  Vec2 rKnee = { hip.x   + sinf(rLegA) * thighLen, hip.y   + cosf(rLegA) * thighLen };
  Vec2 rFoot = { rKnee.x + sinf(rLegA + pose.rShin) * shinLen, rKnee.y + cosf(rLegA + pose.rShin) * shinLen };

  // Apply whole-body flip rotation around hip
  neck     = rotatePoint(neck,     hip, pose.bodyRot);
  shoulder = rotatePoint(shoulder, hip, pose.bodyRot);
  head     = rotatePoint(head,     hip, pose.bodyRot);
  lElbow   = rotatePoint(lElbow,   hip, pose.bodyRot);
  lHand    = rotatePoint(lHand,    hip, pose.bodyRot);
  rElbow   = rotatePoint(rElbow,   hip, pose.bodyRot);
  rHand    = rotatePoint(rHand,    hip, pose.bodyRot);
  lKnee    = rotatePoint(lKnee,    hip, pose.bodyRot);
  lFoot    = rotatePoint(lFoot,    hip, pose.bodyRot);
  rKnee    = rotatePoint(rKnee,    hip, pose.bodyRot);
  rFoot    = rotatePoint(rFoot,    hip, pose.bodyRot);

  // Spawn kick spark at peak of high kick
  if (currentAction == ACTION_MARTIAL_ARTS && stateTime > 2.22f && stateTime < 2.35f && !kickSparkSpawned) {
    spawnImpactSparks(rFoot.x + 4.0f, rFoot.y, 10);
    kickSparkSpawned = true;
  }

  // Color palette (back limbs slightly darker for depth)
  uint16_t colBack   = tft.color565(170, 200, 225);
  uint16_t colFront  = tft.color565(245, 250, 255);
  uint16_t colAccent = tft.color565(255, 70, 90);   // Hero headband / scarf!

  // 1. Back limbs
  drawCapsule(hip.x, hip.y, lKnee.x, lKnee.y, 3.5f, colBack);
  drawCapsule(lKnee.x, lKnee.y, lFoot.x, lFoot.y, 3.0f, colBack);
  drawCapsule(shoulder.x, shoulder.y, lElbow.x, lElbow.y, 3.0f, colBack);
  drawCapsule(lElbow.x, lElbow.y, lHand.x, lHand.y, 2.7f, colBack);

  // 2. Flowing headband tails behind head
  float wind = (currentWorldSpeed > 10.0f) ? 1.0f : 0.35f;
  Vec2 bandBase = { head.x - cosf(pose.bodyRot) * 7.0f, head.y - sinf(pose.bodyRot) * 7.0f };
  Vec2 tail1Mid = { bandBase.x - 14.0f * wind, bandBase.y + sinf(globalTime * 14.0f) * 4.0f };
  Vec2 tail1End = { tail1Mid.x - 14.0f * wind, tail1Mid.y + sinf(globalTime * 14.0f - 1.1f) * 5.0f + 2.0f };
  Vec2 tail2End = { tail1Mid.x - 10.0f * wind, tail1Mid.y + sinf(globalTime * 14.0f - 1.8f) * 4.0f + 6.0f };
  drawCapsule(bandBase.x, bandBase.y, tail1Mid.x, tail1Mid.y, 2.2f, colAccent);
  drawCapsule(tail1Mid.x, tail1Mid.y, tail1End.x, tail1End.y, 1.8f, colAccent);
  drawCapsule(bandBase.x, bandBase.y + 2, tail2End.x, tail2End.y, 1.6f, colAccent);

  // 3. Torso & Head
  drawCapsule(hip.x, hip.y, neck.x, neck.y, 4.2f, colFront);
  canvas.fillCircle((int)roundf(head.x), (int)roundf(head.y), (int)headRadius, colFront);
  // Headband stripe across forehead
  canvas.fillRect((int)roundf(head.x - headRadius + 1), (int)roundf(head.y - 4), (int)(headRadius * 2 - 2), 4, colAccent);

  // 4. Front limbs
  drawCapsule(hip.x, hip.y, rKnee.x, rKnee.y, 3.8f, colFront);
  drawCapsule(rKnee.x, rKnee.y, rFoot.x, rFoot.y, 3.2f, colFront);
  drawCapsule(shoulder.x, shoulder.y, rElbow.x, rElbow.y, 3.2f, colFront);
  drawCapsule(rElbow.x, rElbow.y, rHand.x, rHand.y, 2.9f, colFront);
}

void drawHUD(float fps) {
#if SHOW_HUD
  // Action badge top-left
  canvas.fillRoundRect(10, 10, 128, 22, 5, tft.color565(12, 20, 38));
  canvas.drawRoundRect(10, 10, 128, 22, 5, tft.color565(75, 190, 255));
  canvas.setTextColor(tft.color565(220, 240, 255));
  canvas.setTextSize(1);
  canvas.setCursor(18, 17);
  canvas.print(ACTION_NAMES[currentAction]);

  // FPS badge top-right
  canvas.fillRoundRect(SCREEN_W - 68, 10, 58, 22, 5, tft.color565(12, 20, 38));
  canvas.setTextColor(tft.color565(120, 255, 170));
  canvas.setCursor(SCREEN_W - 60, 17);
  canvas.printf("%2.0f FPS", fps);
#endif
}

void nextAction() {
  currentAction = (ActionState)((currentAction + 1) % ACTION_COUNT);
  stateTime = 0.0f;
  flipDustSpawned = false;
  landDustSpawned = false;
  kickSparkSpawned = false;
}

// ===================== ARDUINO SETUP & LOOP =====================
unsigned long lastMicros = 0;
float smoothFps = 60.0f;
bool lastBtnState = HIGH;
Pose prevPose;
bool blending = false;
float blendTimer = 0.0f;

void setup() {
  Serial.begin(115200);

  if (PIN_TFT_BLK >= 0) {
    pinMode(PIN_TFT_BLK, OUTPUT);
    digitalWrite(PIN_TFT_BLK, HIGH);
  }
  pinMode(PIN_BUTTON, INPUT_PULLUP);

  tft.init();
  tft.setRotation(1); // Landscape 320x240
  tft.fillScreen(TFT_BLACK);

  // Full-screen 16-bit double buffer (320x240x2 = 150 KB, fits easily in ESP32-S3 RAM)
  canvas.setColorDepth(16);
  if (!canvas.createSprite(SCREEN_W, SCREEN_H)) {
    Serial.println("16-bit sprite alloc failed, falling back to 8-bit...");
    canvas.setColorDepth(8);
    canvas.createSprite(SCREEN_W, SCREEN_H);
  }

  prevPose = computeWavePose(0.0f);
  lastMicros = micros();
}

void loop() {
  unsigned long now = micros();
  float dt = (now - lastMicros) / 1000000.0f;
  lastMicros = now;
  dt = clampf(dt, 0.001f, 0.05f);

  float instFps = 1.0f / dt;
  smoothFps = lerpf(smoothFps, instFps, 0.08f);

  // BOOT button skips to the next animation immediately
  bool btnState = digitalRead(PIN_BUTTON);
  if (lastBtnState == HIGH && btnState == LOW) {
    prevPose = getActionPose(currentAction, stateTime);
    nextAction();
    blending = true;
    blendTimer = 0.0f;
  }
  lastBtnState = btnState;

  // Advance animation state
  stateTime += dt;
  if (stateTime >= ACTION_DURATIONS[currentAction]) {
    prevPose = getActionPose(currentAction, stateTime);
    nextAction();
    blending = true;
    blendTimer = 0.0f;
  }

  // World scroll speed depends on current action
  float targetSpeed = 0.0f;
  if (currentAction == ACTION_RUN) {
    targetSpeed = 190.0f;
  } else if (currentAction == ACTION_FLIP && stateTime < 2.35f) {
    targetSpeed = 135.0f;
  }
  currentWorldSpeed = lerpf(currentWorldSpeed, targetSpeed, clampf(dt * 6.0f, 0.0f, 1.0f));
  worldScroll += currentWorldSpeed * dt;

  // Trigger footstep & flip dust effects
  if (currentAction == ACTION_RUN) {
    stepTimer += dt;
    if (stepTimer > 0.27f) {
      stepTimer = 0.0f;
      spawnDustBurst(SCREEN_W * 0.5f - 6.0f, GROUND_Y, 4, -25.0f);
    }
  } else if (currentAction == ACTION_FLIP) {
    if (stateTime > 1.15f && !flipDustSpawned) {
      spawnDustBurst(SCREEN_W * 0.5f, GROUND_Y, 8, -10.0f);
      flipDustSpawned = true;
    }
    if (stateTime > 2.35f && !landDustSpawned) {
      spawnDustBurst(SCREEN_W * 0.5f, GROUND_Y, 12, 0.0f);
      landDustSpawned = true;
    }
  }

  // Compute current pose with smooth transition blending between actions
  Pose pose = getActionPose(currentAction, stateTime);
  if (blending) {
    blendTimer += dt;
    float u = smoothstep(blendTimer / 0.25f);
    pose = lerpPose(prevPose, pose, u);
    if (blendTimer >= 0.25f) {
      blending = false;
    }
  }

  updateParticles(dt, currentWorldSpeed);

  // Render full frame to off-screen sprite, then push in one DMA burst
  drawBackground(worldScroll);
  drawParticles();
  drawStickman(pose, millis() / 1000.0f);
  drawHUD(smoothFps);

  canvas.pushSprite(0, 0);
}
