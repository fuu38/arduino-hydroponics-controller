#include <WiFiS3.h>
#include <WiFiUdp.h>
#include <RTC.h>
#include "ArduinoGraphics.h"
#include "Arduino_LED_Matrix.h"
#include <EEPROM.h>

#include "arduino_secrets.h"
#include "web_ui.h"

// ==========================================
// 設定・フラグ
// ==========================================
// 1にするとセンサー不要のテストモードで動作します
#define DUMMY_MODE 1

const char ssid[] = SECRET_SSID;
const char pass[] = SECRET_PASS;

WiFiServer server(80);
ArduinoLEDMatrix matrix;

// ==========================================
// ハードウェアピン定義
// ==========================================
#define RELAY_PIN 8

// ==========================================
// ポット定義
// ==========================================
struct Pot {
  uint8_t id;
  const char* name;
  uint8_t sensorPin;
  unsigned long lastChangeUnix; // EEPROMに保存するUnixタイム
};

// ポットの数と設定
#define NUM_POTS 2
Pot pots[NUM_POTS] = {
  { 1, "トマト", 2, 0 },
  { 2, "バジル", 3, 0 }
};

// ==========================================
// グローバル状態
// ==========================================
bool lightState = false;       // 現在のライトON/OFF
bool autoLightMode = true;     // 自動モードが有効か
unsigned long lastNtpSync = 0; // 最後にNTPで同期した millis

// NTP設定
const char* ntpServer = "pool.ntp.org";
const int timeZone = 9; // JST
WiFiUDP Udp;
unsigned int localPort = 2390; 

// ==========================================
// LEDマトリクス用 フレーム (警告マーク!)
// ==========================================
const uint32_t warningIcon[] = {
  0x1f01f01f,
  0x1f01f00e,
  0x0040E000
};

// ==========================================
// EEPROM 読み書きヘルパー
// ==========================================
void loadPotData() {
  for (int i = 0; i < NUM_POTS; i++) {
    int address = i * sizeof(unsigned long);
    EEPROM.get(address, pots[i].lastChangeUnix);
    // 初期状態等のチェック
    if (pots[i].lastChangeUnix == 0xFFFFFFFF) {
      pots[i].lastChangeUnix = 0;
    }
  }
}

void savePotData(int potIndex) {
  int address = potIndex * sizeof(unsigned long);
  EEPROM.put(address, pots[potIndex].lastChangeUnix);
}

// ==========================================
// NTP・時刻 処理
// ==========================================
void sendNTPpacket(const char * address) {
  byte packetBuffer[48];
  memset(packetBuffer, 0, 48);
  packetBuffer[0] = 0b11100011;   // LI, Version, Mode
  packetBuffer[1] = 0;     // Stratum
  packetBuffer[2] = 6;     // Polling Interval
  packetBuffer[3] = 0xEC;  // Peer Clock Precision
  packetBuffer[12]  = 49;
  packetBuffer[13]  = 0x4E;
  packetBuffer[14]  = 49;
  packetBuffer[15]  = 52;
  Udp.beginPacket(address, 123);
  Udp.write(packetBuffer, 48);
  Udp.endPacket();
}

unsigned long getNTPtime() {
  Udp.begin(localPort);
  sendNTPpacket(ntpServer);
  delay(1000);
  if (Udp.parsePacket()) {
    byte packetBuffer[48];
    Udp.read(packetBuffer, 48);
    unsigned long highWord = word(packetBuffer[40], packetBuffer[41]);
    unsigned long lowWord = word(packetBuffer[42], packetBuffer[43]);
    unsigned long secsSince1900 = highWord << 16 | lowWord;
    const unsigned long seventyYears = 2208988800UL;
    unsigned long epoch = secsSince1900 - seventyYears;
    epoch += (timeZone * 3600); // タイムゾーン補正
    return epoch;
  }
  return 0;
}

void syncTime() {
  unsigned long t = getNTPtime();
  if (t > 0) {
    RTCTime timeToSet(t);
    RTC.setTime(timeToSet);
    lastNtpSync = millis();
    Serial.println("時刻を同期しました。");
  }
}

