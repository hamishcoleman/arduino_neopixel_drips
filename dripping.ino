// SPDX-FileCopyrightText: 2019 Phillip Burgess for Adafruit Industries
//
// SPDX-License-Identifier: MIT

// OOZE MASTER 3000: NeoPixel simulated liquid physics. Up to 7 NeoPixel
// strands dribble light, while an 8th strand "catches the drips."
// Designed for the Adafruit Feather M0 or M4 with matching version of
// NeoPXL8 FeatherWing, or for RP2040 boards including SCORPIO. This can be
// adapted for other M0, M4, RP2040 or ESP32-S3 boards but you will need to
// do your own "pin sudoku" & level shifting (e.g. NeoPXL8 Friend breakout).
// See here: https://learn.adafruit.com/adafruit-neopxl8-featherwing-and-library
// Requires Adafruit_NeoPixel, Adafruit_NeoPXL8 and Adafruit_ZeroDMA libraries.

#define _STRINGIFY(s) #s
#define STRINGIFY(s) _STRINGIFY(s)

#include <Adafruit_NeoPixel.h>
#include <EEPROM.h>

#define PIXEL_PITCH (1.0 / 150.0) // 150 pixels/m
#define COLOR_ORDER NEO_GRB       // NeoPixel color format (see Adafruit_NeoPixel)

#define GAMMA   2.6   // For linear brightness correction
#define G_CONST 9.806 // Standard acceleration due to gravity
// While the above G_CONST is correct for "real time" drips, you can dial it
// back for a more theatric effect / to slow the drips like they've still got
// a syrupy "drool string" attached (try much lower values like 2.0 to 3.0).

#define LED_PIN 6
#define LED_COUNT 144

typedef enum {
  MODE_IDLE,
  MODE_OOZING,
  MODE_DRIBBLING_1,
  MODE_DRIBBLING_2,
  MODE_DRIPPING
} dropState;

// A color palette allows one to "theme" a project. By default there's just
// one color, and all drips use only that. Setting up a color list, and then
// declaring a range of indices in the drip[] table later, allows some
// randomization while still keeping appearance within a predictable range.
// Each drip could be its own fixed color, or each could be randomly picked
// from a set of colors. Explained further in Adafruit Learning System guide.
// Q: WHY NOT JUST PICK RANDOM RGB COLORS?
// Because that would pick a lot of ugly or too-dark RGB combinations.
// WHY NOT RANDOM FULL-BRIGHTNESS HUES FROM THE ColorHSV() FUNCTION?
// Two reasons: First, to apply a consistent color theme to a project;
// Halloween, Christmas, fire, water, etc. Second, because NeoPixels
// have been around for over a decade and it's time we mature past the
// Lisa Frank stage of all-rainbows-all-the-time and consider matters of
// taste and restraint. If you WANT all rainbows, that's still entirely
// possile just by setting up a palette of bright colors!
#define NUM_COLORS 3
// Note that color randomization does not pair well with the ice_brightness
// effect; you'll probably want to pick one or the other: random colors
// (from palette) and no icicles, or fixed color (per strand or overall)
// with ice. Otherwise the color jump of the icicle looks bad and wrong.

// Optional "Carrie mode" -- if a pin is defined here, and a switch or button
// added between this pin and ground -- when active, each new drip is drawn
// using the last color in the palette table (and slowly returns to original
// color scheme when released). i.e. there might normally be pleasant wintry
// colors in the palette, then plop pure red at the end of the list and watch
// the fun unfold!
#define CARRIE_PIN    A2
// If you could use an extra ground pin for that, define that here; this
// is a signal ground only, for the switch, NOT for powering anything.
//#define CARRIE_GROUND A3

