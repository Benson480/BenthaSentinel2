#include <Arduino.h> // Provide core arduino functions, data types and hardware interfaces.
#include <Wire.h>  // Provides I2C(Inter-integrated circuit) communication for OLED display
#include <Adafruit_GFX.h>  // Provides graphics and text-rendering functions.
#include <Adafruit_SSD1306.h> // Provides the driver for the SSD1306 OLED display
#include <DHT.h> // Provides functions for reading the DHT22 temperature and humidity sensor.
#include <math.h> // Provides mathematical functions such as logarithms and NAN checks

// ====================================
/// BENTHA SENTINEL 2.0
// ADVANCED EDGE INTELLIGENCE FIRMWARE
// VERSION: 0.2.0
// PLATFORM: ESP32-S3

// PROJECT DESCRIPTION:
// An ESP32-S3-based environmental monitoring system
// Incorporating local data processing, statistical
// analysis, anomaly detection and hardware diagnosis.
//
// The firmware performs environmental calculations and
// processes sensor data locally at the edge, reducing
// the need to depend on an external computing system.
// ================================================

// --------------- DEVICE IDENTITY ------------------------

// Unique identifier assigned to this Sentinel device.
// This identifier can later be used when connecting
// multiple devices to a central monitoring platform

#define DEVICE_ID "bentha-sentinel-01"

// Identifies the firmware version currently installed.
// Useful for firmware management, updates and debugging
#define FIRMWARE_VERSION "0.2.0"

// -----------HARDWARE CONFIGURATION> --------

// Defines the horizontal resolution of the OLED display.
#define SCREEN_WIDTH 128

// Defines the vertical resolution of the OLED display
#define SCREEN_HEIGHT 64

// -1 means that the OLED reset pin is not controlled
// through a dedicated ESP32 GPIO pin


#define OLED_RESET -1

// Default I2C address of the SSD1306 OLED module.
#define OLED_ADDRESS 0x3C

// ESP32-S3 GPIO assigned to OLED SDA data line
#define OLED_SDA 8

// ESP32-S3 GPIO assigned to the OLED SCL clock time
#define OLED_SCL 9

// GPIO connected to DHT22 sensor's data pin
#define DHT-PIN 4

// Identifies the connected sensor as a DHT22.
#define DHT_TYPE DHT22

// -----------TIMING CONFIGURATION ----------------

// Interval between consecutive sensor readings
// The DHT22 requires an appropriate minimum interval
// between readings, typically around two seconds.
const unsigned long SENSOR_INTERVAL = 2500;

// Controls how frequently the OLED display is refreshed
// A refresh interval of 500 ms give two updates per second.
const unsigned long DISPLAY_INTERVAL = 500;

// Controls how long each OLED information page remains
// active before the next page is selected
const unsigned long PAGE_INTERVAL = 6000;

// Maximum permitted age of the most recent valid reading.
// If no valid reading is received within this period,
// the system considers the sensor data stale.
const unsigned long SENSOR_TIMEDOUT = 10000;

// ---------- ANALYTICS CONFIGURATION ----------------

// EWMA smoothing coefficient.
//
// A lower value gives more weight to historical readings,
// resulting in smoother output.
// A higher value makes the filtered value respond faster
// to recent temperature changes.                       

const float EWMA_ALPHA = 0.20;

// CUSUM reference allowance.
//
// This value determines how much deviation is tolerated
// before the cummulative deviation begins increasing.
const float CUSUM_K = 0.20;

// CUSUM Alarm threshhold.
//
// An anomaly is declared when either positive or negative
// cumulative deviation exceeds this threshold.
const float CUSUM_THRESHOLD = 2.0;

// Number of readings retained in the rolling history.
// Once the buffer fills, new readings replace old ones.
const int WINDOW_SIZE = 20;


// ===============================================
// HARDWARE OBJECTS
// ===============================================

// Creates an OLED display object using configured
// screen dimensions, I2C interface and reset configuration.
Adafruit_SSD1306 display(
  SCREENWIDTH,
  SCREEN_HEIGHT,
  &Wire,
  OLED_RESET
);

// Creates the DHT22 sensor object using GPIO 4.
DHT dht(DHT_PIN, DHT_TYPE);

// ==========================================
// SENSOR DATA STRUCTURE
// ==========================================

// Defines a structured container for environmental data.
//
// Grouping related measurements into one structure makes
// the firmware easier to maintain and extend.
struct EnvironmentalData {
  
  // Most recently accepted temperature reading in Celcius
  float temperature = NAN;

  // Most recently accepted relative humidity percentage
  float humidity = NAN;

  // Calculated dew point in degree celcius.
  // Represents the temperature at which air becomes satuarated.
  float dewPoint = NAN;

  // Estimate heat index in degrees Celcius.
  // Represents the combined effect of temperature and humidity.
  float heatIndex = NAN;

  // Lowest valid temperature observed since startup.
  float minTemperature = NAN;

  // Highest valid temperature observed since startup.
  float maxTemperature = NAN;

