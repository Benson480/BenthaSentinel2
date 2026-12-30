#include <Arduino.h> // Provide core arduino functions, data types and hardware interfaces.
#include <Wire.h>  // Provides I2C(Inter-integrated circuit) communication for OLED display
#include <Adafruit_GFX.h>  // Provides graphics and text-rendering functions.
#include <Adafruit_SSD1306.h> // Provides the driver for the SSD1306 OLED display
#include <DHT.h> // Provides functions for reading the DHT22 temperature and humidity sensor.
#include <math.h> // Provides mathematical functions such as logarithms and NAN checks

// ====================================
// BENTHA SENTINEL 2.0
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
#define DHT_PIN 4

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
  SCREEN_WIDTH,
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

struct SystemDiagnostics {

  // Number of sensor acquisition attempts that failed
  // validation or returned invalid data
  unsigned long sensorErrors = 0;


  // Total number of successfully accepted sensor readings
  unsigned long successfulReadings = 0;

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

// Accumulates negative temperature deviations.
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


// =============================================
// EWMA FILTER
// ==============================================

// Updates the Exponentially Weighted Moving Average.
//
// EWMA reduces short-term flunctuations in sensor readings
// by combining the current measurement with the previous
// filtered value.
//
// Formula:
// EWMA(t) = alpha * X(t) + (1-alpha) * EWMA(t-1)
//
// X(t) represents the latest temperature measurement.
void updateEWMA(float newTemperature) {

  // If no previous EWMA value exists, initiliaze the
  // filter using the first valid temperature measurement.
  if (isnan(environment.ewmaTemperature)) {

    environment.ewmaTemperature =
      newTemperature;
  } else {

    // Apply the EWMA smoothing formula.
    environment.ewmaTemperature =
      (EWMA_ALPHA * newTemperature) +
      ((1.0 - EWMA_ALPHA) *
      environment.ewmaTemperature);

  }

}

// ======================================
// CUSUM ANOMALY DETECTION
// ======================================


// Detects sustained positive or negative deviations
// in temperature measurements.
//
// A two-sided CUSUM detector is used:
// - positive CUSUM monitors upward deviations.
// - Negative CUSUM monitors downward deviations.
//
// This implementation detects unusual temperature
// behaviour. It does not independently prove that a
// cybersecurity attack has occurred.
void detectTemperatureAnomaly(float temp) {

  // Anomaly detection cannot proceed until an EWMA
  // reference value has been initialized.
  if (isnan(environment.ewmaTemperature)) {
    return;
  }

  // Calculate the difference between the current
  // temperature and the EWMA reference.
  float residual =
    temp - environment.ewmaTemperature;

    // Update the positive cumulative deviation
    // max() prevents the accumulated value from becoming negative.
    cusumPositive = 
      max(0.0f, cusumPositive + residual - CUSUM_K);

    // Update the negative cumulative deviation.
    // This detects sustained downward temperature shifts.
    cusumNegative = 
      max(0.0f, cusumNegative - residual - CUSUM_K);

    // Preserve the previous detection state so the firmware
    // can identify when an anomaly changes from inactive
    // to active.

    bool previousState = anomalyDetected;

    // Declare an anomaly if either cumulative deviation
    // exceeds the configured threshhold.
    anomalyDetected =
      (cusumPositive > CUSUM_THRESHOLD) ||
      (cusumNegative > CUSUM_THRESHOLD);

      // Increment the anomaly event counter only when a new
      // anomaly is detected, rather than on every reading
      // while the anomaly condition remains active.
      if (anomalyDetected && !previousState) {
        diagnostics.anomalyCount++;
      }

      // Limit the cumulative values to prevent unlimited
      // accumulation and keep their numerical range bounded.
      cusumPositive = min(cusumPositive, 10.0f);
      cusumNegative = min(cusumNegative, 10.0f);

}
  
// ============================================
// SENSOR VALIDATION
// ============================================

// Checks whether acquired sensor measurements are valid.
//
// Validation prevent missing, non-numeric or out-of-range
// readings from entering the analytis engine.
bool validateReading(float temp, float rh){

  // Reject NaN values, which can indicate sensor failures.
  if (isnan(temp) || isnan(rh)) {
    return false;
  }

  // Check the supported DHT22 temperature range.
  if (temp < -40.0 || temp > 80.0) {
    return false;
  }

  // Reject humidity readings outside the accepted range.
  if (rh < 0.1 || rh > 100.0) {
    return false;
  }

  // The reading passed all configured validation checks.
  return true;
}

// =================================================
// SENSOR ACQUISITION ENGINE
// =================================================

// Responsible for collecting enviromental measurements,
// validating them and updating the processing engines.
//
// This function forms the main data acquisition pipeline.
void acquireEnvironmentalData() {

  // Request a temperature measurement from the DHT22.
  float newTemperature = dht.readTemperature();

  // Request a relative humidity measurement.
  float newHumidity = dht.readHumidity();

  // Validate both measurements before processing them.
  if (!validateReading(
      newTemperature,
      newHumidity
  )) {
    // Record the failed acquisition attempt.
    diagnostics.sensorErrors++;

    // Mark the current sensor state as invalid.
    environment.valid = false;

    // Exit without passing invalid data into analytics.
    return;
  }

  // Run anomaly detection against the existing EWMA
  // reference before updating the reference with this sample.
  detectTemperatureAnomaly(newTemperature);

  // Store the latest accepted temperature.
  environment.temperature = newTemperature;

  // Store the latest accepted relative humidity.
  environment.humidity = newHumidity;
  
  // Calculate the dew point using new measurements.
  environment.dewPoint = 
    calculateDewPoint(
      newTemperature,
      newHumidity
    );

    // Calculate the heat index using the DHT library.
    // The third argument is false because temperature
    // is supplied in degrees Celcius, not Fahrenheit.
    environment.heatIndex =
      dht.computeHeatIndex(
        newTemperature,
        newHumidity,
        false
      );

      // ------------------ MINIMUM TEMPERATURE -------------------
      

      // Initialize the minimum value on the first valid sample,
      // or replace it whenever a lower temperature is observed.
      if (isnan(environment.minTemperature) ||
        newTemperature < environment.minTemperature) {
          
          environment.minTemperature =
            newTemperature;
      }

      // ------------------- MAXIMUM TEMPERATURE --------------------

      // Initialize the maximum value on the first valid sample,
      // or replace it whenever a higher temperature is observed.
      if (isnan(environment.maxTemperature) ||
        newTemperature > environment.maxTemperature) {

        environment.maxTemperature =
          newTemperature;
        }

        // Update the rolling temperature and humidity averages.
        updateRollingStatistics(
          newTemperature,
          newHumidity
        );

        // Update the exponentially weighted temperature average.
        updateEWMA(newTemperature);

        // Mark the latest sensor data as valid

        environment.valid = true;

        // Record the time at which this valid reading was received.
        environment.lastUpdate = millis();

        // Increase the successful acquisition counter.
        diagnostics.successfulReadings++;

        // Confirm that the sensor has produced at least
        // one valid reading since system startup.
        diagnostics.sensorInitialized = true;
}

// ============================================
// SYSTEM HEALTH ENGINE
// ============================================

// Evaluates whether the sensor data is sufficiently recent
// and whether the latest acquisition was valid.
//
// This is a basic operational health check, not a complete
// cybersecurity or hardware integrity assessment.

void evaluateSystemHealth() {

  // A reading is fresh if:
  // 1. At least one valid reading has been received.
  // 2. Its age is less than SENSOR_TIMEOUT.
  bool sensorFresh =
    diagnostics.sensorInitialized &&
    (millis() - environment.lastUpdate <
    SENSOR_TIMEDOUT);

    // The system is healthy only when the reading is fresh
    // and the latest acquisition is marked valid.
    diagnostics.systemHealthy =
      sensorFresh &&
      environment.valid;
}


// ===================================================
// OLED USER INTERFACE
// ===================================================

// Draws the common heading used by all OLED pages.
//
// The function clears the display, prints the system name,
// draws a horizontal separator and prints the page title.
// This avoids repeating the same dispaly code on every page.
void drawHeader(const char* title) {

  // Clear the OLED's drawing buffer.
  display.clearDisplay();

  // Set the text size to the stantdard small font.
  display.setTextSize(1);

  // Set the text colour to white.
  display.setTextColor(SSD1306_WHITE);

  // Position the cursor at the top-left corner.
  display.setCursor(0, 0);

  // Display the system identity.
  display.print("BENTHA SENTINEL 2.0");

  // Draw a horizontal separator below the system heading.
  display.drawLine(
    0, 11, 127, 11,
    SSD1306_WHITE
  );

  // Position the cursor below the separator.
  display.setCursor(0, 15);

  // Display the title of the current page.
  display.println(title);

}


// ====================================================
// PAGE 1: LIVE ENVIRONMENT
// ====================================================

// Displays real-time environmental measurements.
//
// This is the primary monitoring page for user.
void pageEnvironment() {

  // Draw the common page header.
  drawHeader("LIVE ENVIRONMENT");

  // Check whether the sensor is currently considered healthy.
  if (!diagnostics.systemHealthy) {

    // Inform the user that valid sensor data is unavailable.
    display.setCursor(0, 30);
    display.println("SENSER UNAVAILABLE");

    // Suggest checking the sensor connection.

    display.setCursor(0, 45);
    display.println("CHECK SENSOR");
  } else {
    
    // Display the current temperature.
    display.setCursor(0, 29);
    display.print("TEMP: ");
    display.print(environment.temperature, 1);
    display.print("C");

    // Display the current relative humidity.
    display.setCursor(0, 44);
    display.print("HUMIDITY: ");
    display.print(environment.humidity, 1);
    display.print(" %");
  }
    // Display the completed drawing buffer to THE OLED.
   display.display();

}

// ===============================================
// PAGE 2: ENVIRONEMENT INTELLIGENCE
// ===============================================

// Display calculated environmental indicators.
//
// Unlike raw sensor readings, these values are delived
// locally by ESP32-S3 using mathematical processing.
void pageAnalytics() {
    // Draw common page header.
  drawHeader("EDGE ANALYTICS");

  // Display analytical values only when sensor data is healthy.
  if (diagnostics.systemHealthy) {

    // Display the calculated dew point.
    display.setCursor(0, 27);
    display.print("DEW POINT: ");
    display.print(environment.dewPoint, 1);
    display.println("C");

    // Display the estimated heat index.
    display.setCursor(0, 40);
    display.print("HEAT INDEX: ");
    display.print(environment.heatIndex, 1);
    display.println(" C");

    // Display the exponentially weighted temperature average.
    display.setCursor(0, 53);
    display.print("EWMA: ");
    display.print(environment.ewmaTemperature, 1);
    display.println(" C");

  } else {

    // Indicate that valid measurements are not currently available.
    display.setCursor(0, 35);
    display.println("WAITING FOR DATA");

  }
  // Refresh the physical OLED display.
  display.display();

}


// ===========================================
// PAGE 3: STATISTICAL INTELLIGENCE
// ===========================================

// Present statistical summaries derived from the
// rolling sample buffer and historical measurements.

void pageStatistics() {

  // Draw the common page header.
  drawHeader("STATISTICAL ENGINE");

  // Position the cursor for the average temperature.
  display.setCursor(0, 26);
  display.print("AVG TEMP: ");

  // Check weather the rolling buffer contains valid samples.
  if (historyCount > 0) {

    // Display the average temperature to one decimal place.
    display.print(
      environment.averageTemperature, 1
    );

    display.println(" C");

  } else {

    // Display a placeholder when no samples are available.
    display.println("--");
  }

  // Display the minimum and maximum observed temperatures.
  display.setCursor(0, 39);
  display.print("MIN: ");

  // Display the minimum temperature if initialized.
  if (!isnan(environment.minTemperature)) {
    display.print(environment.minTemperature, 1);
  } else {
    display.print("--");
  }

  display.print(" MAX: ");

  // Display the maximum temperature if initialized.
  if (!isnan(environment.maxTemperature)) {
    display.println(environment.maxTemperature, 1);
  } else {
    display.println("--");
  }

  // Display the total number of successful sensor readings.
  display.setCursor(0, 53);
  display.print("SAMPLES: ");
  display.println(diagnostics.successfulReadings);

  // Send the statistics page to the OLED.
  display.display();

}

// ===================================================
// PAGE 4: SECURITY AND SYSTEM MONITORING
// ===================================================

// Display the device identity and anomaly monitoring state.
//
// IMPORTANT:
// The current anomaly detector monitors temperature shifts.
// It does not yet identify unauthorized network commands,
// replay attacks, malicious firmware or other cyberattacks.

void pageSecurity() {
  
  // Draw the common page header.
  drawHeader("SYSTEM MONITOR");

  // Display the unique device identifier.
  display.setCursor(0, 25);
  display.print("DEVICE: ");
  display.println(DEVICE_ID);

  // Display the current anomaly detection state.
  display.setCursor(0, 37);
  display.print("ANOMALY: ");

  display.println(
    anomalyDetected ? "DETECTED" : "NORMAL"
  );

  // Display the number of anomaly events and sensor errors.
  display.setCursor(0, 49);
  display.print("EVENTS: ");
  display.print(diagnostics.anomalyCount);

  display.print(" ERR: ");
  display.println(diagnostics.sensorErrors);

  // Refresh the OLED display
  display.display();

}

// ===============================================
// PAGE 5: HARDWARE DIAGNOSTICS
// ===============================================

// Displays selected ESP32-S3 hardware and runtime metrics.
//
// This page helps monitor the operational state of
// the embedded device.
void pageDiagnostics() {

  // Draw the common page header.
  drawHeader("HARDWARE DIAGNOSTICS");

  // Retrieve and display the ESP32 chip model
  display.setCursor(0, 24);
  display.print("CHIP: ");
  display.println(ESP.getChipModel());

  // Display currently available heap memory in bytes.
  // This is useful for observing memory consumption.
  display.setCursor(0, 36);
  display.print("HEAP: ");
  display.print(ESP.getFreeHeap());
  display.println(" B");

  // Calculate system uptime in seconds.
  // Uptime is measured from the boot timestamp.
  display.setCursor(0, 48);
  display.print("UPTIME: ");
  display.print(
    (millis() - diagnostics.bootTime) / 1000
  );
  display.println(" SEC");

  // Transfer the diagnostics page to OLED.
  display.display();

}

// ===================================================
// DISPLAY MANAGER
// ===================================================

// Controls automatic navigation between the five OLED pages.
//
// Each page is displayed for PAGE_INTERVAL milliseconds.
// The modulo operation ensures that the page sequence
// continuosly repeats from page zero to page four.
void updateDisplay() {

  // Determine the current page using elapsed uptime.
  // Dividing the PAGE_INTERVAL produces a page time slot.
  // Modulo 5 restricts the result to five available pages.
  unsigned long page =
    (millis() / PAGE_INTERVAL) % 5;

  // Select the appropriate display function.
  switch(page) {

    // Page 1: Current environmental measurements.
    case 0:
      pageEnvironment();
      break;

    // Page 2: Calculated environmental intelligence.
    case 1:
      pageAnalytics();
      break;

    // Page 3: Rolling statistics and historical extremes.
    case 2:
      pageStatistics();
      break;
    // Page 4: Device identity and anomaly monitoring.
    case 3:
      pageSecurity();
      break;

    // page 5: Hardware and runtime diagnostics.
    case 4:
      pageDiagnostics();
      break;


  }

}


// =====================================================
// SYSTEM INITIALIZATION
// =====================================================

// setup() executes once whenever the ESP32-S3 powers on
// or restarts.
//
// It initializes the system hardware and prepares the
// sensor and display for normal operation.
void setup() {

  // Record the initial system uptime.
  diagnostics.bootTime = millis();

  // initialize the I2C interface using the configured
  // ESP32-S3 SDA and SCL GPIO pins.
  Wire.begin(OLED_SDA, OLED_SCL);

  // Initialize the SSD1306 OLED controller.
  // If initialization fails, the firmware enters a safe
  // halt rather than attempting normal display operations.
  if (!display.begin(
      SSD1306_SWITCHCAPVCC,
      OLED_ADDRESS
    )) {

    // OLED unavailable: stop normal execution.
    // The system remains halted until reset or power cycle.
    while(true) {
      delay(1000);
    }

  }

  // Initialize the DHT22 sensor interface.
  dht.begin();

  // Display the intialization heading.
  drawHeader("INITIALIZING");

  // Display the edge intelligence startup message.
  display.setCursor(0, 30);
  display.println("EDGE INTELLIGENCE");

  // Inform the user that the system is starting.
  display.setCursor(0, 45);
  display.println("STARTING SYSTEM...");

  // Render the initialization screen on the OLED.
  display.display();

  // Allow time for the startup message to be visible.
  delay(2000);
                                                                         
}

// =======================================
// MAIN NON-BLOCKING EXECUTION ENGINE
// =======================================

// loop() executes repeatedly after setup() completes.
//
// It schedule sensor acquisition, system health checks
// and OLED updates using millis() instead of using long
// delays between normal operations.
//
// This makes the main execution flow more responsive
// and easier to extend with additional processing tasks.
void loop() {

  // Capture the current millisecond uptime.
  unsigned long now = millis();

  // -------------SENSOR ACQUISITION SCHEDULER --------

  // Check whether the configured sensor interval has elapsed.
  // Unsigned substraction also makes this timing pattern
  // safe across millis() counter rollover.

  if (now - diagnostics.lastSensorRead >=
      SENSOR_INTERVAL) {

    // Record the time of this acquisition attempt.
    diagnostics.lastSensorRead = now;

    // Record the time of this acquisition attempt.
    diagnostics.lastSensorRead = now;

    // Acquire, validate and process sensor measurements.
    acquireEnvironmentalData();
  }

  // ------------ HEALTH MONITORING ------------------
  // Evaluate whether the latest sensor data is valid
  // and recent enough to be considered healthy.
  evaluateSystemHealth();

  // ----------- OLED REFRESH SCHEDULER --------------------

  // Checks whether it is time to refresh the OLED.
  if (now - diagnostics.lastDisplayUpdate >=
      DISPLAY_INTERVAL) {

      // Record the most recent display refresh time.
      diagnostics.lastDisplayUpdate = now;

      // Select and render the current OLED information page.
      updateDisplay();
      } 

}
