struct drip_t {
  uint16_t  offset;            // First pixel for this strand
  uint16_t  length;            // Length of NeoPixel strip IN PIXELS
  uint16_t  dribblePixel;      // Index of pixel where dribble pauses before drop (0 to length-1)
  float     height;            // Height IN METERS of dribblePixel above ground
  uint16_t  palette_min;       // Lower color palette index for this strip
  uint16_t  palette_max;       // Upper color palette index for this strip
  dropState mode;              // One of the above states (MODE_IDLE, etc.)
  uint32_t  eventStartUsec;    // Starting time of current event
  uint32_t  eventDurationUsec; // Duration of current event, in microseconds
  float     eventDurationReal; // Duration of current event, in seconds (float)
  float     pos;               // Position of drip on prior frame
  uint8_t   color[3];          // RGB color (randomly picked from from palette[])
};

#define MAGIC1  0xdead
#define MAGIC2  0xbeef

struct {
  uint16_t magic1;
  uint8_t ice_brightness;
  uint8_t palette[3][3];
  uint8_t n_drips;
  struct drip_t drip[8];
  uint16_t magic2;
} config;

uint8_t n_drip_edit = 0;       // Which drip to edit with serial commands

Adafruit_NeoPixel *pixels = NULL;

void config_default() {
  config.ice_brightness = 0;   // Icycle effect Brightness (0 to <100%)
  // Bright green ectoplasm
  config.palette[0][0] = 0;
  config.palette[0][1] = 255;
  config.palette[0][2] = 0;
  // Blue
  config.palette[1][0] = 0;
  config.palette[1][1] = 0;
  config.palette[1][2] = 255;
  // Red
  config.palette[2][0] = 255;
  config.palette[2][1] = 0;
  config.palette[2][2] = 0;

  config.n_drips = 1;

  config.drip[0].offset = 0;
  config.drip[0].length = 70;
  config.drip[0].dribblePixel = 40;
  config.drip[0].height = 0.157;
  config.drip[0].palette_min = 0;
  config.drip[0].palette_max = 0;

  config.magic1 = MAGIC1;
  config.magic2 = MAGIC2;
}

void config_drips_init() {
  for(int i=0; i<config.n_drips; i++) {
    config.drip[i].mode              = MODE_IDLE; // Start all drips in idle mode
    config.drip[i].eventStartUsec    = 0;
    config.drip[i].eventDurationUsec = random(500000, 2500000); // Initial idle 0.5-2.5 sec
  }
}

void config_load() {
  Serial.println("Load config");
  EEPROM.get(0, config);

  if((config.magic1 != MAGIC1) || (config.magic2 != MAGIC2)) {
    Serial.println("Bad Magic");
    config_default();
  }

  config_drips_init();
}

void config_save() {
  Serial.println("Save config");
  EEPROM.put(0, config);
}

// Show what config has been found
void serial_dump_config() {
  Serial.println("hw: pin " STRINGIFY(LED_PIN) " leds " STRINGIFY(LED_COUNT));
  Serial.print("ice_brightness ");
  Serial.println(config.ice_brightness);
  Serial.println("n: offset_px,len_px,dribble_px,height_m,palette,palette");
  for(int i=0; i<config.n_drips; i++) {
    Serial.print(i+1);
    Serial.print(": ");
    Serial.print(config.drip[i].offset);
    Serial.print(",");
    Serial.print(config.drip[i].length);
    Serial.print(",");
    Serial.print(config.drip[i].dribblePixel);
    Serial.print(",");
    Serial.print(config.drip[i].height);
    Serial.print(",");
    Serial.print(config.drip[i].palette_min);
    Serial.print(",");
    Serial.print(config.drip[i].palette_max);
    Serial.println();
  }
}

void setup() {
  Serial.begin(115200);
  Serial.println("[dripping]");
  Serial.setTimeout(10000);

  config_load();
  serial_dump_config();

  randomSeed(analogRead(A0) + analogRead(A1));

  pinMode(LED_BUILTIN, OUTPUT);

#ifdef CARRIE_PIN
  pinMode(CARRIE_PIN, INPUT_PULLUP);
#endif
#ifdef CARRIE_GROUND
  pinMode(CARRIE_GROUND, OUTPUT);
  digitalWrite(CARRIE_GROUND, LOW);
#endif

  pixels = new Adafruit_NeoPixel(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);
  pixels->begin();
}

