#include <Adafruit_NeoPixel.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <SPI.h>
#include <math.h>
//#include <ESP32Servo.h>  // Use ESP32 native Servo library

// ==================== Servo ====================
//Servo modeServo;
//const int SERVO_PIN = 14;
//const int SERVO_START_ANGLE = 90;  // degrees when mode starts
//const int SERVO_END_ANGLE   = 0;   // degrees when mode stops

// ==================== Pins ====================
#define THERM_PIN      36
#define LEFT_BUTTON    35
#define MIDDLE_BUTTON  34
#define RIGHT_BUTTON   39
#define LED_PIN        33
#define MOTOR_PIN      32
#define HEATER_PIN     14//26

#define TFT_CS   5
#define TFT_RST  4
#define TFT_DC   15
#define TFT_MOSI 23
#define TFT_SCLK 18

// ==================== LED Ring ====================
#define LED_COUNT   24
#define BRIGHTNESS  20
#define TEMP_REF    25.0f
#define TEMP_SPAN   40.0f

Adafruit_NeoPixel ring(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);
Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_MOSI, TFT_SCLK, TFT_RST);

// ==================== Menu ====================
const int menuCount = 5;
const char* menuItems[menuCount] = {
  "Hot Froth",
  "Warm Froth",
  "Cold Froth",
  "Heat Only",
  "Cleaning Mode"
};

const int durationOptions[3] = {15, 30, 45};

// ==================== State ====================
int menuIndex = 1;
int durationIndex = 1;

bool selectingDuration = false;
bool modeActive = false;

unsigned long modeStartTime = 0;
unsigned long lastProgressUpdate = 0;
int lastProgressPixels = 0;

bool displayNeedsUpdate = true;

// ==================== Timing ====================
const unsigned long PROGRESS_INTERVAL_MS = 500;
const unsigned long LED_ANIM_INTERVAL_MS = 10;
const unsigned long SPIN_INTERVAL_MS = 120;

// ==================== LED Animation ====================
float pulsePhase = 0.0f;
int spinOffset = 0;
unsigned long lastSpinUpdate = 0;
unsigned long lastLedUpdate = 0;
uint32_t colors[LED_COUNT];

// ==================== Thermistor ====================
const int ADC_SAMPLES = 16;
int adcBuf[ADC_SAMPLES];
int adcIdx = 0;
long adcSum = 0;

const float SERIES_RES = 10000.0f;
const float THERM_R0  = 10000.0f;
const float THERM_T0  = 298.15f;
const float BETA      = 3950.0f;

// ==================== Buttons ====================
const unsigned long DEBOUNCE_MS = 50;
bool lastL = HIGH, lastM = HIGH, lastR = HIGH;
unsigned long lastLT = 0, lastMT = 0, lastRT = 0;

// =======================================================
// Setup
// =======================================================
void setup() {
  pinMode(LEFT_BUTTON, INPUT);
  pinMode(MIDDLE_BUTTON, INPUT);
  pinMode(RIGHT_BUTTON, INPUT);
  pinMode(MOTOR_PIN, OUTPUT);
  pinMode(HEATER_PIN, OUTPUT);

  digitalWrite(MOTOR_PIN, LOW);
  digitalWrite(HEATER_PIN, LOW);

  Serial.begin(115200);

  ring.begin();
  ring.setBrightness(BRIGHTNESS);
  ring.clear();
  ring.show();

  for (int i = 0; i < ADC_SAMPLES; i++) {
    adcBuf[i] = analogRead(THERM_PIN);
    adcSum += adcBuf[i];
  }

  tft.initR(INITR_GREENTAB);
  tft.setRotation(3);
  tft.fillScreen(ST77XX_BLACK);
  tft.setTextColor(ST77XX_WHITE, ST77XX_BLACK);

  // Servo setup
  //ESP32PWM::allocateTimer(0);  // allocate hardware timer
  //ESP32PWM::allocateTimer(1);
  //ESP32PWM::allocateTimer(2);
  //ESP32PWM::allocateTimer(3);

  //modeServo.attach(SERVO_PIN);  // attach servo
  //modeServo.write(SERVO_END_ANGLE); // default rest position
}

// =======================================================
// Main Loop
// =======================================================
void loop() {
  float tempC = readTemperature();

  handleButtons();
  enforceOutputs();

  if (millis() - lastLedUpdate >= LED_ANIM_INTERVAL_MS) {
    lastLedUpdate = millis();
    updateLEDRing(tempC);
  }

  if (displayNeedsUpdate) {
    displayNeedsUpdate = false;
    updateDisplayScreen();
  }

  if (modeActive) {
    updateActiveMode();
  }
}

// =======================================================
// Temperature
// =======================================================
float readTemperature() {
  adcSum -= adcBuf[adcIdx];
  adcBuf[adcIdx] = analogRead(THERM_PIN);
  adcSum += adcBuf[adcIdx];
  adcIdx = (adcIdx + 1) % ADC_SAMPLES;

  float avg = adcSum / (float)ADC_SAMPLES;
  float v = avg * (3.3f / 4095.0f);
  v = constrain(v, 0.01f, 3.29f);

  float r = SERIES_RES * v / (3.3f - v);
  float invT = (1.0f / THERM_T0) + (1.0f / BETA) * log(r / THERM_R0);
  return (1.0f / invT) - 273.15f;
}