// ==========================================
// 初期化
// ==========================================
void setup() {
  Serial.begin(115200);
  delay(3000); // シリアルモニタを開くまでの猶予（3秒）
  
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW); // 初期はOFF

  matrix.begin();
  RTC.begin();

  if (!DUMMY_MODE) {
    for (int i = 0; i < NUM_POTS; i++) {
      pinMode(pots[i].sensorPin, INPUT_PULLUP);
    }
  }

  loadPotData();

  // WiFi接続
  Serial.print("WiFiに接続中: ");
  Serial.println(ssid);
  WiFi.begin(ssid, pass);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  
  // DHCPで正常なIPアドレスが割り当てられるまで待機
  while (WiFi.localIP() == IPAddress(0, 0, 0, 0)) {
    delay(500);
    Serial.print("*");
  }

  Serial.println("\nWiFi接続完了");
  Serial.print("IPアドレス: ");
  Serial.println(WiFi.localIP());

  server.begin();
  syncTime();

  // EEPROMのデータが空（0）の場合、現在時刻をセットして計測を自動スタートする
  RTCTime current;
  RTC.getTime(current);
  unsigned long nowUnix = current.getUnixTime();
  for (int i = 0; i < NUM_POTS; i++) {
    if (pots[i].lastChangeUnix == 0 && nowUnix > 0) {
      pots[i].lastChangeUnix = nowUnix;
    }
  }
}

// ==========================================
// 状態更新ロジック (センサー読み取り等)
// ==========================================
bool isPotWaterOk(int index) {
  if (DUMMY_MODE) {
    // ダミーモードでは基本OKとし、時々ランダムでエラーになるか、常にOKにする。
    // ここでは常にOKとして返します（テストしやすくするため）。
    return true; 
  } else {
    // 水量センサー (フロートスイッチ)
    // INPUT_PULLUPなので、スイッチON (水あり=GND接点) で LOW になる想定
    return digitalRead(pots[index].sensorPin) == LOW;
  }
}

int getMinutesSinceChange(int index) {
  RTCTime currentTime;
  RTC.getTime(currentTime);
  unsigned long nowUnix = currentTime.getUnixTime();
  
  if (pots[index].lastChangeUnix == 0 || pots[index].lastChangeUnix > nowUnix) {
    return 0;
  }
  unsigned long diffSeconds = nowUnix - pots[index].lastChangeUnix;
  
  if (DUMMY_MODE) {
    // ダミーモード: 現実の1秒で12分（1時間で1ヶ月相当）進むように調整
    // 約14分放置すると1週間(10080分)の警告が出ます。
    return (int)(diffSeconds * 12);
  }
  
  return (int)(diffSeconds / 60); // 秒から分へ変換
}

void updateLogic() {
  bool isWaterLow = false;
  bool isTimeExceeded = false;

  // 1. 各ポットの警告確認
  for (int i = 0; i < NUM_POTS; i++) {
    bool ok = isPotWaterOk(i);
    int minutes = getMinutesSinceChange(i);
    if (!ok) {
      isWaterLow = true;
    }
    if (minutes >= 10080) { // 10080分 = 1週間
      isTimeExceeded = true;
    }
  }

  // LEDマトリクスに警告表示
  static unsigned long lastWarningScroll = 0;
  if (isWaterLow || isTimeExceeded) {
    // Webサーバー処理をブロックしすぎないよう、5秒に1回だけスクロールを流す
    if (millis() - lastWarningScroll > 5000) {
      String msg = "  ";
      if (isWaterLow) msg += "WATER LOW  ";
      if (isTimeExceeded) msg += "CHANGE WATER  ";
      
      matrix.beginDraw();
      matrix.stroke(0xFFFFFFFF);
      matrix.textScrollSpeed(60); // スクロール速度
      matrix.textFont(Font_4x6);
      matrix.beginText(0, 1, 0xFFFFFF);
      matrix.print(msg);
      matrix.endText(SCROLL_LEFT);
      matrix.endDraw();
      lastWarningScroll = millis();
    }
  } else {
    // 警告なしならクリア
    matrix.clear();
  }

  // 2. ライトの自動制御 (6:00 - 18:00)
  RTCTime currentTime;
  RTC.getTime(currentTime);
  uint32_t currentHour = currentTime.getHour(); // 0-23
  
  bool targetState = (currentHour >= 6 && currentHour < 18);
  
  // ダミーモードの場合は、1分ごとにON/OFFを切り替えてテスト
  if(DUMMY_MODE){
     targetState = (currentTime.getMinutes() % 2 == 0);
  }
  
  static bool prevTargetState = targetState;
  
  // スケジュールが切り替わったタイミング（6時と18時の瞬間）で自動モードに復帰
  if (targetState != prevTargetState) {
    prevTargetState = targetState;
    autoLightMode = true; // 時間が来たら自動復帰
  }

  if (autoLightMode) {
    if (lightState != targetState) {
      lightState = targetState;
      digitalWrite(RELAY_PIN, lightState ? HIGH : LOW);
    }
  }

  // 3. NTPの再同期 (1日1回)
  if (millis() - lastNtpSync > 86400000UL) {
    syncTime();
  }
}

