#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <Wire.h>
#include <RTClib.h>
#include <LiquidCrystal_I2C.h>
#include <DHT.h>
#include <ArduinoJson.h>

// --- Cấu hình Hardware ---
#define DHT_PIN 32
#define DHT_TYPE DHT11
#define BUZZER 17
#define BTN_MODE 23
#define BTN_UP 26
#define BTN_DOWN 25
#define BTN_SAVE 27 // Nút dừng báo thức & Lưu cài đặt

const char* ssid = "KTX-B-B201";
const char* password = "roomb2011234";
const char* owm_key = "dce0fa9e279f6ea773a80b7559f61028";
const char* city_id = "1581130"; 

RTC_DS3231 rtc;
LiquidCrystal_I2C lcd(0x27, 20, 4);
DHT dht(DHT_PIN, DHT_TYPE);
WebServer server(80);

// --- Biến hệ thống ---
struct Alarm { int h, m; bool on; };
Alarm alarm1 = {0, 0, false};
bool isAlarming = false; // Trạng thái đang kêu chuông
bool isBL = true; 
int menu = 0, sub = 1;
int sH, sM, sD, sMo, sY;
float tW = 0;

// Custom Icons
byte iconBell[8] = {0x4,0xE,0xE,0xE,0x1F,0x0,0x4,0x0};
byte iconTemp[8] = {0x4,0xA,0xA,0xE,0xE,0x1F,0x1F,0xE};
byte iconHum[8]  = {0x4,0x4,0xA,0xA,0x11,0x11,0x11,0xE};

// --- Xử lý Báo thức (Không dùng delay để tránh treo Web) ---
unsigned long prevBuzzerMilis = 0;
int beepCount = 0;
bool buzzerState = false;

void runAlarmLogic() {
  if (!isAlarming) {
    digitalWrite(BUZZER, HIGH); // Tắt buzzer (Active Low)
    return;
  }

  unsigned long currentMillis = millis();
  
  // Logic: 4 tiếng bíp (0.6s kêu - 0.4s nghỉ), sau đó nghỉ 1s
  if (beepCount < 4) {
    if (!buzzerState && (currentMillis - prevBuzzerMilis >= 400)) { // Khoảng nghỉ giữa bíp
      buzzerState = true;
      digitalWrite(BUZZER, LOW); // Kêu
      prevBuzzerMilis = currentMillis;
    } 
    else if (buzzerState && (currentMillis - prevBuzzerMilis >= 600)) { // Độ dài tiếng bíp 0.6s
      buzzerState = false;
      digitalWrite(BUZZER, HIGH); // Nghỉ
      prevBuzzerMilis = currentMillis;
      beepCount++;
    }
  } else {
    // Sau 4 tiếng bíp, nghỉ 1s
    if (currentMillis - prevBuzzerMilis >= 1000) {
      beepCount = 0; // Reset chu kỳ
    }
  }
}

