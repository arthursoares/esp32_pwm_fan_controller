/*
 * =============================================================================
 * PWM Fan Controller with Temperature Sensor
 * =============================================================================
 *
 * This project controls a 4-pin PWM computer fan based on temperature readings
 * from a DHT11 sensor. It features automatic temperature-based speed control
 * and manual override via a potentiometer.
 *
 * Hardware:
 *   - ESP32-C3 SuperMini development board
 *   - DHT11 temperature and humidity sensor
 *   - SSD1306 128x64 OLED display (I2C)
 *   - 4-pin PWM computer fan (12V)
 *   - Potentiometer for manual speed control
 *   - Status LED
 *
 * Features:
 *   - Automatic fan speed control based on temperature
 *   - Manual override mode via potentiometer
 *   - Real-time RPM monitoring via tachometer
 *   - OLED display showing temperature, humidity, fan speed, and status
 *   - Fan failure detection (optional)
 *   - Serial monitoring for debugging
 *
 * Original concept: DroneBot Workshop 2025
 * Modified for ESP32-C3 SuperMini
 * =============================================================================
 */

// =============================================================================
// LIBRARY INCLUDES
// =============================================================================
#include <Wire.h>              // I2C communication for OLED display
#include <Adafruit_GFX.h>      // Graphics library for OLED
#include <Adafruit_SSD1306.h>  // SSD1306 OLED driver
#include <DHT.h>               // DHT temperature/humidity sensor library

// =============================================================================
// PIN DEFINITIONS (ESP32-C3 SuperMini)
// =============================================================================
// Reference pinout: https://www.espboards.dev/img/5Njj8VNPOT-1000.webp
//
// Note: Some GPIO pins have special functions on ESP32-C3:
//   - GPIO6: Connected to flash (avoid for some uses)
//   - GPIO8: Has onboard blue LED
//   - GPIO9: Boot/strapping pin
//   - GPIO0, GPIO2: Strapping pins (OK to use with pull-ups)

const int PWM_PIN = 6;    // PWM output to fan (4th wire on 4-pin fan)
const int TACH_PIN = 10;  // Tachometer input from fan (3rd wire on 4-pin fan)
const int DHT_PIN = 3;    // DHT11 data pin
const int LED_PIN = 5;    // Status LED (lights up on fan failure)
const int POT_PIN = 1;    // Potentiometer analog input (ADC)

// I2C pins for OLED display
// Moved away from GPIO8 (has blue LED) to avoid interference
const int I2C_SDA = 0;    // I2C data line
const int I2C_SCL = 2;    // I2C clock line

// =============================================================================
// FEATURE FLAGS AND CONFIGURATION
// =============================================================================
// These flags enable/disable features for testing and customization

const bool ENABLE_FAN_FAILURE_DETECTION = false;  // Detect if fan stops spinning
const bool ENABLE_POTENTIOMETER = true;           // Enable manual speed control
const bool INVERT_PWM = false;                    // Invert PWM signal (some fans need this)

// Potentiometer configuration
const int POT_MIN = 0;          // Minimum ADC reading from potentiometer
const int POT_MAX = 4095;       // Maximum ADC reading (12-bit ADC)
const int POT_THRESHOLD = 200;  // ADC value above which triggers MANUAL mode

// =============================================================================
// SENSOR SETUP
// =============================================================================
// DHT11 sensor configuration
#define DHT_TYPE DHT11
DHT dht(DHT_PIN, DHT_TYPE);

// =============================================================================
// OLED DISPLAY SETUP
// =============================================================================
// SSD1306 display configuration (128x64 pixels, I2C interface)
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1  // No hardware reset pin (use -1)
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// =============================================================================
// PWM CONFIGURATION
// =============================================================================
// ESP32 LEDC (LED Control) peripheral settings for PWM generation
//
// 4-pin PC fans expect a 25kHz PWM signal on the control wire.
// The duty cycle (0-100%) controls the fan speed.

const int PWM_CHANNEL = 0;     // LEDC channel (0-7 high-speed, 8-15 low-speed)
const int PWM_FREQ = 25000;    // 25 kHz - standard frequency for PC fans
const int PWM_RESOLUTION = 8;  // 8-bit resolution (duty cycle 0-255)

