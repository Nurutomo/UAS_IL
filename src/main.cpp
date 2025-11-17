#include <Arduino.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <DHT.h>
#include <AccelStepper.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <Preferences.h>

// WiFi Configuration - CHANGE THESE!
const char* ssid = "Gua";
const char* password = "12345678";

// DHT22 Configuration
#define DHTPIN 4          // GPIO4 for DHT22 data pin
#define DHTTYPE DHT22
DHT dht(DHTPIN, DHTTYPE);

// LCD I2C Configuration (16x2)
// Common I2C addresses: 0x27 or 0x3F
LiquidCrystal_I2C lcd(0x27, 16, 2);

// Stepper Motor Configuration (28BYJ-48 with ULN2003 driver)
#define STEPPER_PIN1 5    // IN1 - GPIO5
#define STEPPER_PIN2 6    // IN2 - GPIO6
#define STEPPER_PIN3 7    // IN3 - GPIO7
#define STEPPER_PIN4 10   // IN4 - GPIO10

// 28BYJ-48: 2048 steps per 360 degrees (in full-step mode)
// For 270 degrees: 2048 * (270/360) = 1536 steps
AccelStepper stepper(AccelStepper::FULL4WIRE, STEPPER_PIN1, STEPPER_PIN3, STEPPER_PIN2, STEPPER_PIN4);

#define STEPS_PER_REVOLUTION 2048  // Full 360 degrees
#define STEPS_270_DEGREES 1536     // 270 degrees for potentiometer range

// Timing variables
unsigned long previousMillis = 0;
const long interval = 2000;  // Update sensor every 2 seconds

// Settings stored in NVS memory
Preferences preferences;
float minTemp = 25.0;          // Minimum temperature to turn on (default 25°C)
float maxTemp = 35.0;          // Maximum temperature for full power (default 35°C)
long currentStepperPos = 0;    // Current stepper position
bool autoMode = true;          // Auto control based on temperature

// Web server
AsyncWebServer server(80);

// Current readings
float currentTemp = 0;
float currentHumidity = 0;

void moveStepperToPosition(long targetPosition) {
  stepper.moveTo(targetPosition);
  while (stepper.distanceToGo() != 0) {
    stepper.run();
  }
  currentStepperPos = targetPosition;
  preferences.putLong("stepperPos", currentStepperPos);
}

void updateStepperByTemp(float temp) {
  if (!autoMode) return;
  
  long targetPos = 0;
  
  if (temp <= minTemp) {
    // Below min temp, turn off (position 0)
    targetPos = 0;
  } else if (temp >= maxTemp) {
    // At or above max temp, full power (max 270 degrees)
    targetPos = STEPS_270_DEGREES;
  } else {
    // Linear interpolation between min and max
    float ratio = (temp - minTemp) / (maxTemp - minTemp);
    targetPos = (long)(ratio * STEPS_270_DEGREES);
  }
  
  if (targetPos != currentStepperPos) {
    Serial.print("Moving stepper to position: ");
    Serial.println(targetPos);
    moveStepperToPosition(targetPos);
  }
}

