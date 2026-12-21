//
// ファイル: XboxChatpad.cpp
// 概    要: Arduino STM32 Xbox Chatpad Clone ライブラリ用
// このソースコードは次のソースコードを参考に作成しました
//   たま吉さん      https://github.com/Tamakichi/ArduinoSTM32_PS2Keyboard
//   Cliff L. Biffle http://cliffle.com/project/chatpad
// 作 成 者: Kei Takagi
// 作 成 日: 2017/08/28
//
//

// 2017/09/16 修正: 全体的な見直し、受信バケットの異常処理等追加 By Kei Takagi
// 2017/10/28 修正: By Kei Takagi
//            タイマ割り込みを使った監視、矢印キー、キー出力タイミング
// 2017/10/29 修正: By Kei Takagi
//            ・キーリピート、キークリック時点での表示の廃止：
//              理が重いと受信バケットを取り逃がすため、キーを離したタイミングがとれない
//              テスト機以外の構成でキーを押したときのチャタリングが起きやすい
//            ・日本語表記のチャットパット対応対応
// 2017/10/31 修正: SD使用時にフリーズ回避のためタイマ割り込の方法をオーバーフローへ変更 By Kei Takagi
// 2018/09/17 修正: 豊四季Tiny Basic 0.86対応 By Kei Takagi
// 2026/12/18 修正: 脆弱性対策・ステートフル同期パーサ・同時キーイベントキュー・高速化・ISR安全化
// 2026/12/19 修正: キーリピート機能を追加
//            ・短押しは従来どおり離鍵時に出力 (チャタリング耐性を維持)
//            ・長押し時のみ millis() 基準でリピートイベント (BREAK=1, REPEAT=1) を生成
//            ・リピート後の離鍵イベントは抑止して二重入力を防止
//            ・チェックサム異常 (受信取りこぼしの兆候) 検出時はリピートを一時停止し暴走を防止
//

#include "XboxChatpad.h"
#include <limits.h>
#include <string.h>

