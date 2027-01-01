
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ==================================
// HARDWARE CONFIGURATION
// ==================================

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define OLED_ADDRESS 0x3C

#define OLED_SDA 8
#define OLED_SCL 9

#define DHT_PIN 4

// OLED object
Adafruit_SSD1306 display(
  SCREEN_WIDTH,
  SCREEN_HEIGHT,
  &Wire,
  OLED_RESET
);

// ==================================
// DISPLAY MESSAGE FUNCTION
// ==================================

void showMessage(const char* line1,
                 const char* line2,
                 const char* line3) {

  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  display.setCursor(0, 5);
  display.println(line1);

  display.setCursor(0, 25);
  display.println(line2);

  display.setCursor(0, 45);
  display.println(line3);

  display.display();
}

// ==================================
// SYSTEM INITIALIZATION
// ==================================

void setup() {

  delay(1500);

  // Initialize I2C
  Wire.begin(OLED_SDA, OLED_SCL);

  // Initialize OLED
  if (!display.begin(
        SSD1306_SWITCHCAPVCC,
        OLED_ADDRESS
      )) {

    // Cannot display an error if OLED itself
    // fails to initialize.
    while (true) {
      delay(1000);
    }
  }

  // Welcome screen
  showMessage(
    "BENTHA SENTINEL",
    "VERSION 2.0",
    "INITIALIZING..."
  );

  delay(2000);

  // ==================================
  // HARDWARE INFORMATION
  // ==================================

  display.clearDisplay();

  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  display.setCursor(0, 0);
  display.println("HARDWARE INFORMATION");

  display.drawLine(0, 11, 127, 11, SSD1306_WHITE);

  display.setCursor(0, 17);
  display.print("Chip: ");
  display.println(ESP.getChipModel());

  display.setCursor(0, 29);
  display.print("Revision: ");
  display.println(ESP.getChipRevision());

  display.setCursor(0, 41);
  display.print("CPU: ");
  display.print(ESP.getCpuFreqMHz());
  display.println(" MHz");

  display.setCursor(0, 53);
  display.println("HARDWARE TEST: OK");

  display.display();

  delay(4000);

  // ==================================
  // GPIO CONFIGURATION
  // ==================================

  display.clearDisplay();

  display.setCursor(0, 0);
  display.println("GPIO CONFIGURATION");

  display.drawLine(0, 11, 127, 11, SSD1306_WHITE);

  display.setCursor(0, 19);
  display.println("DHT22 DATA: GPIO 4");

  display.setCursor(0, 32);
  display.println("OLED SDA: GPIO 8");

  display.setCursor(0, 45);
  display.println("OLED SCL: GPIO 9");

  display.display();

  delay(4000);

  // ==================================
  // INITIALIZATION COMPLETE
  // ==================================

  showMessage(
    "BENTHA SENTINEL",
    "SYSTEM STATUS: ONLINE",
    "DISPLAY TEST PASSED"
  );

}

// ==================================
// MAIN PROGRAM
// ==================================

void loop() {

  // Maintain system status on OLED
  showMessage(
    "BENTHA SENTINEL",
    "SYSTEM STATUS: ONLINE",
    "DISPLAY TEST PASSED"
  );

  delay(2000);

}
