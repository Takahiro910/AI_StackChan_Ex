#if defined(USE_SERVO)

#include "NeckMotion.h"
#include <Preferences.h>

namespace {

// pan: ＋−で左右、tilt: ＋が下（中心からの度）。move ミリ秒かけて動き、hold ミリ秒止まる。
struct Key { int8_t pan; int8_t tilt; uint16_t move; uint16_t hold; };
struct NeckMove { const char* name; const Key* keys; uint8_t count; };

const Key kNod[]        = { {0, 15, 220, 0}, {0, 0, 220, 60}, {0, 15, 220, 0}, {0, 0, 220, 0} };
const Key kShake[]      = { {20, 0, 160, 0}, {-20, 0, 260, 0}, {20, 0, 260, 0}, {-20, 0, 260, 0}, {0, 0, 160, 0} };
const Key kTilt[]       = { {15, -10, 400, 1200}, {0, 0, 400, 0} };
const Key kLookAround[] = { {60, 0, 700, 400}, {-60, 0, 1100, 400}, {0, 0, 700, 0} };
const Key kBrag[]       = { {0, -15, 400, 150}, {15, -15, 450, 0}, {-15, -15, 700, 0}, {15, -15, 700, 0}, {-15, -15, 700, 0}, {0, 0, 500, 0} };
const Key kCower[]      = { {0, 20, 200, 0},
                            {5, 20, 80, 0}, {-5, 20, 80, 0}, {5, 20, 80, 0}, {-5, 20, 80, 0},
                            {5, 20, 80, 0}, {-5, 20, 80, 0}, {5, 20, 80, 0}, {-5, 20, 80, 500}, {0, 0, 700, 0} };
const Key kDance[]      = { {30, 0, 180, 0}, {-30, 0, 300, 0}, {30, 0, 300, 0}, {-30, 0, 300, 0}, {30, 0, 300, 0},
                            {-30, 0, 300, 0}, {30, 0, 300, 0}, {-30, 0, 300, 0}, {0, 0, 180, 0} };
// spin は車体のその場旋回が本体。車体がつながるまでの代わりに、首を大きく 1 回振り回して正面で止める
const Key kSpin[]       = { {-60, -10, 300, 0}, {60, -10, 450, 0}, {0, -10, 250, 500}, {0, 0, 300, 0} };
// back_off も車体の後退は未接続。首だけ素早く引く
const Key kBackOff[]    = { {0, 10, 120, 700}, {0, 0, 500, 0} };

#define MOTION(name, keys) { name, keys, sizeof(keys) / sizeof(keys[0]) }
const NeckMove kMotions[] = {
  MOTION("nod", kNod), MOTION("shake", kShake), MOTION("tilt", kTilt),
  MOTION("look_around", kLookAround), MOTION("brag", kBrag), MOTION("cower", kCower),
  MOTION("dance", kDance), MOTION("spin", kSpin), MOTION("back_off", kBackOff),
};
const int kMotionCount = sizeof(kMotions) / sizeof(kMotions[0]);

// 要求は「最後の 1 件」だけ持つ。タスクをまたいで読み書きするので、取り出しは排他で行う
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
volatile int requested = -1;

int take() {
  portENTER_CRITICAL(&mux);
  const int r = requested;
  requested = -1;
  portEXIT_CRITICAL(&mux);
  return r;
}

// 中心位置の微調整。いまの値、保存済みの値、servo タスクへの反映待ち
NeckMotion::Trim trimNow = {0, 0};
NeckMotion::Trim trimSaved = {0, 0};
volatile bool trimDirty = false;

int clampTrim(int v) { return constrain(v, -NeckMotion::kTrimLimit, NeckMotion::kTrimLimit); }

bool takeTrim(NeckMotion::Trim* out) {
  portENTER_CRITICAL(&mux);
  const bool dirty = trimDirty;
  trimDirty = false;
  *out = trimNow;
  portEXIT_CRITICAL(&mux);
  return dirty;
}

}  // namespace

bool NeckMotion::request(const char* name) {
  if(name == nullptr) return false;
  for(int i = 0; i < kMotionCount; i++){
    if(strcmp(name, kMotions[i].name) == 0){
      portENTER_CRITICAL(&mux);
      requested = i;
      portEXIT_CRITICAL(&mux);
      return true;
    }
  }
  return false;
}

bool NeckMotion::pending() { return requested >= 0 || trimDirty; }

NeckMotion::Trim NeckMotion::loadTrim() {
  Preferences prefs;
  if(prefs.begin("stackchan", true)){
    trimSaved.pan = clampTrim(prefs.getChar("trim_pan", 0));
    trimSaved.tilt = clampTrim(prefs.getChar("trim_tilt", 0));
    prefs.end();
  }
  trimNow = trimSaved;
  return trimNow;
}

NeckMotion::Trim NeckMotion::trim() { return trimNow; }
NeckMotion::Trim NeckMotion::savedTrim() { return trimSaved; }

void NeckMotion::requestTrim(int pan, int tilt) {
  portENTER_CRITICAL(&mux);
  trimNow.pan = clampTrim(pan);
  trimNow.tilt = clampTrim(tilt);
  trimDirty = true;
  portEXIT_CRITICAL(&mux);
}

bool NeckMotion::saveTrim() {
  const Trim t = trimNow;
  Preferences prefs;
  if(!prefs.begin("stackchan", false)) return false;
  const bool ok = prefs.putChar("trim_pan", (int8_t)t.pan) && prefs.putChar("trim_tilt", (int8_t)t.tilt);
  prefs.end();
  if(ok) trimSaved = t;
  return ok;
}

void NeckMotion::play(ServoCustom* servo) {
  Trim t;
  if(takeTrim(&t)){
    servo->setTrim(t.pan, t.tilt);
    servo->moveTo(0, 0, 150);
  }
  const int idx = take();
  if(idx < 0) return;
  const NeckMove& m = kMotions[idx];
  for(int i = 0; i < m.count; i++){
    servo->moveTo(m.keys[i].pan, m.keys[i].tilt, m.keys[i].move);
    for(uint32_t t = 0; t < m.keys[i].hold && !pending(); t += 20) delay(20);
    if(pending()) return;
  }
}

#endif  // USE_SERVO