// =============================================================================
// TEMPERATURE CONTROL THRESHOLDS
// =============================================================================
// These define the temperature range for automatic fan speed control.
// Below TEMP_FAN_ON: Fan is off (or at minimum if fan can't stop)
// Above TEMP_FULL_SPEED: Fan runs at 100%
// Between: Fan speed scales proportionally (30% to 100%)

float TEMP_FAN_ON = 20.0;      // Temperature (°C) to start the fan
float TEMP_FULL_SPEED = 28.0;  // Temperature (°C) for full fan speed

// =============================================================================
// TACHOMETER CONFIGURATION
// =============================================================================
// The tachometer signal is a pulse train from the fan.
// Most fans output 2 pulses per revolution.
// We count pulses over a sample period to calculate RPM.

volatile unsigned long tachPulseCount = 0;  // Pulse counter (modified in ISR)
volatile unsigned long lastPulseTime = 0;   // For debouncing (microseconds)

const unsigned long DEBOUNCE_US = 2000;       // 2ms debounce filter
const unsigned long TACH_SAMPLE_TIME = 2000;  // Sample period (2 seconds)
const unsigned long MAX_RPM = 5000;           // Maximum realistic RPM (noise filter)

unsigned long lastTachTime = 0;  // Last time RPM was calculated
unsigned long currentRPM = 0;    // Current fan speed in RPM

// =============================================================================
// SYSTEM STATE VARIABLES
// =============================================================================
float currentTemp = 0.0;       // Current temperature reading (°C)
float currentHumidity = 0.0;   // Current humidity reading (%)
int fanSpeedPercent = 0;       // Current fan speed setting (0-100%)
bool fanFailure = false;       // True if fan failure detected
bool manualMode = false;       // True if potentiometer overrides auto mode
bool displayOK = true;         // True if OLED display is working

// =============================================================================
// INTERRUPT SERVICE ROUTINE - TACHOMETER
// =============================================================================
// This function is called automatically on each falling edge of the tach signal.
// It increments the pulse counter with debouncing to filter noise.
//
// IRAM_ATTR: Places function in IRAM for faster execution (required for ISRs)

void IRAM_ATTR tachISR() {
  unsigned long now = micros();
  // Only count pulse if enough time has passed since last pulse (debounce)
  if (now - lastPulseTime >= DEBOUNCE_US) {
    tachPulseCount++;
    lastPulseTime = now;
  }
}

// =============================================================================
// SETUP FUNCTION
// =============================================================================
// Runs once at startup. Initializes all peripherals and sensors.

void setup() {
  // --- Serial Monitor ---
  // Used for debugging output
  Serial.begin(115200);
  delay(1000);  // Wait for serial connection
  Serial.println();
  Serial.println("=== PWM Fan Controller ===");

  // --- I2C Bus ---
  // Initialize I2C for OLED display communication
  // Using 100kHz clock speed for better reliability
  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(100000);
  delay(100);

  // --- OLED Display ---
  // Initialize SSD1306 display at I2C address 0x3C
  if (display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("Display: OK");
    displayOK = true;

    // Show startup message
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(WHITE);
    display.setCursor(0, 0);
    display.println("Fan Controller");
    display.println("Starting...");
    display.display();
  } else {
    Serial.println("Display: FAIL");
    displayOK = false;
  }

  // --- DHT11 Sensor ---
  // Initialize temperature/humidity sensor
  dht.begin();
  Serial.println("DHT11: OK");
  delay(2000);  // DHT11 needs time to stabilize

  // --- PWM Output ---
  // Configure LEDC peripheral for PWM generation
  // ESP32 Arduino 2.x API: ledcSetup() + ledcAttachPin()
  ledcSetup(PWM_CHANNEL, PWM_FREQ, PWM_RESOLUTION);
  ledcAttachPin(PWM_PIN, PWM_CHANNEL);
  ledcWrite(PWM_CHANNEL, 0);  // Start with fan off
  Serial.println("PWM: OK");

  // --- Tachometer Input ---
  // Configure tach pin with internal pull-up resistor
  // Attach interrupt to count pulses on falling edge
  pinMode(TACH_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(TACH_PIN), tachISR, FALLING);
  Serial.println("TACH: OK");

  // --- Status LED ---
  // Output pin for fan failure indicator
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  // --- Initialize Timing ---
  lastTachTime = millis();

  // --- Print Configuration ---
  Serial.println("=== System Ready ===");
  Serial.print("Temp thresholds: ");
  Serial.print(TEMP_FAN_ON);
  Serial.print("C - ");
  Serial.print(TEMP_FULL_SPEED);
  Serial.println("C");

  delay(500);
}