namespace {

// パケットプロトコル定数
static const uint8_t kPacketHeader0 = 0xB4u;
static const uint8_t kPacketHeader1 = 0xC5u;
// (0xB4 + 0xC5) & 0xFF = 0x79 (チェックサム計算の事前畳み込み定数)
static const uint8_t kHeaderChecksumBase = static_cast<uint8_t>(kPacketHeader0 + kPacketHeader1);
static const uint8_t kPacketSize = 8u;

// 1回のread()で処理する最大バイト数 (連続ノイズによるDoS/長時間ブロック防止)
static const uint8_t kMaxReadBytesPerCall = 64u;
// 再初期化時にRXバッファから破棄する最大バイト数
static const uint16_t kMaxDrainBytes = 128u;
// キーボード文字変換テーブル (翻訳単位内へ集約しヘッダ重複と警告を排除)
#if defined(JAPAN_KEY) && (JAPAN_KEY == 1)
// Normal, Shift  , Green, Orange , People
static const uint8_t AsciiTable[] PROGMEM = {
  '7', '\'', 0 ,  0 ,  0 ,      /* 11 Key7 */
  '6', '&',  0 ,  0 ,  0 ,      /* 12 Key6 */
  '5', '%',  0 ,  0 ,  0 ,      /* 13 Key5 */
  '4', '$',  0 ,  0 ,  0 ,      /* 14 Key4 */
  '3', '#',  0 ,  0 ,  0 ,      /* 15 Key3 */
  '2', '"',  0 ,  0 ,  0 ,      /* 16 Key2 */
  '1', '!',  0 ,  0 ,  0 ,      /* 17 Key1 */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 18 Unused */

  'u', 'U', '(', '+',  0 ,      /* 21 KeyU */
  'y', 'Y', '&','\'',  0 ,      /* 22 KeyY */
  't', 'T', '%', '|',  0 ,      /* 23 KeyT */
  'r', 'R', '$',  0 ,  0 ,      /* 24 KeyR */
  'e', 'E', '#',  0 , KEY_ESC,  /* 25 KeyE */
  'w', 'W', '"','\'',  0 ,      /* 26 KeyW */
  'q', 'Q', '_', '@',  0 ,      /* 27 KeyQ */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 28 Unused */

  'j', 'J','\\', '{',  0 ,      /* 31 KeyJ */
  'h', 'H', ']', '>',  0 ,      /* 32 KeyH */
  'g', 'G', '[', '<',  0 ,      /* 33 KeyG */
  'f', 'F','\\', '.',  0 ,      /* 34 KeyF */
  'd', 'D',  0 ,  0 ,  0 ,      /* 35 KeyD */
  's', 'S',  0 ,  0 ,  0 ,      /* 36 KeyS */
  'a', 'A',  0 ,  0 ,  0 ,      /* 37 KeyA */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 38 Unused */

  'n', 'N','\'',  0 ,  0 ,      /* 41 KeyN */
  'b', 'B', '?',  0 ,  0 ,      /* 42 KeyB */
  'v', 'V', '!',  0 ,  0 ,      /* 43 KeyV */
  'c', 'C', KEY_ESC,  0 ,  0 ,  /* 44 KeyC */
  'x', 'X',  0 ,  0 ,  0 ,      /* 45 KeyX */
  'z', 'Z',  0 ,  0 ,  0 ,      /* 46 KeyZ */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 47 Unused */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 48 Unused */

  KEY_LEFTARROW,  0 , KEY_DOWNARROW,  0 ,  0 , /* 51 KeyLeft */
  'm', 'M', '.', ',',  0 ,      /* 52 KeyM */
  '.',  0 ,  0 ,  0 ,  0 ,      /* 53 Keyカタ */
  ' ', ' ', ' ', ' ',  0 ,      /* 54 KeySpace  */
  KEY_BACKSPACE, KEY_DELETE,  0 ,  0 ,  0 , /* 55 Backspace */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 56 Unused */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 57 Unused */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 58 Unused */

   0 ,  0 ,  0 ,  0 ,  0 ,      /* 61 Unused */
  ',',  0 ,  0 ,  0 ,  0 ,      /* 62 Key漢字 */
  KEY_ENTER, 0 ,  0 ,  0 ,  0 , /* 63 KeyEnter */
  'p', 'P', '-', '=',  0 ,      /* 64 KeyP */
  '0',  0 ,  0 ,  0 ,  0 ,      /* 65 Key0 */
  '9', ')',  0 ,  0 ,  0 ,      /* 66 Key9 */
  '8', '(',  0 ,  0 ,  0 ,      /* 67 Key8 */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 68 Unused */

  KEY_RIGHTARROW,  0 , KEY_UPARROW,  0 ,  0 , /* 71 KeyRight */
  'l', 'L', ':', ';', KEY_CTRLL,/* 72 KeyL */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 73 Unused */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 74 Unused */
  'o', 'O', '^', '~',  0 ,      /* 75 KeyO */
  'i', 'I', ')', '*',  0 ,      /* 76 KeyI */
  'k', 'K', '/', '}', KEY_KANA, /* 77 KeyK */
   0 ,  0 ,  0 ,  0 ,  0        /* 78 Unused */
};
#else
// Normal, Shift  , Green, Orange , People
static const uint8_t AsciiTable[] PROGMEM = {
  '7', '\'', 0 ,  0 ,  0 ,      /* 11 Key7 */
  '6', '&',  0 ,  0 ,  0 ,      /* 12 Key6 */
  '5', '%',  0 ,  0 ,  0 ,      /* 13 Key5 */
  '4', '$',  0 ,  0 ,  0 ,      /* 14 Key4 */
  '3', '#',  0 ,  0 ,  0 ,      /* 15 Key3 */
  '2', '"',  0 ,  0 ,  0 ,      /* 16 Key2 */
  '1', '!',  0 ,  0 ,  0 ,      /* 17 Key1 */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 18 Unused */

  'u', 'U', '&',  0 ,  0 ,      /* 21 KeyU */
  'y', 'Y', '`',  0 ,  0 ,      /* 22 KeyY */
  't', 'T', '%',  0 ,  0 ,      /* 23 KeyT */
  'r', 'R', '#', '$',  0 ,      /* 24 KeyR */
  'e', 'E',  0 ,  0 , KEY_ESC,  /* 25 KeyE */
  'w', 'W', '@',  0 ,  0 ,      /* 26 KeyW */
  'q', 'Q', '!',  0 ,  0 ,      /* 27 KeyQ */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 28 Unused */

  'j', 'J', '\'', '"',  0 ,     /* 31 KeyJ */
  'h', 'H', '/', '\\',  0 ,     /* 32 KeyH */
  'g', 'G',  0 ,  0 ,  0 ,      /* 33 KeyG */
  'f', 'F', '}', '?',  0 ,      /* 34 KeyF */
  'd', 'D', '{',  0 ,  0 ,      /* 35 KeyD */
  's', 'S',  0 ,  0 ,  0 ,      /* 36 KeyS */
  'a', 'A', '~',  0 ,  0 ,      /* 37 KeyA */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 38 Unused */

  'n', 'N', '<',  0 ,  0 ,      /* 41 KeyN */
  'b', 'B', '|', '+',  0 ,      /* 42 KeyB */
  'v', 'V', '-', '_',  0 ,      /* 43 KeyV */
  'c', 'C', KEY_ESC,  0 ,  0 ,  /* 44 KeyC */
  'x', 'X',  0 ,  0 ,  0 ,      /* 45 KeyX */
  'z', 'Z', '`',  0 ,  0 ,      /* 46 KeyZ */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 47 Unused */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 48 Unused */

  KEY_RIGHTARROW,  0 , KEY_UPARROW,  0 ,  0 , /* 51 KeyRight */
  'm', 'M', '>',  0 ,  0 ,      /* 52 KeyM */
  '.', '.', '?',  0 ,  0 ,      /* 53 KeyPeriod */
  ' ', ' ', ' ', ' ',  0 ,      /* 54 KeySpace  */
  KEY_LEFTARROW,  0 , KEY_DOWNARROW,  0 ,  0 , /* 55 KeyLeft */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 56 Unused */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 57 Unused */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 58 Unused */

   0 ,  0 ,  0 ,  0 ,  0 ,      /* 61 Unused */
  ',', ',', ':', ';',  0 ,      /* 62 KeyComma */
  KEY_ENTER, 0 ,  0 ,  0 ,  0 , /* 63 KeyEnter */
  'p', 'P', ')', '=',  0 ,      /* 64 KeyP */
  '0',  0 ,  0 ,  0 ,  0 ,      /* 65 Key0 */
  '9', ')',  0 ,  0 ,  0 ,      /* 66 Key9 */
  '8', '(',  0 ,  0 ,  0 ,      /* 67 Key8 */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 68 Unused */

  KEY_BACKSPACE, KEY_DELETE,  0 ,  0 ,  0 , /* 71 KeyBackspace */
  'l', 'L', ']',  0 , KEY_CTRLL,/* 72 KeyL */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 73 Unused */
   0 ,  0 ,  0 ,  0 ,  0 ,      /* 74 Unused */
  'o', 'O', '(',  0 ,  0 ,      /* 75 KeyO */
  'i', 'I', '*',  0 ,  0 ,      /* 76 KeyI */
  'k', 'K', '[',  0 , KEY_KANA, /* 77 KeyK */
   0 ,  0 ,  0 ,  0 ,  0        /* 78 Unused */
};
#endif

#if defined(__cplusplus) && (__cplusplus >= 201103L)
static_assert((sizeof(AsciiTable) % 5u) == 0u, "AsciiTable size must be a multiple of 5");
#endif

// キーボード文字テーブルの列数・エントリ数
static const uint8_t kTableCols = 5u;
static const uint16_t kTableEntries = static_cast<uint16_t>(sizeof(AsciiTable) / kTableCols);

// 修飾ビット下位4bit (bit0:Shift, bit1:Green/Ctrl, bit2:Orange/Alt, bit3:People/GUI)
// -> AsciiTable列オフセット変換LUT (分岐ゼロ)
// 優先順位: SHIFT(1) > CTRL/Green(2) > ALT/Orange(3) > GUI/People(4) > Normal(0)
static const uint8_t kModOffsetLut[16] PROGMEM = {
  0, 1, 2, 1, 3, 1, 2, 1, 4, 1, 2, 1, 3, 1, 2, 1
};

// Xbox Chatpad 初期化コマンド
static const uint8_t kInitMessage[] = { 0x87, 0x02, 0x8C, 0x1F, 0xCC };
// Xbox Chatpad 監視コマンド (スリープ抑止)
static const uint8_t kKeepAwakeMessage[] = { 0x87, 0x02, 0x8C, 0x1B, 0xD0 };

// 16bit生の値から keyEvent を型安全に構築 (リトルエンディアンではUBなしで1命令へ最適化)
static inline keyEvent makeKeyEventFromRaw(uint16_t raw) {
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
  #if defined(__cplusplus) && (__cplusplus >= 202002L)
    return __builtin_bit_cast(keyEvent, raw);
  #else
    keyEvent evt;
    memcpy(&evt, &raw, sizeof(evt));
    return evt;
  #endif
#else
  keyEvent evt = {};
  evt.code  = static_cast<uint8_t>(raw & 0xFFu);
  evt.BREAK = static_cast<uint8_t>((raw >> 8) & 0x01u);
  evt.KEY   = static_cast<uint8_t>((raw >> 9) & 0x01u);
  evt.SHIFT = static_cast<uint8_t>((raw >> 10) & 0x01u);
  evt.CTRL  = static_cast<uint8_t>((raw >> 11) & 0x01u);
  evt.ALT   = static_cast<uint8_t>((raw >> 12) & 0x01u);
  evt.GUI   = static_cast<uint8_t>((raw >> 13) & 0x01u);
  evt.REPEAT = static_cast<uint8_t>((raw >> 14) & 0x01u);
  return evt;
#endif
}

// 入力なしイベントの生成
static inline keyEvent makeNoneEvent() {
  return makeKeyEventFromRaw(KEY_CODE);
}

// エラーイベントの生成
static inline keyEvent makeErrorEvent() {
  return makeKeyEventFromRaw(KEY_ERROR);
}

// スキャンコード妥当性検証 (0x11..0x18, 0x21..0x28, ..., 0x71..0x78 のみ許可)
// 下位ニブル・上位ビットのマスク落ちによる不正マッピングを完全に防止する
// adj < 0x70 かつ (adj & 0x08) == 0 なら entry は数学的に 0..55 の範囲に収まる
static inline bool isValidScanCode(uint8_t sc) {
  const uint8_t adj = static_cast<uint8_t>(sc - 0x11u);
  if ((adj >= 0x70u) || ((adj & 0x08u) != 0u)) {
    return false;
  }
  if (kTableEntries < 56u) {
    const uint16_t entry = static_cast<uint16_t>(((adj & 0x70u) >> 1) | (adj & 0x07u));
    return entry < kTableEntries;
  }
  return true;
}

// 検証済みスキャンコードから keyEvent を高速デコード
static inline keyEvent decodeValidKeyEvent(uint8_t sc, uint8_t modifiers, uint8_t isBreak) {
  const uint8_t adj = static_cast<uint8_t>(sc - 0x11u);
  const uint16_t entry = static_cast<uint16_t>(((adj & 0x70u) >> 1) | (adj & 0x07u));
  const uint8_t modOffset = pgm_read_byte_near(kModOffsetLut + (modifiers & 0x0Fu));
  // entry * 5 + modOffset をシフトと加算で算出 (乗算回避)
  const uint16_t tableIndex = static_cast<uint16_t>((entry << 2) + entry + modOffset);
  const uint8_t ascii = pgm_read_byte_near(AsciiTable + tableIndex);

  // 表示可能ASCII (0x20..0x7E) なら KEY=0、それ以外は KEY=1
  const uint16_t keyFlag =
      (static_cast<uint8_t>(ascii - 0x20u) <= static_cast<uint8_t>(0x7Eu - 0x20u)) ? 0u : KEY_CODE;
  const uint16_t raw = static_cast<uint16_t>(
      static_cast<uint16_t>(ascii) |
      (isBreak ? BREAK_CODE : 0u) |
      keyFlag |
      (static_cast<uint16_t>(modifiers & 0x0Fu) << 10));
  return makeKeyEventFromRaw(raw);
}

#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
// リピート状態フラグ
static const uint8_t kRptFired  = 0x01u; // リピート出力済み
static const uint8_t kRptPaused = 0x02u; // 一時停止中 (押下継続の再確認待ち)

// リピート対象コードの判定 (表示可能ASCII・BS・DEL・矢印のみ。Enter/ESC/制御コードは対象外)
static inline bool isRepeatableCode(uint8_t code) {
  if (static_cast<uint8_t>(code - 0x20u) <= static_cast<uint8_t>(0x7Eu - 0x20u)) {
    return true;
  }
  switch (code) {
    case KEY_BACKSPACE:
    case KEY_DELETE:
    case KEY_RIGHTARROW:
    case KEY_LEFTARROW:
    case KEY_UPARROW:
    case KEY_DOWNARROW:
      return true;
    default:
      return false;
  }
}
#endif

// availableForWrite() を持つコアでは送信バッファ空きを確認してノンブロッキング送信する
// (ISR内でのTXバッファ満杯によるデッドロックを防止)
template <typename T>
static inline auto tryWriteNonBlocking(T *serial, const uint8_t *data, size_t len, int)
    -> decltype(serial->availableForWrite(), bool()) {
  if (serial->availableForWrite() >= static_cast<int>(len)) {
    serial->write(data, len);
    return true;
  }
  return false;
}

// availableForWrite() を持たない古いコア向けフォールバック
template <typename T>
static inline bool tryWriteNonBlocking(T *serial, const uint8_t *data, size_t len, ...) {
  serial->write(data, len);
  return true;
}

#if XBOXCHATPAD_TIMER_BACKEND != 0
// タイマー割り込みの所有インスタンス (ISRから安全に参照するためvolatile)
static XboxChatpad *volatile s_timerOwner = nullptr;
#endif

#if XBOXCHATPAD_TIMER_BACKEND == 1
// STMicroelectronics公式コア (STM32duino) 用 HardwareTimer
#ifndef XBOXCHATPAD_TIMER_INSTANCE
  #if defined(TIM3)
    #define XBOXCHATPAD_TIMER_INSTANCE TIM3
  #elif defined(TIM2)
    #define XBOXCHATPAD_TIMER_INSTANCE TIM2
  #else
    #define XBOXCHATPAD_TIMER_INSTANCE TIM1
  #endif
#endif

// 引数なしコンストラクタを使用し、動的確保と静的初期化順序問題を回避
static HardwareTimer s_chatpadTimer;
static bool s_timerSetupDone = false;

static void timerStopAndDetach() {
  if (s_timerSetupDone) {
    s_chatpadTimer.pause();
    s_chatpadTimer.detachInterrupt();
  }
}

static void timerStart() {
  if (!s_timerSetupDone) {
    s_chatpadTimer.setup(XBOXCHATPAD_TIMER_INSTANCE);
    s_timerSetupDone = true;
  }
  s_chatpadTimer.pause();
  s_chatpadTimer.detachInterrupt();
  s_chatpadTimer.setOverflow(RATE, MICROSEC_FORMAT);
  s_chatpadTimer.setCount(0);
  // 割り込み無効状態でレジスタ反映し、不要な即時発火を防止
  s_chatpadTimer.refresh();
  s_chatpadTimer.attachInterrupt(handler_getup);
  s_chatpadTimer.resume();
}

#elif XBOXCHATPAD_TIMER_BACKEND == 2
// Roger Clark Arduino_STM32 (libmaple) 用 Timer3
static void timerStopAndDetach() {
  Timer3.pause();
  Timer3.detachInterrupt(TIMER_UPDATE_INTERRUPT);
}

static void timerStart() {
  Timer3.pause();
  Timer3.detachInterrupt(TIMER_UPDATE_INTERRUPT);

  // システムクロックから10kHz(100us/tick)用のプリスケーラを算出 (72MHz時は7200)
#ifdef F_CPU
  uint32_t prescaler = static_cast<uint32_t>(F_CPU) / 10000UL;
#else
  uint32_t prescaler = 7200UL;
#endif
  if (prescaler == 0UL) {
    prescaler = 1UL;
  } else if (prescaler > 65535UL) {
    prescaler = 65535UL;
  }

  uint32_t overflow = static_cast<uint32_t>(RATE) / 100UL;
  if (overflow == 0UL) {
    overflow = 1UL;
  } else if (overflow > 65535UL) {
    overflow = 65535UL;
  }

  Timer3.setPrescaleFactor(static_cast<uint16_t>(prescaler));
  Timer3.setOverflow(static_cast<uint16_t>(overflow));
  Timer3.setCount(0);
  Timer3.refresh();
  Timer3.attachInterrupt(TIMER_UPDATE_INTERRUPT, handler_getup);
  Timer3.resume();
}
#endif

} // namespace

