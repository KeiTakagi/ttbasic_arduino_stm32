//
// file: sound.cpp
// サウンド再生(Timer4 PWM端子 PB9を利用）
// STM32duino (Arduino_Core_STM32) 対応版
// 修正日 2026/10/31, STM32duino公式コア対応
//                   旧libmaple Timer4オブジェクトから公式HardwareTimer(TIM4)によるPWMトーン・音量制御に刷新
//

#include <Arduino.h>
#include <HardwareTimer.h>
#include "sound.h"

const int pwmOutPin = PB9;      // tone用 PWM出力ピン
static HardwareTimer pwmtimer_obj;
static bool pwmtimer_ready = false;

// 音量 0..15 -> デューティ比(%) の知覚対数テーブル (0:無音 ～ 15:50%)
static const uint8_t kVolDutyTable[16] = {
  0, 1, 2, 3, 4, 6, 8, 10, 13, 17, 21, 26, 32, 38, 44, 50
};

//
// 音の停止
//
void dev_notone() {
  if (pwmtimer_ready) {
    pwmtimer_obj.setCaptureCompare(4, 0, PERCENT_COMPARE_FORMAT);
    pwmtimer_obj.pause();
  }
}

//
// PWM単音出力初期設定
//
void dev_toneInit() {
  if (!pwmtimer_ready) {
    pwmtimer_obj.setup(TIM4);
    pwmtimer_ready = true;
  }
  pwmtimer_obj.setMode(4, TIMER_OUTPUT_COMPARE_PWM1, pwmOutPin);
  dev_notone();
}

//
// 音出し
// 引数
//  freq    : 出力周波数 (Hz) 15～ 50000
//  duration: 出力時間(msec)
//  vol     : 音量 (0:無音 ～ 15)
//
void dev_tone(uint16_t freq, uint16_t duration, uint16_t vol) {
  if ((freq < 15 || freq > 50000) || (vol == 0 || vol > 15)) {
    dev_notone();
  } else {
    if (!pwmtimer_ready) {
      dev_toneInit();
    }
    pwmtimer_obj.setOverflow(freq, HERTZ_FORMAT);
    pwmtimer_obj.setCaptureCompare(4, kVolDutyTable[vol], PERCENT_COMPARE_FORMAT);
    pwmtimer_obj.resume();

    if (duration) {
      delay(duration);
      dev_notone();
    }
  }
}