// Allow some manual runtime config and debug
void handle_input() {
  char ch = Serial.read();
  switch(ch) {
    case '?':
      Serial.println(".=dump, r=readnv, w=writenv");
      Serial.println("I=ice_brightness, N=n_drip");
      Serial.println("[1-7] set drip to edit");
      Serial.println("[a-f] set drip param");
      return;
    default:
      Serial.println("?=help");
      return;
    case 'r':
      config_load();
      return;
    case 'w':
      config_save();
      return;
    case 'I':
      config.ice_brightness = Serial.parseInt();
      return;
    case 'N':
      config.n_drips = Serial.parseInt();
      config_drips_init();
      return;
    case '1':
    case '2':
    case '3':
    case '4':
    case '5':
    case '6':
    case '7':
      n_drip_edit = ch - '1';
      return;

    case '.':
      break;
    case 'a':
      config.drip[n_drip_edit].offset = Serial.parseInt();
      break;
    case 'b':
      config.drip[n_drip_edit].length = Serial.parseInt();
      break;
    case 'c':
      config.drip[n_drip_edit].dribblePixel = Serial.parseInt();
      break;
    case 'd':
      config.drip[n_drip_edit].height = Serial.parseFloat();
      break;
    case 'e':
      config.drip[n_drip_edit].palette_min = Serial.parseInt();
      break;
    case 'f':
      config.drip[n_drip_edit].palette_max = Serial.parseInt();
      break;
  }

  serial_dump_config();
}