#if !defined(__cplusplus) || (__cplusplus < 201103L)
// コンストラクタ (C++11未満向けフォールバック)
XboxChatpad::XboxChatpad()
    : _serial(nullptr),
#if XBOXCHATPAD_TIMER_BACKEND == 0
      _last_ping(0),
#endif
      _last_rx_ms(0),
#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
      _rpt_next_ms(0),
      _rpt_rx_ms(0),
#endif
      _evt_queue(),
      _buffer(),
      _buf_len(0),
      _last_key0(0),
      _last_key1(0),
      _last_mod0(0),
      _last_mod1(0),
      _evt_count(0),
      _got_rx(0)
#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
      , _rpt_key(0),
      _rpt_mod(0),
      _rpt_flags(0),
      _rpt_mute()
#endif
#if XBOXCHATPAD_TIMER_BACKEND != 0
      , _keepalive_pending(0)
#endif
#if defined(DEBUG) && (DEBUG == 1)
      , _toggle(0)
#endif
{
}
#endif

// 内部状態の安全な初期化
void XboxChatpad::resetState() {
  _buf_len   = 0;
  _last_key0 = 0;
  _last_key1 = 0;
  _last_mod0 = 0;
  _last_mod1 = 0;
  _evt_count = 0;
  _last_rx_ms = 0;
  _got_rx    = 0;
#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
  _rpt_next_ms = 0;
  _rpt_rx_ms   = 0;
  _rpt_key     = 0;
  _rpt_mod     = 0;
  _rpt_flags   = 0;
  _rpt_mute[0] = 0;
  _rpt_mute[1] = 0;
#endif
#if XBOXCHATPAD_TIMER_BACKEND != 0
  _keepalive_pending = 0;
#endif
}

