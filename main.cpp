#include <Arduino.h>
#include <ESP_Mail_Client.h>
#include <FS.h>
#include <LiquidCrystal_I2C.h>
#include <SPIFFS.h>
#include <WebServer.h>
#include <WiFi.h>
#include <time.h>

// -------- Wi-Fi and email settings --------
const char *WIFI_SSID = "simon";
const char *WIFI_PASSWORD = "SIMON1234";
const char *FALLBACK_AP_NAME = "SmartTank-Pro";
const char *FALLBACK_AP_PASSWORD = "12345678";

const bool EMAIL_ENABLED = true;
const char *SMTP_HOST = "smtp.gmail.com";
const int SMTP_PORT = 465;
const char EMAIL_SENDER[] = "rustusjunior@gmail.com";
const char EMAIL_PASSWORD[] = "erue dlxm jpqc pnba";
const char EMAIL_RECIPIENT[] = "rustusjunior@gmail.com";
const char *SMTP_LOGIN_EMAIL = EMAIL_SENDER;
const char *SMTP_APP_PASSWORD = EMAIL_PASSWORD;
const char *EMAIL_FROM = EMAIL_SENDER;
const char *EMAIL_TO = EMAIL_RECIPIENT;

// -------- Hardware pins: change these to your wiring --------
// LCD I2C pinout: VCC -> 5V, GND -> GND, SDA -> ESP32 SDA, SCL -> ESP32 SCL.
// Common ESP32 wiring uses SDA GPIO21 and SCL GPIO22; check your ESP32-S3 board labels.
const int TANK_TRIG_PIN = 4;
const int TANK_ECHO_PIN = 5;
const int POND_TRIG_PIN = 6;
const int POND_ECHO_PIN = 7;
const int RELAY_PIN = 8;
const int LOW_POND_LED_PIN = 9;

// Many relay modules are active LOW. Change to false if your relay turns on with HIGH.
const bool RELAY_ACTIVE_LOW = true;

// -------- Sensor calibration in centimeters --------
// FULL distance is the sensor reading when water is near the top.
// EMPTY distance is the sensor reading when the tank/pond is empty.
const float TANK_FULL_CM = 8.0;
const float TANK_EMPTY_CM = 90.0;
const float POND_FULL_CM = 10.0;
const float POND_EMPTY_CM = 160.0;

// -------- Control thresholds --------
const float TANK_START_FILL_PERCENT = 80.0;
const float TANK_STOP_FILL_PERCENT = 95.0;
const float POND_MINIMUM_PERCENT = 20.0;
const uint8_t SENSOR_SAMPLE_COUNT = 5;

WebServer server(80);
LiquidCrystal_I2C lcd(0x27, 20, 4);
SMTPSession smtp;

float tankLevel = 0.0;
float pondLevel = 0.0;
bool pumpOn = false;
bool lastPumpOn = false;
bool lastLowPond = false;
uint32_t monthlyPumpStarts = 0;
String lastActivity = "--";
String historyRows[12];
uint8_t historyCount = 0;

