// FILE: TNTSC.cpp
// Arduino STM32 用 NTSCビデオ出力ライブラリ
// STM32duino (Arduino_Core_STM32) 対応版
// 更新日 2026/10/31, STM32duino公式コア対応
//                   TIM2を公式HardwareTimerに移行、SPI DMA送信をSTM32 LL(Low-Layer)による高速送信に刷新
//                   DMA1_Channel3/5割り込みハンドラの実装
//

#include <TNTSC.h>
#include <SPI.h>
#include <HardwareTimer.h>
#include "stm32f1xx_ll_dma.h"
#include "stm32f1xx_ll_spi.h"
#include "stm32f1xx_ll_bus.h"

#ifndef SPI_CLOCK_DIV2
#define SPI_CLOCK_DIV2   0
#define SPI_CLOCK_DIV4   1
#define SPI_CLOCK_DIV8   2
#define SPI_CLOCK_DIV16  3
#define SPI_CLOCK_DIV32  4
#define SPI_CLOCK_DIV64  5
#define SPI_CLOCK_DIV128 6
#define SPI_CLOCK_DIV256 7
#endif

#define PWM_CLK PA1         // 同期信号出力ピン(PWM)
#define DAT PA7             // 映像信号出力ピン
#define NTSC_S_TOP 3        // 垂直同期開始ライン
#define NTSC_S_END 5        // 垂直同期終了ライン
#define NTSC_VTOP 30        // 映像表示開始ライン
#define IRQ_PRIORITY  2     // タイマー割り込み優先度

// 画面解像度別パラメタ設定
typedef struct  {
  uint16_t width;   // 画面横ドット数
  uint16_t height;  // 画面縦ドット数
  uint16_t ntscH;   // NTSC画面縦ドット数
  uint16_t hsize;   // 横バイト数
  uint8_t  flgHalf; // 縦走査線数 (0:通常 1:半分)
  uint32_t spiDiv;  // SPIクロック分周
} SCREEN_SETUP;

#if (defined(F_CPU) && (F_CPU == 48000000L || F_CPU == 48000000UL))
#define NTSC_TIMER_DIV 2 // システムクロック分周 1/2
const SCREEN_SETUP screen_type[] = {
  { 128,  96, 192, 16, 1, SPI_CLOCK_DIV16 }, // 128x96
  { 256,  96, 192, 32, 1, SPI_CLOCK_DIV8  }, // 256x96 
  { 256, 192, 192, 32, 0, SPI_CLOCK_DIV8  }, // 256x192
  { 512,  96, 192, 64, 1, SPI_CLOCK_DIV4  }, // 512x96 
  { 512, 192, 192, 64, 0, SPI_CLOCK_DIV4  }, // 512x192 
  { 128, 108, 216, 16, 1, SPI_CLOCK_DIV16 }, // 128x108
  { 256, 108, 216, 32, 1, SPI_CLOCK_DIV8  }, // 256x108 
  { 256, 216, 216, 32, 0, SPI_CLOCK_DIV8  }, // 256x216
  { 512, 108, 216, 64, 1, SPI_CLOCK_DIV4  }, // 512x108 
  { 512, 216, 216, 64, 0, SPI_CLOCK_DIV4  }, // 512x216 
};
#else
#define NTSC_TIMER_DIV 3 // システムクロック分周 1/3 (72MHz -> 24MHz)
const SCREEN_SETUP screen_type[] = {
  { 112, 108, 216, 14, 1, SPI_CLOCK_DIV32 }, // 112x108
  { 224, 108, 216, 28, 1, SPI_CLOCK_DIV16 }, // 224x108 
  { 224, 216, 216, 28, 0, SPI_CLOCK_DIV16 }, // 224x216
  { 448, 108, 216, 56, 1, SPI_CLOCK_DIV8  }, // 448x108 
  { 448, 216, 216, 56, 0, SPI_CLOCK_DIV8  }, // 448x216 
};
#endif

