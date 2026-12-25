/*
 * ESP32-S3 + 2.0" ST7789 (240x320) SPI TFT — REAL PHOTO ANIMATION
 * "President Bola Ahmed Tinubu — Real Talking Photo Christmas Greeting"
 *
 * Converts a real high-resolution portrait (160x200 RGB565 in flash) into a
 * live animated talking portrait:
 *  - Real-time AUDIO-DRIVEN JAW / MOUTH ANIMATION: shifts the actual lower-lip
 *    & chin photo pixels smoothly in sync with the spoken Nigerian voiceover!
 *  - Seamless REAL-SKIN EYE BLINKING using sampled eyelid pixels from the photo
 *  - Subtle breathing & head-bob motion framed in a ceremonial gold border
 *  - Live animated waving Nigerian Flag (left), twinkling Christmas Tree (right),
 *    Green-White-Green fireworks, and official broadcast lower-third captions
 *  - Live Core 0 I2S Audio (MAX98357A): Nigerian English voiceover (en-NG-AbeoNeural)
 *    with soft festive chime underscore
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
#define CHIME_VOLUME   0.16f // Soft festive chime underscore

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
static volatile float liveVoiceAmp = 0.0f;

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
  if (clipIndex < 0 || clipIndex >= VOICE_CLIP_COUNT) return;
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

// ===================== FESTIVE SPARKLES / FIREWORKS =====================
static constexpr int MAX_SPARKS = 44;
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
    tft.color565(0, 205, 95),    // Naija Green
    tft.color565(255, 255, 255), // White
    tft.color565(255, 220, 75)   // Gold
  };
  for (int i = 0; i < 16; i++) {
    float ang = (i * 6.28318f) / 16.0f;
    float spd = random(24, 60);
    spawnSpark(x, y, cosf(ang) * spd, sinf(ang) * spd, random(45, 85) / 100.0f, cols[i % 3]);
  }
}

void updateSparks(float dt) {
  for (int i = 0; i < MAX_SPARKS; i++) {
    if (sparks[i].life > 0.0f) {
      sparks[i].life -= dt;
      sparks[i].x += sparks[i].vx * dt;
      sparks[i].y += sparks[i].vy * dt;
      sparks[i].vy += 48.0f * dt;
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

// ===================== REAL PHOTO ANIMATOR =====================
// Draws the real 160x200 RGB565 portrait, then animates:
//  1) Real lower-lip & chin pixels shifting downward in sync with liveVoiceAmp
//  2) Real eyelid skin pixels sweeping down over eyes during natural blinks
void drawAnimatedRealPortrait(int px, int py, float mouthOpen, bool blinking) {
  // 1. Draw the crisp real RGB565 portrait (swap bytes for LovyanGFX pushImage!)
  canvas.setSwapBytes(true);
  canvas.pushImage(px, py, PHOTO_W, PHOTO_H, TINUBU_PHOTO);
  canvas.setSwapBytes(false);

  // 2. Real-Photo Jaw / Mouth Lip-Sync (mouth line at y=103, x=60..98)
  int shift = (int)roundf(mouthOpen * 6.5f);
  if (shift >= 1) {
    // Dark realistic mouth cavity revealed as the real jaw drops
    canvas.fillEllipse(px + 79, py + 104 + shift / 2, 14, shift / 2 + 2, tft.color565(36, 12, 14));
    // Subtle upper teeth highlight right under upper lip
    canvas.fillRect(px + 70, py + 102, 18, 2, tft.color565(220, 210, 200));

    // Shift the REAL lower-lip & chin photo pixels downward by `shift`!
    for (int sy = 124; sy >= 104; sy--) {
      float normY = (float)(sy - 104) / 20.0f; // 0 at lip -> 1 at bottom of chin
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

  // 3. Seamless Real-Skin Eye Blink (Left eye x=56..69, Right eye x=89..102, y=69..74)
  if (blinking) {
    for (int dy = 69; dy <= 74; dy++) {
      // Sample exact eyelid skin row right above each eye (y = 66)
      const uint16_t* lidRow = &TINUBU_PHOTO[66 * PHOTO_W];
      for (int sx = 57; sx <= 68; sx++) {
        canvas.drawPixel(px + sx, py + dy, lidRow[sx]);
      }
      for (int sx = 90; sx <= 101; sx++) {
        canvas.drawPixel(px + sx, py + dy, lidRow[sx]);
      }
    }
    // Subtle closed eyelash crease
    canvas.drawFastHLine(px + 58, py + 72, 10, tft.color565(45, 25, 18));
    canvas.drawFastHLine(px + 91, py + 72, 10, tft.color565(45, 25, 18));
  }
}

// ===================== FESTIVE SIDE PANELS & BROADCAST BANNER =====================
void drawFestiveSidePanels(float globalTime) {
  // Deep ceremonial emerald side backdrops
  for (int y = 0; y < BANNER_Y; y += 5) {
    float v = (float)y / (float)BANNER_Y;
    uint16_t col = tft.color565((uint8_t)(6 + v * 10), (uint8_t)(30 + v * 34), (uint8_t)(24 + v * 22));
    canvas.fillRect(0,   y, 80, 5, col);
    canvas.fillRect(240, y, 80, 5, col);
  }

  // Left Panel: Waving Nigerian Flag (Green-White-Green)
  int poleX = 14, topY = 34;
  canvas.fillRect(poleX - 2, topY, 3, BANNER_Y - topY, tft.color565(225, 185, 65));
  canvas.fillCircle(poleX - 1, topY - 2, 3, tft.color565(255, 225, 95));
  uint16_t ngGreen = tft.color565(0, 152, 74);
  for (int x = 0; x < 51; x += 2) {
    float wave = sinf(globalTime * 4.0f - x * 0.14f) * (2.5f * ((float)x / 51.0f));
    uint16_t col = (x < 17 || x >= 34) ? ngGreen : TFT_WHITE;
    canvas.fillRect(poleX + 1 + x, topY + 6 + (int)wave, 2, 36, col);
  }

  // Right Panel: Twinkling Christmas Tree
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

  // Cute steaming pot of Party Jollof below the Nigerian flag!
  int jx = 40, jy = BANNER_Y - 12;
  canvas.fillRoundRect(jx - 16, jy - 16, 32, 16, 5, tft.color565(34, 36, 44));
  canvas.drawFastHLine(jx - 19, jy - 15, 38, tft.color565(150, 155, 165));
  canvas.fillEllipse(jx, jy - 16, 13, 4, tft.color565(235, 78, 25)); // Spicy orange-red Jollof!
  canvas.fillCircle(jx - 4, jy - 17, 2, tft.color565(255, 155, 45));
  canvas.fillCircle(jx + 5, jy - 16, 2, tft.color565(255, 155, 45));
  // Rising Jollof aroma steam swirls
  for (int s = 0; s < 3; s++) {
    float st = fmodf(globalTime * 0.9f + s * 0.33f, 1.0f);
    int smx = jx - 6 + s * 6 + (int)(sinf(st * 6.0f) * 3.0f);
    int smy = jy - 22 - (int)(st * 22.0f);
    canvas.drawCircle(smx, smy, 2, tft.color565(200, 220, 210));
  }

  // Falling golden holiday sparkles in side panels
  for (int i = 0; i < 10; i++) {
    int sx = (i < 5) ? (8 + (i * 15)) : (246 + ((i - 5) * 15));
    int sy2 = ((int)(globalTime * 22.0f + i * 37)) % (BANNER_Y - 10);
    canvas.fillCircle(sx, sy2, 1, tft.color565(255, 235, 145));
  }
}

const char* PART_SUBTITLES[VOICE_CLIP_COUNT] = {
  "Bring Jollof rice to the House of Assembly today!",
  "No watery rice o! Firewood Jollof + big chicken!",
  "Plate must full with meat, salad & plenty dodo!",
  "Senate & Governors don ready spoons for Jollof!",
  "Merry Christmas & Happy New Year, Nigeria!"
};

const float PART_DURATIONS[VOICE_CLIP_COUNT] = {
  8.2f, 6.7f, 7.3f, 7.2f, 7.4f
};

int currentPart = 0;
float partTime = 0.0f;
float smoothMouth = 0.0f;
float blinkTimer = 2.6f;
bool isBlinking = false;
uint8_t fwMask = 0;

void nextPart() {
  currentPart = (currentPart + 1) % VOICE_CLIP_COUNT;
  partTime = 0.0f;
  fwMask = 0;
  triggerVoiceover(currentPart);
}

void drawBroadcastBanner() {
  canvas.fillRect(0, BANNER_Y, SCREEN_W, SCREEN_H - BANNER_Y, tft.color565(0, 52, 28));
  canvas.fillRect(0, BANNER_Y, SCREEN_W, 3, tft.color565(255, 215, 70));

  canvas.fillRect(0, BANNER_Y + 3, 196, 13, tft.color565(0, 128, 62));
  canvas.setTextSize(1);
  canvas.setTextColor(tft.color565(255, 240, 170));
  canvas.setCursor(8, BANNER_Y + 6);
  canvas.print("MERRY CHRISTMAS, NIGERIA!");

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

  // Natural eye blink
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

  // Real-time lip-sync smoothing
  smoothMouth = lerpf(smoothMouth, liveVoiceAmp, clampf(dt * 20.0f, 0.0f, 1.0f));

  // Festive Green-White-Green fireworks in side panels
  if (partTime > 0.7f && !(fwMask & 1)) { fwMask |= 1; spawnFirework(42,  112); }
  if (partTime > 2.6f && !(fwMask & 2)) { fwMask |= 2; spawnFirework(278, 54);  }
  if (partTime > 4.4f && !(fwMask & 4)) { fwMask |= 4; spawnFirework(44,  136); }

  updateSparks(dt);

  // ==================== RENDER FRAME ====================
  drawFestiveSidePanels(globalTime);
  drawSparks();

  // Gentle breathing & head-bob motion on the real portrait
  int px = 80 + (int)(sinf(globalTime * 1.4f) * 1.5f);
  int py = (int)(sinf(globalTime * 2.4f) * 1.5f);
  drawAnimatedRealPortrait(px, py, smoothMouth, isBlinking);

  // Sleek golden ceremonial frame around the real portrait
  canvas.drawFastVLine(79,  0, BANNER_Y, tft.color565(245, 205, 70));
  canvas.drawFastVLine(240, 0, BANNER_Y, tft.color565(245, 205, 70));
  canvas.drawFastHLine(79,  0, 162,      tft.color565(245, 205, 70));

  drawBroadcastBanner();
  canvas.pushSprite(0, 0);
}
