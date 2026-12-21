/*
  TOYOSHIKI Tiny BASIC for Arduino
 (C)2012 Tetsuya Suzuki
  2017/03/22 Modified by Tamakichi、for Arduino STM32
  2018/09/16 修正,Arduino STM32 R20170323の非サポートに変更
  2026/10/31 修正,STM32duino公式コア対応(NVIC_SetPriorityによるタイマー割り込み優先度設定)
             可読性向上: setup()/loop()の起動シーケンスに詳細な技術解説コメントを追加
  2026/11/01 修正,脆弱性改善・P-CODE処理最適化・日本語詳細コメントの拡充
  2026/11/02 修正,TinyBasicコア(tinybasic.h/cpp)とハードウェア抽象化層(tb_platform)の標準化・分離
 */

#include "ttconfig.h"
#include "boot_log.h"
#include "tb_platform.h"
#include "tinybasic.h"

// ============================================================================
// 【システム起動時の初期化シーケンス (setup)】
// Arduinoスケッチが起動した直後に、マイコンのハードウェア設定を1回だけ行います。
//
// 1. タイマー割り込み優先度設定 (NVIC):
//    - NTSCビデオ出力やサウンド生成でTimer2を使用します。
//    - 画面描画のタイミングが乱れないよう、Timer2割り込みの優先度を高めに設定します。
// 2. USB CDCシリアルの接続待機:
//    - PCとUSB接続された直後は仮想COMポートの初期化に数百ミリ秒〜1秒程度かかります。
//    - 起動直後の出力を取りこぼさないよう、最大1.5秒間 Serial の準備完了を待ちます。
// 3. 乱数のシード初期化:
//    - 未接続ピン (PA0) の微弱なアナログノイズを読み取ることで、
//      起動ごとに異なるランダムなシード値を生成し、RND() 関数の乱数列を散らします。
// ============================================================================
void setup(void) {
  BOOT_LOG_INIT();
  BOOT_STAGE(2, "setup() started");

#if defined(NVIC_TIMER2)
  nvic_irq_set_priority(NVIC_TIMER2, 2);
  BOOT_STAGE(3, "nvic_irq_set_priority(NVIC_TIMER2) done");
#elif defined(TIM2_IRQn)
  NVIC_SetPriority(TIM2_IRQn, 2);
  BOOT_STAGE(3, "NVIC_SetPriority(TIM2_IRQn) done");
#endif

#if defined(__STM32F1__) || defined(ARDUINO_ARCH_STM32)
  for (uint8_t tm = 0; tm < 15 && !Serial; tm++) {
    delay(100);
  }
#endif
  uint32_t seed = micros() ^ 0xA5A55A5AUL;
#if defined(PA0)
  seed ^= ((uint32_t)analogRead(PA0) << 16) ^ (uint32_t)analogRead(PA0);
#elif defined(A0)
  seed ^= ((uint32_t)analogRead(A0) << 16) ^ (uint32_t)analogRead(A0);
#endif
  tb_hal_random_seed(seed);
  BOOT_STAGE(4, "setup() completed");
  BOOT_LOG_FREE_RAM();
}

// ============================================================================
// 【メイン実行ループ (loop)】
// BASICインタプリタ basic() を起動します。
// basic() の内部でユーザーからの入力待ち・プログラム実行を行う無限ループ(REPL)が
// 動作するため、通常この関数から制御が戻ることはありません。
// 万一エラー等で basic() を抜けた場合は、意図しない再起動ループを防ぐため
// 停止用ループに入ります。
// ============================================================================
void loop(void) {
  basic();
  // 万一 basic() を抜けた場合は再初期化を防ぐため停止
  while (1) {
    delay(1000);
  }
}
