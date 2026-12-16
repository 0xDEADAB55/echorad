// ECHORAD — Zephyr / nRF Connect SDK firmware.
//
// Migration step 1: platform layer only.
// Ported 1:1 from the Arduino firmware — the original is kept in
// src/main_arduino.cpp for reference. Same structure, same logic, same
// quirks; only the hardware plumbing differs:
//
//   Arduino               -> Zephyr (this port)
//   pinMode/digitalWrite  -> gpio_pin_configure / gpio_pin_set
//   digitalRead           -> gpio_pin_get
//   attachInterrupt       -> gpio callbacks (flag-only, as before)
//   tone()                -> hardware PWM2 ch0 routed to P0.02 (app.overlay),
//                            the same peripheral the Arduino core's tone()
//                            uses (Tone.cpp: NRF_PWM2, channel 0)
//   millis()              -> (uint32_t)k_uptime_get()  [same 32-bit wrap]
//   delay()               -> k_sleep()
//   __SEV/__WFE sleep     -> k_msleep(1) (power optimization is a later phase)
//   Serial                -> USB CDC ACM console (printk)
//
// Not here yet (later migration steps):
//   - power optimization, BLE (the display is real since step 6:
//     lib/display_zephyr + vendored Adafruit GFX/SSD1306 in lib_external)

#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/sys/printk.h>

#include <Display.h>
#include <beacon.h>
#include <EchoController.h>
#include <echorad_platform.h>
#include "rad_sens.h"

// --- millis() shim -----------------------------------------------------------
// Same 32-bit wrap as Arduino's millis() (~49.7 days), so EchoController's
// existing wrap-handling logic stays valid unchanged.
// Declared in include/echorad_platform.h (the Arduino.h seam for the
// controller); non-static so EchoController.cpp links against it.
uint32_t millis()
{
	return (uint32_t)k_uptime_get();
}

// --- hardware specs ---------------------------------------------------------------
// GPIO ports: the SoC's gpio0/gpio1 devices. Pin numbers are constants here —
// identical to the Arduino firmware's PIN_xxx constants
// (vendor/variants/nicenano/variant.h, identity pin map). They used to be DT
// nodes in app.overlay, but edtlib only emits property macros for nodes that
// have a binding, so plain port+pin constants are the robust form.
static const struct device *const GPIO_P0 = DEVICE_DT_GET(DT_NODELABEL(gpio0));
static const struct device *const GPIO_P1 = DEVICE_DT_GET(DT_NODELABEL(gpio1));

// Pin map (Arduino constant -> physical pin):
//   K1/Up     PIN_104 -> P1.04      K2/Down    PIN_011 -> P0.11
//   K3/Select PIN_100 -> P1.00      K4/Switch  PIN_024 -> P0.24
//   geiger    PIN_106 -> P1.06      indicator  PIN_017 -> P0.17
//   buzzer    PIN_002 -> P0.02 (PWM2 ch0 — routed in app.overlay)
static constexpr gpio_pin_t PIN_BTN_UP = 4;         // P1.04
static constexpr gpio_pin_t PIN_BTN_DOWN = 11;      // P0.11
static constexpr gpio_pin_t PIN_BTN_SELECT = 0;     // P1.00
static constexpr gpio_pin_t PIN_BTN_SWITCH = 24;    // P0.24
static constexpr gpio_pin_t PIN_GEIGER = 6;         // P1.06
static constexpr gpio_pin_t PIN_LED_INDICATOR = 17; // P0.17

// Buzzer (P0.02 — was PIN_002): hardware PWM2 channel 0, routed to P0.02 in
// app.overlay — the same peripheral/channel the Arduino core's tone() uses.
static const struct device *const BUZZER_DEV = DEVICE_DT_GET(DT_NODELABEL(pwm2));
static constexpr uint8_t BUZZER_PWM_CHANNEL = 0;

