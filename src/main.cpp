// P0.15 is a built in led, on the nice nano clones from aliexpress it is red.

#include <Arduino.h>
#include "variant.h"
#include <Wire.h>
#include <Display.h>
#include <CG_RadSens.h>
#include <EchoController.h>
#include <Adafruit_LittleFS.h>
#include <InternalFileSystem.h>

static constexpr uint8_t GEIGER_COUNTER_PIN = PIN_106; // Pin P1.00 for reacting to pulses from the Geiger counter
static constexpr uint8_t BUZZER_PIN = PIN_002;         // P0.02 on common nice!nano v2 mappings
static constexpr uint8_t LED_INDICATOR_PIN = PIN_017;  // For indicating a pulse from the Geiger counter

static constexpr uint8_t RED_LED = PIN_015; // Pin P0.15 called "LED".
// Oled buttons
static constexpr uint8_t PIN_K1 = PIN_104; // Sound button
static constexpr uint8_t PIN_K2 = PIN_011; // Light button
static constexpr uint8_t PIN_K3 = PIN_100; // Unit button
static constexpr uint8_t PIN_K4 = PIN_024; // Mode button

// --- Button input layer -----------------------------------------------------
// All four button ISRs only set a flag; the loop debounces, classifies
// short/long press and dispatches to the controller.
struct ButtonState
{
  uint8_t pin;
  volatile bool edgeFlag; // Set from ISR

  // Loop-owned debounce/timing state
  bool pendingCheck;
  bool stablePressed;
  uint32_t lastRawChangeMs;
  uint32_t pressedAtMs;
  bool longPressFired;

  explicit ButtonState(uint8_t buttonPin)
      : pin(buttonPin), edgeFlag(false), pendingCheck(false), stablePressed(false),
        lastRawChangeMs(0), pressedAtMs(0), longPressFired(false)
  {
  }
};

ButtonState buttonStates[4] = {
    ButtonState(PIN_K1),
    ButtonState(PIN_K2),
    ButtonState(PIN_K3),
    ButtonState(PIN_K4),
};

// Array index -> logical button (UI redesign mapping)
const EchoController::ButtonId buttonIds[4] = {
    EchoController::ButtonId::Up,     // K1 (was sound)
    EchoController::ButtonId::Down,   // K2 (was light)
    EchoController::ButtonId::Select, // K3 (was units)
    EchoController::ButtonId::Switch, // K4 (was mode)
};

constexpr uint32_t DEBOUNCE_MS = 50;
constexpr uint32_t LONG_PRESS_MS = 700;
constexpr uint32_t BLINK_DURATION_MS = 50; // Indicator LED on-time per Geiger pulse

static uint32_t blinkOffAt = 0;
volatile uint32_t impulseReceived = false;

static uint32_t loops = 0;

void buzz(uint32_t freq, uint32_t durationMs);
void blink();
void blinkOff();
void onGeigerImpulse();
void sleepUntilInterrupt();
void updateButton(uint8_t index);

CG_RadSens radSens(RS_DEFAULT_I2C_ADDRESS);
EchoController::Controller controller(&radSens, buzz, blink);
EchoDisplay::Display display(&Wire, &controller);

void setup()
{

  // Serial for debug
  Serial.begin(115200);

  // Init led indicator pin
  pinMode(LED_INDICATOR_PIN, OUTPUT);
  digitalWrite(LED_INDICATOR_PIN, LOW);

  // Setup oled buttons
  pinMode(PIN_K1, INPUT_PULLUP);
  pinMode(PIN_K2, INPUT_PULLUP);
  pinMode(PIN_K3, INPUT_PULLUP);
  pinMode(PIN_K4, INPUT_PULLUP);

  // Attach interrupts to buttons for better responsiveness. ISRs only raise a
  // flag; all debouncing and dispatch happens in the loop (ISR-safe).
  attachInterrupt(PIN_K1, []() { buttonStates[0].edgeFlag = true; }, CHANGE);
  attachInterrupt(PIN_K2, []() { buttonStates[1].edgeFlag = true; }, CHANGE);
  attachInterrupt(PIN_K3, []() { buttonStates[2].edgeFlag = true; }, CHANGE);
  attachInterrupt(PIN_K4, []() { buttonStates[3].edgeFlag = true; }, CHANGE);

  // Setup i2c and display
  Wire.setPins(PIN_115, PIN_113); // Set the I2C pins to P1.15 (SDA) and P1.13 (SCL) for the nice!nano v2
  Wire.setClock(100000);          // Set I2C clock speed to 100 kHz
  Wire.setTimeout(50);
  display.init();
  controller.init();

  // setup geiger counter pulse detection
  pinMode(GEIGER_COUNTER_PIN, INPUT_PULLUP);
  attachInterrupt(
      digitalPinToInterrupt(GEIGER_COUNTER_PIN),
      onGeigerImpulse,
      FALLING);

  // Setup buzzer
  pinMode(BUZZER_PIN, OUTPUT);
}

void loop()
{
  loops++;
  blinkOff();
  if (impulseReceived)
  {
    controller.onGeigerPulseReceived();
    impulseReceived = false;
  }
  for (uint8_t i = 0; i < 4; i++)
  {
    updateButton(i);
  }
  display.update();
  controller.tick();
  // Deep-sleep only when no time-critical audio is scheduled (alarm/wake
  // beeps need millisecond-accurate tick() calls).
  if (!controller.isTimingCritical())
  {
    sleepUntilInterrupt();
  }
}

void sleepUntilInterrupt()
{
  __SEV();
  __WFE();
  __WFE();
}

void buzz(uint32_t freq, uint32_t durationMs)
{
  tone(BUZZER_PIN, freq, durationMs);
}

void onGeigerImpulse()
{
  impulseReceived = true;
}

void blink()
{
  digitalWrite(LED_INDICATOR_PIN, HIGH);
  blinkOffAt = millis() + BLINK_DURATION_MS;
}

void blinkOff()
{
  // Turn off LED when its time is up
  if (blinkOffAt && millis() >= blinkOffAt)
  {
    digitalWrite(LED_INDICATOR_PIN, LOW);
    blinkOffAt = 0;
  }
}

void updateButton(uint8_t index)
{
  ButtonState &b = buttonStates[index];

  if (b.edgeFlag)
  {
    b.edgeFlag = false;
    b.pendingCheck = true;
    b.lastRawChangeMs = millis();
  }

  if (!b.pendingCheck)
    return;

  uint32_t now = millis();
  if (now - b.lastRawChangeMs < DEBOUNCE_MS)
    return;

  bool pressed = digitalRead(b.pin) == LOW;

  // Long press fires while held (fast feedback, like the old light button).
  if (b.stablePressed && !b.longPressFired && now - b.pressedAtMs >= LONG_PRESS_MS)
  {
    b.longPressFired = true;
    controller.onButton(buttonIds[index], true);
  }

  if (pressed != b.stablePressed)
  {
    b.stablePressed = pressed;

    if (pressed)
    {
      b.pressedAtMs = now;
      b.longPressFired = false;
    }
    else
    {
      if (!b.longPressFired)
      {
        controller.onButton(buttonIds[index], false);
      }

      b.pendingCheck = false;
    }
  }
  else if (!b.stablePressed)
  {
    // Bounce settled back to the released state without a stable press.
    b.pendingCheck = false;
  }
}
