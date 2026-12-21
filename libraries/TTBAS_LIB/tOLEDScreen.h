//
// file: tOLEDScreen.h
// SH1106/SSD1306/SSD1309利用ターミナルスクリーン制御クラス
// 2017/09/14 作成
// 修正日 2018/08/18, init()に横位置補正、縦位置補正引数の追加
// 修正日 2018/08/31, gpeek(),ginp()の戻り値、引数の型を変更
// 修正日 2026/12/19, 全体最適・脆弱性対策・高速化:
//   - USE_OLED==1 ガード追加（非OLED構成での不要ビルド・リンク排除）
//   - ページ単位ダーティ管理＆バッチ更新・回転0高速フォント直書きパス追加
//   - end() 実装による動的オブジェクト解放、ginp/gscroll/縦スクロール修正
//

#ifndef __tOLEDScreen_h__
#define __tOLEDScreen_h__

#if defined(__has_include)
  #if __has_include("ttconfig.h")
    #include "ttconfig.h"
  #elif __has_include("../../ttbasic/ttconfig.h")
    #include "../../ttbasic/ttconfig.h"
  #endif
#endif

#if !defined(USE_OLED) || (USE_OLED == 1)

#include "tGraphicScreen.h"

#ifndef OLED_DEV
  #define OLED_DEV 1 // 0:SH1106 1:SSD1306/SSD1309
#endif

#if OLED_DEV == 0
  #include <Adafruit_SH1106_STM32.h>
#else
  #include <Adafruit_SSD1306_STM32_TT.h>
#endif

#ifndef PS2DEV
  #define PS2DEV     1
#endif
#define TV_FONT_EX 1    // フォント倍率

class tOLEDScreen : public tGraphicScreen {
 private:
#if OLED_DEV == 0
  Adafruit_SH1106* oled = NULL;
#else
  Adafruit_SSD1306* oled = NULL;
#endif

  uint16_t f_width = 6;     // フォント幅(ドット)
  uint16_t f_height = 8;    // フォント高さ(ドット)
  uint16_t fgcolor = 1;
  uint16_t bgcolor = 0;
  uint16_t fontEx = 1;      // フォント拡大率
  uint16_t pos_gx = 0;      // グラフィックカーソル
  uint16_t pos_gy = 0;      // グラフィックカーソル
  uint8_t  dirtyMask = 0;   // 変更済みページビットマスク (page 0..7)
  bool     batchMode = false; // バッチ描画中は即時転送を抑止

  uint8_t rectToPageMask(int16_t x, int16_t y, int16_t w, int16_t h) const;
  void flushIfNeeded(uint8_t pageMask);

 protected:
  void INIT_DEV() override;                             // デバイスの初期化
  void WRITE(uint8_t x, uint8_t y, uint8_t c) override; // 文字の表示
  void CLEAR() override;                                // 画面全消去
  void CLEAR_LINE(uint8_t l) override;                  // 行の消去
  void SCROLL_UP() override;                            // スクロールアップ
  void SCROLL_DOWN() override;                          // スクロールダウン
  void INSLINE(uint8_t l) override;                     // 指定行に1行挿入(下スクロール)
  void drawBitmap_x2(int16_t x, int16_t y,
         const uint8_t *bitmap, int16_t w, int16_t h,
         uint16_t color, uint16_t ex, uint8_t f = 0);

 public:
  void init(const uint8_t* fnt, uint16_t ln = 256, uint8_t kbd_type = false,
            uint8_t* extmem = NULL, uint8_t vmode = TV_FONT_EX, int8_t rt = 3,
            int8_t Hajst = 0, int8_t Vajst = 0, uint8_t ifmode = 0) override;
  void end() override;
  void cls() override;
  void refresh() override;
  void scroll_up() override;
  void scroll_down() override;
  void setColor(uint16_t fc, uint16_t bc) override;     // 文字色指定
  void setAttr(uint16_t attr) override;                 // 文字属性

  uint8_t drawCurs(uint8_t x, uint8_t y) override;      // カーソル表示
  void setScreen(uint8_t mode, uint8_t rt = 3) override; // スクリーンモード設定

  // グラフィック描画
  void  ginit() override {}
  inline uint8_t *getfontadr() override { return font ? (font + 3) : NULL; }
  uint8_t* getGRAM() override;
  uint16_t getGRAMsize() override;
  void     update(bool forceAll = false);
  void     setBatch(bool enable);
  void     pset(int16_t x, int16_t y, uint16_t c) override;
  void     line(int16_t x1, int16_t y1, int16_t x2, int16_t y2, uint16_t c) override;
  void     circle(int16_t x, int16_t y, int16_t r, uint16_t c, int8_t f) override;
  void     rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c, int8_t f) override;
  void     bitmap(int16_t x, int16_t y, uint8_t* adr, uint16_t index, uint16_t w, uint16_t h,
                  uint16_t d, uint16_t rgb = 0, uint8_t mode = 0) override;
  uint16_t gpeek(int16_t x, int16_t y) override;
  int16_t  ginp(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) override;
  void     set_gcursor(uint16_t, uint16_t) override;
  void     gputch(uint8_t c) override;

  void     cscroll(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t d) override;
  void     gscroll(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t mode) override;
};

#endif // !defined(USE_OLED) || (USE_OLED == 1)

#endif // __tOLEDScreen_h__