// --- button input layer --------------------------------------------------------
// All four button callbacks only set a flag; the loop debounces, classifies
// short/long press and dispatches — identical to the Arduino version.
struct ButtonState
{
	const struct device *port;
	gpio_pin_t pin;
	volatile bool edgeFlag; // Set from ISR

	// Loop-owned debounce/timing state
	bool pendingCheck;
	bool stablePressed;
	uint32_t lastRawChangeMs;
	uint32_t pressedAtMs;
	bool longPressFired;
};

static ButtonState buttonStates[4];

static void initButton(ButtonState &b, const struct device *port, gpio_pin_t pin)
{
	b.port = port;
	b.pin = pin;
	b.edgeFlag = false;
	b.pendingCheck = false;
	b.stablePressed = false;
	b.lastRawChangeMs = 0;
	b.pressedAtMs = 0;
	b.longPressFired = false;
}

// --- controller wiring (step 3) -------------------------------------------------------
// The controller is constructed in main() (function scope, so nothing depends
// on static-init order); button dispatch below reaches it through this
// pointer, mirroring the Arduino main's global controller.
static EchoController::Controller *gController = nullptr;

// Array index -> logical button (UI redesign mapping), as in the Arduino code:
// K1=Up, K2=Down, K3=Select, K4=Switch.
static const EchoController::ButtonId buttonIds[4] = {
	EchoController::ButtonId::Up,     // K1 (was sound)
	EchoController::ButtonId::Down,   // K2 (was light)
	EchoController::ButtonId::Select, // K3 (was units)
	EchoController::ButtonId::Switch, // K4 (was mode)
};

constexpr uint32_t DEBOUNCE_MS = 50;
constexpr uint32_t LONG_PRESS_MS = 700;
constexpr uint32_t BLINK_DURATION_MS = 50; // Indicator LED on-time per Geiger pulse

static uint32_t blinkOffAt = 0;

// Quirk #1, ported as-is: uint32_t holding bool values; two pulses inside one
// loop iteration coalesce into one.
volatile uint32_t impulseReceived = 0;

// --- GPIO callbacks (ISR context: flag-only, like the Arduino ISRs) -------------
static struct gpio_callback btn_up_cb;
static struct gpio_callback btn_down_cb;
static struct gpio_callback btn_select_cb;
static struct gpio_callback btn_switch_cb;
static struct gpio_callback geiger_cb;

static void btn_up_isr(const struct device *port, struct gpio_callback *cb,
		       gpio_port_pins_t pins)
{
	buttonStates[0].edgeFlag = true;
}

static void btn_down_isr(const struct device *port, struct gpio_callback *cb,
			 gpio_port_pins_t pins)
{
	buttonStates[1].edgeFlag = true;
}

static void btn_select_isr(const struct device *port, struct gpio_callback *cb,
			   gpio_port_pins_t pins)
{
	buttonStates[2].edgeFlag = true;
}

static void btn_switch_isr(const struct device *port, struct gpio_callback *cb,
			   gpio_port_pins_t pins)
{
	buttonStates[3].edgeFlag = true;
}

static void geiger_isr(const struct device *port, struct gpio_callback *cb,
		       gpio_port_pins_t pins)
{
	impulseReceived = 1;
}

// --- buzzer ---------------------------------------------------------------------
static struct k_timer buzz_stop_timer;

static void buzz_stop_isr(struct k_timer *timer)
{
	ARG_UNUSED(timer);
	// Pulse 0 = constant inactive level (silence), like noTone() when the
	// duration expires. Any period works with pulse 0.
	pwm_set(BUZZER_DEV, BUZZER_PWM_CHANNEL, PWM_USEC(1000), 0, PWM_POLARITY_NORMAL);
}