// =============================================================================
// DISPLAY UPDATE FUNCTION
// =============================================================================
// Updates the OLED display with current readings and status.
// Includes automatic recovery if I2C connection is lost.

unsigned long lastDisplayCheck = 0;

void updateDisplay() {
  // --- Check Display Connection ---
  // Periodically verify the display is still responding on I2C
  unsigned long now = millis();
  if (now - lastDisplayCheck > 5000) {
    Wire.beginTransmission(0x3C);
    if (Wire.endTransmission() != 0) {
      // Display lost - attempt to recover
      Wire.begin(I2C_SDA, I2C_SCL);
      Wire.setClock(100000);
      delay(50);
      display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
      displayOK = true;
    }
    lastDisplayCheck = now;
  }

  // Skip if display is not working
  if (!displayOK) return;

  // --- Clear and Redraw Display ---
  display.clearDisplay();

  // Title bar
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println("Fan Controller");

  // Temperature and humidity reading
  display.setCursor(0, 12);
  display.print("Temp: ");
  display.print(currentTemp, 1);
  display.print("C ");
  display.print(currentHumidity, 0);
  display.println("%");

  // Fan speed and RPM
  display.setCursor(0, 22);
  display.print("Speed: ");
  display.print(fanSpeedPercent);
  display.print("% RPM:");
  display.println(currentRPM);

  // Status indicator
  display.setCursor(0, 32);
  if (fanFailure) {
    display.println("STATUS: FAILURE!");
  } else if (manualMode) {
    display.println("STATUS: MANUAL");
  } else {
    display.println("STATUS: AUTO");
  }

  // Temperature bar graph (visual indicator)
  display.drawRect(0, 56, 128, 8, WHITE);
  int tempBarWidth = map(currentTemp * 10, 0, 500, 0, 126);  // 0-50°C range
  if (tempBarWidth > 126) tempBarWidth = 126;
  if (tempBarWidth > 0) {
    display.fillRect(1, 57, tempBarWidth, 6, WHITE);
  }

  // Send to display
  display.display();
}

// =============================================================================
// MAIN LOOP
// =============================================================================
// Runs continuously. Reads sensors, calculates fan speed, updates display.