const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>Smart Tank Pro</title>
  <style>
    :root {
      --bg: #f3f6f8;
      --panel: #ffffff;
      --ink: #20242a;
      --muted: #68707b;
      --line: #e7ebef;
      --blue: #0877ff;
      --cyan: #00bfe8;
      --green: #25b45b;
      --red: #e24455;
      --amber: #f2a51a;
    }
    * { box-sizing: border-box; }
    body {
      margin: 0;
      background: var(--bg);
      color: var(--ink);
      font-family: Arial, Helvetica, sans-serif;
    }
    main { width: min(1120px, calc(100% - 28px)); margin: 0 auto; padding: 24px 0 32px; }
    header { display: flex; justify-content: space-between; align-items: flex-start; gap: 16px; margin-bottom: 22px; }
    h1 { margin: 0; font-size: clamp(28px, 5vw, 38px); letter-spacing: 0; }
    h1 span { color: var(--blue); }
    .topline { display: flex; align-items: center; gap: 8px; flex-wrap: wrap; margin-top: 4px; font-size: 13px; font-weight: 700; }
    .dot { width: 10px; height: 10px; border-radius: 50%; background: var(--red); display: inline-block; }
    .dot.live { background: var(--green); }
    .dot.blink { animation: blink 1s linear infinite; }
    @keyframes blink { 50% { opacity: .15; } }
    button, a.button {
      border: 1px solid var(--blue);
      border-radius: 999px;
      background: transparent;
      color: var(--blue);
      font-weight: 700;
      font-size: 12px;
      padding: 6px 12px;
      text-decoration: none;
      cursor: pointer;
      display: inline-flex;
      align-items: center;
      min-height: 30px;
    }
    button.active { background: var(--blue); color: white; }
    #clock { font-size: 18px; font-weight: 800; white-space: nowrap; padding-top: 22px; }
    .grid { display: grid; grid-template-columns: 1fr 1fr; gap: 16px; }
    .tank-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 16px; }
    .card {
      background: var(--panel);
      border: 1px solid transparent;
      border-radius: 8px;
      box-shadow: 0 14px 40px rgba(23, 32, 42, .06);
    }
    .tank-card { padding: 22px; text-align: center; min-height: 330px; display: grid; align-content: center; }
    .tank-card.filling { animation: glowFill 1.8s ease-in-out infinite; }
    .tank-card.alarm { animation: glowAlarm 1.3s ease-in-out infinite; }
    @keyframes glowFill { 50% { border-color: var(--cyan); box-shadow: 0 0 26px rgba(0, 191, 232, .28); } }
    @keyframes glowAlarm { 50% { border-color: var(--red); box-shadow: 0 0 26px rgba(226, 68, 85, .28); } }
    .tank-visual {
      width: 128px;
      height: 190px;
      border: 4px solid var(--line);
      border-radius: 8px 8px 18px 18px;
      margin: 0 auto 18px;
      position: relative;
      overflow: hidden;
      background: #fbfcfd;
    }
    .water {
      position: absolute;
      left: 0;
      bottom: 0;
      width: 100%;
      height: 0%;
      background: linear-gradient(180deg, #56d8ff 0%, #0877ff 85%);
      transition: height .45s ease;
    }
    .water::before {
      content: "";
      position: absolute;
      left: -50%;
      top: -10px;
      width: 200%;
      height: 24px;
      background: radial-gradient(ellipse at center, rgba(255,255,255,.75) 0 35%, transparent 37%);
      background-size: 42px 20px;
      animation: wave 2.2s linear infinite;
    }
    @keyframes wave { to { transform: translateX(42px); } }
    .percent { font-size: 34px; font-weight: 800; }
    .label { color: var(--muted); font-size: 13px; font-weight: 800; text-transform: uppercase; }
    .side { display: grid; gap: 16px; }
    .status-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 16px; }
    .status-card { padding: 18px; min-height: 96px; display: flex; gap: 14px; align-items: center; }
    .icon { width: 42px; height: 42px; border-radius: 8px; background: #eef6ff; color: var(--blue); display: grid; place-items: center; font-size: 24px; font-weight: 800; }
    .status-card.alarm .icon { background: #fff0f2; color: var(--red); }
    .status-card.run .icon { background: #ecfff4; color: var(--green); animation: spin 1.8s linear infinite; }
    @keyframes spin { to { transform: rotate(360deg); } }
    .value { margin-top: 4px; font-size: 22px; font-weight: 800; }
    .wide { padding: 22px; display: flex; justify-content: space-between; align-items: center; gap: 18px; min-height: 96px; }
    .log { margin-top: 16px; padding: 20px; }
    .log-head { display: flex; justify-content: space-between; align-items: center; gap: 12px; margin-bottom: 14px; }
    .badge { border: 1px solid var(--line); border-radius: 999px; padding: 6px 10px; font-size: 12px; font-weight: 800; color: var(--muted); background: #fafbfc; }
    table { width: 100%; border-collapse: collapse; font-size: 14px; overflow: hidden; border-radius: 8px; }
    th, td { padding: 11px 14px; border-bottom: 1px solid var(--line); text-align: left; }
    th { background: #f9fafb; font-size: 12px; color: var(--muted); }
    tr:last-child td { border-bottom: 0; }
    @media (max-width: 860px) {
      .grid, .tank-grid, .status-grid { grid-template-columns: 1fr; }
      header { align-items: flex-start; }
      .wide { align-items: flex-start; flex-direction: column; }
    }
  </style>
</head>
<body>
<main>
  <header>
    <div>
      <h1>SmartTank <span>Pro</span></h1>
      <div class="topline">
        <span id="conn-dot" class="dot blink"></span><span id="conn-text">Syncing...</span>
        <button id="voice" onclick="toggleVoice()">ENABLE VOICE</button>
        <a class="button" href="/download">DOWNLOAD MONTH LOG</a>
      </div>
    </div>
    <div id="clock">--:--:--</div>
  </header>

  <section class="grid">
    <div class="tank-grid">
      <article id="tank-card" class="card tank-card">
        <div class="tank-visual"><div id="tank-water" class="water"></div></div>
        <div class="percent"><span id="tank-level">0</span>%</div>
        <div class="label">Storage Tank</div>
      </article>
      <article id="pond-card" class="card tank-card">
        <div class="tank-visual"><div id="pond-water" class="water"></div></div>
        <div class="percent"><span id="pond-level">0</span>%</div>
        <div class="label">Pond / Well Source</div>
      </article>
    </div>

    <div class="side">
      <div class="status-grid">
        <article id="system-card" class="card status-card">
          <div class="icon">~</div>
          <div><div class="label">Tank Status</div><div id="tank-status" class="value">--</div></div>
        </article>
        <article id="pump-card" class="card status-card">
          <div class="icon">P</div>
          <div><div class="label">Pump Relay</div><div id="pump-status" class="value">--</div></div>
        </article>
        <article id="source-card" class="card status-card">
          <div class="icon">!</div>
          <div><div class="label">Source Status</div><div id="source-status" class="value">--</div></div>
        </article>
        <article id="alarm-card" class="card status-card">
          <div class="icon">L</div>
          <div><div class="label">Low Water LED</div><div id="led-status" class="value">--</div></div>
        </article>
      </div>
      <article class="card wide">
        <div><div class="label">Monthly Pump Starts</div><div id="monthly" class="percent">0</div></div>
        <div><div class="label">Last Activity</div><div id="last" class="value">--</div></div>
      </article>
    </div>
  </section>

  <section class="card log">
    <div class="log-head">
      <strong>Live Hardware Log</strong>
      <span class="badge">Auto-refreshing</span>
    </div>
    <table>
      <thead><tr><th>Timestamp</th><th>Action</th></tr></thead>
      <tbody id="history"></tbody>
    </table>
  </section>
</main>

<script>
let lastPhrase = "";
let voiceEnabled = false;

function toggleVoice() {
  voiceEnabled = !voiceEnabled;
  const b = document.getElementById("voice");
  b.textContent = voiceEnabled ? "DISABLE VOICE" : "ENABLE VOICE";
  b.classList.toggle("active", voiceEnabled);
  speak("Voice status enabled.");
}

function speak(text) {
  if (!voiceEnabled || !("speechSynthesis" in window)) return;
  speechSynthesis.cancel();
  speechSynthesis.speak(new SpeechSynthesisUtterance(text));
}

function pct(value) {
  return Number(value || 0).toFixed(1);
}

function setCard(id, activeClass, enabled) {
  document.getElementById(id).classList.toggle(activeClass, enabled);
}

function renderHistory(history) {
  const body = document.getElementById("history");
  body.innerHTML = "";
  history.forEach(row => {
    body.insertAdjacentHTML("beforeend", `<tr><td>${row.ts}</td><td>${row.action}</td></tr>`);
  });
}

async function update() {
  try {
    const response = await fetch("/data");
    const d = await response.json();
    document.getElementById("tank-level").textContent = pct(d.tankLevel);
    document.getElementById("pond-level").textContent = pct(d.pondLevel);
    document.getElementById("tank-water").style.height = d.tankLevel + "%";
    document.getElementById("pond-water").style.height = d.pondLevel + "%";
    document.getElementById("tank-status").textContent = d.tankStatus;
    document.getElementById("pump-status").textContent = d.pump;
    document.getElementById("source-status").textContent = d.sourceStatus;
    document.getElementById("led-status").textContent = d.lowPondLed ? "ON" : "OFF";
    document.getElementById("monthly").textContent = d.monthly;
    document.getElementById("last").textContent = d.last;
    document.getElementById("clock").textContent = d.controllerTime || "--:--:--";
    setCard("tank-card", "filling", d.pump === "ON");
    setCard("pond-card", "alarm", d.lowPondLed);
    setCard("pump-card", "run", d.pump === "ON");
    setCard("source-card", "alarm", d.lowPondLed);
    setCard("alarm-card", "alarm", d.lowPondLed);
    renderHistory(d.history || []);
    document.getElementById("conn-dot").className = "dot live";
    document.getElementById("conn-text").textContent = "Live";
    const phrase = d.pump === "ON" ? "Pump on. Tank is filling." : d.lowPondLed ? "Source water is below twenty percent. Pump locked." : d.tankStatus;
    if (phrase !== lastPhrase) { speak(phrase); lastPhrase = phrase; }
  } catch (e) {
    document.getElementById("conn-dot").className = "dot blink";
    document.getElementById("conn-text").textContent = "Reconnecting...";
  }
}

setInterval(update, 800);
update();
</script>
</body>
</html>
)rawliteral";

float clampPercent(float value) {
  if (value < 0.0) return 0.0;
  if (value > 100.0) return 100.0;
  return value;
}

String nowText() {
  struct tm timeinfo;
  if (getLocalTime(&timeinfo, 50)) {
    char buffer[24];
    strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &timeinfo);
    return String(buffer);
  }
  String uptime = String(millis() / 1000);
  uptime += "s";
  return uptime;
}

bool timeReady() {
  struct tm timeinfo;
  return getLocalTime(&timeinfo, 50);
}

String controllerClockText() {
  struct tm timeinfo;
  if (getLocalTime(&timeinfo, 50)) {
    char buffer[16];
    strftime(buffer, sizeof(buffer), "%H:%M:%S", &timeinfo);
    return String(buffer);
  }

  String uptime = "UP ";
  uptime += String(millis() / 1000);
  uptime += "s";
  return uptime;
}

String logPath() {
  struct tm timeinfo;
  if (getLocalTime(&timeinfo, 50)) {
    char buffer[24];
    strftime(buffer, sizeof(buffer), "/log_%Y_%m.csv", &timeinfo);
    return String(buffer);
  }
  return "/log_boot.csv";
}

void addHistory(const String &action) {
  const String ts = nowText();
  lastActivity = ts;
  String row = "{\"ts\":\"";
  row += ts;
  row += "\",\"action\":\"";
  row += action;
  row += "\"}";

  const uint8_t lastIndex = historyCount < 11 ? historyCount : 11;
  for (int i = lastIndex; i > 0; --i) {
    historyRows[i] = historyRows[i - 1];
  }
  historyRows[0] = row;
  if (historyCount < 12) historyCount++;

  File file = SPIFFS.open(logPath(), FILE_APPEND);
  if (file) {
    if (file.size() == 0) {
      file.println("timestamp,action,tank_percent,pond_percent,pump");
    }
    file.print(ts);
    file.print(',');
    file.print(action);
    file.print(',');
    file.print(tankLevel, 1);
    file.print(',');
    file.print(pondLevel, 1);
    file.print(',');
    file.println(pumpOn ? "ON" : "OFF");
    file.close();
  }
}

void sendEmail(const String &subject, const String &body) {
  if (!EMAIL_ENABLED || WiFi.status() != WL_CONNECTED) return;

  ESP_Mail_Session session;
  session.server.host_name = SMTP_HOST;
  session.server.port = SMTP_PORT;
  session.login.email = SMTP_LOGIN_EMAIL;
  session.login.password = SMTP_APP_PASSWORD;
  session.login.user_domain = "";

  SMTP_Message message;
  message.sender.name = "SmartTank Pro";
  message.sender.email = EMAIL_FROM;
  message.subject = subject;
  message.addRecipient("Owner", EMAIL_TO);
  message.text.content = body;
  message.text.charSet = "utf-8";
  message.text.transfer_encoding = Content_Transfer_Encoding::enc_7bit;

  smtp.debug(0);
  if (smtp.connect(&session)) {
    MailClient.sendMail(&smtp, &message);
    smtp.closeSession();
  }
}

float readSingleDistanceCm(int trigPin, int echoPin) {
  digitalWrite(trigPin, LOW);
  delayMicroseconds(3);
  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);

  const unsigned long duration = pulseIn(echoPin, HIGH, 30000);
  if (duration == 0) return NAN;
  return duration / 58.0;
}

float readDistanceCm(int trigPin, int echoPin) {
  float samples[SENSOR_SAMPLE_COUNT];
  uint8_t validCount = 0;

  for (uint8_t i = 0; i < SENSOR_SAMPLE_COUNT; i++) {
    const float distance = readSingleDistanceCm(trigPin, echoPin);
    if (!isnan(distance) && distance > 1.0 && distance < 450.0) {
      samples[validCount] = distance;
      validCount++;
    }
    delay(20);
  }

  if (validCount == 0) return NAN;

  for (uint8_t i = 0; i < validCount - 1; i++) {
    for (uint8_t j = i + 1; j < validCount; j++) {
      if (samples[j] < samples[i]) {
        const float tmp = samples[i];
        samples[i] = samples[j];
        samples[j] = tmp;
      }
    }
  }

  return samples[validCount / 2];
}

float distanceToPercent(float distance, float fullCm, float emptyCm, float previous) {
  if (isnan(distance)) return previous;
  const float percent = (emptyCm - distance) * 100.0 / (emptyCm - fullCm);
  const float clamped = clampPercent(percent);
  return (previous * 0.65) + (clamped * 0.35);
}

void setPump(bool enabled) {
  pumpOn = enabled;
  digitalWrite(RELAY_PIN, RELAY_ACTIVE_LOW ? !enabled : enabled);
}

String tankStatus() {
  if (pumpOn) return "FILLING";
  if (tankLevel >= TANK_STOP_FILL_PERCENT) return "FULL";
  if (tankLevel <= TANK_START_FILL_PERCENT) return "READY";
  return "STANDBY";
}

String sourceStatus() {
  if (pondLevel <= POND_MINIMUM_PERCENT) return "LOW WATER";
  return "WATER OK";
}

void updateControl() {
  const bool lowPond = pondLevel <= POND_MINIMUM_PERCENT;

  if (pumpOn && (tankLevel >= TANK_STOP_FILL_PERCENT || lowPond)) {
    setPump(false);
  } else if (!pumpOn && tankLevel <= TANK_START_FILL_PERCENT && !lowPond) {
    setPump(true);
  }

  digitalWrite(LOW_POND_LED_PIN, lowPond ? HIGH : LOW);

  if (pumpOn != lastPumpOn) {
    if (pumpOn) {
      monthlyPumpStarts++;
      addHistory("Pump ON: tank filling from pond/well");
      sendEmail("SmartTank pump started", "Pump started because the storage tank needs water.");
    } else {
      addHistory(lowPond ? "Pump OFF: source below 20%" : "Pump OFF: tank full");
      sendEmail("SmartTank pump stopped", lowPond ? "Pump stopped because source water is below 20%." : "Pump stopped because the tank is full.");
    }
    lastPumpOn = pumpOn;
  }

  if (lowPond != lastLowPond) {
    addHistory(lowPond ? "Alert: pond/well dropped to 20% or below" : "Pond/well recovered above 20%");
    if (lowPond) sendEmail("SmartTank low source water", "Pond/well water is at or below 20%. Auto filling is locked.");
    lastLowPond = lowPond;
  }
}

void updateLcd() {
  static unsigned long lastLcd = 0;
  if (millis() - lastLcd < 1000) return;
  lastLcd = millis();

  char line[21];
  lcd.clear();
  snprintf(line, sizeof(line), "Tank:%5.1f%% %s", tankLevel, pumpOn ? "FILL" : tankStatus().c_str());
  lcd.setCursor(0, 0);
  lcd.print(line);
  snprintf(line, sizeof(line), "Pond:%5.1f%% %s", pondLevel, sourceStatus().c_str());
  lcd.setCursor(0, 1);
  lcd.print(line);
  snprintf(line, sizeof(line), "Pump:%-3s Relay:%s", pumpOn ? "ON" : "OFF", pumpOn ? "ON" : "OFF");
  lcd.setCursor(0, 2);
  lcd.print(line);
  snprintf(line, sizeof(line), "Time:%s S:%lu", controllerClockText().c_str(), static_cast<unsigned long>(monthlyPumpStarts));
  lcd.setCursor(0, 3);
  lcd.print(line);
}

void printLcdLine(uint8_t row, const String &text) {
  lcd.setCursor(0, row);
  lcd.print("                    ");
  lcd.setCursor(0, row);
  lcd.print(text.substring(0, 20));
}

String dataJson() {
  String json = "{";
  json += "\"tankLevel\":";
  json += String(tankLevel, 1);
  json += ",";
  json += "\"pondLevel\":";
  json += String(pondLevel, 1);
  json += ",";
  json += "\"tankStatus\":\"";
  json += tankStatus();
  json += "\",";
  json += "\"sourceStatus\":\"";
  json += sourceStatus();
  json += "\",";
  json += "\"pump\":\"";
  if (pumpOn) {
    json += "ON";
  } else {
    json += "OFF";
  }
  json += "\",";
  json += "\"lowPondLed\":";
  if (pondLevel <= POND_MINIMUM_PERCENT) {
    json += "true";
  } else {
    json += "false";
  }
  json += ",";
  json += "\"monthly\":";
  json += String(monthlyPumpStarts);
  json += ",";
  json += "\"last\":\"";
  json += lastActivity;
  json += "\",";
  json += "\"controllerTime\":\"";
  json += controllerClockText();
  json += "\",";
  json += "\"timeReady\":";
  if (timeReady()) {
    json += "true";
  } else {
    json += "false";
  }
  json += ",";
  json += "\"history\":[";
  for (uint8_t i = 0; i < historyCount; i++) {
    if (i) json += ",";
    json += historyRows[i];
  }
  json += "]}";
  return json;
}

void handleDownload() {
  const String path = logPath();
  if (!SPIFFS.exists(path)) {
    server.send(404, "text/plain", "No monthly log file yet.");
    return;
  }
  File file = SPIFFS.open(path, FILE_READ);
  server.sendHeader("Content-Disposition", "attachment; filename=\"smarttank_month_log.csv\"");
  server.streamFile(file, "text/csv");
  file.close();
}

void setupWebServer() {
  server.on("/", HTTP_GET, []() {
    server.send_P(200, "text/html", INDEX_HTML);
  });
  server.on("/data", HTTP_GET, []() {
    server.send(200, "application/json", dataJson());
  });
  server.on("/download", HTTP_GET, handleDownload);
  server.begin();
}

void setup() {
  Serial.begin(115200);

  pinMode(TANK_TRIG_PIN, OUTPUT);
  pinMode(TANK_ECHO_PIN, INPUT);
  pinMode(POND_TRIG_PIN, OUTPUT);
  pinMode(POND_ECHO_PIN, INPUT);
  pinMode(RELAY_PIN, OUTPUT);
  pinMode(LOW_POND_LED_PIN, OUTPUT);
  setPump(false);
  digitalWrite(LOW_POND_LED_PIN, LOW);

  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("SmartTank Pro");
  lcd.setCursor(0, 1);
  lcd.print("Starting...");

  SPIFFS.begin(true);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  printLcdLine(2, "WiFi connecting");

  unsigned long wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - wifiStart < 15000) {
    delay(250);
    Serial.print(".");
  }

  if (WiFi.status() == WL_CONNECTED) {
    configTime(3 * 3600, 0, "pool.ntp.org", "time.nist.gov");
    struct tm timeinfo;
    getLocalTime(&timeinfo, 5000);
    String ipLine = "IP:";
    ipLine += WiFi.localIP().toString();
    printLcdLine(2, ipLine);
    Serial.println();
    Serial.print("SmartTank IP: ");
    Serial.println(WiFi.localIP());
  } else {
    WiFi.mode(WIFI_AP);
    WiFi.softAP(FALLBACK_AP_NAME, FALLBACK_AP_PASSWORD);
    String apLine = "AP:";
    apLine += WiFi.softAPIP().toString();
    printLcdLine(2, apLine);
    Serial.println();
    Serial.print("Fallback AP IP: ");
    Serial.println(WiFi.softAPIP());
  }

  setupWebServer();
  addHistory("Controller started");
}

void loop() {
  static unsigned long lastSensorRead = 0;

  server.handleClient();

  if (millis() - lastSensorRead >= 1000) {
    lastSensorRead = millis();
    tankLevel = distanceToPercent(readDistanceCm(TANK_TRIG_PIN, TANK_ECHO_PIN), TANK_FULL_CM, TANK_EMPTY_CM, tankLevel);
    pondLevel = distanceToPercent(readDistanceCm(POND_TRIG_PIN, POND_ECHO_PIN), POND_FULL_CM, POND_EMPTY_CM, pondLevel);
    updateControl();
    updateLcd();
  }
}