static void buzz(uint32_t freq, uint32_t durationMs)
{
	// Same range guard as the Arduino core's tone() (20..25000 Hz).
	if (freq < 20 || freq > 25000)
	{
		return;
	}

	// Zephyr 4.4 PWM API: pwm_set() takes period/pulse in nanoseconds.
	// 50% duty square wave on PWM2 ch0 (-> P0.02), same as tone().
	const uint32_t periodNs = PWM_USEC(1000000 / freq);
	pwm_set(BUZZER_DEV, BUZZER_PWM_CHANNEL, periodNs, periodNs / 2,
		PWM_POLARITY_NORMAL);

	// tone(pin, freq, duration) semantics: auto-stop after the duration.
	// A new buzz() replaces the in-progress one (single channel).
	k_timer_start(&buzz_stop_timer, K_MSEC(durationMs), K_NO_WAIT);
}

// --- indicator LED blink -----------------------------------------------------------
static void blink()
{
	gpio_pin_set(GPIO_P0, PIN_LED_INDICATOR, 1);
	blinkOffAt = millis() + BLINK_DURATION_MS;
}

static void blinkOff()
{
	// Turn off LED when its time is up
	if (blinkOffAt && millis() >= blinkOffAt)
	{
		gpio_pin_set(GPIO_P0, PIN_LED_INDICATOR, 0);
		blinkOffAt = 0;
	}
}