#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
// リピートイベントの生成判定
// 引数
//   out : 生成したイベントの格納先
// 戻り値
//   true: リピートイベントを生成した false: 生成なし
bool XboxChatpad::pollRepeat(keyEvent &out) {
  if ((_rpt_key == 0u) || ((_rpt_flags & kRptPaused) != 0u)) {
    return false;
  }
  const uint32_t now = millis();
#if (CHATPAD_REPEAT_TIMEOUT) > 0
  // 正常パケットが途絶えた場合は離鍵取りこぼしの可能性があるため一時停止
  if (static_cast<uint32_t>(now - _rpt_rx_ms) > static_cast<uint32_t>(CHATPAD_REPEAT_TIMEOUT)) {
    _rpt_flags = static_cast<uint8_t>(_rpt_flags | kRptPaused);
    return false;
  }
#endif
  // millis() のラップアラウンドを考慮した時刻比較
  if (static_cast<int32_t>(now - _rpt_next_ms) < 0) {
    return false;
  }

  out = decodeValidKeyEvent(_rpt_key, _rpt_mod, 1u);
  out.REPEAT = 1u;

  if ((_rpt_flags & kRptFired) == 0u) {
    // 初回リピート: 以後このキーの離鍵イベントは抑止する
    _rpt_flags = static_cast<uint8_t>(_rpt_flags | kRptFired);
    if ((_rpt_mute[0] != _rpt_key) && (_rpt_mute[1] != _rpt_key)) {
      if (_rpt_mute[0] == 0u) {
        _rpt_mute[0] = _rpt_key;
      } else {
        _rpt_mute[1] = _rpt_key;
      }
    }
  }
  // 呼び出し間隔が空いても溜め撃ちせず、現在時刻から次回時刻を設定
  _rpt_next_ms = now + static_cast<uint32_t>(CHATPAD_REPEAT_RATE);
  return true;
}
#endif

