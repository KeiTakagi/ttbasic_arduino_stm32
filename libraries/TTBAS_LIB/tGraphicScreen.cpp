// 修正日 2018/01/07 [ENTER]キー処理用にKEY_LFを追加
// 修正日 2018/08/23 SC_KEY_XXX をKEY_XXXに変更
// 修正日 2018/09/14 [F7],[F8]の編集追加

#if defined(__has_include)
  #if __has_include("ttconfig.h")
    #include "ttconfig.h"
  #elif __has_include("../../ttbasic/ttconfig.h")
    #include "../../ttbasic/ttconfig.h"
  #endif
#endif

#if !defined(DISPLAY_DEVICE) || (DISPLAY_DEVICE != 0)

#include "tGraphicScreen.h"
#include "ps22tty.h"


//
// カーソルの移動
// ※pos_x,pos_yは本関数のみでのみ変更可能
//
void tGraphicScreen::MOVE(uint8_t y, uint8_t x) {
  if (!screen || x >= width || y >= height) return;
  if (this->flgCur && this->pos_x < width && this->pos_y < height) {
    uint8_t c = VPEEK(this->pos_x, this->pos_y);
    this->WRITE((uint8_t)this->pos_x, (uint8_t)this->pos_y, c ? c : 32);
    this->drawCurs(x, y);
  }
  this->pos_x = x;
  this->pos_y = y;
}

// シリアルポートスクリーン制御出力(tTVscreenと同じ)
void tGraphicScreen::Serial_Ctrl(int16_t ch) {
  const char* s = NULL;
  size_t len = 0;
  switch (ch) {
    case KEY_BACKSPACE:
      s = "\x08\x1b[P";
      len = 4;
      break;
    case KEY_CTRL_L:
      s = "\x1b[2J\x1b[H";
      len = 7;
      break;
  }
  if (s) {
    if (serialMode == 0) {
      Serial.write((const uint8_t*)s, len);
    } else if (this->serialMode == 1) {
      Serial1.write((const uint8_t*)s, len);
    }
  }
}
// PS/2キーボードリセット(tTVscreenと同じ)
void tGraphicScreen::reset_kbd(uint8_t kbd_type) {
  endPS2();
  setupPS2(kbd_type);
}

// 文字の出力(tTVscreenと同じ: USB CDC未接続時の不要ミラー出力をスキップ)
void tGraphicScreen::putch(uint8_t c) {
  tscreenBase::putch(c);
  if (serialMode == 0) {
    if (Serial) Serial.write(c);
  } else if (this->serialMode == 1) {
    Serial1.write(c);
  }
}

// 改行(tTVscreenと同じ: USB CDC未接続時の不要ミラー出力をスキップ)
void tGraphicScreen::newLine() {
  static const uint8_t crlf[2] = { 0x0d, 0x0a };
  tscreenBase::newLine();
  if (this->serialMode == 0) {
    if (Serial) Serial.write(crlf, 2);
  } else if (this->serialMode == 1) {
    Serial1.write(crlf, 2);
  }
}

// シリアル後続バイトのタイムアウト付き読み取り (エスケープシーケンス解析用)
static int16_t readSerialByteTimeout(uint8_t smode, uint16_t timeout_ms) {
  uint32_t start = millis();
  for (;;) {
    if (smode == 0) {
      if (Serial.available()) return (int16_t)Serial.read();
    } else if (smode == 1) {
      if (Serial1.available()) return (int16_t)Serial1.read();
    } else {
      return -1;
    }
    if ((uint32_t)(millis() - start) >= timeout_ms) return -1;
    yield();
  }
}

