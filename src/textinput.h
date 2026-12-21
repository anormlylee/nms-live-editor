// 输入小窗：游戏要求输入文字时弹出的本机原生窗口，系统输入法（含中文）可用。只能在主线程调用。
#pragma once

// 关闭小窗时回调一次：submitted 为假表示取消，此时 text 是空串
typedef void (*TextDone)(bool submitted, const char *text);

// title 是游戏给的提示（如“重命名”），text 是已有文字，maxChars 是游戏允许的最多字数
void textShow(const char *title, const char *text, int maxChars, TextDone done);
bool textVisible();
void textCancel();   // 游戏那边已经不等了，按取消关掉