// --- Giao diện Web iOS Minimal ---
const char HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head><meta name="viewport" content="width=device-width,initial-scale=1"><meta charset="UTF-8">
<style>
  body{background:#000;color:#fff;font-family:-apple-system;padding:20px;text-align:center}
  .card{background:#1c1c1e;border-radius:15px;padding:20px;margin-bottom:20px}
  .btn{background:#ff9f0a;color:#000;border:none;padding:15px;border-radius:10px;width:100%;font-weight:bold;font-size:16px}
  input[type=time]{background:#333;color:#fff;border:none;padding:15px;border-radius:10px;width:90%;margin:15px 0;font-size:20px}
</style></head><body>
  <h1>Smart Alarm</h1>
  <div class="card"><h3>Set Alarm Time</h3>
    <input type="time" id="t">
    <button class="btn" onclick="save()">SAVE TO DEVICE</button>
  </div>
  <div class="card"><h3>Backlight</h3>
    <button class="btn" style="background:#333;color:#fff" onclick="fetch('/led?s=1')">ON</button>
    <button class="btn" style="background:#333;color:#fff;margin-top:10px" onclick="fetch('/led?s=0')">OFF</button>
  </div>
<script>
  function save(){
    const v=document.getElementById('t').value.split(':');
    if(v.length<2) return;
    fetch(`/save?h=${v[0]}&m=${v[1]}`).then(()=>alert('Alarm Synced!'));
  }
</script></body></html>
)rawliteral";

void setup() {
  pinMode(BUZZER, OUTPUT); digitalWrite(BUZZER, HIGH);
  pinMode(BTN_MODE, INPUT_PULLUP); pinMode(BTN_UP, INPUT_PULLUP);
  pinMode(BTN_DOWN, INPUT_PULLUP); pinMode(BTN_SAVE, INPUT_PULLUP);
  
  Wire.begin(); lcd.init(); lcd.backlight();
  lcd.createChar(0, iconBell); lcd.createChar(1, iconTemp); lcd.createChar(2, iconHum);
  rtc.begin(); dht.begin();

  // 1. WELCOME (5s)
  lcd.setCursor(6,1); lcd.print("WELCOME");
  lcd.setCursor(4,2); lcd.print("FPT UNIVERSITY");
  delay(5000); 
  for(int i=0; i<20; i++){ for(int j=0; j<4; j++){ lcd.setCursor(i,j); lcd.print(" "); } delay(30); }

  // 2. WiFi Connecting (10s)
  lcd.setCursor(0,0); lcd.print("WiFi Connecting...");
  WiFi.begin(ssid, password);
  unsigned long startW = millis();
  while(WiFi.status() != WL_CONNECTED && millis()-startW < 10000) { delay(500); lcd.print("."); }

  // 3. IP Display (7s)
  lcd.clear(); lcd.setCursor(0,1); lcd.print("IP Address:");
  lcd.setCursor(0,2); lcd.print(WiFi.status()==WL_CONNECTED ? WiFi.localIP().toString() : "Offline");
  delay(7000); lcd.clear();

  server.on("/", [](){ server.send(200, "text/html", FPSTR(HTML)); });
  server.on("/save", [](){
    alarm1.h = server.arg("h").toInt(); 
    alarm1.m = server.arg("m").toInt();
    alarm1.on = true; server.send(200);
  });
  server.on("/led", [](){
    isBL = server.arg("s") == "1";
    isBL ? lcd.backlight() : lcd.noBacklight();
    server.send(200);
  });
  server.begin();
}

void loop() {
  server.handleClient();
  DateTime now = rtc.now();
  runAlarmLogic();

  // Kiểm tra thời điểm báo thức
  if (alarm1.on && now.hour() == alarm1.h && now.minute() == alarm1.m && now.second() == 0) {
    isAlarming = true;
  }

  // Nhấn SAVE để dừng báo thức hoặc lưu menu
  if (digitalRead(BTN_SAVE) == LOW) {
    if (isAlarming) {
      isAlarming = false; // Dừng kêu ngay lập tức
      alarm1.on = false;  // Tắt báo thức cho lần này
    }
    delay(200);
  }

  // MODE: Smart Cursor (Trỏ đúng giờ hiện tại khi vào menu)
  if (digitalRead(BTN_MODE) == LOW) {
    if (menu == 0) {
      menu = 1; 
      sH = now.hour(); sM = now.minute();
      sD = now.day(); sMo = now.month(); sY = now.year();
    } else { menu = 0; }
    lcd.clear(); delay(250);
  }

  if (menu == 0) {
    // DASHBOARD
    lcd.setCursor(0,0);
    if(alarm1.on) { lcd.write(0); lcd.print(" [ON]  "); } else { lcd.print("  [OFF] "); }
    lcd.print(WiFi.status()==WL_CONNECTED ? "\xDB [ON] " : "\xDF [OFF]");
    lcd.print("30C"); // Weather giả lập

    lcd.setCursor(4,1);
    char tB[10]; sprintf(tB, "%02d:%02d:%02d", now.hour(), now.minute(), now.second());
    lcd.print(tB);

    lcd.setCursor(1,2);
    const char* dW[] = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
    lcd.print(dW[now.dayOfTheWeek()]); lcd.print(", ");
    lcd.print(now.day()); lcd.print("/"); lcd.print(now.month()); lcd.print("/"); lcd.print(now.year());

    lcd.setCursor(3,3);
    lcd.write(1); lcd.print(" "); lcd.print((int)dht.readTemperature()); lcd.print("C  ");
    lcd.write(2); lcd.print(" "); lcd.print((int)dht.readHumidity()); lcd.print("%");
  } 
  else {
    // HIỂN THỊ MENU
    lcd.setCursor(0,0); lcd.print("> SET TIME:");
    lcd.setCursor(0,1); lcd.print(sH < 10 ? "0":""); lcd.print(sH);
    lcd.print(":"); lcd.print(sM < 10 ? "0":""); lcd.print(sM);
    // Bạn có thể thêm logic nút UP/DOWN ở đây để chỉnh sH, sM
  }
}