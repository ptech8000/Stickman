/*
 * ESP32-S3 + 2.0" ST7789 (240x320) SPI TFT — Stickman Animation: JESUS vs SATAN
 *
 * A 6-scene choreographed 60 FPS stickman battle & story animation:
 *  1. THE STANDOFF  - Calm golden halo vs fiery trident
 *  2. FIERY STRIKE  - Satan hurls fireballs; Jesus blocks with a golden light shield
 *  3. LIGHT vs DARK - Mid-arena clash with gold & crimson sparks
 *  4. SHADOW SURGE  - Satan slams trident; Jesus rises and gathers golden light
 *  5. LIGHT PREVAILS- Radiant beam of light banishes darkness and turns sky to dawn
 *  6. VICTORY       - Peaceful golden dawn & floating light motes before looping
 *
 * Press the ESP32-S3 BOOT button (GPIO 0) anytime to skip to the next scene.
 *
 * Library required: LovyanGFX (by lovyan03)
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

#define TFT_SPI_MODE   0     // 0 for 8-pin GMT020-02-8P (with CS)
#define TFT_INVERT     true  // Set false if colors look inverted
#define TFT_RGB_ORDER  false // Set true if red & blue are swapped
#define SHOW_HUD       1     // Set 0 to hide scene title & FPS badge
#define SHOW_SUBTITLES 1     // Set 0 to hide bottom voiceover captions
// ==============================================================

static constexpr int SCREEN_W = 320;
static constexpr int SCREEN_H = 240;
static constexpr int GROUND_Y = 202;

class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 _panel_instance;
  lgfx::Bus_SPI      _bus_instance;

public:
  LGFX(void) {
    {
      auto cfg = _bus_instance.config();
      cfg.spi_host    = SPI2_HOST;
      cfg.spi_mode    = TFT_SPI_MODE;
      cfg.freq_write  = 27000000; // 27 MHz (fast & rock-solid on jumper wires)
      cfg.freq_read   = 16000000;
      cfg.spi_3wire   = false;    // Standard 4-wire SPI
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

// Joint angles in radians relative to character facing direction:
// facing = +1 (looking right), -1 (looking left)
struct Pose {
  float x;          // World X position
  float y;          // Height above standing ground (0 = standing)
  float facing;     // +1.0f = right, -1.0f = left
  float bodyRot;    // Whole-body rotation (for tumbles/knocks)
  float torsoLean;  // + leans forward in facing direction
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

enum SceneId {
  SCENE_STANDOFF = 0,
  SCENE_FIREBALL,
  SCENE_CLASH,
  SCENE_SURGE,
  SCENE_BEAM_VICTORY,
  SCENE_PEACE,
  SCENE_COUNT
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

uint16_t lerpColor565(uint8_t r1, uint8_t g1, uint8_t b1,
                      uint8_t r2, uint8_t g2, uint8_t b2, float t) {
  t = clampf(t, 0.0f, 1.0f);
  uint8_t r = (uint8_t)lerpf(r1, r2, t);
  uint8_t g = (uint8_t)lerpf(g1, g2, t);
  uint8_t b = (uint8_t)lerpf(b1, b2, t);
  return tft.color565(r, g, b);
}

Pose lerpPose(const Pose& a, const Pose& b, float t) {
  Pose r;
  r.x         = lerpf(a.x,         b.x,         t);
  r.y         = lerpf(a.y,         b.y,         t);
  r.facing    = (t < 0.5f) ? a.facing : b.facing;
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

Vec2 rotatePoint(Vec2 p, Vec2 origin, float angle) {
  if (fabsf(angle) < 0.0001f) return p;
  float c = cosf(angle);
  float s = sinf(angle);
  float lx = p.x - origin.x;
  float ly = p.y - origin.y;
  return { origin.x + lx * c - ly * s, origin.y + lx * s + ly * c };
}

// ===================== PARTICLES =====================
static constexpr int MAX_PARTICLES = 44;
Particle particles[MAX_PARTICLES];

void spawnParticle(float x, float y, float vx, float vy, float life, float r, uint16_t col, bool antiG = false) {
  for (int i = 0; i < MAX_PARTICLES; i++) {
    if (particles[i].life <= 0.0f) {
      particles[i] = {x, y, vx, vy, life, life, r, col, antiG};
      return;
    }
  }
}

void spawnBurst(float x, float y, int count, uint16_t col1, uint16_t col2, float speed = 95.0f, bool antiG = false) {
  for (int i = 0; i < count; i++) {
    float ang = random(0, 360) * 0.0174533f;
    float spd = random(30, 100) * (speed / 100.0f);
    float life = random(25, 65) / 100.0f;
    float r = random(2, 5);
    spawnParticle(x, y, cosf(ang) * spd, sinf(ang) * spd, life, r, (i % 2 == 0) ? col1 : col2, antiG);
  }
}

void updateParticles(float dt) {
  for (int i = 0; i < MAX_PARTICLES; i++) {
    if (particles[i].life > 0.0f) {
      particles[i].life -= dt;
      particles[i].x += particles[i].vx * dt;
      particles[i].y += particles[i].vy * dt;
      particles[i].vy += (particles[i].antiGravity ? -45.0f : 110.0f) * dt;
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

// Draw a fiery trident held at hand position pointing along angle
void drawTrident(Vec2 hand, float angle, uint16_t shaftCol, uint16_t tipCol) {
  float dx = sinf(angle);
  float dy = cosf(angle);
  Vec2 base = { hand.x - dx * 20.0f, hand.y - dy * 20.0f };
  Vec2 head = { hand.x + dx * 30.0f, hand.y + dy * 30.0f };
  drawCapsule(base.x, base.y, head.x, head.y, 1.8f, shaftCol);

  // Perpendicular vector for the 3 prongs
  float px = -dy;
  float py =  dx;
  Vec2 crossL = { head.x - px * 8.0f, head.y - py * 8.0f };
  Vec2 crossR = { head.x + px * 8.0f, head.y + py * 8.0f };
  drawCapsule(crossL.x, crossL.y, crossR.x, crossR.y, 1.5f, tipCol);

  Vec2 tipM = { head.x + dx * 12.0f, head.y + dy * 12.0f };
  Vec2 tipL = { crossL.x + dx * 10.0f, crossL.y + dy * 10.0f };
  Vec2 tipR = { crossR.x + dx * 10.0f, crossR.y + dy * 10.0f };
  drawCapsule(head.x, head.y, tipM.x, tipM.y, 1.6f, tipCol);
  drawCapsule(crossL.x, crossL.y, tipL.x, tipL.y, 1.4f, tipCol);
  drawCapsule(crossR.x, crossR.y, tipR.x, tipR.y, 1.4f, tipCol);
}

// Draw a radiant golden staff/cross held in hand
void drawLightStaff(Vec2 hand, float angle, float glowPulse) {
  float dx = sinf(angle);
  float dy = cosf(angle);
  Vec2 base = { hand.x - dx * 24.0f, hand.y - dy * 24.0f };
  Vec2 top  = { hand.x + dx * 32.0f, hand.y + dy * 32.0f };
  uint16_t gold = tft.color565(255, 220, 95);
  uint16_t bright = tft.color565(255, 250, 200);
  drawCapsule(base.x, base.y, top.x, top.y, 2.0f, gold);

  // Crossbar near top
  Vec2 barCenter = { hand.x + dx * 22.0f, hand.y + dy * 22.0f };
  float px = -dy;
  float py =  dx;
  drawCapsule(barCenter.x - px * 9.0f, barCenter.y - py * 9.0f,
              barCenter.x + px * 9.0f, barCenter.y + py * 9.0f, 2.0f, gold);
  canvas.fillCircle((int)barCenter.x, (int)barCenter.y, (int)(3 + glowPulse * 2.0f), bright);
}

// Render either Jesus (isJesus = true) or Satan (isJesus = false)
// Returns right-hand position for FX anchoring
Vec2 drawCharacter(const Pose& p, bool isJesus, float globalTime, bool drawWeapon) {
  const float torsoLen    = 31.0f;
  const float headRadius  = 9.5f;
  const float upperArmLen = 18.0f;
  const float forearmLen  = 17.0f;
  const float thighLen    = 22.0f;
  const float shinLen     = 21.0f;
  const float standHipY   = GROUND_Y - (thighLen + shinLen) + 2.0f;
  const float f = p.facing;

  Vec2 hip = { p.x, standHipY - p.y };

  // Ground shadow
  float sScale = clampf(1.0f - (p.y / 110.0f), 0.30f, 1.05f);
  canvas.fillEllipse((int)hip.x, GROUND_Y + 4, (int)(20 * sScale), (int)(4 * sScale), tft.color565(10, 10, 18));

  // Joint calculations mirrored by facing f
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

  // Apply whole-body rotation around hip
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

  if (isJesus) {
    uint16_t colBack  = tft.color565(205, 220, 240);
    uint16_t colFront = tft.color565(255, 255, 255);
    uint16_t colGold  = tft.color565(255, 215, 70);
    uint16_t colSash  = tft.color565(220, 55, 65);

    // Soft golden aura behind head & torso
    float pulse = 0.5f + 0.5f * sinf(globalTime * 5.0f);
    canvas.drawCircle((int)head.x, (int)head.y, (int)(headRadius + 7 + pulse * 3), tft.color565(120, 100, 40));

    // Flowing robe/sash tail behind hip
    float sway = sinf(globalTime * 4.5f) * 4.0f;
    Vec2 sashMid = { hip.x - f * 12.0f, hip.y + 12.0f + sway * 0.4f };
    Vec2 sashEnd = { hip.x - f * 22.0f, hip.y + 24.0f + sway };
    drawCapsule(shoulder.x, shoulder.y + 4, hip.x, hip.y, 2.2f, colSash);
    drawCapsule(hip.x, hip.y, sashMid.x, sashMid.y, 2.2f, colSash);
    drawCapsule(sashMid.x, sashMid.y, sashEnd.x, sashEnd.y, 1.8f, colSash);

    // Back limbs
    drawCapsule(hip.x, hip.y, lKnee.x, lKnee.y, 3.0f, colBack);
    drawCapsule(lKnee.x, lKnee.y, lFoot.x, lFoot.y, 2.6f, colBack);
    drawCapsule(shoulder.x, shoulder.y, lElbow.x, lElbow.y, 2.6f, colBack);
    drawCapsule(lElbow.x, lElbow.y, lHand.x, lHand.y, 2.4f, colBack);

    // Torso & Head
    drawCapsule(hip.x, hip.y, neck.x, neck.y, 3.6f, colFront);
    canvas.fillCircle((int)head.x, (int)head.y, (int)headRadius, colFront);

    // Floating golden halo above head
    int hx = (int)head.x;
    int hy = (int)(head.y - headRadius - 6 - pulse * 1.5f);
    canvas.drawEllipse(hx, hy, 12, 3, colGold);
    canvas.drawEllipse(hx, hy - 1, 11, 3, tft.color565(255, 245, 175));

    // Front limbs
    drawCapsule(hip.x, hip.y, rKnee.x, rKnee.y, 3.2f, colFront);
    drawCapsule(rKnee.x, rKnee.y, rFoot.x, rFoot.y, 2.8f, colFront);
    drawCapsule(shoulder.x, shoulder.y, rElbow.x, rElbow.y, 2.8f, colFront);
    drawCapsule(rElbow.x, rElbow.y, rHand.x, rHand.y, 2.5f, colFront);

    if (drawWeapon) {
      float staffAngle = f * (rArmA + p.rForearm) + p.bodyRot + 0.35f;
      drawLightStaff(rHand, staffAngle, pulse);
    }
  } else {
    // SATAN (Crimson / Ember Darkness)
    uint16_t colBack  = tft.color565(145, 22, 32);
    uint16_t colFront = tft.color565(235, 42, 48);
    uint16_t colHorn  = tft.color565(255, 130, 40);
    uint16_t colEmber = tft.color565(255, 195, 55);

    // Barbed waving tail behind hip
    float tailWave = sinf(globalTime * 7.0f) * 6.0f;
    Vec2 t1 = { hip.x - f * 12.0f, hip.y + 4.0f + tailWave * 0.4f };
    Vec2 t2 = { hip.x - f * 24.0f, hip.y - 4.0f + tailWave };
    drawCapsule(hip.x, hip.y, t1.x, t1.y, 1.8f, colBack);
    drawCapsule(t1.x, t1.y, t2.x, t2.y, 1.6f, colFront);
    // Pointed arrow tip on tail
    canvas.fillTriangle((int)t2.x, (int)t2.y - 4,
                        (int)t2.x, (int)t2.y + 4,
                        (int)(t2.x - f * 7.0f), (int)t2.y, colHorn);

    // Back limbs
    drawCapsule(hip.x, hip.y, lKnee.x, lKnee.y, 3.0f, colBack);
    drawCapsule(lKnee.x, lKnee.y, lFoot.x, lFoot.y, 2.6f, colBack);
    drawCapsule(shoulder.x, shoulder.y, lElbow.x, lElbow.y, 2.6f, colBack);
    drawCapsule(lElbow.x, lElbow.y, lHand.x, lHand.y, 2.4f, colBack);

    // Torso & Head
    drawCapsule(hip.x, hip.y, neck.x, neck.y, 3.6f, colFront);
    canvas.fillCircle((int)head.x, (int)head.y, (int)headRadius, colFront);

    // Glowing eyes
    canvas.fillCircle((int)(head.x + f * 3.5f), (int)(head.y - 1.5f), 1, colEmber);

    // Horns on head
    Vec2 hBase1 = { head.x - 4.0f, head.y - headRadius + 1.0f };
    Vec2 hTip1  = { head.x - 9.0f, head.y - headRadius - 9.0f };
    Vec2 hBase2 = { head.x + 4.0f, head.y - headRadius + 1.0f };
    Vec2 hTip2  = { head.x + 9.0f, head.y - headRadius - 9.0f };
    drawCapsule(hBase1.x, hBase1.y, hTip1.x, hTip1.y, 1.8f, colHorn);
    drawCapsule(hBase2.x, hBase2.y, hTip2.x, hTip2.y, 1.8f, colHorn);

    // Front limbs
    drawCapsule(hip.x, hip.y, rKnee.x, rKnee.y, 3.2f, colFront);
    drawCapsule(rKnee.x, rKnee.y, rFoot.x, rFoot.y, 2.8f, colFront);
    drawCapsule(shoulder.x, shoulder.y, rElbow.x, rElbow.y, 2.8f, colFront);
    drawCapsule(rElbow.x, rElbow.y, rHand.x, rHand.y, 2.5f, colFront);

    if (drawWeapon) {
      float tridentAngle = f * (rArmA + p.rForearm) + p.bodyRot + (f * 0.45f);
      drawTrident(rHand, tridentAngle, tft.color565(180, 30, 35), colEmber);
    }
  }

  return rHand;
}

// ===================== VOICEOVER I2S ENGINE (CORE 0) =====================
static i2s_chan_handle_t i2sTxChan = nullptr;
static volatile int requestedClip = -1;
static volatile bool stopCurrentClip = false;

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

  for (;;) {
    int clip = requestedClip;
    if (clip >= 0 && clip < 6 && i2sTxChan != nullptr) {
      requestedClip = -1;
      stopCurrentClip = false;

      const uint8_t* data = VOICE_CLIPS[clip];
      size_t len = VOICE_CLIP_LENS[clip];
      size_t pos = 0;

      while (pos < len && !stopCurrentClip) {
        size_t chunk = len - pos;
        if (chunk > 256) chunk = 256;
        for (size_t i = 0; i < chunk; i++) {
          pcmBuf[i] = (int16_t)(decodeMuLaw(data[pos + i]) * VOICE_VOLUME);
        }
        size_t written = 0;
        i2s_channel_write(i2sTxChan, pcmBuf, chunk * sizeof(int16_t), &written, pdMS_TO_TICKS(100));
        pos += chunk;
      }

      // Write a brief silence tail to keep the amp quiet between clips
      memset(pcmBuf, 0, sizeof(pcmBuf));
      size_t written = 0;
      i2s_channel_write(i2sTxChan, pcmBuf, sizeof(pcmBuf), &written, pdMS_TO_TICKS(50));
    } else {
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }
}

void initAudioI2S() {
  i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan_cfg.auto_clear = true;
  if (i2s_new_channel(&chan_cfg, &i2sTxChan, nullptr) != ESP_OK) {
    Serial.println("I2S channel alloc failed");
    return;
  }

  i2s_std_config_t std_cfg = {
    .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(VOICE_SAMPLE_RATE),
    .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
    .gpio_cfg = {
      .mclk = I2S_GPIO_UNUSED,
      .bclk = (gpio_num_t)PIN_I2S_BCLK,
      .ws   = (gpio_num_t)PIN_I2S_LRC,
      .dout = (gpio_num_t)PIN_I2S_DOUT,
      .din  = I2S_GPIO_UNUSED,
      .invert_flags = {
        .mclk_inv = false,
        .bclk_inv = false,
        .ws_inv   = false,
      },
    },
  };

  if (i2s_channel_init_std_mode(i2sTxChan, &std_cfg) == ESP_OK) {
    i2s_channel_enable(i2sTxChan);
    xTaskCreatePinnedToCore(audioTask, "voiceover", 4096, nullptr, 2, nullptr, 0);
  }
}

// ===================== SCENE CHOREOGRAPHY =====================
const char* SCENE_TITLES[SCENE_COUNT] = {
  "THE STANDOFF",
  "FIERY STRIKE",
  "LIGHT vs DARK",
  "SHADOW SURGE",
  "LIGHT PREVAILS",
  "VICTORY OF LIGHT"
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
  4.0f,  // STANDOFF (audio 3.23s)
  4.4f,  // FIREBALL (audio 3.37s)
  4.4f,  // CLASH    (audio 2.68s)
  4.2f,  // SURGE    (audio 3.41s)
  4.6f,  // BEAM     (audio 3.20s)
  4.4f   // PEACE    (audio 3.42s)
};

SceneId currentScene = SCENE_STANDOFF;
float sceneTime = 0.0f;
float dawnFactor = 0.0f; // 0 = split dark/light sky, 1 = full golden dawn
float screenShake = 0.0f;

// One-shot FX triggers per scene
bool fx1Done = false;
bool fx2Done = false;
bool fx3Done = false;

void nextScene() {
  currentScene = (SceneId)((currentScene + 1) % SCENE_COUNT);
  sceneTime = 0.0f;
  fx1Done = fx2Done = fx3Done = false;
  triggerVoiceover((int)currentScene);
}

// Background with split Celestial vs Fiery sky that transforms to Golden Dawn
void drawArenaBackground(float dawn, float globalTime) {
  // Sky bands (left = celestial blue -> golden dawn, right = dark crimson -> golden dawn)
  for (int row = 0; row < 4; row++) {
    int y = row * 51;
    uint16_t leftCol = lerpColor565(
      14 + row * 6, 26 + row * 10, 58 + row * 12,
      45 + row * 28, 95 + row * 26, 155 + row * 15, dawn
    );
    uint16_t rightCol = lerpColor565(
      34 + row * 12, 10 + row * 4, 18 + row * 4,
      65 + row * 32, 105 + row * 24, 150 + row * 12, dawn
    );
    uint16_t midCol = lerpColor565(
      24 + row * 8, 18 + row * 6, 38 + row * 8,
      55 + row * 30, 100 + row * 25, 152 + row * 14, dawn
    );

    canvas.fillRect(0,   y, 120, 51, leftCol);
    canvas.fillRect(120, y, 80,  51, midCol);
    canvas.fillRect(200, y, 120, 51, rightCol);
  }

  // Rising golden sun / radiance during victory
  if (dawn > 0.15f) {
    int sunY = (int)lerpf(210, 88, dawn);
    int sunR = (int)(16 + dawn * 24);
    canvas.fillCircle(90, sunY, sunR + 10, tft.color565(180, 150, 70));
    canvas.fillCircle(90, sunY, sunR, tft.color565(255, 230, 130));
    canvas.fillCircle(90, sunY, sunR / 2, tft.color565(255, 252, 220));
  }

  // Distant silhouette hills
  uint16_t hillL = lerpColor565(16, 26, 48, 36, 58, 86, dawn);
  uint16_t hillR = lerpColor565(42, 14, 20, 42, 62, 86, dawn);
  canvas.fillTriangle(-10, GROUND_Y, 75, 142, 165, GROUND_Y, hillL);
  canvas.fillTriangle(155, GROUND_Y, 245, 136, 330, GROUND_Y, hillR);

  // Subtle stars / ambient motes
  for (int i = 0; i < 10; i++) {
    int sx = (i * 37 + 19) % SCREEN_W;
    int sy = 26 + ((i * 29) % 90);
    if ((int)(globalTime * 3.0f + i) % 3 != 0) {
      uint16_t dotCol = (sx < 160 || dawn > 0.5f)
                          ? tft.color565(255, 240, 175)
                          : tft.color565(255, 100, 60);
      canvas.drawPixel(sx, sy, dotCol);
    }
  }

  // Ground plane
  uint16_t gCol = lerpColor565(20, 18, 28, 34, 46, 58, dawn);
  uint16_t lineCol = lerpColor565(190, 160, 120, 255, 225, 120, dawn);
  canvas.fillRect(0, GROUND_Y, SCREEN_W, SCREEN_H - GROUND_Y, gCol);
  canvas.drawFastHLine(0, GROUND_Y, SCREEN_W, lineCol);
}

void drawHUD(float fps) {
#if SHOW_HUD
  // Scene title pill top-left
  canvas.fillRoundRect(8, 8, 152, 20, 5, tft.color565(12, 14, 24));
  canvas.drawRoundRect(8, 8, 152, 20, 5, tft.color565(255, 210, 90));
  canvas.setTextColor(tft.color565(255, 240, 190));
  canvas.setTextSize(1);
  canvas.setCursor(16, 14);
  canvas.print(SCENE_TITLES[currentScene]);

  // FPS top-right
  canvas.fillRoundRect(SCREEN_W - 60, 8, 52, 20, 5, tft.color565(12, 14, 24));
  canvas.setTextColor(tft.color565(130, 245, 175));
  canvas.setCursor(SCREEN_W - 53, 14);
  canvas.printf("%2.0f FPS", fps);
#endif

#if SHOW_SUBTITLES
  // Bottom voiceover subtitle bar
  const char* sub = SCENE_SUBTITLES[currentScene];
  int textW = (int)strlen(sub) * 6;
  int sx = (SCREEN_W - textW) / 2;
  if (sx < 4) sx = 4;
  canvas.fillRect(0, GROUND_Y + 12, SCREEN_W, 24, tft.color565(10, 12, 20));
  canvas.setTextColor(tft.color565(245, 240, 215));
  canvas.setTextSize(1);
  canvas.setCursor(sx, GROUND_Y + 20);
  canvas.print(sub);
#endif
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
  tft.setRotation(1); // Landscape 320x240
  tft.fillScreen(TFT_BLACK);

  canvas.setColorDepth(16);
  if (!canvas.createSprite(SCREEN_W, SCREEN_H)) {
    canvas.setColorDepth(8);
    canvas.createSprite(SCREEN_W, SCREEN_H);
  }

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

  // BOOT button skips to next scene
  bool btn = digitalRead(PIN_BUTTON);
  if (lastBtnState == HIGH && btn == LOW) {
    nextScene();
  }
  lastBtnState = btn;

  // Advance scene timer
  sceneTime += dt;
  if (sceneTime >= SCENE_DURATIONS[currentScene]) {
    nextScene();
  }

  // Decay screen shake
  screenShake = fmaxf(0.0f, screenShake - dt * 18.0f);

  // Target sky dawn factor
  float targetDawn = 0.0f;
  if (currentScene == SCENE_BEAM_VICTORY) {
    targetDawn = smoothstep((sceneTime - 1.2f) / 2.2f);
  } else if (currentScene == SCENE_PEACE) {
    targetDawn = 1.0f;
  }
  dawnFactor = lerpf(dawnFactor, targetDawn, clampf(dt * 3.5f, 0.0f, 1.0f));

  // Default calm stances
  float breath = sinf(globalTime * 3.2f) * 1.5f;
  Pose jesus = {
    78.0f, breath, 1.0f, 0.0f, 0.04f, 0.0f,
    -0.25f, 0.35f,   // back arm
     0.35f, 0.70f,   // front arm holding light staff
    -0.22f, -0.05f,
     0.22f, -0.05f
  };

  Pose satan = {
    242.0f, breath, -1.0f, 0.0f, 0.14f, -0.05f,
    -0.30f, 0.55f,
     0.55f, 0.85f,   // front arm holding trident
    -0.32f, -0.15f,
     0.32f, -0.20f
  };

  bool showJesusWeapon = true;
  bool showSatan = true;
  bool showShield = false;
  float shieldAlpha = 0.0f;
  bool showFireball = false;
  float fireballX = 210.0f, fireballY = 148.0f;
  bool showBeam = false;
  float beamProgress = 0.0f;
  bool showDarkPillars = false;
  float pillarHeight = 0.0f;

  // ==================== SCENE LOGIC ====================
  if (currentScene == SCENE_STANDOFF) {
    float u = smoothstep(sceneTime / 1.0f);
    jesus.x = lerpf(32.0f, 78.0f, u);
    satan.x = lerpf(288.0f, 242.0f, u);

    // Satan stomps & raises trident tauntingly
    if (sceneTime > 1.3f) {
      float taunt = sinf((sceneTime - 1.3f) * 6.0f);
      satan.rUpperArm = 1.75f + taunt * 0.25f;
      satan.rForearm  = 0.45f;
      if (!fx1Done && sceneTime > 1.6f) {
        spawnBurst(satan.x - 18, GROUND_Y - 50, 10, tft.color565(255, 120, 30), tft.color565(255, 45, 45), 70.0f, true);
        fx1Done = true;
      }
    }
  } else if (currentScene == SCENE_FIREBALL) {
    // 0.0 - 0.9s: Satan winds up; 0.9 - 2.2s: fireball flies to Jesus' shield; 2.2 - 4.2s: shatters!
    if (sceneTime < 0.9f) {
      float u = smoothstep(sceneTime / 0.9f);
      satan.torsoLean = lerpf(0.14f, -0.25f, u);
      satan.rUpperArm = lerpf(0.55f, 2.2f, u);
      satan.rForearm  = 0.3f;
    } else if (sceneTime < 2.25f) {
      float u = (sceneTime - 0.9f) / 1.35f;
      satan.torsoLean = 0.35f;
      satan.rUpperArm = 1.45f;
      satan.rForearm  = 0.1f;

      // Jesus calmly raises hand to form golden shield
      float ju = smoothstep(u * 2.2f);
      jesus.rUpperArm = lerpf(0.35f, 1.55f, ju);
      jesus.rForearm  = lerpf(0.70f, 0.10f, ju);
      showJesusWeapon = false;

      showShield = (u > 0.25f);
      shieldAlpha = clampf((u - 0.25f) * 2.5f, 0.0f, 1.0f);

      showFireball = true;
      fireballX = lerpf(212.0f, 122.0f, u);
      fireballY = 148.0f + sinf(u * 12.0f) * 4.0f;

      // Trail embers behind fireball
      if (random(0, 100) < 45) {
        spawnParticle(fireballX + 8, fireballY + random(-4, 5), random(10, 35), random(-20, 20), 0.3f, 2.5f, tft.color565(255, 110, 30), true);
      }
    } else {
      // Impact! Fireball shatters on golden shield
      showJesusWeapon = false;
      jesus.rUpperArm = 1.55f;
      jesus.rForearm  = 0.10f;
      showShield = (sceneTime < 3.4f);
      shieldAlpha = clampf(1.0f - (sceneTime - 2.8f) / 0.6f, 0.0f, 1.0f);

      if (!fx1Done) {
        spawnBurst(122.0f, 148.0f, 22, tft.color565(255, 225, 95), tft.color565(255, 85, 30), 130.0f, false);
        screenShake = 5.0f;
        fx1Done = true;
      }
    }
  } else if (currentScene == SCENE_CLASH) {
    // 0.0 - 1.2s: Both dash to center; 1.2 - 2.6s: clash of weapons; 2.6 - 4.4s: recoil back
    if (sceneTime < 1.2f) {
      float u = smoothstep(sceneTime / 1.2f);
      jesus.x = lerpf(78.0f, 134.0f, u);
      satan.x = lerpf(242.0f, 186.0f, u);
      float run = sinf(sceneTime * 16.0f);
      jesus.lThigh =  run * 0.65f; jesus.rThigh = -run * 0.65f;
      satan.lThigh =  run * 0.65f; satan.rThigh = -run * 0.65f;
      jesus.torsoLean = 0.25f;
      satan.torsoLean = 0.30f;
    } else if (sceneTime < 2.6f) {
      float u = (sceneTime - 1.2f) / 1.4f;
      jesus.x = 134.0f + sinf(u * 14.0f) * 3.0f;
      satan.x = 186.0f - sinf(u * 14.0f) * 3.0f;

      // Crossed strikes
      jesus.torsoLean = 0.22f;
      jesus.rUpperArm = 1.65f + sinf(u * 12.0f) * 0.25f;
      jesus.rForearm  = 0.20f;
      satan.torsoLean = 0.28f;
      satan.rUpperArm = 1.65f - sinf(u * 12.0f) * 0.25f;
      satan.rForearm  = 0.20f;

      if (!fx1Done) {
        spawnBurst(160.0f, 138.0f, 20, tft.color565(255, 240, 120), tft.color565(255, 70, 50), 125.0f, false);
        screenShake = 5.5f;
        fx1Done = true;
      }
      if (!fx2Done && sceneTime > 1.9f) {
        spawnBurst(160.0f, 134.0f, 18, tft.color565(255, 250, 190), tft.color565(255, 110, 35), 135.0f, false);
        screenShake = 4.5f;
        fx2Done = true;
      }
    } else {
      float u = smoothstep((sceneTime - 2.6f) / 1.2f);
      jesus.x = lerpf(134.0f, 84.0f, u);
      satan.x = lerpf(186.0f, 238.0f, u);
      jesus.y = 4.0f * u * (1.0f - u) * 28.0f; // graceful backstep hop
      satan.y = 4.0f * u * (1.0f - u) * 22.0f;
    }
  } else if (currentScene == SCENE_SURGE) {
    // Satan slams trident -> dark fire pillars; Jesus levitates & gathers radiant light
    jesus.x = 84.0f;
    satan.x = 238.0f;

    if (sceneTime < 1.0f) {
      float u = smoothstep(sceneTime / 1.0f);
      satan.rUpperArm = lerpf(0.55f, 2.5f, u);
      satan.y = 4.0f * u * (1.0f - u) * 16.0f;
    } else {
      satan.torsoLean = 0.35f;
      satan.rUpperArm = 0.65f;
      satan.rForearm  = 0.15f;
      showDarkPillars = true;
      pillarHeight = smoothstep((sceneTime - 1.0f) / 0.6f) * 58.0f;
      if (!fx1Done) {
        spawnBurst(212.0f, GROUND_Y, 16, tft.color565(255, 90, 30), tft.color565(200, 20, 30), 95.0f, true);
        screenShake = 4.0f;
        fx1Done = true;
      }
    }

    // Jesus rises peacefully above the flames, arms opening wide
    float rise = smoothstep((sceneTime - 0.8f) / 2.2f);
    jesus.y = lerpf(0.0f, 44.0f, rise);
    jesus.lUpperArm = lerpf(-0.25f, -1.35f, rise);
    jesus.lForearm  = lerpf(0.35f,  -0.15f, rise);
    jesus.rUpperArm = lerpf(0.35f,   1.35f, rise);
    jesus.rForearm  = lerpf(0.70f,   0.15f, rise);
    showJesusWeapon = false;

    if (rise > 0.2f && random(0, 100) < 40) {
      spawnParticle(jesus.x + random(-24, 25), GROUND_Y - jesus.y - 30 + random(-20, 20),
                    random(-12, 13), random(-30, -10), 0.6f, 2.2f, tft.color565(255, 235, 130), true);
    }
  } else if (currentScene == SCENE_BEAM_VICTORY) {
    // 0.0 - 0.8s: Jesus hovers & extends both hands; 0.8 - 3.6s: Radiant Beam pushes Satan off-screen!
    jesus.x = 84.0f;
    jesus.y = lerpf(44.0f, 32.0f, smoothstep(sceneTime / 2.0f));
    showJesusWeapon = false;

    float aim = smoothstep(sceneTime / 0.7f);
    jesus.lUpperArm = lerpf(-1.35f, 1.35f, aim);
    jesus.lForearm  = 0.12f;
    jesus.rUpperArm = lerpf(1.35f,  1.55f, aim);
    jesus.rForearm  = 0.08f;

    if (sceneTime >= 0.75f) {
      showBeam = true;
      beamProgress = clampf((sceneTime - 0.75f) / 0.45f, 0.0f, 1.0f);

      if (!fx1Done) {
        spawnBurst(116.0f, GROUND_Y - jesus.y - 52, 18, tft.color565(255, 255, 220), tft.color565(255, 215, 70), 110.0f, true);
        screenShake = 6.0f;
        fx1Done = true;
      }

      // Satan pushed back & banished off right side
      float knock = smoothstep((sceneTime - 1.0f) / 1.8f);
      satan.x = lerpf(238.0f, 365.0f, knock);
      satan.y = sinf(knock * PI) * 34.0f;
      satan.bodyRot = knock * 2.4f;
      satan.rUpperArm = 2.4f;
      satan.lUpperArm = 2.0f;

      if (knock < 0.85f && random(0, 100) < 55) {
        spawnParticle(satan.x - 10, GROUND_Y - satan.y - 45, random(-30, 50), random(-45, 20), 0.5f, 3.0f, tft.color565(255, 95, 45), true);
      }
      if (satan.x > 345.0f) {
        showSatan = false;
      }
    }
  } else if (currentScene == SCENE_PEACE) {
    // Jesus descends gently to ground, arms open in peace, golden light motes float upward
    showSatan = false;
    showJesusWeapon = true;
    float land = smoothstep(sceneTime / 1.2f);
    jesus.x = lerpf(84.0f, 160.0f, land);
    jesus.y = lerpf(32.0f, 0.0f, land);
    jesus.lUpperArm = lerpf(1.35f, -0.95f, land);
    jesus.lForearm  = lerpf(0.12f,  0.45f, land);
    jesus.rUpperArm = lerpf(1.55f,  0.95f, land);
    jesus.rForearm  = lerpf(0.08f,  0.45f, land);

    if (random(0, 100) < 35) {
      spawnParticle(random(20, SCREEN_W - 20), GROUND_Y - random(0, 30),
                    random(-8, 9), random(-25, -10), 1.1f, 2.2f, tft.color565(255, 240, 155), true);
    }
  }

  updateParticles(dt);

  // ==================== RENDER FRAME ====================
  drawArenaBackground(dawnFactor, globalTime);

  // Dark flame pillars in Surge scene
  if (showDarkPillars) {
    for (int i = 0; i < 3; i++) {
      int px = 152 + i * 32;
      int h = (int)(pillarHeight * (0.75f + 0.25f * sinf(globalTime * 15.0f + i * 2.0f)));
      canvas.fillTriangle(px - 10, GROUND_Y, px, GROUND_Y - h, px + 10, GROUND_Y, tft.color565(215, 40, 35));
      canvas.fillTriangle(px - 5,  GROUND_Y, px, GROUND_Y - (int)(h * 0.65f), px + 5, GROUND_Y, tft.color565(255, 175, 45));
    }
  }

  // Draw characters
  Vec2 jesusHand = drawCharacter(jesus, true, globalTime, showJesusWeapon);
  if (showSatan) {
    drawCharacter(satan, false, globalTime, true);
  }

  // Golden Light Shield
  if (showShield && shieldAlpha > 0.05f) {
    int sx = (int)(jesusHand.x + 12);
    int sy = (int)(jesusHand.y + 4);
    canvas.drawEllipse(sx, sy, 10, 34, tft.color565(255, 215, 70));
    canvas.drawEllipse(sx + 1, sy, 8, 30, tft.color565(255, 250, 200));
  }

  // Satan's Fireball
  if (showFireball) {
    canvas.fillCircle((int)fireballX, (int)fireballY, 12, tft.color565(220, 45, 25));
    canvas.fillCircle((int)fireballX, (int)fireballY, 8,  tft.color565(255, 145, 35));
    canvas.fillCircle((int)fireballX, (int)fireballY, 4,  tft.color565(255, 240, 160));
  }

  // Radiant Victory Beam of Light
  if (showBeam) {
    int bx = (int)jesusHand.x + 4;
    int by = (int)jesusHand.y;
    int bw = (int)((SCREEN_W - bx + 10) * beamProgress);
    int flicker = (int)(sinf(globalTime * 35.0f) * 3.0f);
    canvas.fillRect(bx, by - 16 - flicker, bw, 32 + flicker * 2, tft.color565(255, 205, 65));
    canvas.fillRect(bx, by - 9,            bw, 18,               tft.color565(255, 245, 175));
    canvas.fillRect(bx, by - 4,            bw, 8,                tft.color565(255, 255, 255));
    // Glowing cross flare at origin
    canvas.fillCircle(bx, by, 16 + flicker, tft.color565(255, 245, 180));
    canvas.fillRect(bx - 3, by - 26, 6, 52, tft.color565(255, 255, 230));
    canvas.fillRect(bx - 18, by - 3, 36, 6, tft.color565(255, 255, 230));
  }

  drawParticles();

  // Victory banner in Peace scene
  if (currentScene == SCENE_PEACE && sceneTime > 1.0f) {
    canvas.fillRoundRect(68, 42, 184, 26, 6, tft.color565(24, 34, 60));
    canvas.drawRoundRect(68, 42, 184, 26, 6, tft.color565(255, 220, 90));
    canvas.setTextColor(tft.color565(255, 245, 195));
    canvas.setTextSize(2);
    canvas.setCursor(78, 48);
    canvas.print("LIGHT PREVAILS");
  }

  drawHUD(smoothFps);

  // Push full frame (with optional micro camera shake on impacts)
  int shakeX = (screenShake > 0.3f) ? random(-(int)screenShake, (int)screenShake + 1) : 0;
  int shakeY = (screenShake > 0.3f) ? random(-(int)screenShake, (int)screenShake + 1) : 0;
  canvas.pushSprite(shakeX, shakeY);
}
