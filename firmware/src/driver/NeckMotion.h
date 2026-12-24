#ifndef _NECK_MOTION_H
#define _NECK_MOTION_H

#include <Arduino.h>
#include "ServoCustom.h"

// 首の動き（do_motion ツールの中身）。
// request() は要求を置くだけですぐ戻る。実際に動かすのは servo タスクで、play() が 1 つの動きを最後まで再生する。
// 再生中に次の要求が来たら、いまの 1 コマが終わったところで打ち切って次へ移る（最後の要求だけを残す）。
namespace NeckMotion {
  bool request(const char* name);   // 知らない名前なら false
  bool pending();
  void play(ServoCustom* servo);    // servo タスク専用
}

#endif  //_NECK_MOTION_H
