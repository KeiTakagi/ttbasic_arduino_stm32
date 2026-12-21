//
// ファイル: XboxChatpad.h
// 概    要: Arduino STM32 Xbox Chatpad Clone ライブラリ用
// このソースコードは次のソースコードを参考に作成しました
//   たま吉さん      https://github.com/Tamakichi/ArduinoSTM32_PS2Keyboard
//   Cliff L. Biffle http://cliffle.com/project/chatpad
// 作 成 者: Kei Takagi
// 作 成 日: 2017/08/28
//
//

// 2017/09/16 修正, 全体的な見直し、受信バケットの異常処理等追加 By Kei Takagi
// 2017/10/28 修正: By Kei Takagi
//            タイマ割り込みを使った監視、矢印キー、キー出力タイミング
// 2017/10/29 修正: By Kei Takagi
//            キーリピート、キークリック時点での表示の廃止：
//            理が重いと受信バケットを取り逃がすため、キーを離したタイミングがとれない
//            テスト機以外の構成でキーを押したときのチャタリングが起きやすい
// 2018/09/17 修正: 豊四季Tiny Basic 0.86対応 By Kei Takagi
// 2026/12/18 修正: 脆弱性対策・高速化・メモリ最適化・STM32公式/libmaple両コア対応
// 2026/12/19 修正: 長押し時のキーリピート機能を追加 (離鍵出力方式との互換を維持)
//

#ifndef __XBOXCHATPAD_H__
#define __XBOXCHATPAD_H__

#include <stdint.h>
#include "Arduino.h"

// コア種別の判定 (Roger Clark Arduino_STM32 / libmaple)
#if !defined(ARDUINO_ARCH_STM32) && (defined(__STM32F1__) || defined(ARDUINO_ARCH_STM32F1))
#define XBOXCHATPAD_LIBMAPLE_CORE 1
#include "HardwareSerial.h"
#else
#define XBOXCHATPAD_LIBMAPLE_CORE 0
#endif

// 電源投入からの待ち時間 (ms)
// チャットパッドは電源投入後500ms以上待って
// 初期化コマンドを送信する必要がある
#ifndef STARTWAIT
#define STARTWAIT 500
#endif

// 日本語表記のチャットパッド対応
// #define JAPAN_KEY 0 ←英語版(デフォルト)
// #define JAPAN_KEY 1 ←日本語版
#ifndef JAPAN_KEY
#define JAPAN_KEY 1
#endif

// タイマー割り込みを 1:使う 0:使わない
// STM32環境ではTIM3がPWM(PA6)や標準tone()と競合しやすいため、
// デフォルトは安全なポーリング方式(0)とする（read()/GetUp()呼び出しで1秒間隔送信）
#ifndef TIMER
#define TIMER 0
#endif

// 豊四季TinyBasic個別バージョン対応
// #define TTBASIC086 0 ←豊四季TinyBasic 0.85以前
// #define TTBASIC086 1 ←豊四季TinyBasic 0.86以降 デフォルト
#ifndef TTBASIC086
#define TTBASIC086 1
#endif

// キーリピートを 1:使う 0:使わない
// 短押しは従来どおり離鍵時に1文字出力し、CHATPAD_REPEAT_DELAY 以上押し続けた場合のみ
// その時点で1文字出力 → 以後 CHATPAD_REPEAT_RATE 間隔で同じ文字を出力する。
// リピートが発生したキーの離鍵イベントは二重入力防止のため出力しない。
#ifndef CHATPAD_KEY_REPEAT
#define CHATPAD_KEY_REPEAT 1
#endif

// リピート開始までの時間 (ms)
#ifndef CHATPAD_REPEAT_DELAY
#define CHATPAD_REPEAT_DELAY 500
#endif

// リピート間隔 (ms)
#ifndef CHATPAD_REPEAT_RATE
#define CHATPAD_REPEAT_RATE 80
#endif