// 初期化コマンドシーケンスの送信
void XboxChatpad::sendInitSequence(HardwareSerial *serial) {
  // Xbox Chatpad clone (TYX-517PCB1 VER2.5 等) は初期化伝文を複数回送信する必要がある
  for (uint8_t i = 0; i < 3u; ++i) {
    serial->write(kInitMessage, sizeof(kInitMessage));
    delay(30);
  }
}

// 監視コマンド送信 (必ずメインループコンテキストから単一ライターで実行)
// 未初期化状態または一定時間(3秒)無応答の場合は kInitMessage を再送して自動復帰させる
void XboxChatpad::sendKeepAwake(HardwareSerial *serial) {
  if (!serial) {
    return;
  }
  const uint32_t now = millis();
  const bool needInit = (!_got_rx) || (static_cast<uint32_t>(now - _last_rx_ms) >= 3000UL);
  const uint8_t *msg = needInit ? kInitMessage : kKeepAwakeMessage;
  const size_t msgLen = needInit ? sizeof(kInitMessage) : sizeof(kKeepAwakeMessage);
  if (tryWriteNonBlocking(serial, msg, msgLen, 0)) {
#if XBOXCHATPAD_TIMER_BACKEND != 0
    _keepalive_pending = 0u;
#endif
  }
}

//
// 利用開始(初期化)
// 引数
//   serial    : シリアルポート参照
// 戻り値
//  0:正常終了 0以外: 異常終了
uint8_t XboxChatpad::begin(HardwareSerial &serial) {
  // 既存のタイマー割り込みがあれば先に停止し、初期化中の送信競合を完全に防ぐ
#if XBOXCHATPAD_TIMER_BACKEND != 0
  timerStopAndDetach();
  s_timerOwner = this;
#endif

  resetState();

#if defined(DEBUG) && (DEBUG == 1)
  pinMode(LED_PIN, OUTPUT);
  _toggle = 0;
#endif

  _serial = &serial;

  // 電源投入後500ms以上待って InitMessage (87 02 8C 1F CC) を送信する
  // チャットパッドクローンの場合、キーボードが使用できるまで電源ONから約2～5秒必要
  serial.begin(19200);
  delay(STARTWAIT);
  sendInitSequence(&serial);

#if XBOXCHATPAD_TIMER_BACKEND != 0
  // 初期化送信が完了してからタイマー割り込みを開始 (単一ライター保証)
  timerStart();
#else
  _last_ping = millis();
#endif

  return 0;
}