void setup() {
  Serial.begin(115200);
  Serial.println("ESP32-C3 Super Mini - LCD I2C, 28BYJ-48, DHT22");
  
  // Initialize NVS (non-volatile storage)
  preferences.begin("settings", false);
  minTemp = preferences.getFloat("minTemp", 25.0);
  maxTemp = preferences.getFloat("maxTemp", 35.0);
  currentStepperPos = preferences.getLong("stepperPos", 0);
  autoMode = preferences.getBool("autoMode", true);
  
  // Initialize I2C (default pins for ESP32-C3: SDA=GPIO8, SCL=GPIO9)
  Wire.begin();
  
  // Initialize LCD
  lcd.init();
  lcd.backlight();
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("ESP32-C3 Ready");
  lcd.setCursor(0, 1);
  lcd.print("Connecting WiFi");
  
  // Connect to WiFi
  WiFi.begin(ssid, password);
  int wifiRetry = 0;
  while (WiFi.status() != WL_CONNECTED && wifiRetry < 20) {
    delay(500);
    Serial.print(".");
    wifiRetry++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi connected!");
    Serial.print("IP Address: ");
    Serial.println(WiFi.localIP());
    
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("WiFi Connected");
    lcd.setCursor(0, 1);
    lcd.print(WiFi.localIP());
    delay(3000);
  } else {
    // WiFi connection failed, start hotspot (AP mode)
    Serial.println("\nWiFi connection failed! Starting Hotspot...");
    
    WiFi.mode(WIFI_AP);
    WiFi.softAP("ESP32-TempControl", "12345678");  // Hotspot name and password
    
    IPAddress IP = WiFi.softAPIP();
    Serial.print("Hotspot IP Address: ");
    Serial.println(IP);
    
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Hotspot Mode");
    lcd.setCursor(0, 1);
    lcd.print(IP);
    delay(3000);
  }
  
  // Initialize DHT22
  dht.begin();
  
  // Initialize 28BYJ-48 Stepper Motor
  stepper.setMaxSpeed(1000);
  stepper.setAcceleration(500);
  stepper.setCurrentPosition(currentStepperPos);
  
  // Web server routes
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *request){
    String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width, initial-scale=1'>";
    html += "<style>body{font-family:Arial;margin:20px;background:#f5f5f5;} .card{background:#fff;padding:20px;margin:10px 0;border-radius:8px;box-shadow:0 2px 4px rgba(0,0,0,0.1);}";
    html += "input[type=number],input[type=submit],button{padding:10px;margin:5px;font-size:16px;border:none;border-radius:4px;cursor:pointer;}";
    html += "button{background:#4CAF50;color:white;} button:hover{background:#45a049;}";
    html += "input[type=submit]{background:#008CBA;color:white;} input[type=submit]:hover{background:#007399;}";
    html += ".status{font-size:20px;font-weight:bold;color:#333;} .label{color:#666;}</style>";
    html += "<script>let maxSteps=" + String(STEPS_270_DEGREES) + ";";
    html += "function updateData(){fetch('/data').then(r=>r.json()).then(d=>{";
    html += "document.getElementById('temp').innerText=d.temp.toFixed(1);";
    html += "document.getElementById('hum').innerText=d.humidity.toFixed(1);";
    html += "document.getElementById('pos').innerText=d.position;";
    html += "document.getElementById('mode').innerText=d.autoMode?'AUTO':'MANUAL';";
    html += "document.getElementById('minTemp').value=d.minTemp.toFixed(1);";
    html += "document.getElementById('maxTemp').value=d.maxTemp.toFixed(1);";
    html += "document.getElementById('manualPos').value=d.position;";
    html += "}).catch(e=>console.error('Error:',e));}";
    html += "function setTemp(){const min=document.getElementById('minTemp').value;";
    html += "const max=document.getElementById('maxTemp').value;";
    html += "fetch('/settemp?min='+min+'&max='+max).then(()=>updateData());return false;}";
    html += "function setMode(auto){fetch('/mode?auto='+auto).then(()=>updateData());}";
    html += "function movePos(){const pos=document.getElementById('manualPos').value;";
    html += "fetch('/move?pos='+pos).then(()=>updateData());return false;}";
    html += "setInterval(updateData,2000);window.onload=updateData;</script></head><body>";
    html += "<h1>ESP32-C3 Temperature Control</h1>";
    html += "<div class='card'><h2>Current Status</h2>";
    html += "<p class='status'>Temperature: <span id='temp'>--</span> &deg;C</p>";
    html += "<p class='status'>Humidity: <span id='hum'>--</span> %</p>";
    html += "<p class='label'>Stepper Position: <span id='pos'>--</span> / " + String(STEPS_270_DEGREES) + "</p>";
    html += "<p class='label'>Mode: <span id='mode'>--</span></p></div>";
    html += "<div class='card'><h2>Settings</h2>";
    html += "<form onsubmit='return setTemp()'>";
    html += "Min Temp (&deg;C): <input type='number' id='minTemp' step='0.1'><br>";
    html += "Max Temp (&deg;C): <input type='number' id='maxTemp' step='0.1'><br>";
    html += "<input type='submit' value='Save Temperature'></form></div>";
    html += "<div class='card'><h2>Control</h2>";
    html += "<button onclick='setMode(1)'>AUTO Mode</button>";
    html += "<button onclick='setMode(0)'>MANUAL Mode</button><br>";
    html += "<form onsubmit='return movePos()'>";
    html += "Position (0-" + String(STEPS_270_DEGREES) + "): <input type='number' id='manualPos' min='0' max='" + String(STEPS_270_DEGREES) + "'>";
    html += "<input type='submit' value='Move'></form></div></body></html>";
    request->send(200, "text/html", html);
  });
  
  server.on("/data", HTTP_GET, [](AsyncWebServerRequest *request){
    String json = "{";
    json += "\"temp\":" + String(currentTemp, 2) + ",";
    json += "\"humidity\":" + String(currentHumidity, 2) + ",";
    json += "\"position\":" + String(currentStepperPos) + ",";
    json += "\"autoMode\":" + String(autoMode ? "true" : "false") + ",";
    json += "\"minTemp\":" + String(minTemp, 2) + ",";
    json += "\"maxTemp\":" + String(maxTemp, 2);
    json += "}";
    request->send(200, "application/json", json);
  });
  
  server.on("/settemp", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("min")) {
      minTemp = request->getParam("min")->value().toFloat();
      preferences.putFloat("minTemp", minTemp);
    }
    if (request->hasParam("max")) {
      maxTemp = request->getParam("max")->value().toFloat();
      preferences.putFloat("maxTemp", maxTemp);
    }
    request->send(200, "text/plain", "OK");
  });
  
  server.on("/mode", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("auto")) {
      autoMode = request->getParam("auto")->value().toInt();
      preferences.putBool("autoMode", autoMode);
    }
    request->send(200, "text/plain", "OK");
  });
  
  server.on("/move", HTTP_GET, [](AsyncWebServerRequest *request){
    if (request->hasParam("pos") && !autoMode) {
      long pos = request->getParam("pos")->value().toInt();
      pos = constrain(pos, 0, STEPS_270_DEGREES);
      moveStepperToPosition(pos);
    }
    request->send(200, "text/plain", "OK");
  });
  
  server.begin();
  Serial.println("Web server started");
  
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("System Ready!");
  delay(1000);
}

