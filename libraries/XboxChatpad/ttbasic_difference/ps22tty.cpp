//
// チャットパッドの入力 (XboxChatpad -> TTBASIC TTYコード変換)
// 修正日 2026/12/19:
//   - 不要な tTVscreen.h 依存を撤去（非NTSCビルドへの巻き込み・マクロ衝突解消）
//   - STM32duino 3.1.0 の Serial2 未定義環境 (ENABLE_HWSERIAL2未指定) に自動対応
//   - XboxChatpad 特殊キーコードと mcurses/TTBASIC キーコードの不一致を補正
//

#if defined(__has_include)
  #if __has_include("ttconfig.h")
    #include "ttconfig.h"
  #elif __has_include("../../ttbasic/ttconfig.h")
    #include "../../ttbasic/ttconfig.h"
  #endif
#endif

#if !defined(DISPLAY_DEVICE) || (DISPLAY_DEVICE != 0)

#include <XboxChatpad.h>
#include "ps22tty.h"

namespace {

// TTBASIC / mcurses 側の特殊キー定義（mcurses.h とのマクロ衝突回避のため定数化）
constexpr uint8_t kTtyKeyDelete   = 0x02u; // KEY_DC
constexpr uint8_t kTtyKeyInsert   = 0x05u; // KEY_IC
constexpr uint8_t kTtyKeyPageDown = 0x10u; // KEY_NPAGE
constexpr uint8_t kTtyKeyPageUp   = 0x11u; // KEY_PPAGE

#if defined(ARDUINO_ARCH_STM32) && !defined(HAVE_HWSERIAL2)
// STM32duino公式コア (2.x: HardwareSerial / 3.x: Uart) で ENABLE_HWSERIAL2 未定義時は
// USART2 (PA_3=RX, PA_2=TX) を遅延生成。setupPS2() 未参照時は --gc-sections で完全除去される
static HardwareSerial& getChatpadSerial() {
  using ChatpadUart = decltype(Serial2);
  static ChatpadUart chatpadSerial(PA_3, PA_2);
  return chatpadSerial;
}
#else
static HardwareSerial& getChatpadSerial() {
  return Serial2;
}
#endif

} // namespace

XboxChatpad kb;

void setupPS2(uint8_t kb_type) {
  (void)kb_type;
  // チャットパッドのセットアップ
  kb.begin(getChatpadSerial());
}

void endPS2(void) {
  kb.end();
}

// キー入力文字の取得
uint8_t ps2read(void) {
  keyEvent k = kb.read(); // キー入力情報
  if (!k.code || k.code == KEY_ERROR || !k.BREAK) {
    return 0;
  }

  // XboxChatpad の特殊キーコードを TTBASIC (mcurses) 期待値へマッピング
  switch (k.code) {
    case KEY_DELETE:   return kTtyKeyDelete;
    case KEY_INSERT:   return kTtyKeyInsert;
    case KEY_PAGEDOWN: return kTtyKeyPageDown;
    case KEY_PAGEUP:   return kTtyKeyPageUp;
    default:           return k.code;
  }
}

#endif // !defined(DISPLAY_DEVICE) || (DISPLAY_DEVICE != 0)
