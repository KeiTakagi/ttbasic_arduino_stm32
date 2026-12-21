//
// ファイル: XboxChatpad_dump.ino
// 概    要: Xbox Chatpad 受信パケットのダンプ・再送間隔計測スケッチ
//           キーを押しっぱなしにしたとき、同一内容の状態パケット (B4 C5 ...) が
//           どの間隔で再送されるかを計測し、CHATPAD_REPEAT_TIMEOUT の設定値を決めるために使用する。
// 作 成 日: 2026/12/19
//
// 使い方
//   1. Xbox Chatpad を Serial2 (PA2=TX, PA3=RX) に接続して書き込む
//   2. シリアルモニタ (115200bps) を開き、任意のキーを数秒間押しっぱなしにする
//   3. 出力の "dt=" (前回の B4 パケットからの経過ms) を確認する
//      ・押下中に同一内容のパケットが繰り返し表示される → 再送あり
//        CHATPAD_REPEAT_TIMEOUT を最大 dt の 2～3 倍程度に設定できる
//      ・押下時と離鍵時にしか表示されない → 再送なし (CHATPAD_REPEAT_TIMEOUT は 0 のまま)
//

#include <Arduino.h>

// 初期化コマンド / 監視コマンド (XboxChatpad.cpp と同一)
static const uint8_t kInitMessage[]      = { 0x87, 0x02, 0x8C, 0x1F, 0xCC };
static const uint8_t kKeepAwakeMessage[] = { 0x87, 0x02, 0x8C, 0x1B, 0xD0 };

static uint8_t  pkt[8];
static uint8_t  pktLen = 0;
static uint32_t lastPktMs = 0;
static uint32_t lastPingMs = 0;

// 16進2桁表示
static void printHex2(uint8_t v) {
  if (v < 0x10u) {
    Serial.print('0');
  }
  Serial.print(v, HEX);
}

// 1パケット (8バイト) を時刻・前回からの経過時間付きで表示
static void printPacket(uint32_t now) {
  Serial.print(now);
  Serial.print("ms dt=");
  Serial.print(now - lastPktMs);
  Serial.print("ms : ");
  uint8_t sum = 0;
  for (uint8_t i = 0; i < 8u; ++i) {
    printHex2(pkt[i]);
    Serial.print(' ');
    sum = static_cast<uint8_t>(sum + pkt[i]);
  }
  // 下位8bit総和が0なら正常
  Serial.println(sum == 0u ? "[OK]" : "[SUM NG]");
  lastPktMs = now;
}

void setup() {
  Serial.begin(115200);
#if defined(__STM32F1__) && !defined(ARDUINO_ARCH_STM32)
  for (uint8_t i = 0; i < 30 && !Serial.isConnected(); ++i) delay(100);
#else
  for (uint8_t i = 0; i < 30 && !Serial; ++i) delay(100);
#endif
  Serial.println("XboxChatpad packet dump:");

  Serial2.begin(19200);
  delay(500);
  for (uint8_t i = 0; i < 3u; ++i) {
    Serial2.write(kInitMessage, sizeof(kInitMessage));
    delay(30);
  }
  lastPingMs = millis();
  lastPktMs = lastPingMs;
}

void loop() {
  const uint32_t now = millis();

  // 1秒ごとに監視コマンドを送信 (スリープ抑止)
  if (now - lastPingMs >= 1000UL) {
    Serial2.write(kKeepAwakeMessage, sizeof(kKeepAwakeMessage));
    lastPingMs = now;
  }

  while (Serial2.available() > 0) {
    const int b = Serial2.read();
    if (b < 0) {
      break;
    }
    const uint8_t ub = static_cast<uint8_t>(b);
    if (pktLen == 0u) {
      if (ub == 0xB4u) {
        pkt[pktLen++] = ub;
      } else {
        // 状態パケット以外 (0xA5 応答等) はそのまま表示
        Serial.print("  other: ");
        printHex2(ub);
        Serial.println();
      }
      continue;
    }
    if ((pktLen == 1u) && (ub != 0xC5u)) {
      pktLen = (ub == 0xB4u) ? 1u : 0u;
      continue;
    }
    pkt[pktLen++] = ub;
    if (pktLen >= 8u) {
      printPacket(millis());
      pktLen = 0;
    }
  }
}
