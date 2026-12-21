//
// 豊四季Tiny BASIC 起動診断シリアルログシステム (boot_log.h)
// 作成日: 2026/10/31
// 改訂日: 2026/11/01 OLEDおよびデバイス起動ハングアップ診断機能の強化
//
// 【機能概要】
// マイコン起動時(setup / basic初期化 / 各デバイスドライバ)の各工程で
// シリアル通信(USB CDC Serial および Serial1:PA9/115200bps)に
// 経過ミリ秒付きの詳細な診断ログを出力します。
//
// ttconfig.h の #define ENABLE_BOOT_LOG で有効(1) / 無効(0) を切り替え可能です。
// 0(無効)設定時は、コードおよび文字列リテラルがコンパイル時に完全に除去され、
// プログラムメモリ(Flash)およびRAMを一切消費しません。
//

#ifndef __BOOT_LOG_H__
#define __BOOT_LOG_H__

#include <Arduino.h>

#if defined(__has_include)
  #if __has_include("ttconfig.h")
    #include "ttconfig.h"
  #elif __has_include("../../ttbasic/ttconfig.h")
    #include "../../ttbasic/ttconfig.h"
  #endif
#endif

#ifndef ENABLE_BOOT_LOG
#define ENABLE_BOOT_LOG 0
#endif

#if ENABLE_BOOT_LOG

#ifdef __cplusplus
extern "C" {
#endif
void boot_log_init(void);
void boot_log(const char* msg);
void boot_log_val(const char* msg, int32_t val);
void boot_log_hex(const char* msg, uint32_t val);
void boot_log_ram(void);
#ifdef __cplusplus
}
#endif

#define BOOT_LOG_INIT() boot_log_init()
#define BOOT_LOG(msg) boot_log(msg)
#define BOOT_LOG_VAL(msg, val) boot_log_val(msg, (int32_t)(val))
#define BOOT_LOG_HEX(msg, val) boot_log_hex(msg, (uint32_t)(val))
#define BOOT_LOG_FREE_RAM() boot_log_ram()

#else // !ENABLE_BOOT_LOG

#define BOOT_LOG_INIT() do {} while(0)
#define BOOT_LOG(msg) do {} while(0)
#define BOOT_LOG_VAL(msg, val) do {} while(0)
#define BOOT_LOG_HEX(msg, val) do {} while(0)
#define BOOT_LOG_FREE_RAM() do {} while(0)

#endif // ENABLE_BOOT_LOG

#endif // __BOOT_LOG_H__