// 利用終了
// 引数
//  なし
// 戻り値
//  なし
void XboxChatpad::end() {
  HardwareSerial *const serial = _serial;
  if (!serial) {
    return;
  }

  // 必ず先にタイマー割り込みを停止・デタッチし、ISRからのUse-After-Endを防止
#if XBOXCHATPAD_TIMER_BACKEND != 0
  if (s_timerOwner == this) {
    timerStopAndDetach();
    s_timerOwner = nullptr;
  }
#endif

  _serial = nullptr;
  resetState();
  serial->end();
}

// キーボード初期化 (begin()後の再初期化にも対応し、既存のシリアル接続を維持する)
// 引数
//  なし
// 戻り値
//  0:正常終了、 0以外:異常終了
uint8_t XboxChatpad::init() {
  HardwareSerial *const serial = _serial;

#if XBOXCHATPAD_TIMER_BACKEND != 0
  if (s_timerOwner == this) {
    timerStopAndDetach();
  }
#endif

  resetState();

#if defined(DEBUG) && (DEBUG == 1)
  pinMode(LED_PIN, OUTPUT);
  _toggle = 0;
#endif

  if (serial) {
    // 既存のゴミ受信データを上限付きで破棄してから再初期化コマンドを送信
    uint16_t drained = 0;
    while ((serial->available() > 0) && (drained < kMaxDrainBytes)) {
      (void)serial->read();
      ++drained;
    }
    sendInitSequence(serial);

#if XBOXCHATPAD_TIMER_BACKEND != 0
    s_timerOwner = this;
    timerStart();
#else
    _last_ping = millis();
#endif
  }

  return 0;
}

// シリアルポートまたは内部キューに未読データがあるかを返す
// 戻り値 未読データ/イベント数
int XboxChatpad::available(void) {
  int ret = static_cast<int>(_evt_count);
  HardwareSerial *const serial = _serial;
  if (serial) {
    const int serialAvail = serial->available();
    if (serialAvail > 0) {
      if (serialAvail > (INT_MAX - ret)) {
        return INT_MAX;
      }
      ret += serialAvail;
    }
  }
  return ret;
}

