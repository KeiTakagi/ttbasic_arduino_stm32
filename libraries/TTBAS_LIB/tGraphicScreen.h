//
// 2017/08/25 作成 by たま吉さん
// 2018/08/18 修正 by たま吉さん,init()にNTSC用横位置補正、縦位置補正引数の追加
// 2018/08/30 修正 by たま吉さん,gcls()の追加

#ifndef __tGraphicScreen_h__
#define __tGraphicScreen_h__

//#include <Arduino.h>
#include "tscreenBase.h"
#include "tGraphicDev.h"

// PS/2・XboxChatpadキーボードの利用 0:利用しない 1:利用する
#ifndef PS2DEV
#define PS2DEV     1
#endif

class tGraphicScreen : public tscreenBase , public tGraphicDev {
 
 protected:
  uint8_t* font = NULL;                                 // 利用フォント(tTVscreenと同じ)
  
 protected:
  virtual void MOVE(uint8_t y, uint8_t x) override;     // キャラクタカーソル移動(tTVscreenと同じ)
  virtual uint8_t drawCurs(uint8_t x, uint8_t y) = 0;   // カーソル表示


  public:
    virtual void init(const uint8_t* fnt, uint16_t ln, uint8_t kbd_type, uint8_t* extmem, uint8_t vmode, int8_t rt, int8_t Hajst, int8_t Vajst, uint8_t ifmode) = 0;
    virtual void setScreen(uint8_t mode, uint8_t rt) { (void)mode; (void)rt; } // スクリーンモード設定
    inline uint8_t IS_PRINT(uint8_t ch) override
      { return (ch != 0 && ch != ERR) ? 1 : 0; }
    void set_allowCtrl(uint8_t flg) override
      { allowCtrl = flg; }
    void Serial_Ctrl(int16_t ch);
    void reset_kbd(uint8_t kbd_type = false);
    void putch(uint8_t c) override;
    uint8_t get_ch() override;
    inline uint8_t getDevice() { return dev; }
    uint8_t isKeyIn() override;
    void newLine() override;
    void show_curs(uint8_t flg) override;
    void draw_cls_curs() override;
    uint8_t edit() override;
    void cscroll(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t d);
    void gcls() { CLEAR(); }
};

#endif
