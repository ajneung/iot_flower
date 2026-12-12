/*
 * =========================================================================
 * FLORA CROSSING IoT 3D LAB - ESP32 MQTT Publisher (Arduino IDE C++)
 * =========================================================================
 * อุปกรณ์ที่รองรับ (ต่อสายทั้งหมด 9 เส้น):
 *   1. บอร์ด ESP32 (DevKit V1 / NodeMCU-32S ฯลฯ)
 *   2. เซ็นเซอร์อุณหภูมิ/ความชื้นอากาศ DHT22 หรือ DHT11 -> ขา GPIO 4
 *   3. เซ็นเซอร์ความชื้นในดิน Analog (Capacitive)       -> ขา GPIO 34 (ADC1)
 *   4. เซ็นเซอร์วัดแสง LDR Module (Analog AO)           -> ขา GPIO 35 (ADC1)
 *      (สำคัญ: ใช้ขา ADC1 เช่น 32, 33, 34, 35 เท่านั้น ห้ามใช้ ADC2 เพราะชน Wi-Fi!)
 *
 * ไลบรารีที่ต้องติดตั้งใน Arduino IDE (ติดตั้งเพียง 2 ตัว ไม่ต้องลงไลบรารีเพิ่มสำหรับ LDR):
 *   1. PubSubClient (by Nick O'Leary)
 *   2. DHT sensor library (by Adafruit) + Adafruit Unified Sensor
 *
 * การตั้งค่า MQTT:
 *   - Broker : broker.emqx.io (TCP Port 1883 - ฟรี ไม่ต้องสมัครบัญชี)
 *   - Topic  : /<STUDENT_NAME>/environment
 *   - Format : {"temperature":27.5,"humidity":64.0,"soil_moisture":62,"light":85}
 * =========================================================================
 */

#include <WiFi.h>
#include <PubSubClient.h>
#include <DHT.h>

// =========================================================================
// [ส่วนที่นักเรียนต้องแก้ไข] มีเพียง 3 บรรทัดนี้เท่านั้น!
// =========================================================================
const char* WIFI_SSID     = "YOUR_WIFI_NAME";      // 1) ชื่อ Wi-Fi (ต้องเป็นคลื่น 2.4GHz)
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";  // 2) รหัสผ่าน Wi-Fi
const char* STUDENT_NAME  = "yourname";            // 3) ชื่อภาษาอังกฤษของนักเรียน (ห้ามเว้นวรรค)

// ค่า MQTT Broker (ไม่ต้องแก้ไข)
const char* MQTT_BROKER   = "public.cloud.shiftr.io";
const int   MQTT_PORT     = 1883;

// =========================================================================
// โหมดอ่านค่าเซ็นเซอร์ (false = อ่านจากเซ็นเซอร์จริง, true = จำลองค่าทดสอบ)
// =========================================================================
#define USE_MOCK_DATA false

// =========================================================================
// การตั้งค่าขาเซ็นเซอร์และการคาลิเบรต
// =========================================================================
#define DHT_PIN       4       // ขา DATA ของ DHT22 / DHT11
#define DHT_TYPE      DHT22   // ถ้าใช้เซ็นเซอร์สีฟ้า (DHT11) ให้เปลี่ยนเป็น DHT11
#define SOIL_PIN      34      // ขา AOUT ของเซ็นเซอร์ความชื้นในดิน (ADC1)
#define LDR_PIN       35      // ขา AO ของเซ็นเซอร์วัดแสง LDR Module (ADC1)

// ค่าคาลิเบรตเซ็นเซอร์ความชื้นในดิน (Capacitive: แห้ง = ค่าสูง, เปียก = ค่าต่ำ)
const int SOIL_DRY_VALUE   = 3200;  // 0%
const int SOIL_WET_VALUE   = 1300;  // 100%

// ค่าคาลิเบรตเซ็นเซอร์วัดแสง LDR Module (บอร์ดสีฟ้า LM393 ทั่วไป: มืด = ค่าสูง, สว่าง = ค่าต่ำ)
// *หมายเหตุ: หากใช้โมดูลแบบที่ยิ่งสว่างค่ายิ่งสูง ให้สลับเลข 2 บรรทัดนี้ได้เลยครับ
const int LDR_DARK_VALUE   = 3800;  // 0%   (เอามือปิดมิด -> โหมดกลางคืน/หิ่งห้อย/ดาวตก)
const int LDR_BRIGHT_VALUE = 400;   // 100% (สว่างจ้า / ส่องแฟลชมือถือ -> กลางวันแดดใส)

// ระยะเวลาในการส่งข้อมูลแต่ละครั้ง (มิลลิวินาที)
const unsigned long PUBLISH_INTERVAL_MS = 3000;  // ส่งทุก 3 วินาที (ตอบสนองมือบังแสงได้ทันใจ!)