  // Average temperature across the ratained sample window.
  float averageTemperature = NAN;

  // Average humidity across the retained sample window.
  float averageHumidity = NAN;

  // Exponetially weighted moving average of temperature.
  float ewmaTemperature = NAN;

  // Indicates whether the most recent sensor acquisition
  // was accepted by the validation process.
  bool valid = false;

  // Timestamp of the most recent valid sensor reading.
  // Uses the ESP32 millisecond uptime counter
  unsigned long lastUpdate = 0;

};

  // Global environmental data object.
  // Other firmware functions access this shared structure.
EnvironmentalData environment;

// ============================================
// SYSTEM DIAGNOSTICS
// ============================================

// Holds operational information about device.
//
// These values help monitor sensor reliability,
// Sytem operation and anomaly detection activity.

struct SystemDiagnosis {

  // Number of sensor acquisition attempts that failed
  // validation or returned invalid data
  unsigned long sensorErrors = 0;


  // Total number of successfully accepted sensor readings
  unsigned long successfulReading = 0;

  // Millisecond timestamp recorded during system startup.
  unsigned long bootTime = 0;

  // Timestamp of the most recent sensor acquisition attempts
  unsigned long lastSensorRead = 0;

  // Timestamp of the most recent OLED refresh.
  unsigned long lastDisplayUpdate = 0;

  // Number of anomaly events detected by the CUSUM engine.
  unsigned long anomalyCount = 0;

  // Indicates that at least one valid sensor reading
  // has succesfully been acquired.

  bool sensorInitialized = false;

  // Indicates whether the system currently considers
  // its sensor data healthy and sufficiently recent.
  bool systemHealthy = false;

};

// Global diagnostics object.
SystemDiagnostics diagnostics;

// ==================================================
// ANOMALY DETECTION ENGINE
// ==================================================

// Implements a two-sided CUSUM (Cumulative Sum) detector.
//
// CUSUM accumulates deviations from a reference value.
// It can identify persitent upward or downward shifts.
// that may not be obvious from individual readings.

// Accumulates positive temperature deviations.
float cusumPositive = 0.0;

// Accumulatesnegative temperature deviations.
float cusumNegative = 0.0;

// Represents the current anomaly detection state.
// TRUE means the configured CUSUM threshold was exceeded.
bool anomalyDetected = false;

// ======================================================
// ROLLING STATISTICS ENGINE
// ======================================================

// Stores recent temperature measurements.
// The array acts as a fixed-size circular buffer.
float temperatureHistory[WINDOW_SIZE] = {0};

// Stores recent relative humidity measurements.
float humidityHistory[WINDOW_SIZE] = {0};

// Indicates the array position where the next reading
// should be inserted.

int historyIndex = 0;

// Tracks how many valid samples are currently stored.
// This prevents calculations using unfilled array positions.
int historyCount = 0;

// ========================================================
// ENVIRONMENTAL CALCULATIONS
// ========================================================

// Calculates the dew point using Magnus approximation
//
// Inputs:
// temp = Temperature in degree Celcius.
// rh = Relative humidity in percent
//
// Output:
// Estimated dew point in degree Celcius.
//
// The magnus approximation is commonly used for
// Practical atmospheric humidity calculations.
float calculateDewPoint(float temp, float rh) {

  // Empirical constants used by the Magnus formula.
  const float a = 17.62;
  const float b = 243.12;

  // Calculates the intermediate gamma value.
  // The logarithm operates on relative humidity as a fraction.

  float gamma = 
    log(rh / 100.0) +
    ( a * temp) / (b + temp);

    // Converts gamma into the estimated dew point.
    return (b * gamma) / (a - gamma);
}

// ==================================================
// ROLLING STATISTICS
// ==================================================

// Inserts a new temperature and humidity measurement
// into the rolling sample buffer and recalculates averages.
//
// This provides a short-term statistical summary of
// recent environmental conditions.
void updateRollingStatistics(float temp, float rh) {
  
  // Insert the new temperature into the current buffer slot.
  temperatureHistory[historyIndex] = temp;

  // Insert the corresponding humidity measurement.
  humidityHistory[historyIndex] =rh;

  // Advance the buffer position.
  // Modulo ensures that the index returns zero
  // when the end of the array is reached.
  historyIndex = (historyIndex + 1) % WINDOW_SIZE;

  // Increase the number of retained samples until
  // the buffer reaches its maximum capacity.

  if (historyCount < WINDOW_SIZE) {
    historyCount++;
  }

  // Temperature accumulators used to calculate averages.
  float tempSum = 0;
  float humiditySum = 0;

  // Sum the valid samples currently stored in the buffers.
  for (int i = 0; i < historyCount; i++) {

    tempSum += temperatureHistory[i];
    humiditySum += humidityHistory[i];
  
  }

  // Calculate the average temperature.
  environment.averageTemperature =
    tempSum / historyCount;

  // Calculate the average relative humidity.
  environment.averageHumidity =
    humiditySum / historyCount;

}

// EWMA FILTER


  




















