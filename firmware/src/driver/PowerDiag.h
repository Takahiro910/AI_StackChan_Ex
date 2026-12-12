#ifndef _POWER_DIAG_H
#define _POWER_DIAG_H

#include <Arduino.h>

// 電源とリセット理由の診断。USB を外した状態（シリアルが読めない状態）で落ちる原因を調べるためのもの。
//  - 起動のたびにリセット理由を NVS に記録する（直近 8 回）。
//  - AXP192 機では電池電圧・電池電流・APS 電圧を 100ms ごとに測り、直近 64 点を RTC メモリに置く。
//    RTC メモリは電源が落ちないリセット（ブラウンアウト、パニック、WDT）をまたいで残るので、
//    再起動後に「落ちる直前の 6 秒」を読める。電源ごと落ちた場合は残らず、リセット理由が POWERON になる。
//  - GET /diag で JSON を返す。電池駆動中でも Wi-Fi 越しに読める。
// -DENABLE_POWER_DIAG で有効になる。
namespace PowerDiag {
  void begin();                 // M5.begin() の直後に呼ぶ。リセット理由の記録と、直前の実行の記録の退避
  void startSampler();          // 計測タスクを起動する（AXP192 機のみ）
  const char* resetReasonName();
  uint32_t bootCount();
  String json();                // /diag の中身
}

#endif // _POWER_DIAG_H
