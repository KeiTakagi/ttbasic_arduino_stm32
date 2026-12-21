//
// RTClock.h
// STM32duino (Arduino_Core_STM32) 対応 内蔵RTCライブラリ
// 作成日 2026/10/31
// STM32 LL (Low-Layer) ドライバおよびC標準<time.h>(struct tm)を用いたRTC制御
//

#ifndef __RTCLOCK_H__
#define __RTCLOCK_H__

#include <Arduino.h>
#include <time.h>
#include "stm32f1xx_ll_rcc.h"

class RTClock {
public:
  RTClock(uint32_t src = LL_RCC_RTC_CLKSOURCE_LSE);
  void begin();
  time_t getTime();
  void getTime(struct tm &st);
  void setTime(const struct tm &st);
  void setTime(time_t t);

  // newlib mktime/localtime/tzset 依存を排除した軽量グレゴリオ暦変換
  static void   unixToTm(time_t t, struct tm &st);
  static time_t tmToUnix(const struct tm &st);
private:
  uint32_t _src;
  bool _started;
  void initRTC();
};

#endif