void loop() {
  // Show we are in the loop
  digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN));

  if(Serial.available()) {
    handle_input();
  }

  uint32_t t = micros(); // Current time, in microseconds

  float x = 0.0; // multipurpose interim result
  pixels->clear();

  for(int i=0; i<config.n_drips; i++) {
    uint32_t dtUsec = t - config.drip[i].eventStartUsec; // Elapsed time, in microseconds, since start of current event
    float    dtReal = (float)dtUsec / 1000000.0;  // Elapsed time, in seconds

    // Handle transitions between drip states (oozing, dribbling, dripping, etc.)
    if(dtUsec >= config.drip[i].eventDurationUsec) {              // Are we past end of current event?
      config.drip[i].eventStartUsec += config.drip[i].eventDurationUsec; // Yes, next event starts here
      dtUsec                 -= config.drip[i].eventDurationUsec; // We're already this far into next event
      dtReal                  = (float)dtUsec / 1000000.0;
      switch(config.drip[i].mode) { // Current mode...about to switch to next mode...
        case MODE_IDLE:
          config.drip[i].mode              = MODE_OOZING; // Idle to oozing transition
          config.drip[i].eventDurationUsec = random(800000, 1200000); // 0.8 to 1.2 sec ooze
          config.drip[i].eventDurationReal = (float)config.drip[i].eventDurationUsec / 1000000.0;
          // Randomize next drip color from palette settings:
          memcpy(config.drip[i].color, config.palette[random(config.drip[i].palette_min, config.drip[i].palette_max + 1)], sizeof config.palette[0]);
#ifdef CARRIE_PIN
          // If "Carrie" switch is on, override color with last palette entry
          if (!digitalRead(CARRIE_PIN)) {
            memcpy(config.drip[i].color, config.palette[NUM_COLORS - 1], sizeof config.palette[0]);
          }
#endif
          break;
        case MODE_OOZING:
          if(config.drip[i].dribblePixel) { // If dribblePixel is nonzero...
            config.drip[i].mode              = MODE_DRIBBLING_1; // Oozing to dribbling transition
            config.drip[i].pos               = (float)config.drip[i].dribblePixel;
            config.drip[i].eventDurationUsec = 250000 + config.drip[i].dribblePixel * random(30000, 40000);
            config.drip[i].eventDurationReal = (float)config.drip[i].eventDurationUsec / 1000000.0;
          } else { // No dribblePixel...
            config.drip[i].pos               = (float)config.drip[i].dribblePixel; // Oozing to dripping transition
            config.drip[i].mode              = MODE_DRIPPING;
            config.drip[i].eventDurationReal = sqrt(config.drip[i].height * 2.0 / G_CONST); // SCIENCE
            config.drip[i].eventDurationUsec = (uint32_t)(config.drip[i].eventDurationReal * 1000000.0);
          }
          break;
        case MODE_DRIBBLING_1:
          config.drip[i].mode              = MODE_DRIBBLING_2; // Dripping 1st half to 2nd half transition
          config.drip[i].eventDurationUsec = config.drip[i].eventDurationUsec * 3 / 2; // Second half is 1/3 slower
          config.drip[i].eventDurationReal = (float)config.drip[i].eventDurationUsec / 1000000.0;
          break;
        case MODE_DRIBBLING_2:
          config.drip[i].mode              = MODE_DRIPPING; // Dribbling 2nd half to dripping transition
          config.drip[i].pos               = (float)config.drip[i].dribblePixel;
          config.drip[i].eventDurationReal = sqrt(config.drip[i].height * 2.0 / G_CONST); // SCIENCE
          config.drip[i].eventDurationUsec = (uint32_t)(config.drip[i].eventDurationReal * 1000000.0);
          break;
        case MODE_DRIPPING:
          config.drip[i].mode              = MODE_IDLE; // Dripping to idle transition
          config.drip[i].eventDurationUsec = random(500000, 1200000); // Idle for 0.5 to 1.2 seconds
          config.drip[i].eventDurationReal = (float)config.drip[i].eventDurationUsec / 1000000.0;
          break;
      }
    }

    // Render drip state to NeoPixels...
    if(config.ice_brightness > 0) {
      // Draw icycles if ice_brightness is set
      x = config.ice_brightness * 0.01;
      for(int d=0; d<=config.drip[i].dribblePixel; d++) {
        set(i, i, d, x);
      }
    }
    switch(config.drip[i].mode) {
      case MODE_IDLE:
        // Do nothing
        break;
      case MODE_OOZING:
        x = dtReal / config.drip[i].eventDurationReal; // 0.0 to 1.0 over ooze interval
        x = sqrt(x); // Perceived area increases linearly
        if(config.ice_brightness > 0) {
          x = ((float)config.ice_brightness * 0.01) +
              x * (float)(100 - config.ice_brightness) * 0.01;
        }
        set(i, i, 0, x);
        break;
      case MODE_DRIBBLING_1:
        // Point b moves from first to second pixel over event time
        x = dtReal / config.drip[i].eventDurationReal; // 0.0 to 1.0 during move
        x = 3 * x * x - 2 * x * x * x; // Easing function: 3*x^2-2*x^3 0.0 to 1.0
        dripDraw(i, 0.0, x * config.drip[i].dribblePixel, false);
        break;
      case MODE_DRIBBLING_2:
        // Point a moves from first to second pixel over event time
        x = dtReal / config.drip[i].eventDurationReal; // 0.0 to 1.0 during move
        x = 3 * x * x - 2 * x * x * x; // Easing function: 3*x^2-2*x^3 0.0 to 1.0
        dripDraw(i, x * config.drip[i].dribblePixel, config.drip[i].dribblePixel, false);
        break;
      case MODE_DRIPPING:
        x = 0.5 * G_CONST * dtReal * dtReal; // Position in meters
        x = config.drip[i].dribblePixel + x / PIXEL_PITCH; // Position in pixels
        dripDraw(i, config.drip[i].pos, x, true);
        config.drip[i].pos = x;
        break;
    }

  }

  pixels->show();
}

