//
// PS/2・XboxChatpad キーボード入力共通インターフェース (ps22tty.h)
// 2026/12/19 重複前方宣言の統合のため新設
//

#ifndef __PS22TTY_H__
#define __PS22TTY_H__

#include <stdint.h>

void setupPS2(uint8_t kb_type = 0);
void endPS2(void);
uint8_t ps2read(void);

#endif // __PS22TTY_H__
