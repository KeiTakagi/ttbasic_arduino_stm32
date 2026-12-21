//
// 豊四季Tiny BASIC for Arduino STM32 構築コンフィグレーション
// 作成日 2017/06/22 たま吉さん
//
// 修正日 2017/07/29 NTSC利用有無指定の追加
// 修正日 2017/08/06 Wireライブラリ新旧対応
// 修正日 2017/08/23 設定の整合性チェック＆補正対応
// 修正日 2017/10/09 コンパイル条件追加、補足説明の追加
// 修正日 2017/10/09 NTSC_SCMODE追加
// 修正日 2017/11/08 RTC_CLOCK_SRC追加,OLD_RTC_LIB指定追加（RTClock仕様変更対応）
// 修正日 2017/11/10 DEV_SCMODE,DEV_IFMODE,MAX_SCMODE,DEV_RTMODE追加（内部処理用)
// 修正日 2018/08/18 OLEDのデバイス指定をplatform.local.txtでも指定出来るように修正
// 修正日 2018/09/16 Arduino STM32 R20170323の非サポートに変更
// 修正日 2018/09/24 USE_SCREEN_MODEは起動時のコンソール画面の指定とする
// 修正日 2026/10/31 STM32duino公式コア対応
//                   旧独自型定義(uint8等)・__FLASH__マクロの撤去、
//                   RTCクロックソース指定をSTM32 LL標準マクロ(LL_RCC_RTC_CLKSOURCE_*)に刷新
// 修正日 2026/11/01 設定体系の統合・簡素化:
//                   - 画面デバイスを単一セレクタ(DISPLAY_DEVICE)による自動排他制御に刷新
//                   - tOLEDScreen.hやsdfiles.hに跨っていたOLEDコントローラ種別(OLED_DEV)や
//                     ピン定義(SD_CS, OLED_CS, TFT_CS等)を本ヘッダーに完全集約
// 修正日 2026/11/02 移植性向上:
//                   - TinyBasicコアとハードウェア依存層の分離に伴い、STM32F1固有のLLヘッダや
//                     Arduinoヘッダを環境判定マクロで保護し、他マイコン環境への移植性を確保
// 修正日 2026/12/19 キーボード入力デバイス切替 (KEYBOARD_DEVICE) を追加:
//                   - 0: PS/2キーボード (PB4/PB5), 1: Xbox Chatpad (PA2/PA3, デフォルト)
//

#ifndef __ttconfig_h__
#define __ttconfig_h__

#include <stdint.h>
#if defined(ARDUINO)
  #include <Arduino.h>
#endif
#if defined(STM32F1xx)
  #include "stm32f1xx_ll_rcc.h"
#endif
#if !defined(LL_RCC_RTC_CLKSOURCE_LSE)
  #define LL_RCC_RTC_CLKSOURCE_LSE 1
#endif

// ============================================================================
// 【起動診断ログ出力 (シリアルデバッグ)】
// ============================================================================
//   0: ログ出力を無効化 (通常運用・起動最速・Flashメモリ削減推奨)
//   1: 詳細な起動シーケンスログをSerial(USB CDC)およびSerial1(PA9/115200bps)に出力
//      ※ログを有効にするとFlash容量を約2KB消費します。通常運用時は 0 を推奨します。
#define ENABLE_BOOT_LOG 0

// SDカード初期化診断ログ出力 (ENABLE_SD_DIAG_LOG)
//   0: 無効 (通常運用推奨・Flash節約)
//   1: files""等でSDマウント失敗時に、CS/MISO状態・エラーコード原因・SW-SPI CMD0応答を詳細出力
#ifndef ENABLE_SD_DIAG_LOG
  #define ENABLE_SD_DIAG_LOG 0
#endif


// ============================================================================
// 【セクション1: メイン画面デバイス設定】（最もよく変更する基本設定）
// ============================================================================
//
// 画面出力デバイスの選択（以下の 0～3 の中から 1つだけ を選択してください）
//   0: シリアル専用版   （画面デバイスなし。PC等のシリアルモニタで操作）
//   1: NTSCビデオ出力   （コンポジットビデオ信号出力: ビデオ信号PB15(SPI2) / 同期信号PA1）
//   2: OLEDディスプレイ （SSD1306 / SH1106 / SSD1309 モジュール）
//   3: TFTカラー液晶    （ILI9341 SPI接続 320x240 モジュール）
//
#define DISPLAY_DEVICE 3

// ----------------------------------------------------------------------------
// 1-0. 起動時コンソール画面の優先指定 (USE_SCREEN_MODE)
// ----------------------------------------------------------------------------
// コンソールモード (CONSOLE コマンドの引数) と同一の指定値です:
//   0: 起動時からデバイススクリーン(NTSC/OLED/TFT)を使用 (CONSOLE 0 と同等) 【推奨デフォルト】
//      ※ OLED画面に直接プロンプトが表示され、シリアル側はキーボード入力として機能します
//   1: 起動時からシリアルターミナルを使用 (CONSOLE 1 と同等)
//      ※ プロンプトはシリアル側に出力され、OLEDは待機(黒)となります
//
// ※ DISPLAY_DEVICE が 0 (シリアル専用) の場合は、自動的に 1 (シリアル) に補正されます
#define USE_SCREEN_MODE 0

