//
// file: Adafruit_ILI9341_STM32.h
// STM32duino 公式コア対応 軽量 ILI9341 SPI TFT ドライバ
// 旧 Arduino STM32 (libmaple) 専用 Adafruit_ILI9341_STM の互換APIを提供
//

#ifndef _ADAFRUIT_ILI9341_STM32_H_
#define _ADAFRUIT_ILI9341_STM32_H_

#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>

#define ILI9341_TFTWIDTH   240
#define ILI9341_TFTHEIGHT  320

// ILI9341 主要コマンド
#define ILI9341_SWRESET    0x01
#define ILI9341_SLPOUT     0x11
#define ILI9341_INVOFF     0x20
#define ILI9341_INVON      0x21
#define ILI9341_GAMMASET   0x26
#define ILI9341_DISPOFF    0x28
#define ILI9341_DISPON     0x29
#define ILI9341_CASET      0x2A
#define ILI9341_PASET      0x2B
#define ILI9341_RAMWR      0x2C
#define ILI9341_RAMWRC     0x3C
#define ILI9341_RAMRD      0x2E
#define ILI9341_MADCTL     0x36
#define ILI9341_PIXFMT     0x3A
#define ILI9341_FRMCTR1    0xB1
#define ILI9341_DFUNCTR    0xB6
#define ILI9341_PWCTR1     0xC0
#define ILI9341_PWCTR2     0xC1
#define ILI9341_VMCTR1     0xC5
#define ILI9341_VMCTR2     0xC7
#define ILI9341_GMCTRP1    0xE0
#define ILI9341_GMCTRN1    0xE1

// RGB565 基本カラー定義
#define ILI9341_BLACK       0x0000
#define ILI9341_NAVY        0x000F
#define ILI9341_DARKGREEN   0x03E0
#define ILI9341_DARKCYAN    0x03EF
#define ILI9341_MAROON      0x7800
#define ILI9341_PURPLE      0x780F
#define ILI9341_OLIVE       0x7BE0
#define ILI9341_LIGHTGREY   0xC618
#define ILI9341_DARKGREY    0x7BEF
#define ILI9341_BLUE        0x001F
#define ILI9341_GREEN       0x07E0
#define ILI9341_CYAN        0x07FF
#define ILI9341_RED         0xF800
#define ILI9341_MAGENTA     0xF81F
#define ILI9341_YELLOW      0xFFE0
#define ILI9341_WHITE       0xFFFF
#define ILI9341_ORANGE      0xFD20
#define ILI9341_GREENYELLOW 0xAFE5
#define ILI9341_PINK        0xFC18

class Adafruit_ILI9341_STM32 : public Adafruit_GFX {
 public:
  Adafruit_ILI9341_STM32(int8_t cs, int8_t dc, int8_t rst = -1, SPIClass& spi = SPI);

  void begin(uint32_t freq = 24000000);
  void setRotation(uint8_t r) override;
  void invertDisplay(bool i) override;

  void setAddrWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1);
  void pushColor(uint16_t color);
  void pushColors(uint16_t* data, uint16_t len, uint8_t first = 0);

  void drawPixel(int16_t x, int16_t y, uint16_t color) override;
  void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) override;
  void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) override;
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) override;
  void fillScreen(uint16_t color) override;

  uint16_t readPixel(int16_t x, int16_t y);
  uint16_t color565(uint8_t r, uint8_t g, uint8_t b);

  void writecommand(uint8_t c);
  void writedata(uint8_t d);

 private:
  SPIClass* _spi;
  SPISettings _spiSettings;
  int8_t _cs;
  int8_t _dc;
  int8_t _rst;
  uint8_t _rotation;
  bool _windowFirstWrite;

  inline void startWrite() {
    _spi->beginTransaction(_spiSettings);
    digitalWrite(_cs, LOW);
  }
  inline void endWrite() {
    digitalWrite(_cs, HIGH);
    _spi->endTransaction();
  }
  inline void writeCmdNoCS(uint8_t c) {
    digitalWrite(_dc, LOW);
    _spi->transfer(c);
  }
  inline void writeDataNoCS(uint8_t d) {
    digitalWrite(_dc, HIGH);
    _spi->transfer(d);
  }
  void setAddrWindowNoCS(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1);
  void writeColorRunNoCS(uint16_t color, uint32_t count);
};

#endif // _ADAFRUIT_ILI9341_STM32_H_