// This "draws" a drip in the NeoPixel buffer...zero to peak brightness
// at center and back to zero. Peak brightness diminishes with length,
// and drawn dimmer as pixels approach strand length.
void dripDraw(uint8_t dNum, float a, float b, bool fade) {
  if(a > b) { // Sort a,b inputs if needed so a<=b
    float t = a;
    a = b;
    b = t;
  }
  // Find range of pixels to draw. If first pixel is off end of strand,
  // nothing to draw. If last pixel is off end of strand, clip to strand length.
  int firstPixel = (int)a;
  if(firstPixel >= config.drip[dNum].length) return;
  int lastPixel  = (int)b + 1;
  if(lastPixel >= config.drip[dNum].length) lastPixel = config.drip[dNum].length - 1;

  float center   = (a + b) * 0.5;    // Midpoint of a-to-b
  float range    = center - a + 1.0; // Distance from center to a, plus 1 pixel
  for(int i=firstPixel; i<= lastPixel; i++) {
    float x = fabs(center - (float)i); // Pixel distance from center point
    if(x < range) {                    // Inside drip
      x = (range - x) / range;         // 0.0 (edge) to 1.0 (center)
      if(fade) {
        int dLen   = config.drip[dNum].length - config.drip[dNum].dribblePixel; // Length of drip
        if(dLen > 0) { // Scale x by 1.0 at top to 1/3 at bottom of drip
          int dPixel = i - config.drip[dNum].dribblePixel; // Pixel position along drip
          x *= 1.0 - ((float)dPixel / (float)dLen * 0.66);
        }
      }
    } else {
      x = 0.0;
    }
    if(config.ice_brightness > 0) {
      // Upper pixels may be partially lit for an icycle effect
      if(i <= config.drip[dNum].dribblePixel) {
        // Math because preprocessor doesn't allow float constant in #if.
        // Optimizer will reduce the math to float constants, it's fine.
        x = ((float)config.ice_brightness * 0.01) +
            x * (float)(100 - config.ice_brightness) * 0.01;
      }
    }
    set(dNum, dNum, i, x);
  }
}

// Set one pixel to a given brightness level (0.0 to 1.0).
// Strand # and drip # are BOTH passed in because "splats" are always
// // on strand 7 but colors come from drip indices.
void set(uint8_t strand, uint8_t d, uint8_t pixel, float brightness) {
#if !defined(USE_HDR) // NeoPXL8HDR does its own gamma correction, else...
  brightness = pow(brightness, GAMMA);
#endif
  pixels->setPixelColor(config.drip[d].offset + pixel,
    (int)((float)config.drip[d].color[0] * brightness + 0.5),
    (int)((float)config.drip[d].color[1] * brightness + 0.5),
    (int)((float)config.drip[d].color[2] * brightness + 0.5));
}

// NeoPXL8HDR requires some background processing in a second thread.
// See NeoPXL8 library examples (NeoPXL8HDR/strandtest) for explanation.
// Currently this sketch only enables HDR if using Feather SCORPIO,
// but it could be useful for other RP2040s and for ESP32S3too.
#ifdef USE_HDR

#if defined(ARDUINO_ARCH_RP2040)

void loop1() {
  if (pixels) pixels->refresh();
}

void setup1() {
}

#elif defined(CONFIG_IDF_TARGET_ESP32S3)

void loop0(void *param) {
  for(;;) {
    yield();
    if (pixels) pixels->refresh();
  }
}

#else // SAMD

#include "Adafruit_ZeroTimer.h"

Adafruit_ZeroTimer zerotimer = Adafruit_ZeroTimer(3);

void TC3_Handler() {
  Adafruit_ZeroTimer::timerHandler(3);
}

void timerCallback(void) {
  if (pixels) pixels->refresh();
}

#endif // end SAMD

#endif // end USE_HDR
