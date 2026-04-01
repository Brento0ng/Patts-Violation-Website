/*
 * =========================================================
 *  ESP32 + HuskyLens - Student Violation Recording System
 * =========================================================
 * 
 * HARDWARE REQUIRED:
 *  - ESP32 Dev Board
 *  - HuskyLens (connected via I2C)
 *  - Barcode Scanner (connected to Serial2: RX=16, TX=17)
 *  - Push Button x2:
 *      REGISTER_BTN -> GPIO 12
 *      VIOLATION_BTN -> GPIO 13
 *  - Optional: OLED Display (I2C: SDA=21, SCL=22)
 * 
 * LIBRARIES TO INSTALL (Arduino Library Manager):
 *  - "HUSKYLENS" by DFRobot
 *  - "ArduinoJson" by Benoit Blanchon
 * 
 * HOW IT WORKS:
 *  MODE 1 - REGISTER: Press REGISTER_BTN
 *    -> Scan barcode (student number)
 *    -> HuskyLens learns face and assigns faceId
 *    -> Sends POST /api/register to server
 * 
 *  MODE 2 - VIOLATION: Press VIOLATION_BTN
 *    -> Scan barcode
 *    -> HuskyLens verifies face
 *    -> Sends POST /api/violation to server
 * =========================================================
 */

#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "HUSKYLENS.h"
#include <Wire.h>

// ============= CONFIGURATION =============
// Change these to match your setup:
const char* WIFI_SSID     = "YOUR_WIFI_NAME";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char* SERVER_IP     = "192.168.1.100"; // <-- Change to your PC's IP address
const int   SERVER_PORT   = 3000;
const char* VIOLATION_TYPE = "Dress Code";   // Default violation type

// Pin definitions
#define REGISTER_BTN  12
#define VIOLATION_BTN 13
#define LED_PIN       2  // Built-in LED

// Barcode scanner uses Serial2
#define BARCODE_RX 16
#define BARCODE_TX 17

// ==========================================

HUSKYLENS huskylens;

String serverBase;
String scannedBarcode = "";
bool barcodeReady = false;

void setup() {
  Serial.begin(115200);
  Serial2.begin(9600, SERIAL_8N1, BARCODE_RX, BARCODE_TX);

  pinMode(REGISTER_BTN, INPUT_PULLUP);
  pinMode(VIOLATION_BTN, INPUT_PULLUP);
  pinMode(LED_PIN, OUTPUT);

  Serial.println("\n=== ESP32 Violation System Booting ===");

  // Connect to WiFi
  connectWiFi();

  // Connect to HuskyLens via I2C
  Wire.begin();
  while (!huskylens.begin(Wire)) {
    Serial.println("HuskyLens not found. Check I2C wiring...");
    delay(1000);
  }
  Serial.println("✅ HuskyLens connected!");

  // Set HuskyLens to Face Recognition mode
  huskylens.writeAlgorithm(ALGORITHM_FACE_RECOGNITION);
  Serial.println("✅ HuskyLens set to Face Recognition mode");

  serverBase = "http://" + String(SERVER_IP) + ":" + String(SERVER_PORT);
  Serial.println("🌐 Server: " + serverBase);
  Serial.println("\n=== READY ===");
  Serial.println("Press REGISTER button to register a student");
  Serial.println("Press VIOLATION button to record a violation");
  blinkLED(3);
}

void loop() {
  // Check for barcode input
  readBarcode();

  // Register button pressed
  if (digitalRead(REGISTER_BTN) == LOW) {
    delay(50); // debounce
    if (digitalRead(REGISTER_BTN) == LOW) {
      Serial.println("\n--- REGISTRATION MODE ---");
      handleRegistration();
      delay(1000);
    }
  }

  // Violation button pressed
  if (digitalRead(VIOLATION_BTN) == LOW) {
    delay(50); // debounce
    if (digitalRead(VIOLATION_BTN) == LOW) {
      Serial.println("\n--- VIOLATION MODE ---");
      handleViolation();
      delay(1000);
    }
  }
}

// ============================================================
//  MODE 1: REGISTRATION
// ============================================================
void handleRegistration() {
  // Step 1: Scan barcode
  Serial.println("Step 1: Scan barcode (student ID)...");
  String studentNumber = waitForBarcode(10000); // 10 sec timeout

  if (studentNumber == "") {
    Serial.println("❌ No barcode scanned. Registration cancelled.");
    blinkLED(5);
    return;
  }
  Serial.println("✅ Barcode scanned: " + studentNumber);

  // Step 2: Learn face with HuskyLens
  Serial.println("Step 2: Look at camera for face registration...");
  int faceId = learnFace();

  if (faceId <= 0) {
    Serial.println("❌ Face not learned. Registration cancelled.");
    blinkLED(5);
    return;
  }
  Serial.println("✅ Face learned! Face ID: " + String(faceId));

  // Step 3: Send to server
  Serial.println("Step 3: Sending to server...");
  DynamicJsonDocument doc(256);
  doc["studentNumber"] = studentNumber;
  doc["faceId"] = String(faceId);
  doc["name"] = ""; // Can be filled manually on website
  doc["course"] = "";
  doc["section"] = "";

  String payload;
  serializeJson(doc, payload);

  int httpCode = sendPost("/api/register", payload);

  if (httpCode == 200) {
    Serial.println("✅ Registration SUCCESS!");
    blinkLED(2);
  } else if (httpCode == 409) {
    Serial.println("⚠️ Student already registered.");
    blinkLED(3);
  } else {
    Serial.println("❌ Registration FAILED. HTTP: " + String(httpCode));
    blinkLED(5);
  }
}