// 入力キー情報の取得
// 仕様
//  ・入力したキーに対応するASCIIコード文字またはキーコードと付随する情報を返す
//    - エラーまたは入力なしの場合、下位8ビットに以下の値を設定する
//      0x00で入力なし、0xFFでエラー
// 戻り値: 入力情報 (keyEvent)
keyEvent XboxChatpad::read() {
  HardwareSerial *const serial = _serial;
  if (!serial) {
    return makeErrorEvent();
  }

  // 保留中の監視コマンドまたはポーリング監視を実行
#if XBOXCHATPAD_TIMER_BACKEND == 0
  GetUp();
#else
  if (_keepalive_pending) {
    GetUp();
  }
#endif

  // 高速パス: 同時押し/同時離しで蓄積済みのイベントがあればI/Oなしで即返却
  if (_evt_count > 0u) {
    const keyEvent out = _evt_queue[0];
    _evt_queue[0] = _evt_queue[1];
    _evt_queue[1] = _evt_queue[2];
    --_evt_count;
    return out;
  }

  // 最軽量アイドルファストパス: 受信途中のデータも到着データもリピート対象キーもなければ即復帰
#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
  if ((_buf_len == 0u) && (_rpt_key == 0u) && (serial->available() <= 0)) {
    return makeNoneEvent();
  }
#else
  if ((_buf_len == 0u) && (serial->available() <= 0)) {
    return makeNoneEvent();
  }
#endif

  // ステートフル同期パーサ:
  // peek()の重複呼び出しを廃し、1バイト単位で 0xB4 0xC5 ヘッダへ高速同期する
  uint8_t processed = 0u;
  bool frameError = false;
#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
  // チェックサム異常 (受信バッファ溢れ等によるバイト欠落の兆候) を検出したか
  bool corrupted = false;
#endif

  while (processed < kMaxReadBytesPerCall) {
    if (_buf_len < kPacketSize) {
      const int avail = serial->available();
      if (avail <= 0) {
        break;
      }

      if (_buf_len == 0u) {
        // 先頭バイト 0xB4 を検出するまで不要バイト (0xA5ステータス等) を高速スキップ
        const int b = serial->read();
        if (b < 0) {
          break;
        }
        ++processed;
        const uint8_t ub = static_cast<uint8_t>(b);
        if (ub == kPacketHeader0) {
          _buffer[0] = kPacketHeader0;
          _buf_len = 1u;
        } else if (ub == 0xA5u) {
          // Chatpad生存ステータスレポート受信を記録
          _got_rx = 1u;
          _last_rx_ms = millis();
        }
        continue;
      }

      if (_buf_len == 1u) {
        // 2バイト目が 0xC5 か即座に検証 (8バイト待たずに不正ヘッダを破棄)
        const int b = serial->read();
        if (b < 0) {
          break;
        }
        ++processed;
        const uint8_t ub = static_cast<uint8_t>(b);
        if (ub == kPacketHeader1) {
          _buffer[1] = kPacketHeader1;
          _buf_len = 2u;
        } else if (ub == kPacketHeader0) {
          // 連続する 0xB4 0xB4 0xC5 に対応
          _buffer[0] = kPacketHeader0;
          _buf_len = 1u;
        } else {
          _buf_len = 0u;
          frameError = true;
        }
        continue;
      }

      // 残りバイト (2..7) を到着済みかつ予算内の分だけノンブロッキング読み込み
      const uint8_t need = static_cast<uint8_t>(kPacketSize - _buf_len);
      const uint8_t budget = static_cast<uint8_t>(kMaxReadBytesPerCall - processed);
      uint8_t toRead = (avail < static_cast<int>(need)) ? static_cast<uint8_t>(avail) : need;
      if (toRead > budget) {
        toRead = budget;
      }
      for (uint8_t i = 0u; i < toRead; ++i) {
        const int b = serial->read();
        if (b < 0) {
          break;
        }
        _buffer[_buf_len++] = static_cast<uint8_t>(b);
        ++processed;
      }
      if (_buf_len < kPacketSize) {
        break;
      }
    }

    // 8バイト揃ったパケットのチェックサム検証
    // 0..7バイトの総和下位8bit == 0 (0xB4+0xC5 = 0x79 として事前畳み込み)
    const uint8_t sum = static_cast<uint8_t>(
        kHeaderChecksumBase +
        _buffer[2] + _buffer[3] + _buffer[4] +
        _buffer[5] + _buffer[6] + _buffer[7]);

    if (sum != 0u) {
      // チェックサム不一致: バッファ内 [2..7] に埋め込まれた真の 0xB4 0xC5 先頭を探索して保護
      frameError = true;
#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
      corrupted = true;
#endif
      uint8_t nextLen = 0u;
      for (uint8_t j = 2u; j < kPacketSize; ++j) {
        if (_buffer[j] == kPacketHeader0) {
          if ((j + 1u < kPacketSize) && (_buffer[j + 1u] != kPacketHeader1)) {
            continue;
          }
          nextLen = static_cast<uint8_t>(kPacketSize - j);
          for (uint8_t k = 0u; k < nextLen; ++k) {
            _buffer[k] = _buffer[j + k];
          }
          break;
        }
      }
      _buf_len = nextLen;
      continue;
    }

    // 正常フレーム確定: バッファ消費＆生存応答時刻を更新
    _buf_len = 0u;
    _got_rx = 1u;
    _last_rx_ms = millis();

    const uint8_t modifiers = _buffer[3];
    const uint8_t key0      = _buffer[4];
    const uint8_t key1      = _buffer[5];

    // スキャンコードの厳密検証 (不正コードで _last_key0/_last_key1 を汚染させない)
    if ((key0 != 0u && !isValidScanCode(key0)) ||
        (key1 != 0u && !isValidScanCode(key1))) {
#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
      // 異常データ受信時は押下状態が信頼できないためリピートを一時停止
      if (_rpt_key != 0u) {
        _rpt_flags = static_cast<uint8_t>(_rpt_flags | kRptPaused);
      }
#endif
      return makeErrorEvent();
    }

#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
    const uint32_t rxNow = millis();
    _rpt_rx_ms = rxNow;
    if (_rpt_key != 0u) {
      if ((_rpt_key == key0) || (_rpt_key == key1)) {
        // 正常パケットで押下継続を確認できたため一時停止を解除
        if ((_rpt_flags & kRptPaused) != 0u) {
          _rpt_flags = static_cast<uint8_t>(_rpt_flags & ~kRptPaused);
          if ((_rpt_flags & kRptFired) != 0u) {
            _rpt_next_ms = rxNow + static_cast<uint32_t>(CHATPAD_REPEAT_RATE);
          }
        }
      } else {
        // リピート対象キーが離された
        _rpt_key   = 0u;
        _rpt_flags = 0u;
      }
    }
#endif

    const uint8_t prev0 = _last_key0;
    const uint8_t prev1 = _last_key1;
    const uint8_t prevMod0 = _last_mod0;
    const uint8_t prevMod1 = _last_mod1;

    // 継続押下中のキーは押下時点の修飾ビットを維持し、新規押下キーは現在の修飾ビットを記録する
    uint8_t nextMod0 = 0u;
    if (key0 != 0u) {
      if (key0 == prev0) {
        nextMod0 = prevMod0;
      } else if (key0 == prev1) {
        nextMod0 = prevMod1;
      } else {
        nextMod0 = modifiers;
      }
    }
    uint8_t nextMod1 = 0u;
    if (key1 != 0u) {
      if (key1 == prev1) {
        nextMod1 = prevMod1;
      } else if (key1 == prev0) {
        nextMod1 = prevMod0;
      } else {
        nextMod1 = modifiers;
      }
    }

    _last_key0 = key0;
    _last_key1 = key1;
    _last_mod0 = nextMod0;
    _last_mod1 = nextMod1;

    // 状態変化したスキャンコードと対応修飾ビットを収集
    // 順序: 離鍵優先 -> 新規押下 (離鍵時は押下時点の修飾キーを使用し Shift 先離し時の文字化けを防止)
    uint8_t ev[4];
    uint8_t evMod[4];
    uint8_t evCount = 0u;

    if ((prev0 != 0u) && (prev0 != key0) && (prev0 != key1)) {
      ev[evCount] = static_cast<uint8_t>(prev0 | 0x80u);
      evMod[evCount] = prevMod0;
      ++evCount;
    }
    if ((prev1 != 0u) && (prev1 != prev0) && (prev1 != key0) && (prev1 != key1)) {
      ev[evCount] = static_cast<uint8_t>(prev1 | 0x80u);
      evMod[evCount] = prevMod1;
      ++evCount;
    }
    if ((key0 != 0u) && (key0 != prev0) && (key0 != prev1)) {
      ev[evCount] = key0;
      evMod[evCount] = nextMod0;
      ++evCount;
    }
    if ((key1 != 0u) && (key1 != key0) && (key1 != prev0) && (key1 != prev1)) {
      ev[evCount] = key1;
      evMod[evCount] = nextMod1;
      ++evCount;
    }

    if (evCount > 0u) {
      keyEvent first = {};
      uint8_t outCount = 0u;
      for (uint8_t i = 0u; i < evCount; ++i) {
        const uint8_t sc = static_cast<uint8_t>(ev[i] & 0x7Fu);
        const uint8_t isBreak = static_cast<uint8_t>(ev[i] >> 7);
#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
        if (isBreak) {
          // リピート済みキーの離鍵イベントは抑止 (二重入力防止)
          if (_rpt_mute[0] == sc) {
            _rpt_mute[0] = 0u;
            continue;
          }
          if (_rpt_mute[1] == sc) {
            _rpt_mute[1] = 0u;
            continue;
          }
        }
#endif
        const keyEvent decoded = decodeValidKeyEvent(sc, evMod[i], isBreak);
#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
        if (!isBreak) {
          // 新規押下キーをリピート候補に設定 (後から押したキーを優先、対象外キーは候補解除)
          if (isRepeatableCode(decoded.code)) {
            _rpt_key     = sc;
            _rpt_mod     = evMod[i];
            _rpt_flags   = 0u;
            _rpt_next_ms = rxNow + static_cast<uint32_t>(CHATPAD_REPEAT_DELAY);
          } else {
            _rpt_key   = 0u;
            _rpt_flags = 0u;
          }
        }
#endif
        if (outCount == 0u) {
          first = decoded;
        } else if (_evt_count < 3u) {
          _evt_queue[_evt_count++] = decoded;
        }
        ++outCount;
      }
      if (outCount > 0u) {
        return first;
      }
      // 抑止した離鍵イベントのみ: 同期は正常なので次へ
      frameError = false;
      continue;
    }

    // 修飾キーのみ操作または同一キー継続再送パケット: 同期は正常なのでエラーフラグをクリアして次へ
    frameError = false;
  }

#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
  if (corrupted) {
    // 受信データ欠落の兆候: 離鍵を取りこぼした可能性があるため、
    // 次の正常パケットで押下継続を確認できるまでリピートを一時停止
    if (_rpt_key != 0u) {
      _rpt_flags = static_cast<uint8_t>(_rpt_flags | kRptPaused);
    }
  } else if (!frameError && (_buf_len == 0u)) {
    // 受信途中のパケットが無いときのみリピートを生成 (離鍵パケットを先に処理するため)
    keyEvent rpt;
    if (pollRepeat(rpt)) {
      return rpt;
    }
  }
#endif

  return frameError ? makeErrorEvent() : makeNoneEvent();
}

