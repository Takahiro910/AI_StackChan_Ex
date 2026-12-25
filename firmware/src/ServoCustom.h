#ifndef _SERVO_CUSTOM_H
#define _SERVO_CUSTOM_H

#include <Stackchan_servo.h>

class ServoCustom : public StackchanSERVO {
public:
    ServoCustom(){};
    void moveToOrigin();
    void moveTo(int degX, int degY);
    void moveTo(int degX, int degY, uint32_t millis_for_move);

    // 取り付けのずれを直す微調整（度）。向きは moveTo と同じで、YAML の servo.offset に足して効く。
    // begin の前に呼んだときは、begin に渡す offset へ trimOffsetX / trimOffsetY を足しておく。
    void setTrim(int pan, int tilt);
    int trimOffsetX() const;
    int trimOffsetY() const;

private:
    int _trim_pan = 0;
    int _trim_tilt = 0;

};

#endif  //_SERVO_CUSTOM_H
