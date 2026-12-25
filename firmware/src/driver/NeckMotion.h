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

  // 中心位置の微調整（度）。ホーンの取り付けのずれを、組み直さずに直す。向きは動きと同じ（tilt は＋が下）。
  // requestTrim() は値を置くだけですぐ戻り、servo タスクが反映して中心へ動かす。saveTrim() で本体（NVS）に残る。
  struct Trim { int pan; int tilt; };
  const int kTrimLimit = 15;
  Trim loadTrim();                  // NVS から読む。起動時、servo->begin の前に 1 回
  Trim trim();                      // いまの値
  Trim savedTrim();                 // 保存済みの値
  void requestTrim(int pan, int tilt);
  bool saveTrim();
}

#endif  //_NECK_MOTION_H