#define NTSC_LINE (262+0)                     // 画面構成走査線数
static uint8_t* vram;                         // ビデオ表示フレームバッファ
static volatile uint8_t* ptr;                 // ビデオ表示フレームバッファ参照用ポインタ
static volatile int ntsc_count=1;             // 走査線を数える変数

static void (*_bktmStartHook)() = NULL;       // ブランキング期間開始フック
static void (*_bktmEndHook)()  = NULL;        // ブランキング期間終了フック

static uint8_t  _screen;
static uint16_t _width;
static uint16_t _height;
static uint16_t _ntscHeight;
static uint16_t _vram_size;
static volatile int16_t _ntsc_line = NTSC_LINE;
static volatile int16_t _ntsc_adjust = 0;
static volatile int16_t _hAdjust = 0; // 横表示位置補正
static volatile int16_t _vAdjust = 0; // 縦表示位置補正
static uint8_t  _spino = 1;
static SPIClass* pSPI = NULL;
static HardwareTimer* timer2 = NULL;

static constexpr uint8_t kScreenTypeCount =
    static_cast<uint8_t>(sizeof(screen_type) / sizeof(screen_type[0]));

uint16_t TNTSC_class::width()  { return _width; }
uint16_t TNTSC_class::height() { return _height; }
uint16_t TNTSC_class::vram_size() { return _vram_size; }
uint16_t TNTSC_class::screen() { return _screen; }

// ブランキング期間開始フック設定
void TNTSC_class::setBktmStartHook(void (*func)()) {
  _bktmStartHook = func;
}

// ブランキング期間終了フック設定
void TNTSC_class::setBktmEndHook(void (*func)()) {
  _bktmEndHook = func;
}

// DMA用割り込みハンドラ(データ出力をクリア・スピン待ちに有限ガード付与)
extern "C" void DMA1_Channel3_IRQHandler(void) {
  if (LL_DMA_IsActiveFlag_TC3(DMA1)) {
    LL_DMA_ClearFlag_TC3(DMA1);
    uint32_t guard = 256U;
    while (LL_SPI_IsActiveFlag_BSY(SPI1) && --guard) {}
    LL_SPI_TransmitData8(SPI1, 0);
  }
}

extern "C" void DMA1_Channel5_IRQHandler(void) {
  if (LL_DMA_IsActiveFlag_TC5(DMA1)) {
    LL_DMA_ClearFlag_TC5(DMA1);
    uint32_t guard = 256U;
    while (LL_SPI_IsActiveFlag_BSY(SPI2) && --guard) {}
    LL_SPI_TransmitData8(SPI2, 0);
  }
}

// DMAを使ったデータ出力
void TNTSC_class::SPI_dmaSend(uint8_t *transmitBuf, uint16_t length) {
  if (!transmitBuf || length == 0) return;
  uint32_t ll_ch = (_spino == 2) ? LL_DMA_CHANNEL_5 : LL_DMA_CHANNEL_3;
  LL_DMA_DisableChannel(DMA1, ll_ch);
  LL_DMA_SetMemoryAddress(DMA1, ll_ch, (uint32_t)transmitBuf);
  LL_DMA_SetDataLength(DMA1, ll_ch, length);
  LL_DMA_EnableChannel(DMA1, ll_ch);
}

// ビデオ用データ表示(ラスタ出力）
void TNTSC_class::handle_vout() {
  int16_t vtop = (int16_t)(NTSC_VTOP + _vAdjust);
  int16_t vend = (int16_t)(vtop + (int16_t)_ntscHeight - 1);

  if (ntsc_count >= vtop && ntsc_count <= vend) {
    SPI_dmaSend((uint8_t *)ptr, screen_type[_screen].hsize);
    if (screen_type[_screen].flgHalf) {
      if ((ntsc_count - vtop) & 1)
        ptr += screen_type[_screen].hsize;
    } else {
      ptr += screen_type[_screen].hsize;
    }
  } else if (ntsc_count == vend + 1) {
    if (_bktmStartHook) _bktmStartHook();
  } else if (ntsc_count == vtop - 1) {
    if (_bktmEndHook) _bktmEndHook();
  }

  // 次の走査線用同期パルス幅設定
  if (ntsc_count >= NTSC_S_TOP - 1 && ntsc_count <= NTSC_S_END - 1) {
    // 垂直同期パルス(PWMパルス幅変更)
    TIM2->CCR2 = 1412;
  } else {
    // 水平同期パルス(PWMパルス幅変更)
    TIM2->CCR2 = 112;
  }

  ntsc_count++;
  if (ntsc_count > _ntsc_line) {
    ntsc_count = 1;
    ptr = vram;
  }
}