// ==========================================
// API ルーター
// ==========================================

// JSON文字列を作成して返す
void sendStateResponse(WiFiClient& client) {
  client.println("HTTP/1.1 200 OK");
  client.println("Content-Type: application/json");
  client.println("Connection: close");
  client.println();

  RTCTime currentTime;
  RTC.getTime(currentTime);
  char timeStr[10];
  sprintf(timeStr, "%02d:%02d", currentTime.getHour(), currentTime.getMinutes());

  String json = "{";
  json += "\"time\":\"" + String(timeStr) + "\",";
  json += "\"light_on\":" + String(lightState ? "true" : "false") + ",";
  json += "\"light_auto\":" + String(autoLightMode ? "true" : "false") + ",";
  json += "\"pots\":[";

  for (int i = 0; i < NUM_POTS; i++) {
    bool ok = isPotWaterOk(i);
    int minutes = getMinutesSinceChange(i);
    
    json += "{";
    json += "\"id\":" + String(pots[i].id) + ",";
    json += "\"name\":\"" + String(pots[i].name) + "\",";
    json += "\"water_ok\":" + String(ok ? "true" : "false") + ",";
    json += "\"minutes_since_change\":" + String(minutes);
    json += "}";
    if (i < NUM_POTS - 1) json += ",";
  }
  
  json += "]}";
  client.println(json);
}

void loop() {
  updateLogic();

  WiFiClient client = server.available();
  if (client) {
    String req = client.readStringUntil('\r');
    client.readStringUntil('\n'); // skip \n

    // Content-Length などボディを読むための単純なパース
    int contentLength = 0;
    while(client.available() || client.connected()) {
      String line = client.readStringUntil('\n');
      if (line == "\r") break; // ヘッダ終了
      if (line.startsWith("Content-Length:")) {
        contentLength = line.substring(15).toInt();
      }
    }

    // ボディの読み取り
    String body = "";
    if (contentLength > 0) {
      for(int i = 0; i < contentLength; i++){
        body += (char)client.read();
      }
    }

    if (req.indexOf("GET / ") != -1 || req.indexOf("GET /index.html") != -1) {
      client.println("HTTP/1.1 200 OK");
      client.println("Content-Type: text/html");
      client.println("Connection: close");
      client.println();
      client.print(html_page); // web_ui.h から配信

    } else if (req.indexOf("GET /api/state") != -1) {
      sendStateResponse(client);

    } else if (req.indexOf("POST /api/light") != -1) {
      // {"state":true} のような手抜きパース
      if (body.indexOf("true") != -1) {
        lightState = true;
      } else {
        lightState = false;
      }
      autoLightMode = false; // 手動操作されたら自動モード解除
      digitalWrite(RELAY_PIN, lightState ? HIGH : LOW);
      sendStateResponse(client);

    } else if (req.indexOf("POST /api/reset") != -1) {
      // {"id":1}
      int idPos = body.indexOf("\"id\":");
      if (idPos != -1) {
        int idEnd = body.indexOf("}", idPos);
        int targetId = body.substring(idPos + 5, idEnd).toInt();
        for (int i = 0; i < NUM_POTS; i++) {
          if (pots[i].id == targetId) {
            RTCTime currentTime;
            RTC.getTime(currentTime);
            pots[i].lastChangeUnix = currentTime.getUnixTime();
            
            // ダミーモードであっても、次回起動時に備えてEEPに書いておく
            savePotData(i);
            break;
          }
        }
      }
      sendStateResponse(client);

    } else {
      client.println("HTTP/1.1 404 Not Found");
      client.println("Connection: close");
      client.println();
    }
    
    client.stop();
  }
}