// --- button event dispatch (step 3: into the controller UI state machine)
// Debounce/short-long classification happens above (platform layer); the
// dispatch itself is the same as the Arduino main.
static void onButtonEvent(uint8_t index, bool isLongPress)
{
	gController->onButton(buttonIds[index], isLongPress);
}
static void updateButton(uint8_t index)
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

	// Pressed = pin LOW (internal pull-up), exactly like digitalRead(pin) == LOW.
	bool pressed = gpio_pin_get(b.port, b.pin) == 0;

	// Long press fires while held (fast feedback, like the old light button).
	if (b.stablePressed && !b.longPressFired && now - b.pressedAtMs >= LONG_PRESS_MS)
	{
		b.longPressFired = true;
		onButtonEvent(index, true);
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
				onButtonEvent(index, false);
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

int main(void)
{
	printk("ECHORAD (Zephyr step 3: platform + controller) booting\n");

	// RadSens module on I2C0 (SDA P1.15 / SCL P1.13, address 0x66) — pins
	// per app.overlay, identical to the Arduino Wire.setPins layout.
	RadSens radSens(DEVICE_DT_GET(DT_NODELABEL(i2c0)), RS_DEFAULT_I2C_ADDRESS);

	// Same wiring as the Arduino main: the controller takes the sensor + the
	// buzz/blink callbacks; the display pulls UI state from the controller.
	EchoController::Controller controller(&radSens, buzz, blink);
    EchoDisplay::Display display(DEVICE_DT_GET(DT_NODELABEL(i2c0)), &controller);
	gController = &controller;

	display.init();
	controller.init();

	// BLE beacon: interval/urgent follow the controller every tick (Bluetooth
	// submenu); the identity suffix lives in /lfs/echorad.id.
	Beacon beacon;
	beacon.init();

	k_timer_init(&buzz_stop_timer, buzz_stop_isr, NULL);

	// Setup OLED buttons: input + pull-up, any-edge interrupt (CHANGE).
	// Pressed = pin LOW, same as digitalRead(pin) == LOW on Arduino.
	initButton(buttonStates[0], GPIO_P1, PIN_BTN_UP);
	initButton(buttonStates[1], GPIO_P0, PIN_BTN_DOWN);
	initButton(buttonStates[2], GPIO_P1, PIN_BTN_SELECT);
	initButton(buttonStates[3], GPIO_P0, PIN_BTN_SWITCH);

	gpio_pin_configure(GPIO_P1, PIN_BTN_UP, GPIO_INPUT | GPIO_PULL_UP);
	gpio_pin_configure(GPIO_P0, PIN_BTN_DOWN, GPIO_INPUT | GPIO_PULL_UP);
	gpio_pin_configure(GPIO_P1, PIN_BTN_SELECT, GPIO_INPUT | GPIO_PULL_UP);
	gpio_pin_configure(GPIO_P0, PIN_BTN_SWITCH, GPIO_INPUT | GPIO_PULL_UP);

	gpio_pin_interrupt_configure(GPIO_P1, PIN_BTN_UP, GPIO_INT_EDGE_BOTH);
	gpio_pin_interrupt_configure(GPIO_P0, PIN_BTN_DOWN, GPIO_INT_EDGE_BOTH);
	gpio_pin_interrupt_configure(GPIO_P1, PIN_BTN_SELECT, GPIO_INT_EDGE_BOTH);
	gpio_pin_interrupt_configure(GPIO_P0, PIN_BTN_SWITCH, GPIO_INT_EDGE_BOTH);

	gpio_init_callback(&btn_up_cb, btn_up_isr, BIT(PIN_BTN_UP));
	gpio_add_callback(GPIO_P1, &btn_up_cb);
	gpio_init_callback(&btn_down_cb, btn_down_isr, BIT(PIN_BTN_DOWN));
	gpio_add_callback(GPIO_P0, &btn_down_cb);
	gpio_init_callback(&btn_select_cb, btn_select_isr, BIT(PIN_BTN_SELECT));
	gpio_add_callback(GPIO_P1, &btn_select_cb);
	gpio_init_callback(&btn_switch_cb, btn_switch_isr, BIT(PIN_BTN_SWITCH));
	gpio_add_callback(GPIO_P0, &btn_switch_cb);

	// Setup indicator LED
	gpio_pin_configure(GPIO_P0, PIN_LED_INDICATOR, GPIO_OUTPUT);
	gpio_pin_set(GPIO_P0, PIN_LED_INDICATOR, 0);

	// Setup geiger counter pulse detection: falling edge, pull-up.
	gpio_pin_configure(GPIO_P1, PIN_GEIGER, GPIO_INPUT | GPIO_PULL_UP);
	gpio_pin_interrupt_configure(GPIO_P1, PIN_GEIGER, GPIO_INT_EDGE_FALLING);
	gpio_init_callback(&geiger_cb, geiger_isr, BIT(PIN_GEIGER));
	gpio_add_callback(GPIO_P1, &geiger_cb);

	printk("ECHORAD: ready - press buttons, console shows events\n");

	while (1)
	{
		blinkOff();
		if (impulseReceived)
		{
			// Same as the Arduino loop: the controller handles the pulse
			// (sound-mode click/beep + blinkCallback()).
			impulseReceived = 0;
			controller.onGeigerPulseReceived();
		}
		for (uint8_t i = 0; i < 4; i++)
		{
			updateButton(i);
		}
		display.update();
		controller.tick();
		// Bluetooth submenu: identity regeneration + beacon settings follow
		// the controller state every tick.
		if (controller.consumeRegenIdentityRequest())
			beacon.regenerateIdentity();
		beacon.configure(controller.getBeaconIntervalMs(),
			       controller.getBeaconUrgent());
		// BLE beacon: payload is read from the controller every tick; the
		// module decides the bursts (periodic + urgent) and advertising on/off.
		BeaconData beaconData = {
			controller.getDynamicRadiationLevel(),
			controller.getStaticRadiationLevel(),
			controller.getAccumulatedDoseSv(),
			controller.getBatteryLevelVoltage(),
			controller.getIsBatteryCharging(),
		};
		beacon.tick(millis(), beaconData);
		// Sleep until the next pass. Was __SEV()/__WFE() on Arduino; Zephyr's
		// idle thread does the real WFE. Power optimization is a later phase.
		// (Arduino skipped the sleep while isTimingCritical(); with the
		// shallow k_msleep(1) the 1 ms cadence keeps beep edges accurate,
		// so the gate is not needed here.)
		k_msleep(1);
	}

	return 0;
}
