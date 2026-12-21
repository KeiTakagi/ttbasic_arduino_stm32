//
// RTClock.cpp
// STM32duino (Arduino_Core_STM32) 対応 内蔵RTCライブラリ
// 作成日 2026/10/31
// STM32 LL (Low-Layer) ドライバおよびC標準<time.h>(struct tm)を用いたRTC制御
//

#include "RTClock.h"
#include <string.h>
#include "stm32f1xx_ll_rtc.h"
#include "stm32f1xx_ll_pwr.h"
#include "stm32f1xx_ll_rcc.h"
#include "stm32f1xx_ll_bus.h"

static void wait_rtof() {
  uint32_t to = 100000;
  while (!LL_RTC_IsActiveFlag_RTOF(RTC) && --to) {}
}

// Howard Hinnant アルゴリズムによる依存ゼロのグレゴリオ暦 <-> Unix秒変換
// newlib の mktime/localtime_r -> tzset -> sscanf/ctype 連鎖リンク (~5KB Flash) を完全に排除
static int32_t daysFromCivil(int32_t y, uint32_t m, uint32_t d) {
  y -= (m <= 2U) ? 1 : 0;
  const int32_t era = (y >= 0 ? y : y - 399) / 400;
  const uint32_t yoe = (uint32_t)(y - era * 400);
  const uint32_t doy = (153U * (m + (m > 2U ? (uint32_t)-3 : 9U)) + 2U) / 5U + d - 1U;
  const uint32_t doe = yoe * 365U + yoe / 4U - yoe / 100U + doy;
  return era * 146097 + (int32_t)doe - 719468;
}