// 正常パケットが途絶えた場合にリピートを一時停止するまでの時間 (ms)
// 0: 無効。チャットパッドが押下中に状態パケットを周期再送する場合のみ
// 「再送間隔より十分長い値」を設定すること (examples/XboxChatpad_dump で計測可能)
#ifndef CHATPAD_REPEAT_TIMEOUT
#define CHATPAD_REPEAT_TIMEOUT 0
#endif

// デバッグを 1:使う 0:使わない
#ifndef DEBUG
#define DEBUG 0
#endif

// タイマーバックエンドの自動選択
//   2: Roger Clark Arduino_STM32 (libmaple Timer3)
//   1: STMicroelectronics公式コア (STM32duino HardwareTimer)
//   0: ポーリング方式 (millis() による監視コマンド送信)
#if defined(TIMER) && (TIMER == 1)
  #if XBOXCHATPAD_LIBMAPLE_CORE
    #include "wiring_private.h"
    #include "wirish_time.h"
    #define XBOXCHATPAD_TIMER_BACKEND 2
  #elif defined(ARDUINO_ARCH_STM32) && !defined(HAL_TIM_MODULE_ONLY) && \
        (defined(HAL_TIM_MODULE_ENABLED) || (defined(USE_HAL_TIM_MODULE) && (USE_HAL_TIM_MODULE == 1))) && \
        (defined(TIM3) || defined(TIM2) || defined(TIM1))
    #include <HardwareTimer.h>
    #define XBOXCHATPAD_TIMER_BACKEND 1
  #else
    #define XBOXCHATPAD_TIMER_BACKEND 0
  #endif
#else
  #define XBOXCHATPAD_TIMER_BACKEND 0
#endif

// 非AVR/ホストテスト環境向けのPROGMEM互換フォールバック
#ifndef PROGMEM
#define PROGMEM
#endif
#ifndef pgm_read_byte_near
#define pgm_read_byte_near(addr) (*(const uint8_t *)(addr))
#endif

// 状態管理用
#define BREAK_CODE       0x0100  // BREAKコード
#define KEY_CODE         0x0200  // KEYコード
#define SHIFT_CODE       0x0400  // SHIFTあり
#define CTRL_CODE        0x0800  // CTRLあり
#define ALT_CODE         0x1000  // ALTあり
#define GUI_CODE         0x2000  // GUIあり
#define REPEAT_CODE      0x4000  // キーリピートで生成したイベント

#define KEY_NONE          0      // 継続またはバッファに変換対象なし
#define KEY_ERROR         255    // キーコードエラー

#define KEY_CTRLC         3
#define KEY_BACKSPACE     8
#define KEY_TAB           9
#define KEY_LINE_FEED     10
#define KEY_KANA          11     // カナ入力切替 (Ctrl+K 相当)
#define KEY_CTRLL         12
#define KEY_ENTER         13
#define KEY_ESC           27

#if defined(TTBASIC086) && (TTBASIC086 == 0)
// 豊四季TinyBasic 0.85以前
#define KEY_RIGHTARROW    131
#define KEY_LEFTARROW     130
#define KEY_UPARROW       129
#define KEY_DOWNARROW     128
#define KEY_DELETE        127
#define KEY_HOME          132
#define KEY_INSERT        134
#define KEY_PAGEDOWN      135
#define KEY_PAGEUP        136
#define KEY_END           137
#else
// 豊四季TinyBasic 0.86以降
#define KEY_RIGHTARROW    0x1E
#define KEY_LEFTARROW     0x1F
#define KEY_UPARROW       0x1C
#define KEY_DOWNARROW     0x1D
#define KEY_DELETE        127
#define KEY_HOME          0x01
#define KEY_INSERT        134
#define KEY_PAGEDOWN      135
#define KEY_PAGEUP        136
#define KEY_END           0x0F
#endif

#if defined(TIMER) && (TIMER == 1)
// タイマ割込間隔 1sec (マイクロ秒)
#ifndef RATE
#define RATE 1000000UL
#endif
#endif

#if defined(DEBUG) && (DEBUG == 1)
#ifndef LED_PIN
#define LED_PIN PC13
#endif
#endif

