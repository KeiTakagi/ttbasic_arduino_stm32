//
// File: TFlash.cpp
// Arduino STM32 内部フラッシュメモリ書き込みライブラリ
// STM32duino (Arduino_Core_STM32) 対応版
// 修正日 2026/10/31, STM32duino公式コア対応
//                   旧libmaple レジスタ直叩きからSTM32 HAL(HAL_FLASHEx_Erase/HAL_FLASH_Program)
//                   およびCMSIS(FLASH_SR_WRPRTERR)による安全なフラッシュ消去・書き込みに刷新
// 修正日 2026/12/20, セキュリティ強化:
//                   - リンカスクリプト終端シンボル(_sidata + (_edata - _sdata))による
//                     ファームウェア本体の動的消去・書込み保護を実装
//                   - 実搭載Flash容量(LL_GetFlashSize / FLASH_BANK1_END)の動的検出に対応
//

#include <Arduino.h>
#include <TFlash.h>
#if defined(STM32F1xx)
  #include "stm32yyxx_ll_utils.h"
#endif

// STM32F1 Flash基準・デフォルト終端アドレス
#define TFLASH_BASE_ADDR       0x08000000UL
#define TFLASH_DEFAULT_MIN     0x08002000UL
#if defined(FLASH_PAGE_SIZE)
  #define TFLASH_PAGE_BYTES    ((uint32_t)FLASH_PAGE_SIZE)
#else
  #define TFLASH_PAGE_BYTES    1024UL
#endif

#if defined(FLASH_BANK1_END)
  #define TFLASH_FALLBACK_END  ((uint32_t)(FLASH_BANK1_END) + 1UL)
#else
  #define TFLASH_FALLBACK_END  0x08020000UL
#endif

// リンカスクリプト提供シンボル（ファームウェア本体 .text/.rodata + .data 初期値イメージ終端）
#if defined(__GNUC__) && defined(ARDUINO_ARCH_STM32)
extern "C" {
  extern uint8_t _sidata;
  extern uint8_t _sdata;
  extern uint8_t _edata;
}
#endif

static uint32_t g_custom_min_addr = 0UL;

static uint32_t computeFirmwareEndAligned() {
  uint32_t minAddr = TFLASH_DEFAULT_MIN;
#if defined(__GNUC__) && defined(ARDUINO_ARCH_STM32)
  uintptr_t sidata = (uintptr_t)&_sidata;
  uintptr_t dataLen = (uintptr_t)&_edata - (uintptr_t)&_sdata;
  uintptr_t rawEnd = sidata + dataLen;
  if (rawEnd >= TFLASH_BASE_ADDR && rawEnd < 0x08200000UL) {
    uint32_t aligned = ((uint32_t)rawEnd + (TFLASH_PAGE_BYTES - 1UL)) & ~(TFLASH_PAGE_BYTES - 1UL);
    if (aligned > minAddr) {
      minAddr = aligned;
    }
  }
#endif
  return minAddr;
}

void TFlash_Class::setMinAddress(uint32_t minAddr) {
  uint32_t fwMin = computeFirmwareEndAligned();
  uint32_t aligned = (minAddr + (TFLASH_PAGE_BYTES - 1UL)) & ~(TFLASH_PAGE_BYTES - 1UL);
  g_custom_min_addr = (aligned > fwMin) ? aligned : fwMin;
}

uint32_t TFlash_Class::getMinAddress() const {
  uint32_t fwMin = computeFirmwareEndAligned();
  return (g_custom_min_addr > fwMin) ? g_custom_min_addr : fwMin;
}

uint32_t TFlash_Class::getEndAddress() const {
  uint32_t endAddr = TFLASH_FALLBACK_END;
#if defined(STM32F1xx) && defined(FLASH_SIZE_DATA_REGISTER)
  uint32_t kb = (uint32_t)LL_GetFlashSize();
  // 異常値ガード (STM32F103 は通常 32KB〜1024KB)
  if (kb >= 32UL && kb <= 1024UL) {
    endAddr = TFLASH_BASE_ADDR + (kb * 1024UL);
  }
#endif
  // STM32F103C8等の物理128KB個体では、レジスタが64KBを返していても
  // 64KB超のファームウェアが動作しているため、ビルド時上限(TFLASH_FALLBACK_END)を採用する
  if (endAddr < TFLASH_FALLBACK_END && computeFirmwareEndAligned() > endAddr) {
    endAddr = TFLASH_FALLBACK_END;
  }
  return endAddr;
}