// =========================================================================
// ตัวแปรระบบ (ไม่ต้องแก้ไข)
// =========================================================================
WiFiClient espClient;
PubSubClient mqttClient(espClient);
DHT dht(DHT_PIN, DHT_TYPE);

String mqttTopic;
unsigned long lastPublishTime = 0;
int mockScenario = 0;         // 0=วนอัตโนมัติ, 1=สดชื่น, 2=แห้ง, 3=แฉะ, 4=ร้อน, 5=กลางคืนมืด
int autoCycleIndex = 0;
unsigned long lastCycleSwitch = 0;

// -------------------------------------------------------------------------
// เชื่อมต่อ Wi-Fi
// -------------------------------------------------------------------------
void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;

  Serial.print("\n[Wi-Fi] กำลังเชื่อมต่อ: ");
  Serial.println(WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  int retry = 0;
  while (WiFi.status() != WL_CONNECTED && retry < 30) {
    delay(500);
    Serial.print(".");
    retry++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n[Wi-Fi] เชื่อมต่อสำเร็จ!");
    Serial.print("[Wi-Fi] IP Address: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\n[Wi-Fi] เชื่อมต่อไม่สำเร็จ! กรุณาตรวจสอบชื่อ/รหัสผ่าน หรือใช้ Wi-Fi 2.4GHz");
  }
}

// -------------------------------------------------------------------------
// เชื่อมต่อ MQTT Broker (EMQX)
// -------------------------------------------------------------------------
void connectMQTT() {
  if (mqttClient.connected()) return;
  if (WiFi.status() != WL_CONNECTED) return;

  String clientId = "ESP32_Flora_";
  clientId += STUDENT_NAME;
  clientId += "_";
  clientId += String(random(0xffff), HEX);

  Serial.print("[MQTT] กำลังเชื่อมต่อไปยัง ");
  Serial.print(MQTT_BROKER);
  Serial.println(" ...");

  if (mqttClient.connect(clientId.c_str(), "public", "public")) {
    Serial.println("[MQTT] เชื่อมต่อ Broker สำเร็จ!");
    Serial.print("[MQTT] พร้อมส่งข้อมูลไปยัง Topic: ");
    Serial.println(mqttTopic);
  } else {
    Serial.print("[MQTT] เชื่อมต่อไม่สำเร็จ, rc=");
    Serial.print(mqttClient.state());
    Serial.println(" (จะลองใหม่ใน 3 วินาที)");
    delay(3000);
  }
}

// -------------------------------------------------------------------------
// อ่านค่า Analog แบบเฉลี่ย 10 ครั้ง แล้วแปลงเป็น 0 - 100%
// -------------------------------------------------------------------------
int readMappedAnalogPercent(int pin, int zeroVal, int hundredVal, int &rawAdcOut) {
  long sum = 0;
  const int samples = 10;
  for (int i = 0; i < samples; i++) {
    sum += analogRead(pin);
    delay(5);
  }
  rawAdcOut = sum / samples;

  int percent = map(rawAdcOut, zeroVal, hundredVal, 0, 100);
  return constrain(percent, 0, 100);
}

// -------------------------------------------------------------------------
// สร้างค่าจำลองสำหรับทดสอบ (กรณีเปิด USE_MOCK_DATA = true)
// -------------------------------------------------------------------------
void getMockSensorValues(float &temp, float &humi, int &soil, int &light) {
  while (Serial.available() > 0) {
    char c = Serial.read();
    if (c >= '0' && c <= '5') {
      mockScenario = c - '0';
      Serial.print("\n[MOCK] เปลี่ยนโหมดเป็น: ");
      if (mockScenario == 0) Serial.println("0 (วนอัตโนมัติทุก 12 วินาที)");
      if (mockScenario == 1) Serial.println("1 (🌸 กลางวัน สดชื่น)");
      if (mockScenario == 2) Serial.println("2 (🥀 ดินแห้ง เหี่ยว)");
      if (mockScenario == 3) Serial.println("3 (⛈️ ดินแฉะ ฝนตก)");
      if (mockScenario == 4) Serial.println("4 (☀️ แดดร้อนจัด)");
      if (mockScenario == 5) Serial.println("5 (🌙 กลางคืน หิ่งห้อย+ดาวตก)");
    }
  }

  int activeState = mockScenario;
  if (activeState == 0) {
    if (millis() - lastCycleSwitch >= 12000) {
      lastCycleSwitch = millis();
      autoCycleIndex = (autoCycleIndex + 1) % 5;
    }
    activeState = autoCycleIndex + 1;
  }

  float jitter = (random(-10, 11)) / 10.0;
  switch (activeState) {
    case 1: // กลางวัน สดชื่น
      temp = 27.0 + jitter * 0.5; humi = 64.0 + jitter;
      soil = constrain(62 + random(-3, 4), 45, 72);
      light = constrain(85 + random(-5, 6), 70, 98);
      break;
    case 2: // ดินแห้ง เหี่ยว
      temp = 31.5 + jitter * 0.5; humi = 40.0 + jitter;
      soil = constrain(20 + random(-4, 5), 5, 32);
      light = constrain(75 + random(-5, 6), 60, 90);
      break;
    case 3: // ดินแฉะ ฝนตก
      temp = 25.0 + jitter * 0.5; humi = 85.0 + jitter;
      soil = constrain(90 + random(-3, 5), 80, 98);
      light = constrain(42 + random(-4, 5), 32, 55);
      break;
    case 4: // ร้อนจัด แดดแรง
      temp = 39.0 + jitter * 0.6; humi = 32.0 + jitter;
      soil = constrain(48 + random(-3, 4), 42, 60);
      light = constrain(96 + random(-2, 4), 90, 100);
      break;
    case 5: // กลางคืนมืด (หิ่งห้อย + ดาวตก!)
    default:
      temp = 24.0 + jitter * 0.4; humi = 70.0 + jitter;
      soil = constrain(60 + random(-3, 4), 45, 70);
      light = constrain(10 + random(-4, 5), 0, 22);
      break;
  }
}

