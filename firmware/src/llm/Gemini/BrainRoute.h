#if defined(REALTIME_API)

#ifndef _BRAIN_ROUTE_H
#define _BRAIN_ROUTE_H

#include <Arduino.h>
#include <atomic>
#include <WiFi.h>
#include <WebSocketsClient.h>

// Gemini Live への道筋（中継サーバー brain 経由 / 直結）を選び、brain が落ちていたら直結へ切り替える。
//
// すべて WebSocket タスクから呼ぶ（onEvent() も同じタスクの中で呼ばれる）。例外は brain の生死を調べる確認タスクだけで、
// 名前解決に十数秒かかることがあっても、録音や送信を止めないように分けてある。
class BrainRoute {
public:
    typedef void (*ConnectDirectFn)();

    // brain を使う設定のときだけ呼ぶ。呼ばなければ enabled() は false のままで、何もしない
    void begin(WebSocketsClient* ws, const String& host, uint16_t port, ConnectDirectFn connectDirect);
    bool enabled() const { return ws != nullptr; }
    bool viaBrain() const { return route == VIA_BRAIN; }

    // webSocket.loop() の前に毎回呼ぶ。false の間は loop() を呼ばない（接続先を調べている最中）
    bool update(bool idle);

    // webSocketEvent() から呼ぶ
    void onReceive() { pingOutstanding = false; }
    void onSetupComplete();
    void onDisconnected();

private:
    enum Route { UNDECIDED, VIA_BRAIN, DIRECT };
    enum Probe { PROBE_NONE, PROBE_RUNNING, PROBE_OK, PROBE_FAILED };

    static void probeTask(void* arg);
    bool probeOnce();
    void startProbe();
    void connectBrain();
    void connectDirect();
    void brainFailed(const char* why);
    void checkAlive(uint32_t now);

    WebSocketsClient* ws = nullptr;
    ConnectDirectFn connectDirectFn = nullptr;
    String host;
    uint16_t port = 0;

    Route route = UNDECIDED;
    std::atomic<Probe> probe{PROBE_NONE};   // 確認タスクと WebSocket タスクの受け渡し
    IPAddress brainIp;               // 確認タスクが書き、PROBE_OK になってから読む
    int failures = 0;                // brain に続けて失敗した回数
    bool ready = false;              // setupComplete を受け取った
    bool lost = false;               // brain との接続が切れた
    uint32_t connectStartMs = 0;
    uint32_t nextProbeMs = 0;
    uint32_t returnIntervalMs = 0;   // 直結へ切り替えたあと、brain を調べ直す間隔
    uint32_t lastBusyMs = 0;
    uint32_t pingSentMs = 0;
    bool pingOutstanding = false;
};

#endif  //_BRAIN_ROUTE_H

#endif  //REALTIME_API