// ============================================================
//  MODE 2: VIOLATION RECORDING
// ============================================================
void handleViolation() {
  // Step 1: Scan barcode
  Serial.println("Step 1: Scan barcode (student ID)...");
  String studentNumber = waitForBarcode(10000);

  if (studentNumber == "") {
    Serial.println("❌ No barcode scanned. Cancelled.");
    blinkLED(5);
    return;
  }
  Serial.println("✅ Barcode scanned: " + studentNumber);

  // Step 2: Verify face
  Serial.println("Step 2: Look at camera for face verification...");
  int faceId = recognizeFace();

  if (faceId <= 0) {
    Serial.println("❌ Face not recognized. Verification failed.");
    blinkLED(5);
    return;
  }
  Serial.println("✅ Face recognized! Face ID: " + String(faceId));

  // Step 3: Send violation to server
  Serial.println("Step 3: Recording violation...");
  DynamicJsonDocument doc(256);
  doc["studentNumber"] = studentNumber;
  doc["faceId"] = String(faceId);
  doc["violationType"] = VIOLATION_TYPE;
  doc["description"] = "Recorded via ESP32";
  doc["recordedBy"] = "ESP32 Device";

  String payload;
  serializeJson(doc, payload);

  int httpCode = sendPost("/api/violation", payload);

  if (httpCode == 200) {
    Serial.println("✅ Violation recorded!");
    blinkLED(2);
  } else if (httpCode == 403) {
    Serial.println("❌ Face ID does not match student! Identity mismatch.");
    blinkLED(5);
  } else if (httpCode == 404) {
    Serial.println("❌ Student not registered! Please register first.");
    blinkLED(5);
  } else {
    Serial.println("❌ Failed. HTTP: " + String(httpCode));
    blinkLED(5);
  }
}

// ============================================================
//  HUSKYLENS: Learn a new face, return assigned faceId
// ============================================================
int learnFace() {
  // Tell HuskyLens to learn the next face
  // The face will be assigned an ID automatically
  unsigned long start = millis();
  int learnedId = -1;

  Serial.println("Waiting for face to be in frame (5 seconds)...");

  while (millis() - start < 5000) {
    if (huskylens.request()) {
      if (huskylens.isLearned()) {
        // Get the latest learned ID
        if (huskylens.available()) {
          HUSKYLENSResult result = huskylens.read();
          learnedId = result.ID;
        }
      }
    }
    delay(100);
  }

  // If no face was auto-learned, try to request learning
  if (learnedId <= 0) {
    // HuskyLens learn command: press the learn button on HuskyLens
    // OR use the command below (writes algorithm + learn trigger)
    huskylens.writeLearned(1); // Learn face as ID = next available ID
    delay(2000);

    // Read back the ID
    if (huskylens.request() && huskylens.available()) {
      HUSKYLENSResult result = huskylens.read();
      learnedId = result.ID;
    }
  }

  return learnedId;
}

// ============================================================
//  HUSKYLENS: Recognize a face, return faceId (or -1)
// ============================================================
int recognizeFace() {
  unsigned long start = millis();

  while (millis() - start < 7000) { // 7 second timeout
    if (huskylens.request()) {
      if (huskylens.isLearned() && huskylens.available()) {
        HUSKYLENSResult result = huskylens.read();
        if (result.ID > 0) {
          return result.ID; // Recognized face ID
        }
      }
    }
    delay(200);
  }

  return -1; // Not recognized
}

// ============================================================
//  BARCODE: Read from Serial2, wait with timeout
// ============================================================
String waitForBarcode(unsigned long timeoutMs) {
  scannedBarcode = "";
  unsigned long start = millis();

  while (millis() - start < timeoutMs) {
    if (Serial2.available()) {
      char c = Serial2.read();
      if (c == '\n' || c == '\r') {
        if (scannedBarcode.length() > 0) {
          scannedBarcode.trim();
          return scannedBarcode;
        }
      } else {
        scannedBarcode += c;
      }
    }
    delay(10);
  }

  return ""; // Timeout
}

void readBarcode() {
  // Non-blocking barcode read (for background use if needed)
  while (Serial2.available()) {
    char c = Serial2.read();
    if (c == '\n' || c == '\r') {
      if (scannedBarcode.length() > 0) {
        barcodeReady = true;
      }
    } else {
      scannedBarcode += c;
    }
  }
}

// ============================================================
//  HTTP POST helper
// ============================================================
int sendPost(String endpoint, String jsonPayload) {
  if (WiFi.status() != WL_CONNECTED) {
    connectWiFi();
  }

  HTTPClient http;
  String url = serverBase + endpoint;
  http.begin(url);
  http.addHeader("Content-Type", "application/json");

  Serial.println("POST " + url);
  Serial.println("Body: " + jsonPayload);

  int httpCode = http.POST(jsonPayload);
  String response = http.getString();
  Serial.println("Response: " + response);

  http.end();
  return httpCode;
}

// ============================================================
//  WiFi Connection
// ============================================================
void connectWiFi() {
  Serial.print("Connecting to WiFi: ");
  Serial.print(WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    delay(500);
    Serial.print(".");
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n✅ WiFi connected!");
    Serial.println("IP: " + WiFi.localIP().toString());
  } else {
    Serial.println("\n❌ WiFi connection failed!");
  }
}

// ============================================================
//  LED Blink helper
// ============================================================
void blinkLED(int times) {
  for (int i = 0; i < times; i++) {
    digitalWrite(LED_PIN, HIGH);
    delay(150);
    digitalWrite(LED_PIN, LOW);
    delay(150);
  }
}