// -------------------------------------------------------------------------
// setup()
// -------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(500);

  Serial.println("\n==================================================");
  Serial.println("   FLORA CROSSING IoT 3D LAB - ESP32 Started!");
  Serial.println("==================================================");

  mqttTopic = "/" + String(STUDENT_NAME) + "/environment";

  #if USE_MOCK_DATA
    Serial.println("[MODE] โหมดจำลองค่า (USE_MOCK_DATA = true)");
    Serial.println("       พิมพ์ 1=สดชื่น, 2=แห้ง, 3=ฝนตก, 4=ร้อน, 5=กลางคืน, 0=วนอัตโนมัติ");
  #else
    Serial.println("[MODE] โหมดอ่านค่าจากเซ็นเซอร์จริง (DHT + Soil + LDR)");
    dht.begin();
    analogReadResolution(12); // ESP32 ADC 12-bit (0 - 4095)
  #endif

  connectWiFi();
  mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
  connectMQTT();
}

// -------------------------------------------------------------------------
// loop()
// -------------------------------------------------------------------------
void loop() {
  if (WiFi.status() != WL_CONNECTED) connectWiFi();
  if (!mqttClient.connected()) connectMQTT();
  mqttClient.loop();

  unsigned long now = millis();
  if (now - lastPublishTime >= PUBLISH_INTERVAL_MS) {
    lastPublishTime = now;

    float temperature = 0.0;
    float humidity = 0.0;
    int soilMoisture = 0;
    int lightLevel = 0;

    #if USE_MOCK_DATA
      getMockSensorValues(temperature, humidity, soilMoisture, lightLevel);
    #else
      humidity = dht.readHumidity();
      temperature = dht.readTemperature();

      if (isnan(humidity) || isnan(temperature)) {
        Serial.println("[SENSOR] อ่านค่า DHT ไม่สำเร็จ! กรุณาตรวจสอบสายไฟขา GPIO 4");
        return;
      }

      int rawSoilAdc = 0;
      int rawLdrAdc  = 0;
      soilMoisture = readMappedAnalogPercent(SOIL_PIN, SOIL_DRY_VALUE, SOIL_WET_VALUE, rawSoilAdc);
      lightLevel   = readMappedAnalogPercent(LDR_PIN,  LDR_DARK_VALUE, LDR_BRIGHT_VALUE, rawLdrAdc);

      Serial.print("[ADC] Soil Raw=");
      Serial.print(rawSoilAdc);
      Serial.print(" ("); Serial.print(soilMoisture); Serial.print("%) | LDR Raw=");
      Serial.print(rawLdrAdc);
      Serial.print(" ("); Serial.print(lightLevel); Serial.println("%)");
    #endif

    // สร้างข้อความ JSON ครบ 4 ค่า (อุณหภูมิ, ความชื้นอากาศ, ความชื้นดิน, แสงสว่าง)
    char payload[160];
    snprintf(
      payload,
      sizeof(payload),
      "{\"temperature\":%.1f,\"humidity\":%.1f,\"soil_moisture\":%d,\"light\":%d}",
      temperature,
      humidity,
      soilMoisture,
      lightLevel
    );

    if (mqttClient.connected()) {
      bool ok = mqttClient.publish(mqttTopic.c_str(), payload);
      Serial.print("[PUBLISH] ");
      Serial.print(mqttTopic);
      Serial.print(" => ");
      Serial.print(payload);
      Serial.println(ok ? "  [OK]" : "  [FAILED]");
    } else {
      Serial.println("[PUBLISH] ข้ามการส่ง (ยังไม่ได้เชื่อมต่อ MQTT)");
    }
  }
}