void TNTSC_class::adjust(int16_t cnt, int16_t hcnt, int16_t vcnt) {
  if (cnt < -30) cnt = -30;
  if (cnt > 30)  cnt = 30;
  if (hcnt < -120) hcnt = -120;
  if (hcnt > 400)  hcnt = 400;
  if (vcnt < -20)  vcnt = -20;
  if (vcnt > 30)   vcnt = 30;

  _ntsc_adjust = cnt;
  _ntsc_line = (int16_t)(NTSC_LINE + cnt);
  _hAdjust = hcnt;
  _vAdjust = vcnt;

  if (timer2 != NULL) {
    int32_t ccr1 = 225 - 60 + (int32_t)_hAdjust;
    if (ccr1 < 10) ccr1 = 10;
    if (ccr1 > 1500) ccr1 = 1500;
    TIM2->CCR1 = (uint32_t)ccr1;
  }
}

// NTSCビデオ表示開始
void TNTSC_class::begin(uint8_t mode, uint8_t spino, uint8_t* extram) {
  // 再初期化時のリソースリーク防止
  if (timer2 != NULL || vram != NULL || pSPI != NULL) {
    end();
  }

  // スクリーン設定
  _screen = (mode < kScreenTypeCount) ? mode : SC_DEFAULT;
  _width  = screen_type[_screen].width;
  _height = screen_type[_screen].height;
  _vram_size  = (uint16_t)(screen_type[_screen].hsize * _height);
  _ntscHeight = screen_type[_screen].ntscH;
  _spino = spino;
  flgExtVram = false;

  if (extram) {
    vram = extram;
    flgExtVram = true;
  } else {
    vram = (uint8_t*)malloc(_vram_size);
    if (!vram) {
      _width = 0;
      _height = 0;
      _vram_size = 0;
      return;
    }
  }
  cls();
  ptr = vram;
  ntsc_count = 1;

  // SPIの初期化・設定
  if (spino == 2) {
    pSPI = new SPIClass(PB15, PB14, PB13); // MOSI, MISO, SCK
  } else {
    pSPI = &SPI;
  }
  if (!pSPI) {
    if (!flgExtVram) { free(vram); }
    vram = NULL;
    return;
  }
  pSPI->begin();

  SPI_TypeDef* spi_raw = (_spino == 2) ? SPI2 : SPI1;
  // SPE無効化後に安全にCR1を再構成する
  spi_raw->CR1 &= ~SPI_CR1_SPE;
  {
    uint32_t guard = 1000U;
    while ((spi_raw->SR & SPI_SR_BSY) && --guard) {}
  }
  uint32_t rawDiv = screen_type[_screen].spiDiv;
  uint32_t div = (_spino == 2) ? ((rawDiv > 0U) ? (rawDiv - 1U) : 0U) : rawDiv;
  // SPI設定: マスターモード, MSBFIRST, SPI_MODE3 (CPOL=1, CPHA=1), ソフトウェアNSS, 指定分周比
  spi_raw->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_CPOL | SPI_CR1_CPHA | ((div & 0x07U) << 3);
  spi_raw->CR1 |= SPI_CR1_BIDIMODE | SPI_CR1_BIDIOE; // 1線送信モード
  spi_raw->CR2 |= SPI_CR2_TXDMAEN;                    // TX DMA有効化
  spi_raw->CR1 |= SPI_CR1_SPE;                        // SPI有効化

  // DMA設定
  LL_AHB1_GRP1_EnableClock(LL_AHB1_GRP1_PERIPH_DMA1);

  uint32_t ll_ch = (_spino == 2) ? LL_DMA_CHANNEL_5 : LL_DMA_CHANNEL_3;
  IRQn_Type irqn = (_spino == 2) ? DMA1_Channel5_IRQn : DMA1_Channel3_IRQn;

  LL_DMA_DisableChannel(DMA1, ll_ch);
  LL_DMA_ConfigTransfer(DMA1, ll_ch,
    LL_DMA_DIRECTION_MEMORY_TO_PERIPH |
    LL_DMA_MODE_NORMAL |
    LL_DMA_PERIPH_NOINCREMENT |
    LL_DMA_MEMORY_INCREMENT |
    LL_DMA_PDATAALIGN_BYTE |
    LL_DMA_MDATAALIGN_BYTE |
    LL_DMA_PRIORITY_VERYHIGH);

  LL_DMA_SetPeriphAddress(DMA1, ll_ch, (uint32_t)&(spi_raw->DR));
  LL_DMA_EnableIT_TC(DMA1, ll_ch);

  NVIC_SetPriority(irqn, 0);
  NVIC_EnableIRQ(irqn);

  // タイマ2の初期設定
  if (timer2 == NULL) {
    timer2 = new HardwareTimer(TIM2);
  }
  timer2->pause();
  timer2->setPrescaleFactor(NTSC_TIMER_DIV);
  timer2->setOverflow(1524, TICK_FORMAT);

  // PA1: 水平同期信号出力設定 (Active LOW PWM)
  timer2->setMode(2, TIMER_OUTPUT_COMPARE_PWM2, PWM_CLK);
  timer2->setCaptureCompare(2, 112, TICK_COMPARE_FORMAT);

  // 映像出力用 割り込みハンドラ登録
  int32_t ccr1 = 225 - 60 + (int32_t)_hAdjust;
  if (ccr1 < 10) ccr1 = 10;
  if (ccr1 > 1500) ccr1 = 1500;
  timer2->setMode(1, TIMER_OUTPUT_COMPARE_ACTIVE);
  timer2->setCaptureCompare(1, (uint32_t)ccr1, TICK_COMPARE_FORMAT);
  timer2->attachInterrupt(1, handle_vout);
  timer2->setInterruptPriority(IRQ_PRIORITY, 0);

  timer2->refresh();
  timer2->resume();
}