// =======================================================
// Buttons
// =======================================================
void handleButtons() {
  bool L = digitalRead(LEFT_BUTTON);
  bool M = digitalRead(MIDDLE_BUTTON);
  bool R = digitalRead(RIGHT_BUTTON);

  if (L != lastL && L == LOW && millis() - lastLT > DEBOUNCE_MS) {
    lastLT = millis();
    if (!modeActive) {
      if (!selectingDuration) menuIndex = (menuIndex + menuCount - 1) % menuCount;
      else durationIndex = (durationIndex + 2) % 3;
      displayNeedsUpdate = true;
    }
  }

  if (R != lastR && R == LOW && millis() - lastRT > DEBOUNCE_MS) {
    lastRT = millis();
    if (!modeActive) {
      if (!selectingDuration) menuIndex = (menuIndex + 1) % menuCount;
      else durationIndex = (durationIndex + 1) % 3;
      displayNeedsUpdate = true;
    }
  }

  if (M != lastM && M == LOW && millis() - lastMT > DEBOUNCE_MS) {
    lastMT = millis();
    if (!modeActive) {
      if (!selectingDuration) selectingDuration = true;
      else startMode();
    } else {
      stopMode();
    }
    displayNeedsUpdate = true;
  }

  lastL = L;
  lastM = M;
  lastR = R;
}

// =======================================================
// Mode Control
// =======================================================
void startMode() {
  modeActive = true;
  selectingDuration = false;
  modeStartTime = millis();
  lastProgressUpdate = millis();
  lastProgressPixels = 0;

  // move servo to start
  //modeServo.write(SERVO_START_ANGLE);
}

void stopMode() {
  modeActive = false;
  selectingDuration = false;
  lastProgressPixels = 0;


  // move servo back to end
  //modeServo.write(SERVO_END_ANGLE);
}

void updateActiveMode() {
  unsigned long elapsed = millis() - modeStartTime;
  unsigned long total = ((menuIndex == 4) ? 60 : durationOptions[durationIndex]) * 1000UL;

  if (millis() - lastProgressUpdate >= PROGRESS_INTERVAL_MS) {
    lastProgressUpdate = millis();
    updateProgressBar(elapsed, total);
  }

  if (elapsed >= total) {
    stopMode();
    displayNeedsUpdate = true;
  }
}

// =======================================================
// GPIO Enforcement
// =======================================================
void enforceOutputs() {
  if (!modeActive) {
    digitalWrite(MOTOR_PIN, LOW);
    digitalWrite(HEATER_PIN, LOW);
    return;
  }

  digitalWrite(MOTOR_PIN, HIGH);

  bool needsHeat =
    (menuIndex == 0) ||
    (menuIndex == 1);

  digitalWrite(HEATER_PIN, needsHeat ? HIGH : LOW);
}

// =======================================================
// LED Ring
// =======================================================
void updateLEDRing(float tempC) {
  float pulse = 0.6f + 0.4f * sin(pulsePhase);
  pulsePhase += 0.04f;
  if (pulsePhase > TWO_PI) pulsePhase -= TWO_PI;

  float heat = constrain((tempC - TEMP_REF) / TEMP_SPAN, 0.0f, 1.0f);
  float r = 255 * heat;
  float g = 40 * (1.0f - heat);
  float b = 255 * (1.0f - heat);

  for (int i = 0; i < LED_COUNT; i++) {
    float falloff = 0.85f + 0.15f * sin(i * TWO_PI / LED_COUNT);
    float br = r, bg = g, bb = b;

    if (!modeActive) {
      switch (menuIndex) {
        case 0: br=255; bg=0; bb=0; break;
        case 1: br=255; bg=165; bb=0; break;
        case 2: br=0; bg=0; bb=255; break;
        case 3: br=255; bg=80; bb=0; break;
        case 4: br=128; bg=0; bb=128; break;
      }
    }

    colors[i] = ring.Color(br*pulse*falloff, bg*pulse*falloff, bb*pulse*falloff);
  }

  if (millis() - lastSpinUpdate >= SPIN_INTERVAL_MS) {
    spinOffset = (spinOffset + 1) % LED_COUNT;
    lastSpinUpdate = millis();
  }

  for (int i = 0; i < LED_COUNT; i++) {
    ring.setPixelColor(i, colors[(i + spinOffset) % LED_COUNT]);
  }

  ring.show();
}

// =======================================================
// Display
// =======================================================
void updateDisplayScreen() {
  tft.fillRect(0, 0, 160, 80, ST77XX_BLACK);

  if (!modeActive) {
    tft.setTextSize(1);
    if (!selectingDuration) {
      tft.setCursor(30, 40);
      tft.print("< "); tft.print(menuItems[menuIndex]); tft.print(" >");
    } else {
      tft.setCursor(5, 5);
      tft.print(menuItems[menuIndex]);
      tft.setCursor(5, 30);
      tft.print("< "); tft.print(durationOptions[durationIndex]); tft.print(" >");
      tft.setCursor(5, 60);
      tft.print("Press O to start");
    }
  } else {
    tft.setCursor(5, 5);
    tft.print(menuItems[menuIndex]);
    tft.fillRect(5, 30, 150, 10, ST77XX_WHITE);
    tft.setCursor(5, 50);
    tft.print("Press O to stop");
  }
}

// =======================================================
// Progress Bar
// =======================================================
void updateProgressBar(unsigned long elapsedMs, unsigned long totalMs) {
  if (elapsedMs > totalMs) elapsedMs = totalMs;

  int width = (int)(150.0f * elapsedMs / totalMs);
  if (width <= lastProgressPixels) return;

  tft.fillRect(5 + lastProgressPixels, 30,
               width - lastProgressPixels, 10,
               ST77XX_GREEN);

  lastProgressPixels = width;
}