void loop() {
  // =========================================================================
  // STEP 1: READ TEMPERATURE AND HUMIDITY
  // =========================================================================
  // DHT11 can return NaN if read fails, so we only update if valid
  float newTemp = dht.readTemperature();
  float newHumidity = dht.readHumidity();

  if (!isnan(newTemp)) currentTemp = newTemp;
  if (!isnan(newHumidity)) currentHumidity = newHumidity;

  // =========================================================================
  // STEP 2: CHECK FOR MANUAL OVERRIDE (POTENTIOMETER)
  // =========================================================================
  // If potentiometer reading exceeds threshold, switch to manual mode
  // and use pot position to set fan speed directly
  int potValue = 0;
  if (ENABLE_POTENTIOMETER) {
    potValue = analogRead(POT_PIN);
    if (potValue > POT_THRESHOLD) {
      manualMode = true;
      // Map pot value to 0-100% fan speed
      fanSpeedPercent = map(potValue, POT_THRESHOLD, POT_MAX, 0, 100);
      fanSpeedPercent = constrain(fanSpeedPercent, 0, 100);
    } else {
      manualMode = false;
    }
  } else {
    manualMode = false;
  }

  // =========================================================================
  // STEP 3: AUTOMATIC TEMPERATURE CONTROL
  // =========================================================================
  // Only active when not in manual mode
  // Fan speed scales with temperature between thresholds
  if (!manualMode) {
    if (currentTemp < TEMP_FAN_ON) {
      // Below minimum threshold - fan off
      fanSpeedPercent = 0;
    } else if (currentTemp >= TEMP_FULL_SPEED) {
      // Above maximum threshold - full speed
      fanSpeedPercent = 100;
    } else {
      // Proportional control: 30% at TEMP_FAN_ON, 100% at TEMP_FULL_SPEED
      // Using *10 to avoid floating point issues with map()
      fanSpeedPercent = map(currentTemp * 10, TEMP_FAN_ON * 10, TEMP_FULL_SPEED * 10, 30, 100);
    }
  }

  // =========================================================================
  // STEP 4: CONVERT PERCENTAGE TO PWM VALUE
  // =========================================================================
  // Map 0-100% to 0-255 duty cycle
  int pwmValue = map(fanSpeedPercent, 0, 100, 0, 255);

  // Some fans expect inverted PWM (255=slow, 0=fast)
  if (INVERT_PWM) {
    pwmValue = 255 - pwmValue;
  }

  // =========================================================================
  // STEP 5: CALCULATE RPM FROM TACHOMETER
  // =========================================================================
  // Every TACH_SAMPLE_TIME milliseconds, calculate RPM from pulse count
  unsigned long currentTime = millis();
  if (currentTime - lastTachTime >= TACH_SAMPLE_TIME) {
    // RPM formula: (pulses / time) * 60 / pulses_per_revolution
    // Most fans have 2 pulses per revolution
    unsigned long rawRPM = (tachPulseCount * 60000) / (TACH_SAMPLE_TIME * 2);

    // Sanity check - filter out unrealistic values (noise)
    if (rawRPM <= MAX_RPM) {
      currentRPM = rawRPM;
    }
    // If rawRPM > MAX_RPM, keep previous valid reading

    // =========================================================================
    // STEP 6: FAN FAILURE DETECTION (OPTIONAL)
    // =========================================================================
    // If fan should be spinning (>20% PWM) but RPM is very low, flag failure
    if (ENABLE_FAN_FAILURE_DETECTION && fanSpeedPercent > 20 && currentRPM < 500) {
      fanFailure = true;
      pwmValue = 0;         // Shut off fan for safety
      fanSpeedPercent = 0;
    } else {
      fanFailure = false;
    }

    // Reset pulse counter for next sample period
    tachPulseCount = 0;
    lastTachTime = currentTime;
  }

  // =========================================================================
  // STEP 7: APPLY PWM TO FAN
  // =========================================================================
  // Write the calculated duty cycle to the PWM output
  if (!fanFailure) {
    ledcWrite(PWM_CHANNEL, pwmValue);
  } else {
    ledcWrite(PWM_CHANNEL, 0);  // Fan off on failure
  }

  // =========================================================================
  // STEP 8: UPDATE STATUS LED
  // =========================================================================
  // LED on = fan failure detected
  digitalWrite(LED_PIN, fanFailure ? HIGH : LOW);

  // =========================================================================
  // STEP 9: UPDATE OLED DISPLAY
  // =========================================================================
  updateDisplay();

  // =========================================================================
  // STEP 10: SERIAL OUTPUT FOR MONITORING
  // =========================================================================
  // Print current status to serial monitor for debugging
  Serial.print("T:");
  Serial.print(currentTemp, 1);
  Serial.print("C ");
  Serial.print(currentHumidity, 0);
  Serial.print("% | Fan:");
  Serial.print(fanSpeedPercent);
  Serial.print("%(");
  Serial.print(pwmValue);
  Serial.print(") ");
  Serial.print(currentRPM);
  Serial.print("rpm | POT:");
  Serial.print(potValue);
  if (manualMode) Serial.print(" [MANUAL]");
  if (fanFailure) Serial.print(" [FAIL]");
  Serial.println();

  // =========================================================================
  // LOOP DELAY
  // =========================================================================
  // Wait 500ms before next iteration
  // This also limits DHT11 read rate (needs ~2s between reads)
  delay(500);
}