static void civilFromDays(int32_t z, int32_t &y, uint32_t &m, uint32_t &d, uint32_t &yday) {
  z += 719468;
  const int32_t era = (z >= 0 ? z : z - 146096) / 146097;
  const uint32_t doe = (uint32_t)(z - era * 146097);
  const uint32_t yoe = (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
  y = (int32_t)yoe + era * 400;
  const uint32_t doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
  const uint32_t mp = (5U * doy + 2U) / 153U;
  d = doy - (153U * mp + 2U) / 5U + 1U;
  m = mp + (mp < 10U ? 3U : (uint32_t)-9);
  y += (m <= 2U) ? 1 : 0;
  // 年初からの通算日数 (0..365)
  static const uint16_t kMonthOff[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
  bool leap = ((y % 4 == 0) && (y % 100 != 0)) || (y % 400 == 0);
  yday = kMonthOff[m - 1U] + (d - 1U) + ((leap && m > 2U) ? 1U : 0U);
}

void RTClock::unixToTm(time_t t, struct tm &st) {
  memset(&st, 0, sizeof(st));
  // STM32F103 RTCは32bit秒カウンタ(1970～2106年)。32bit除算に統一し64bit除算ヘルパ(__udivmoddi4)のリンクを回避
  uint32_t sec = (t > 0) ? (uint32_t)t : 0UL;
  uint32_t days = sec / 86400UL;
  uint32_t rem  = sec - days * 86400UL;

  int32_t y = 1970;
  uint32_t m = 1, d = 1, yday = 0;
  civilFromDays((int32_t)days, y, m, d, yday);

  st.tm_year  = (int)(y - 1900);
  st.tm_mon   = (int)(m - 1U);
  st.tm_mday  = (int)d;
  st.tm_hour  = (int)(rem / 3600UL);
  rem %= 3600UL;
  st.tm_min   = (int)(rem / 60UL);
  st.tm_sec   = (int)(rem % 60UL);
  st.tm_wday  = (int)((days + 4UL) % 7UL); // 1970-01-01 は木曜日 (4)
  st.tm_yday  = (int)yday;
  st.tm_isdst = 0;
}

time_t RTClock::tmToUnix(const struct tm &st) {
  int32_t y = (int32_t)st.tm_year + 1900;
  int32_t mon = (int32_t)st.tm_mon;
  // 月の正規化 (0..11)
  if (mon < 0 || mon >= 12) {
    int32_t dy = mon / 12;
    mon %= 12;
    if (mon < 0) { mon += 12; dy--; }
    y += dy;
  }
  int32_t days = daysFromCivil(y, (uint32_t)(mon + 1), 1U) + ((int32_t)st.tm_mday - 1);
  int64_t total = (int64_t)days * 86400LL +
                  (int64_t)st.tm_hour * 3600LL +
                  (int64_t)st.tm_min * 60LL +
                  (int64_t)st.tm_sec;
  if (total < 0) return (time_t)-1;
  return (time_t)total;
}

RTClock::RTClock(uint32_t src) {
  _src = src;
  _started = false;
}

void RTClock::begin() {
  initRTC();
}

void RTClock::initRTC() {
  if (_started) return;
  _started = true;

  LL_APB1_GRP1_EnableClock(LL_APB1_GRP1_PERIPH_PWR | LL_APB1_GRP1_PERIPH_BKP);
  LL_PWR_EnableBkUpAccess();

  if ((RCC->BDCR & RCC_BDCR_RTCEN) == 0) {
    uint32_t prescaler = 32767UL; // LSE 32.768kHz

    if (_src == LL_RCC_RTC_CLKSOURCE_LSE) {
      LL_RCC_LSE_Enable();
      uint32_t to = 1000000UL;
      while (!LL_RCC_LSE_IsReady() && --to) {}
      if (LL_RCC_LSE_IsReady()) {
        LL_RCC_SetRTCClockSource(LL_RCC_RTC_CLKSOURCE_LSE);
        prescaler = 32767UL;
      } else {
        LL_RCC_LSI_Enable();
        uint32_t to_lsi = 500000UL;
        while (!LL_RCC_LSI_IsReady() && --to_lsi) {}
        LL_RCC_SetRTCClockSource(LL_RCC_RTC_CLKSOURCE_LSI);
        prescaler = 39999UL; // LSI ~40kHz
      }
    } else if (_src == LL_RCC_RTC_CLKSOURCE_HSE_DIV128) {
      LL_RCC_SetRTCClockSource(LL_RCC_RTC_CLKSOURCE_HSE_DIV128);
      // HSE_VALUE (通常 8MHz) / 128 = 62500Hz -> 62499
      prescaler = (HSE_VALUE / 128UL) - 1UL;
    } else {
      LL_RCC_LSI_Enable();
      uint32_t to_lsi = 500000UL;
      while (!LL_RCC_LSI_IsReady() && --to_lsi) {}
      LL_RCC_SetRTCClockSource(LL_RCC_RTC_CLKSOURCE_LSI);
      prescaler = 39999UL; // LSI ~40kHz
    }
    LL_RCC_EnableRTC();

    LL_RTC_WaitForSynchro(RTC);
    wait_rtof();
    LL_RTC_EnterInitMode(RTC);
    LL_RTC_SetAsynchPrescaler(RTC, prescaler);
    wait_rtof();
    LL_RTC_ExitInitMode(RTC);
    wait_rtof();
  } else {
    LL_RTC_WaitForSynchro(RTC);
  }
}

time_t RTClock::getTime() {
  initRTC();
  wait_rtof();
  return (time_t)LL_RTC_TIME_Get(RTC);
}

void RTClock::getTime(struct tm &st) {
  time_t t = getTime();
  unixToTm(t, st);
}

void RTClock::setTime(time_t t) {
  initRTC();
  LL_PWR_EnableBkUpAccess();
  wait_rtof();
  LL_RTC_TIME_SetCounter(RTC, (uint32_t)t);
  wait_rtof();
}

void RTClock::setTime(const struct tm &st) {
  time_t t = tmToUnix(st);
  if (t != (time_t)-1) {
    setTime(t);
  }
}