uint16_t TFlash_Class::getTotalPages(uint16_t pageSize) const {
  if (pageSize == 0U) return 0U;
  uint32_t endAddr = getEndAddress();
  if (endAddr <= TFLASH_BASE_ADDR) return 0U;
  return (uint16_t)((endAddr - TFLASH_BASE_ADDR) / (uint32_t)pageSize);
}

static inline bool isAllowedFlashAddr(const TFlash_Class* self, uint32_t addr) {
  return (addr >= self->getMinAddress()) && (addr < self->getEndAddress());
}

// 指定ページの消去
TFLASH_Status TFlash_Class::erasePage(uint32_t pageAddress) {
  if (!isAllowedFlashAddr(this, pageAddress))
    return TFLASH_BAD_ADDRESS;
  if ((pageAddress & (TFLASH_PAGE_BYTES - 1UL)) != 0UL)
    return TFLASH_BAD_ADDRESS;

  FLASH_EraseInitTypeDef EraseInitStruct = {};
  uint32_t PageError = 0;

  EraseInitStruct.TypeErase   = FLASH_TYPEERASE_PAGES;
#if defined(FLASH_BANK_1)
  EraseInitStruct.Banks       = FLASH_BANK_1;
#endif
  EraseInitStruct.PageAddress = pageAddress;
  EraseInitStruct.NbPages     = 1;

  if (HAL_FLASHEx_Erase(&EraseInitStruct, &PageError) != HAL_OK) {
    return TFLASH_ERROR_PG;
  }
  return TFLASH_COMPLETE;
}

// 指定アドレスへの16ビットデータ書き込み
TFLASH_Status TFlash_Class::write(uint16_t* adr, uint16_t data) {
  uint32_t uadr = (uint32_t)(uintptr_t)adr;
  if (!adr || (uadr & 1UL) != 0UL ||
      !isAllowedFlashAddr(this, uadr) || !isAllowedFlashAddr(this, uadr + 1UL)) {
    return TFLASH_BAD_ADDRESS;
  }

  if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, uadr, data) != HAL_OK) {
    return TFLASH_ERROR_PG;
  }
  return TFLASH_COMPLETE;
}

// 指定アドレスへのバイトデータ列の書込み
TFLASH_Status TFlash_Class::write(uint16_t* adr, uint8_t* data, uint16_t len) {
  if (len == 0) {
    return TFLASH_COMPLETE;
  }
  if (!adr || !data) {
    return TFLASH_BAD_ADDRESS;
  }
  uint32_t uadr = (uint32_t)(uintptr_t)adr;
  uint32_t writeBytes = (uint32_t)len + (uint32_t)(len & 1U);
  uint32_t endAddr = getEndAddress();
  if ((uadr & 1UL) != 0UL || !isAllowedFlashAddr(this, uadr) ||
      writeBytes > (endAddr - uadr)) {
    return TFLASH_BAD_ADDRESS;
  }

  TFLASH_Status status = TFLASH_COMPLETE;
  uint16_t d1, d2;

  for (uint32_t i = 0; i < (uint32_t)(len / 2U); i++) {
    d1 = *data++;
    d2 = *data++;
    status = write(adr++, (uint16_t)(d1 | (d2 << 8)));
    if (status != TFLASH_COMPLETE)
      return status;
  }
  if (len & 1U) {
    // 端数バイトの処理
    d1 = *data;
    d2 = 0xffU;
    status = write(adr, (uint16_t)(d1 | (d2 << 8)));
  }
  return status;
}

// 書込みロック
void TFlash_Class::lock() {
  HAL_FLASH_Lock();
}

// 書込みアンロック
void TFlash_Class::unlock() {
  HAL_FLASH_Unlock();
}

TFlash_Class TFlash;