// ----------------------------------------------------------------------------
// 1-1. NTSCビデオ詳細設定 (DISPLAY_DEVICE == 1 の場合のみ有効)
// ----------------------------------------------------------------------------
#define NTSC_SCMODE 1  // 画面モード (1:横48x縦28, 2:横40x縦24, 3:横32x縦20)

// ----------------------------------------------------------------------------
// 1-2. OLED詳細設定 (DISPLAY_DEVICE == 2 の場合のみ有効)
// ----------------------------------------------------------------------------
// OLEDコントローラチップ種別の選択 (旧仕様では tOLEDScreen.h を直接編集する必要がありましたが、本設定に統合しました)
#define OLED_DEV    1  // 0: SH1106 (1.3インチ等), 1: SSD1306 / SSD1309 (0.96インチ等)
#define OLED_IFMODE 0  // 通信インターフェース (0: I2C, 1: SPI)
#define OLED_SCMODE 1  // 画面モード (1: 通常, 2: 拡大)
#define OLED_RTMODE 0  // 画面の向き (0～3: 90度回転ステップ)

// ※OLEDのピン配置を変更する場合のみ、以下のコメントを解除して指定してください
// #define OLED_CS  PB11  // チップセレクト (SPI時)
// #define OLED_DC  PB12  // データ/コマンド (SPI時)
// #define OLED_RST -1    // リセットピン (-1: 未接続/マイコンリセット連動)

// ----------------------------------------------------------------------------
// 1-3. TFTカラー液晶詳細設定 (DISPLAY_DEVICE == 3 の場合のみ有効)
// ----------------------------------------------------------------------------
#define TFT_SCMODE 1  // 画面モード (1～6)
#define TFT_RTMODE 3  // 画面の向き (0～3)

// ※TFTのピン配置を変更する場合のみ、以下のコメントを解除して指定してください
// #define TFT_CS   PB11  // チップセレクト
// #define TFT_DC   PB12  // データ/コマンド
// #define TFT_RST  -1    // リセットピン (-1: 未接続/マイコンリセット連動)


// ============================================================================
// 【セクション1-B: キーボード入力デバイス設定】
// ============================================================================
// 接続するキーボードの選択（DISPLAY_DEVICE != 0 の場合に使用されます）
//   0: PS/2 キーボード  （PB4=CLK, PB5=DATA、日本語/US配列、ローマ字カナ入力対応）
//   1: Xbox Chatpad     （Serial2: PA2=TX, PA3=RX、キーリピート対応）【デフォルト】
//   2: 接続なし         （外部キーボード未使用、PA2/PA3・PB4/PB5 を汎用ピンとして開放）
#ifndef KEYBOARD_DEVICE
#define KEYBOARD_DEVICE 1
#endif


// ============================================================================
// 【セクション2: 周辺モジュール・ハードウェア設定】
// ============================================================================
//
// 1. SDカードモジュールの利用 (0: 利用しない, 1: 利用する)
//    ※ SDカードを有効にすると、内蔵RTCはタイムスタンプ取得のため自動的に有効化されます
#define USE_SD_CARD 1

// ※SDカードのCSピンを変更する場合のみ、以下のコメントを解除して指定してください
// (旧仕様では sdfiles.h に直書きされていましたが、本設定に集約しました)
// #define SD_CS (PA4)  // SDカードのCSピン (デフォルト: PA4)

// 2. 内蔵RTC (リアルタイムクロック) の利用 (0: 利用しない, 1: 利用する)
#define USE_INNERRTC 1

// 内蔵RTCのクロックソース選択
//   LL_RCC_RTC_CLKSOURCE_LSE:        外部32.768kHz水晶振動子 (BluePill標準・高精度推奨)
//   LL_RCC_RTC_CLKSOURCE_LSI:        マイコン内蔵40kHz RC発振器 (外付け水晶なしの場合)
//   LL_RCC_RTC_CLKSOURCE_HSE_DIV128: メイン水晶発振器の128分周
#define RTC_CLOCK_SRC LL_RCC_RTC_CLKSOURCE_LSE

// 3. I2C通信ライブラリの選択 (0: SoftWire ソフトウェアエミュレーション, 1: Wire ハードウェアI2C)
#define I2C_USE_HWIRE 1

// 4. フォントデータの選択 (0～3)
//   0: 6x8ドット TVout標準フォント
//   1: 6x8ドット 豊四季オリジナルフォント (英数字・半角カナ・記号) (推奨デフォルト)
//   2: 8x8ドット TVout標準フォント
//   3: 8x8ドット IchigoJam互換フォント (要フォントファイル)
#define FONTSELECT 1

