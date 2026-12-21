//
// 豊四季Tiny BASIC 起動診断シリアルログ・フォルト捕捉システム (boot_log.cpp)
// 2026/11/01 作成 - Flash消費削減のため非インライン単一実装
// 2026/12/19 強化 - USB CDC不明デバイス時の原因特定用:
//                   1) Serial1 (PA9 TX / 115200bps) への常時ミラー出力 + flush()
//                   2) premain直後(constructor 102)での早期ステージ記録 & PC13 LED点灯
//                   3) HardFault/BusFault/UsageFault/MemManage 緊急捕捉 + LED回数点滅
//

#include "boot_log.h"

#if ENABLE_BOOT_LOG

#include <stdint.h>

// オンボードLEDピンの定義 (BluePillは通常PC13 / Active LOW)
#if defined(LED_BUILTIN)
  #define BOOT_LED LED_BUILTIN
#elif defined(PC13)
  #define BOOT_LED PC13
#else
  #define BOOT_LED -1
#endif

// 到達した最終起動ステージ番号 (フォルトハンドラから参照)
static volatile uint8_t g_boot_stage = 0;
static bool g_led_state = false;
static bool g_s1_ready = false;

extern "C" char* sbrk(int incr);
static int32_t get_free_ram() {
  volatile char top = 't';
  uintptr_t sp = reinterpret_cast<uintptr_t>(&top);
  uintptr_t hp = reinterpret_cast<uintptr_t>(sbrk(0));
  return (sp >= hp) ? static_cast<int32_t>(sp - hp) : 0;
}

// ----------------------------------------------------------------------------
// 割り込み停止状態(HardFault等)でも動作する低レベルUSART1/PC13直接出力ヘルパ
// ----------------------------------------------------------------------------
#if defined(STM32F1xx)
static void fault_led_init(void) {
  RCC->APB2ENR |= RCC_APB2ENR_IOPCEN;
  // PC13 を汎用プッシュプル出力 (2MHz: MODE13=10, CNF13=00) に設定
  GPIOC->CRH = (GPIOC->CRH & ~(0xFUL << 20)) | (0x2UL << 20);
}

static void fault_led_set(bool on) {
  // BluePill PC13 は Active-LOW (LOWで点灯, HIGHで消灯)
  GPIOC->BSRR = on ? (1UL << (13 + 16)) : (1UL << 13);
}

static void fault_delay_loops(volatile uint32_t loops) {
  while (loops--) {
    __NOP();
  }
}

static void fault_usart1_putc(char c) {
  if ((RCC->APB2ENR & RCC_APB2ENR_USART1EN) == 0UL) return;
  if ((USART1->CR1 & USART_CR1_UE) == 0UL) return;
  uint32_t to = 200000UL;
  while (((USART1->SR & USART_SR_TXE) == 0UL) && --to) {}
  USART1->DR = (uint8_t)c;
}

static void fault_usart1_puts(const char* s) {
  while (*s) {
    fault_usart1_putc(*s++);
  }
}

static void fault_usart1_hex32(uint32_t v) {
  static const char hex[] = "0123456789ABCDEF";
  fault_usart1_puts("0x");
  for (int i = 7; i >= 0; --i) {
    fault_usart1_putc(hex[(v >> (i * 4)) & 0xFU]);
  }
}

static void fault_usart1_dec(uint32_t v) {
  char buf[12];
  int i = 0;
  do {
    buf[i++] = (char)('0' + (v % 10UL));
    v /= 10UL;
  } while (v > 0UL && i < 11);
  while (i > 0) {
    fault_usart1_putc(buf[--i]);
  }
}

static void __attribute__((noreturn)) fault_trap(const char* kind) {
  __disable_irq();
  fault_led_init();

  fault_usart1_puts("\r\n[FATAL] ");
  fault_usart1_puts(kind);
  fault_usart1_puts(" at stage=");
  fault_usart1_dec(g_boot_stage);
  fault_usart1_puts(" CFSR=");
  fault_usart1_hex32(SCB->CFSR);
  fault_usart1_puts(" HFSR=");
  fault_usart1_hex32(SCB->HFSR);
  fault_usart1_puts(" BFAR=");
  fault_usart1_hex32(SCB->BFAR);
  fault_usart1_puts("\r\n");

  // 到達ステージ番号回数だけ PC13 LED を高速点滅 → 長休止 を繰り返す
  uint8_t blinks = (g_boot_stage > 0U) ? g_boot_stage : 1U;
  for (;;) {
    for (uint8_t i = 0; i < blinks; ++i) {
      fault_led_set(true);
      fault_delay_loops(900000UL);
      fault_led_set(false);
      fault_delay_loops(900000UL);
    }
    fault_delay_loops(4500000UL);
  }
}

