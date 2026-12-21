//
// file: tTVscreen.h
// ターミナルスクリーン制御ライブラリ ヘッダファイル for Arduino STM32
// V1.0 作成日 2017/03/22 by たま吉さん
// 修正日 2026/10/31, STM32duino公式コア対応
// 修正日 2026/12/19, 全体最適・脆弱性対策・高速化:
//   - USE_NTSC==1 ガード追加（非NTSC構成での不要ビルド・DMA IRQ巻き込み排除）
//   - ビットバンド8bitマスクバグ (j & 0xf8 -> j & ~7U) と境界チェック修正
//   - 未使用メンバ削除、drawCurs 直接ビットバンド反転高速化
//

#ifndef __tTVscreen_h__
#define __tTVscreen_h__

#if defined(__has_include)
  #if __has_include("ttconfig.h")
    #include "ttconfig.h"
  #elif __has_include("../../ttbasic/ttconfig.h")
    #include "../../ttbasic/ttconfig.h"
  #endif
#endif

#if !defined(USE_NTSC) || (USE_NTSC == 1)

#include <Arduino.h>
#include <TTVout.h>
#include "tGraphicScreen.h"

// スクリーン定義
#define SC_FIRST_LINE  0  // スクロール先頭行
#define SC_TEXTNUM   256  // 1行確定文字列長さ

extern uint16_t f_width;    // フォント幅(ドット)
extern uint16_t f_height;   // フォント高さ(ドット)

class tTVscreen : public tGraphicScreen {
  private:
    TTVout TV;

    uint16_t c_width = 0;     // 横文字数
    uint16_t c_height = 0;    // 縦文字数
    uint8_t* vram = NULL;     // VRAM先頭
    volatile uint32_t *b_adr = NULL; // フレームバッファビットバンドアドレス

    void tv_init(int16_t ajst, int16_t Hajst, int16_t Vajst, uint8_t* extmem = NULL, uint8_t vmode = SC_DEFAULT);

    uint8_t drawCurs(uint8_t x, uint8_t y) override;

    // 文字の表示
    void write(uint8_t x, uint8_t y, uint8_t c) { TV.print_char((uint16_t)(x * f_width), (uint16_t)(y * f_height), c); }
    // 指定行の1行クリア
    void clerLine(uint16_t l) {
      if (this->vram && l < this->c_height) {
        memset(this->vram + (size_t)f_height * (this->g_width >> 3) * l, 0, (size_t)f_height * (this->g_width >> 3));
      }
    }
    void tv_dot(int16_t x, int16_t y, int16_t n, uint8_t c) {
      if (!b_adr || n <= 0) return;
      int16_t x0 = (x < 0) ? 0 : x;
      int16_t y0 = (y < 0) ? 0 : y;
      int16_t x1 = (int16_t)(x + n);
      int16_t y1 = (int16_t)(y + n);
      if (x1 > (int16_t)g_width)  x1 = (int16_t)g_width;
      if (y1 > (int16_t)g_height) y1 = (int16_t)g_height;
      for (int16_t i = y0; i < y1; i++) {
        uint32_t row = (uint32_t)g_width * (uint16_t)i;
        for (int16_t j = x0; j < x1; j++) {
          b_adr[row + ((uint16_t)j & ~7U) + 7U - ((uint16_t)j & 7U)] = c;
        }
      }
    }
    void tv_bitmap(int16_t x, int16_t y, uint8_t* adr, uint16_t index, uint16_t w, uint16_t h, uint16_t n);

  public:
    // グラフィック描画
    void ginit() override {}

    uint8_t *getfontadr() override { return font ? (font + 3) : NULL; }
    uint8_t *getGRAM() override { return this->vram; }
    uint16_t getGRAMsize() override { return (uint16_t)((this->g_width >> 3) * this->g_height); }
    void     pset(int16_t x, int16_t y, uint16_t c) override { this->TV.set_pixel(x, y, (uint8_t)c); }
    void     line(int16_t x1, int16_t y1, int16_t x2, int16_t y2, uint16_t c) override { TV.draw_line(x1, y1, x2, y2, (uint8_t)c); }
    void     circle(int16_t x, int16_t y, int16_t r, uint16_t c, int8_t f) override { TV.draw_circle(x, y, r, (uint8_t)c, f ? f : -1); }
    void     rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c, int8_t f) override { TV.draw_rect(x, y, w, h, (uint8_t)c, f ? f : -1); }
    void     bitmap(int16_t x, int16_t y, uint8_t* adr, uint16_t index, uint16_t w, uint16_t h, uint16_t d, uint16_t rgb = 0, uint8_t mode = 0) override {
               (void)rgb; (void)mode;
               tv_bitmap(x, y, adr, index, w, h, d);
             }
    void     gscroll(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t mode) override;
    uint16_t gpeek(int16_t x, int16_t y) override {
               if (!b_adr || x < 0 || y < 0 || x >= (int16_t)g_width || y >= (int16_t)g_height) return 0;
               return (uint16_t)b_adr[(uint32_t)g_width * (uint16_t)y + ((uint16_t)x & ~7U) + 7U - ((uint16_t)x & 7U)];
             }
    int16_t  ginp(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) override;
    void     set_gcursor(uint16_t x, uint16_t y) override { TV.set_cursor(x, y); }
    void     gputch(uint8_t c) override { TV.write(c); }

  protected:
    void INIT_DEV() override {}
    void WRITE(uint8_t x, uint8_t y, uint8_t c) override { write(x, y, c); }
    void CLEAR() override { TV.cls(); }
    void CLEAR_LINE(uint8_t l) override { clerLine(l); }
    void SCROLL_UP() override;
    void SCROLL_DOWN() override;
    void INSLINE(uint8_t l) override;

  public:
    // スクリーンの初期設定
    void init(const uint8_t* fnt,
              uint16_t ln = 256, uint8_t kbd_type = false,
              uint8_t* extmem = NULL, uint8_t vmode = 1, int8_t NTSCajst = 0,
              int8_t Hajst = 0, int8_t Vajst = 0, uint8_t ifmode = 0) override;

    void end() override;                    // スクリーンの利用の終了
    void refresh_line(uint16_t l) override; // 行の再表示

    // 垂直同期信号補正
    void adjustNTSC(int8_t ajst, int8_t hpos = 0, int8_t vpos = 0) { this->TV.TNTSC->adjust(ajst, hpos, vpos); }
};

#endif // !defined(USE_NTSC) || (USE_NTSC == 1)

#endif // __tTVscreen_h__