// 5. シリアルターミナル・通信パラメータ
#define DEF_SMODE     0       // 起動時デフォルトシリアルポート (0: USB CDC仮想シリアル, 1: GPIO UART1)
#define GPIO_S1_BAUD  115200  // Serial1 (PA9/PA10) の通信速度 (bps)
#define FLG_CHK_BOOT1 0       // 起動時にBOOT1ピン(PB2)の状態をチェックしてシリアル起動を強制選択する (0:無効推奨, 1:有効)
#define TERM_W        80      // ターミナルモード時の初期画面桁数 (WIDTHコマンドで変更可能)
#define TERM_H        24      // ターミナルモード時の初期画面行数 (WIDTHコマンドで変更可能)


// ============================================================================
// 【セクション3: 自動排他制御・整合性補正ロジック】（※編集不要）
// ============================================================================

// 1. DISPLAY_DEVICE 定数に基づく画面デバイス排他制御と互換マクロ自動生成
#if defined(DISPLAY_DEVICE)
  #if DISPLAY_DEVICE == 0
    #define USE_NTSC 0
    #define USE_OLED 0
    #define USE_TFT  0
    #undef USE_SCREEN_MODE
    #define USE_SCREEN_MODE 1
  #elif DISPLAY_DEVICE == 1
    #define USE_NTSC 1
    #define USE_OLED 0
    #define USE_TFT  0
  #elif DISPLAY_DEVICE == 2
    #define USE_NTSC 0
    #define USE_OLED 1
    #define USE_TFT  0
  #elif DISPLAY_DEVICE == 3
    #define USE_NTSC 0
    #define USE_OLED 0
    #define USE_TFT  1
  #else
    #error "不正な DISPLAY_DEVICE 指定です。0(シリアル), 1(NTSC), 2(OLED), 3(TFT) のいずれかを指定してください。"
  #endif
#else
  // DISPLAY_DEVICE が未定義の場合の下位互換フォールバック (USE_NTSC等の直接指定対応)
  #if USE_TFT == 1 || USE_OLED == 1
    #undef USE_NTSC
    #define USE_NTSC 0
  #endif
  #if USE_TFT == 1 && USE_OLED == 1
    #undef USE_OLED
    #define USE_OLED 0
  #endif
#endif

// 1-B. KEYBOARD_DEVICE の妥当性検証
#if (KEYBOARD_DEVICE != 0) && (KEYBOARD_DEVICE != 1) && (KEYBOARD_DEVICE != 2)
  #error "不正な KEYBOARD_DEVICE 指定です。0(PS/2キーボード), 1(Xbox Chatpad), 2(接続なし) のいずれかを指定してください。"
#endif

// 2. 画面デバイスが存在しない場合のコンソール画面補正 (1: シリアルターミナル)
#if USE_NTSC == 0 && USE_TFT == 0 && USE_OLED == 0
  #undef USE_SCREEN_MODE
  #define USE_SCREEN_MODE 1
#endif

// 3. SDカード利用時の内蔵RTC強制有効化
#if USE_SD_CARD == 1 && USE_INNERRTC == 0
  #undef USE_INNERRTC
  #define USE_INNERRTC 1
#endif

// 4. フォントインクルード
#if FONTSELECT == 0
  #if defined(__has_include) && !__has_include(<font6x8.h>)
    #error "FONTSELECT=0 のフォントヘッダ font6x8.h が見つかりません。FONTSELECT=1 を使用してください。"
  #endif
  #define DEVICE_FONT font6x8
  #include <font6x8.h>
#elif FONTSELECT == 1
  #define DEVICE_FONT font6x8tt
  #include <font6x8tt.h>
#elif FONTSELECT == 2
  #if defined(__has_include) && !__has_include(<font8x8.h>)
    #error "FONTSELECT=2 のフォントヘッダ font8x8.h が見つかりません。FONTSELECT=1 を使用してください。"
  #endif
  #define DEVICE_FONT font8x8
  #include <font8x8.h>
#elif FONTSELECT == 3
  #if defined(__has_include) && !__has_include(<ichigoFont8x8.h>)
    #error "FONTSELECT=3 のフォントヘッダ ichigoFont8x8.h が見つかりません。FONTSELECT=1 を使用してください。"
  #endif
  #define DEVICE_FONT ichigoFont8x8
  #include <ichigoFont8x8.h>
#else
  #error "不正な FONTSELECT 指定です (0～3)。"
#endif

// 5. デバイスコンソール内部抽象化マクロ
#if USE_NTSC == 1
  #define DEV_SCMODE NTSC_SCMODE
  #define DEV_RTMODE CONFIG.NTSC
  #define DEV_IFMODE 0
  #define MAX_SCMODE 3
#elif USE_OLED == 1
  #define DEV_SCMODE OLED_SCMODE
  #define DEV_RTMODE OLED_RTMODE
  #define DEV_IFMODE OLED_IFMODE
  #define MAX_SCMODE 3
#elif USE_TFT == 1
  #define DEV_SCMODE TFT_SCMODE
  #define DEV_RTMODE TFT_RTMODE
  #define DEV_IFMODE 0
  #define MAX_SCMODE 6
#endif

#endif  // __ttconfig_h__