// キーボードイベント構造体
typedef struct {
  uint8_t code  : 8; // code
  uint8_t BREAK : 1; // BREAKコード
  uint8_t KEY   : 1; // KEYコード判定
  uint8_t SHIFT : 1; // SHIFTあり
  uint8_t CTRL  : 1; // CTRLあり
  uint8_t ALT   : 1; // ALTあり
  uint8_t GUI   : 1; // GUIあり
  uint8_t REPEAT: 1; // キーリピートで生成したイベント (BREAK=1 と同時に設定)
  uint8_t dumy  : 1; // ダミー
} keyEvent;

// キーボードイベント共用体
typedef union {
  uint16_t  value;
  keyEvent  kevt;
} keyinfo;

#if defined(__cplusplus) && (__cplusplus >= 201103L)
static_assert(sizeof(keyEvent) == sizeof(uint16_t), "keyEvent size must be 2 bytes");
#endif

#if XBOXCHATPAD_TIMER_BACKEND != 0
void handler_getup(void);
#endif

// クラス定義
class XboxChatpad {
  private:
    // アライメント最適化のためポインタ/32bit型を先頭に配置
    HardwareSerial *volatile _serial = nullptr;
#if XBOXCHATPAD_TIMER_BACKEND == 0
    uint32_t _last_ping = 0;
#endif
    uint32_t _last_rx_ms = 0;    // 最後に有効なChatpad応答(0xA5 または 0xB4 0xC5)を受信した時刻
#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
    uint32_t _rpt_next_ms = 0;   // 次回リピート出力時刻
    uint32_t _rpt_rx_ms = 0;     // 最後に正常パケットを受信した時刻
#endif
    // 1パケット内の最大同時イベント(4件)のうち、残余3件を保持する固定長キュー
    keyEvent _evt_queue[3] = {};
    // ステートフル受信フレームバッファ
    uint8_t  _buffer[8] = {};
    uint8_t  _buf_len = 0;
    uint8_t  _last_key0 = 0;
    uint8_t  _last_key1 = 0;
    uint8_t  _last_mod0 = 0;
    uint8_t  _last_mod1 = 0;
    uint8_t  _evt_count = 0;
    uint8_t  _got_rx = 0;        // 起動後に有効応答を1回以上受信済みか (未受信/タイムアウト時はInitを再送)
#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
    uint8_t  _rpt_key = 0;       // リピート対象スキャンコード (0:なし)
    uint8_t  _rpt_mod = 0;       // リピート対象の押下時修飾ビット
    uint8_t  _rpt_flags = 0;     // bit0:リピート出力済み bit1:一時停止中
    uint8_t  _rpt_mute[2] = {};  // 離鍵イベントを抑止するスキャンコード (同時押し最大2キー分)
#endif
#if XBOXCHATPAD_TIMER_BACKEND != 0
    volatile uint8_t _keepalive_pending = 0;
#endif
#if defined(DEBUG) && (DEBUG == 1)
    volatile uint8_t _toggle = 0;
#endif

    void resetState();
    void sendInitSequence(HardwareSerial *serial);
    void sendKeepAwake(HardwareSerial *serial);
#if defined(CHATPAD_KEY_REPEAT) && (CHATPAD_KEY_REPEAT == 1)
    bool pollRepeat(keyEvent &out);
#endif
#if XBOXCHATPAD_TIMER_BACKEND != 0
    void onTimerInterrupt();
    friend void handler_getup(void);
#endif

  public:
#if defined(__cplusplus) && (__cplusplus >= 201103L)
    constexpr XboxChatpad() = default;
#else
    XboxChatpad();
#endif
    // キーボード利用開始
    uint8_t begin(HardwareSerial &serial);
    // キーボード利用終了
    void end();
    // キーボード初期化
    uint8_t init();
    // シリアルポートまたは内部キューに未読データがあるかを返す
    int available(void);
    // キーボード入力の読み込み
    keyEvent read();
    // キーボード上LED制御
    uint8_t ctrl_LED(uint8_t swCaps, uint8_t swNum, uint8_t swScrol);
    // 監視コマンド送信
    void GetUp();
};

#endif
