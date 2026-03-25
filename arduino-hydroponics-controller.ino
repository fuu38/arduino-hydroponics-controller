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
#define DUMMY_MODE 0

const char ssid[] = SECRET_SSID;
const char pass[] = SECRET_PASS;

WiFiServer server(80);
ArduinoLEDMatrix matrix;

// ==========================================
// ハードウェアピン定義
// ==========================================
// 現在はフロートスイッチのみ（ポット設定で定義）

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
#define NUM_POTS 4
Pot pots[NUM_POTS] = {
  { 1, "トマト", 2, 0 },
  { 2, "バジル", 3, 0 },
  { 3, "ポット3", 4, 0 },
  { 4, "ポット4", 5, 0 }
};

// ==========================================
// グローバル状態
// ==========================================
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
    // 水量センサー (XKC-Y23A 非接触液面センサー)
    // テストの結果、水があるときに HIGH になることが分かったため
    // HIGH = 水あり (正常: true) と判定する
    return digitalRead(pots[index].sensorPin) == HIGH;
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
  
  // どのポットが警告対象かを記憶する文字列
  String lowWaterPots = "";
  String exceedPots = "";

  // 1. 各ポットの警告確認
  for (int i = 0; i < NUM_POTS; i++) {
    bool ok = isPotWaterOk(i);
    int minutes = getMinutesSinceChange(i);
    
    // 水不足の場合
    if (!ok) {
      isWaterLow = true;
      if (lowWaterPots.length() > 0) lowWaterPots += ",";
      lowWaterPots += String(pots[i].id);
    }
    
    // 水替え時期の場合
    if (minutes >= 10080) { // 10080分 = 1週間
      isTimeExceeded = true;
      if (exceedPots.length() > 0) exceedPots += ",";
      exceedPots += String(pots[i].id);
    }
  }

  // LEDマトリクスに警告表示
  static unsigned long lastWarningScroll = 0;
  if (isWaterLow || isTimeExceeded) {
    // Webサーバー処理をブロックしすぎないよう、5秒に1回だけスクロールを流す
    if (millis() - lastWarningScroll > 5000) {
      String msg = "  ";
      if (isWaterLow) msg += "WATER LOW (POT " + lowWaterPots + ")  ";
      if (isTimeExceeded) msg += "CHANGE WATER (POT " + exceedPots + ")  ";
      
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

  // 2. NTPの再同期 (1日1回)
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