// キーボードLED点灯設定
// 引数
//  swCaps : CapsLock   LED制御 0:off 1:on
//  swNum  : NumLock    LED制御 0:off 1:on
//  swScrol: ScrollLock LED制御 0:off 1:on
// 戻り値
//  0:正常 1:異常
uint8_t XboxChatpad::ctrl_LED(uint8_t swCaps, uint8_t swNum, uint8_t swScrol) {
  (void)swCaps;
  (void)swNum;
  (void)swScrol;
  return 0;
}

#if XBOXCHATPAD_TIMER_BACKEND != 0
// タイマー割り込みから呼ばれる監視要求フラグ設定 (ISRから非リエントラントなUART送信を直接呼ばない)
void XboxChatpad::onTimerInterrupt() {
  if (!_serial) {
    return;
  }
#if defined(DEBUG) && (DEBUG == 1)
  const uint8_t nextToggle = static_cast<uint8_t>(_toggle ^ 1u);
  _toggle = nextToggle;
  digitalWrite(LED_PIN, nextToggle);
#endif
  _keepalive_pending = 1u;
}

// 監視コマンド送信要求 (タイマー割り込みハンドラ)
void handler_getup(void) {
  XboxChatpad *const owner = s_timerOwner;
  if (owner) {
    owner->onTimerInterrupt();
  }
}
#endif

// 起きろコマンド送信 (メインループコンテキストで実行)
void XboxChatpad::GetUp() {
  HardwareSerial *const serial = _serial;
  if (!serial) {
    return;
  }
#if XBOXCHATPAD_TIMER_BACKEND == 0
  // KeepAwakeMessageを定期的に送信する必要がある
  // 送信しない場合、チャットパッドはスリープ状態に戻る
  const uint32_t now = millis();
  if ((now - _last_ping) >= 1000UL) {
#if defined(DEBUG) && (DEBUG == 1)
    const uint8_t nextToggle = static_cast<uint8_t>(_toggle ^ 1u);
    _toggle = nextToggle;
    digitalWrite(LED_PIN, nextToggle);
#endif
    _last_ping = now;
    sendKeepAwake(serial);
  }
#else
  // タイマーISRが立てた送信要求フラグをメインコンテキストで処理 (UART送信の完全単一ライター化)
  if (_keepalive_pending) {
    sendKeepAwake(serial);
  }
#endif
}