void loop() {
  unsigned long currentMillis = millis();
  
  // Read DHT22 sensor every 2 seconds
  if (currentMillis - previousMillis >= interval) {
    previousMillis = currentMillis;
    
    // Read temperature and humidity
    currentHumidity = dht.readHumidity();
    currentTemp = dht.readTemperature();
    
    // Check if readings are valid
    if (isnan(currentHumidity) || isnan(currentTemp)) {
      Serial.println("Failed to read from DHT sensor!");
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("DHT Error!");
      return;
    }
    
    // Display on Serial Monitor
    Serial.print("Temperature: ");
    Serial.print(currentTemp);
    Serial.print(" C, Humidity: ");
    Serial.print(currentHumidity);
    Serial.print(" %, Mode: ");
    Serial.println(autoMode ? "AUTO" : "MANUAL");
    
    // Display on LCD
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("T:");
    lcd.print(currentTemp, 1);
    lcd.print("C H:");
    lcd.print(currentHumidity, 0);
    lcd.print("%");
    
    lcd.setCursor(0, 1);
    if (autoMode) {
      lcd.print("AUTO ");
      lcd.print(currentStepperPos * 100 / STEPS_270_DEGREES);
      lcd.print("%");
    } else {
      lcd.print("MANUAL ");
      lcd.print(currentStepperPos);
    }
    
    // Update stepper position based on temperature (only in auto mode)
    if (autoMode) {
      updateStepperByTemp(currentTemp);
    }
  }
  
  // Run stepper motor smoothly
  stepper.run();
}