// シリアル1キー変換: ANSI/VT100エスケープシーケンス (矢印・編集・Fキー等) を変換・消費し、
// CONSOLE 0 時の特殊キー押下で先頭 0x1B (ESC) が Break 強制中断に誤爆するのを防ぐ
static uint8_t decodeSerialInput(uint8_t smode, uint8_t first) {
  if (first == 0x7FU) return KEY_BACKSPACE;
  if (first != 0x1BU) return first;

  int16_t c2 = readSerialByteTimeout(smode, 80);
  if (c2 < 0 || c2 == 0x1B) return KEY_ESCAPE;

  if (c2 == '[' || c2 == 'O') {
    uint16_t num = 0;
    bool has_sep = false;
    for (uint8_t i = 0; i < 6U; i++) {
      int16_t ch = readSerialByteTimeout(smode, 80);
      if (ch < 0) return 0;
      if (c2 == '[' && ch >= '0' && ch <= '9') {
        if (!has_sep) num = (uint16_t)(num * 10U + (uint16_t)(ch - '0'));
        continue;
      }
      if (c2 == '[' && ch == ';') {
        has_sep = true;
        continue;
      }
      if (ch >= 0x40 && ch <= 0x7E) {
        if (!has_sep && num == 0U) {
          switch (ch) {
            case 'A': return KEY_UP;
            case 'B': return KEY_DOWN;
            case 'C': return KEY_RIGHT;
            case 'D': return KEY_LEFT;
            case 'H': return KEY_HOME;
            case 'F': return KEY_END;
            default:  return 0;
          }
        }
        if (!has_sep && ch == '~') {
          switch (num) {
            case 1:  return KEY_HOME;
            case 2:  return KEY_IC;
            case 3:  return KEY_DC;
            case 4:  return KEY_END;
            case 5:  return KEY_PPAGE;
            case 6:  return KEY_NPAGE;
            default: return 0;
          }
        }
        return 0;
      }
    }
    return 0;
  }
  return 0;
}

// キー入力チェック&キーの取得(tTVscreenと同じ)
uint8_t tGraphicScreen::isKeyIn() {
  if (serialMode == 0) {
    if (Serial.available())
      return decodeSerialInput(0, (uint8_t)Serial.read());
  } else if (this->serialMode == 1) {
    if (Serial1.available())
      return decodeSerialInput(1, (uint8_t)Serial1.read());
  }
#if PS2DEV == 1
  return ps2read();
#else
  return 0;
#endif
}

// 文字入力(tTVscreenと同じ)
uint8_t tGraphicScreen::get_ch() {
  uint8_t c = 0;
  while (1) {
    if (this->serialMode == 0) {
      if (Serial.available()) {
        c = decodeSerialInput(0, (uint8_t)Serial.read());
        if (c) {
          this->dev = 1;
          break;
        }
      }
    } else if (this->serialMode == 1) {
      if (Serial1.available()) {
        c = decodeSerialInput(1, (uint8_t)Serial1.read());
        if (c) {
          this->dev = 2;
          break;
        }
      }
    }
#if PS2DEV == 1
    c = ps2read();
    if (c) {
      this->dev = 0;
      break;
    }
#endif
    yield();
  }
  return c;
}


// カーソルの表示/非表示
void tGraphicScreen::show_curs(uint8_t flg) {
  this->flgCur = flg;
  if (this->flgCur)
    this->drawCurs((uint8_t)this->pos_x, (uint8_t)this->pos_y);
  else
    this->draw_cls_curs();
}

// カーソルの消去
void tGraphicScreen::draw_cls_curs() {
  if (!screen || this->pos_x >= width || this->pos_y >= height) return;
  uint8_t c = VPEEK(this->pos_x, this->pos_y);
  this->WRITE((uint8_t)this->pos_x, (uint8_t)this->pos_y, c ? c : 32);
}

