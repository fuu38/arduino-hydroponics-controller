// xkc_y23a_test.ino
// XKC-Y23A 非接触液面センサー(4個同時)の動作確認用スケッチ

// センサーの数を定義
const int NUM_SENSORS = 4;

// 各センサーのOUTピンを接続するデジタルピンの配列 (2, 3, 4, 5番ピンを使用)
// 実際の配線に合わせて変更してください。
const int WATER_SENSOR_PINS[NUM_SENSORS] = {2, 3, 4, 5};

void setup() {
  // シリアル通信の初期化 (ボーレートは115200に設定)
  Serial.begin(115200);
  while (!Serial) {
    ; // シリアルポートの接続待ち (一部のArduinoボード用)
  }
  
  // 各ピンの入力設定をループで行う
  for (int i = 0; i < NUM_SENSORS; i++) {
    // センサーの出力タイプに合わせて INPUT_PULLUP または INPUT を使用
    // 常に0か1のどちらかに固定されてしまう場合は pinMode(WATER_SENSOR_PINS[i], INPUT); を試してください。
    pinMode(WATER_SENSOR_PINS[i], INPUT_PULLUP);
  }
  
  Serial.println("XKC-Y23A x4 Water Level Sensors Test Started.");
  Serial.println("---------------------------------------------");
}

void loop() {
  Serial.print("Readings: ");
  
  // 4つのセンサーの状態を順番に読み取り、横一列に表示する
  for (int i = 0; i < NUM_SENSORS; i++) {
    int sensorState = digitalRead(WATER_SENSOR_PINS[i]);
    
    Serial.print("S");
    Serial.print(i + 1); // センサー番号(1〜4)
    Serial.print(":");
    
    // 値が HIGH[1] の時と LOW[0] の時の表示
    if (sensorState == HIGH) {
      Serial.print("1(HI)  ");
    } else {
      Serial.print("0(LO)  ");
    }
  }
  
  Serial.println(); // 最後に改行する
  
  // 500ミリ秒(0.5秒)ごとに更新
  delay(500);
}