// premain()(101) 直後、ユーザー静的コンストラクタ(65535)より前に実行
// ここで PC13 LED を点灯させ、Stage 1 到達を記録する
__attribute__((constructor(102))) static void boot_log_early_ctor(void) {
  g_boot_stage = 1;
  fault_led_init();
  fault_led_set(true);
}

extern "C" {
void HardFault_Handler(void)  { fault_trap("HardFault"); }
void BusFault_Handler(void)   { fault_trap("BusFault"); }
void UsageFault_Handler(void) { fault_trap("UsageFault"); }
void MemManage_Handler(void)  { fault_trap("MemManage"); }
}
#endif // STM32F1xx

// ----------------------------------------------------------------------------
// 通常診断ログ出力 (Serial USB CDC と Serial1 PA9 の両方へ同時出力)
// ----------------------------------------------------------------------------
static void log_out(const char* msg, int32_t val = 0, uint8_t mode = 0, uint8_t stage = 0) {
  uint32_t ms = millis();
  if (BOOT_LED >= 0) {
    g_led_state = !g_led_state;
    digitalWrite(BOOT_LED, g_led_state ? LOW : HIGH);
  }

  auto emit = [&](Print& p) {
    p.print(F("[BOOT +"));
    p.print(ms);
    p.print(F("ms]"));
    if (stage > 0U) {
      p.print(F("[S"));
      if (stage < 10U) p.print('0');
      p.print(stage);
      p.print(']');
    }
    p.print(' ');
    p.print(msg ? msg : "(null)");
    if (mode == 1) {
      p.print(F(": "));
      p.println(val);
    } else if (mode == 2) {
      p.print(F(": 0x"));
      p.println(static_cast<uint32_t>(val), HEX);
    } else {
      p.println();
    }
  };

#if defined(HAVE_HWSERIAL1) || defined(USART1)
  if (g_s1_ready) {
    emit(Serial1);
    Serial1.flush();
  }
#endif
  if (Serial) {
    emit(Serial);
  }
}

extern "C" {

void boot_log_init(void) {
  g_boot_stage = 2;
  if (BOOT_LED >= 0) {
    pinMode(BOOT_LED, OUTPUT);
    digitalWrite(BOOT_LED, HIGH);
  }
#if defined(HAVE_HWSERIAL1) || defined(USART1)
  Serial1.begin(115200);
  g_s1_ready = true;
  Serial1.println(F("\r\n=========================================="));
  Serial1.println(F("[BOOT] Diagnostic Log (Serial1 PA9 115200)"));
  Serial1.println(F("=========================================="));
  Serial1.flush();
#endif
  Serial.begin(115200);
  for (uint8_t i = 0; i < 30; i++) {
    if (Serial) {
      delay(150);
      break;
    }
    if (BOOT_LED >= 0) digitalWrite(BOOT_LED, (i % 2) ? LOW : HIGH);
    delay(100);
  }
  if (BOOT_LED >= 0) digitalWrite(BOOT_LED, LOW);

  if (Serial) {
    Serial.println(F("\r\n[BOOT] Diagnostic Log (USB CDC)"));
  }
  log_out("boot_log_init done (USB ready?)", Serial ? 1 : 0, 1, 2);
}

void boot_log_stage(uint8_t stage, const char* msg) {
  g_boot_stage = stage;
  log_out(msg, 0, 0, stage);
}

void boot_log(const char* msg) {
  log_out(msg, 0, 0, g_boot_stage);
}

void boot_log_val(const char* msg, int32_t val) {
  log_out(msg, val, 1, g_boot_stage);
}

void boot_log_hex(const char* msg, uint32_t val) {
  log_out(msg, static_cast<int32_t>(val), 2, g_boot_stage);
}

void boot_log_ram(void) {
  boot_log_val("Free SRAM (bytes)", get_free_ram());
}

} // extern "C"

#endif // ENABLE_BOOT_LOG