// NTSCビデオ表示終了
void TNTSC_class::end() {
  if (timer2 != NULL) {
    timer2->pause();
    timer2->detachInterrupt(1);
    delete timer2;
    timer2 = NULL;
  }
  uint32_t ll_ch = (_spino == 2) ? LL_DMA_CHANNEL_5 : LL_DMA_CHANNEL_3;
  LL_DMA_DisableChannel(DMA1, ll_ch);
  IRQn_Type irqn = (_spino == 2) ? DMA1_Channel5_IRQn : DMA1_Channel3_IRQn;
  NVIC_DisableIRQ(irqn);

  if (pSPI != NULL) {
    pSPI->end();
    if (_spino == 2) {
      delete pSPI;
    }
    pSPI = NULL;
  }
  if (!flgExtVram && vram != NULL) {
    free(vram);
  }
  vram = NULL;
  ptr = NULL;
  flgExtVram = false;
}

// VRAMアドレス取得
uint8_t* TNTSC_class::VRAM() {
  return vram;
}

// 画面クリア
void TNTSC_class::cls() {
  if (vram && _vram_size) {
    memset(vram, 0, _vram_size);
  }
}

// フレーム間待ち
void TNTSC_class::delay_frame(uint16_t x) {
  if (timer2 == NULL) return;
  int16_t target = (int16_t)(_ntscHeight + NTSC_VTOP + _vAdjust);
  if (target < 1) target = 1;
  if (target > _ntsc_line) target = _ntsc_line;
  while (x) {
    while (ntsc_count != target) {}
    while (ntsc_count == target) {}
    x--;
  }
}

TNTSC_class TNTSC;