// スクリーン編集
uint8_t tGraphicScreen::edit() {
  uint8_t ch = 0;       // 入力文字
  uint8_t prv_ch  = 0;  // 1つ前の入力文字
  
  do {
    prv_ch = ch;
    ch = get_ch();
    show_curs(false);
    if ((dev != 1 && dev != 2) || allowCtrl) { // シリアル入力は allowCtrl=0 時に制御キー解釈を抑制
      switch(ch) {
        case KEY_ENTER:      // 0x0d [Enter]キー
          show_curs(true);
          return this->enter_text();
          break;

      case KEY_LF:         // シリアルからの[\r(0x0a)]入力対応
        if (prv_ch != KEY_ENTER) {
            show_curs(true);
            return this->enter_text();
          }
          break;
  
        case KEY_CTRL_L:    // [F1],[CTRL+L] 画面クリア
          cls();
          locate(0,0);
          Serial_Ctrl(KEY_CTRL_L);
          break;
   
        case KEY_HOME:      // [HOMEキー] 行先頭移動
          locate(0, pos_y);
          break;
          
        case KEY_NPAGE:     // [PageDown] 表示プログラム最終行に移動
          if (pos_x == 0 && pos_y == height-1) {
            this->edit_scrollUp();
          } else {
            this->moveBottom();
          }
          break;
          
        case KEY_PPAGE:     // [PageUP] 画面(0,0)に移動
          if (pos_x == 0 && pos_y == 0) {
            this->edit_scrollDown();
          } else {
            locate(0, 0);
          }  
          break;
  
        case KEY_CTRL_R:    // [CTRL_R(F5)] 画面更新
          this->refresh();  break;
  
        case KEY_END:       // [ENDキー] 行の右端移動
           this->moveLineEnd();
           break;
  
        case KEY_IC:         // [Insert]キー
          flgIns = !flgIns;
          break;        
  
        case KEY_BACKSPACE:  // [BS]キー
            this->movePosPrevChar();
            this->delete_char();
           Serial_Ctrl(KEY_BACKSPACE);
          break;        
  
        case KEY_DC:         // [Del]キー
        case KEY_CTRL_X:
          this->delete_char();
          break;        
        
        case KEY_RIGHT:      // [→]キー
          this->movePosNextChar();
          break;
  
        case KEY_LEFT:       // [←]キー
          this->movePosPrevChar();
          break;
  
        case KEY_DOWN:       // [↓]キー
          this->movePosNextLineChar();
          break;
        
        case KEY_UP:         // [↑]キー
          this->movePosPrevLineChar();
          break;

        case KEY_F7:        // [F7] 行の分割
        splitLine();
        break;

        case KEY_F8:        // [F8] 行の結合
        margeLine();
        break;
      
        case KEY_CTRL_N:    // [F3],[CTRL+N] 行挿入 
          this->Insert_newLine(pos_y);       
          break;
  
        case KEY_CTRL_D:    // [F2],[CTRL+D] 行削除
          this->clerLine(pos_y);
          break;
        
        default:            // その他
        
        if (IS_PRINT(ch)) {
          this->Insert_char(ch);
        }        
        break;
      }
    } else {
      // PS/2キーボード以外からの入力
      if (ch == KEY_CR) {
        show_curs(true);
        return this->enter_text(); 
      } else {
        this->Insert_char(ch);
      }
    }
    show_curs(true);
  } while (1);
  show_curs(true);
  return 0;
}

// キャラクタ画面スクロール (境界・負値・ゼロ幅高さガード付き)
void tGraphicScreen::cscroll(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t d) {
  if (!screen || x < 0 || y < 0 || w <= 0 || h <= 0 || d > 3) return;
  if ((int32_t)x + w > (int32_t)width || (int32_t)y + h > (int32_t)height) return;

  switch (d) {
    case 0: // 上
      for (int16_t i = 0; i < h - 1; i++) {
        memcpy(&VPEEK(x, y + i), &VPEEK(x, y + i + 1), (size_t)w);
      }
      memset(&VPEEK(x, y + h - 1), 0, (size_t)w);
      break;

    case 1: // 下
      for (int16_t i = 0; i < h - 1; i++) {
        memcpy(&VPEEK(x, y + h - 1 - i), &VPEEK(x, y + h - 2 - i), (size_t)w);
      }
      memset(&VPEEK(x, y), 0, (size_t)w);
      break;

    case 2: // 右
      for (int16_t i = 0; i < h; i++) {
        if (w > 1) memmove(&VPEEK(x + 1, y + i), &VPEEK(x, y + i), (size_t)(w - 1));
        VPOKE(x, y + i, 0);
      }
      break;

    case 3: // 左
      for (int16_t i = 0; i < h; i++) {
        if (w > 1) memmove(&VPEEK(x, y + i), &VPEEK(x + 1, y + i), (size_t)(w - 1));
        VPOKE(x + w - 1, y + i, 0);
      }
      break;
  }

  for (int16_t i = 0; i < h; i++) {
    for (int16_t j = 0; j < w; j++) {
      uint8_t c = VPEEK(x + j, y + i);
      this->WRITE((uint8_t)(x + j), (uint8_t)(y + i), c ? c : 32);
    }
  }
}

#endif // !defined(DISPLAY_DEVICE) || (DISPLAY_DEVICE != 0)
