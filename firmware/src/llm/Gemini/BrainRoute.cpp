#if defined(REALTIME_API)

#include "BrainRoute.h"

static const char BRAIN_PATH[] = "/ws/google.ai.generativelanguage.v1beta.GenerativeService.BidiGenerateContent";

static const int      MAX_FAILURES          = 2;                // 続けてこの回数失敗したら直結へ
static const uint32_t RETRY_MS              = 1000;
static const uint32_t PROBE_TIMEOUT_MS      = 1500;             // TCP 接続と応答、それぞれの上限
static const uint32_t SETUP_TIMEOUT_MS      = 15 * 1000;        // brain が Gemini への接続をあきらめる時間（8 秒）より長く
static const uint32_t PING_INTERVAL_MS      = 4 * 1000;
static const uint32_t PING_TIMEOUT_MS       = 6 * 1000;
static const uint32_t RETURN_INTERVAL_MS    = 60 * 1000;
static const uint32_t RETURN_INTERVAL_MAX_MS = 10 * 60 * 1000;
static const uint32_t RETURN_IDLE_MS        = 30 * 1000;        // 会話の合間に切り替えて文脈を失わないよう、この時間は待つ

static bool reached(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }

void BrainRoute::begin(WebSocketsClient* _ws, const String& _host, uint16_t _port, ConnectDirectFn connectDirect)
{
    ws = _ws;
    host = _host;
    port = _port;
    connectDirectFn = connectDirect;
    returnIntervalMs = RETURN_INTERVAL_MS;
    nextProbeMs = millis();
    Serial.printf("[Route] brain: %s:%u\n", host.c_str(), port);
}

bool BrainRoute::probeOnce()
{
    IPAddress ip;
    if(!WiFi.hostByName(host.c_str(), ip)) return false;

    WiFiClient client;
    if(!client.connect(ip, port, PROBE_TIMEOUT_MS)) return false;
    client.print("GET /healthz HTTP/1.1\r\nHost: brain\r\nConnection: close\r\n\r\n");

    // 別のサーバーが同じポートにいても間違えないよう、応答の 1 行目まで確かめる
    String line;
    const uint32_t start = millis();
    while(millis() - start < PROBE_TIMEOUT_MS && line.length() < 64){
        if(client.available()){
            const char c = client.read();
            if(c == '\n') break;
            line += c;
        }else{
            if(!client.connected()) break;
            delay(5);
        }
    }
    client.stop();
    if(line.indexOf(" 200") < 0) return false;
    brainIp = ip;
    return true;
}

void BrainRoute::probeTask(void* arg)
{
    BrainRoute* self = (BrainRoute*)arg;
    const bool ok = self->probeOnce();     // WiFiClient と String は、ここを抜けた時点で解放済み
    self->probe = ok ? PROBE_OK : PROBE_FAILED;
    vTaskDelete(NULL);
}

void BrainRoute::startProbe()
{
    probe = PROBE_RUNNING;
    if(xTaskCreatePinnedToCore(probeTask, "brainProbe", 4096, this, 1, NULL, APP_CPU_NUM) != pdPASS){
        probe = PROBE_FAILED;
    }
}

void BrainRoute::connectBrain()
{
    Serial.printf("[Route] via brain (%s)\n", brainIp.toString().c_str());
    route = VIA_BRAIN;
    ready = lost = pingOutstanding = false;
    connectStartMs = millis();
    ws->begin(brainIp, port, BRAIN_PATH);
    // API キーは送らない。ライブラリ既定の "Origin: file://" を消すためにも、必ず何か設定する
    // （brain は Origin の付いた接続を、ブラウザのページとみなして断る）
    ws->setExtraHeaders("X-Stackchan: head");
}

void BrainRoute::connectDirect()
{
    Serial.println("[Route] direct (brain unavailable)");
    route = DIRECT;
    ready = lost = pingOutstanding = false;
    nextProbeMs = millis() + returnIntervalMs;
    connectDirectFn();
}

void BrainRoute::brainFailed(const char* why)
{
    failures++;
    Serial.printf("[Route] brain failed (%d/%d): %s\n", failures, MAX_FAILURES, why);
    if(failures >= MAX_FAILURES){
        connectDirect();
    }else{
        route = UNDECIDED;
        nextProbeMs = millis() + RETRY_MS;
    }
}

void BrainRoute::onSetupComplete()
{
    if(route != VIA_BRAIN) return;
    ready = true;
    failures = 0;
    returnIntervalMs = RETURN_INTERVAL_MS;
    pingSentMs = millis();
}

void BrainRoute::onDisconnected()
{
    if(route == VIA_BRAIN) lost = true;
}

// 相手の電源が落ちると切断の合図が来ない。ping を送り、何も届かなければ切れたとみなす。
// 返事の再生中は受信の処理が数秒止まることがあるが、それは必ず受信（onReceive）のあとなので、誤って切ることはない。
void BrainRoute::checkAlive(uint32_t now)
{
    if(pingOutstanding){
        if(now - pingSentMs > PING_TIMEOUT_MS){
            Serial.println("[Route] no response from brain");
            pingOutstanding = false;
            ws->disconnect();       // onDisconnected() が呼ばれる
            lost = true;
        }
    }else if(now - pingSentMs > PING_INTERVAL_MS){
        pingSentMs = now;
        pingOutstanding = true;
        ws->sendPing();
    }
}

bool BrainRoute::update(bool idle)
{
    const uint32_t now = millis();
    if(!idle) lastBusyMs = now;

    switch(route){
    case UNDECIDED:
        if(probe == PROBE_NONE){
            if(reached(now, nextProbeMs)) startProbe();
        }else if(probe == PROBE_OK){
            probe = PROBE_NONE;
            connectBrain();
        }else if(probe == PROBE_FAILED){
            probe = PROBE_NONE;
            brainFailed("not reachable");
        }
        break;

    case VIA_BRAIN:
        if(ready && !lost) checkAlive(now);
        if(!ready && !lost && now - connectStartMs > SETUP_TIMEOUT_MS){
            ws->disconnect();
            lost = true;
        }
        if(lost){
            if(ready){
                // 使えていた接続が切れた（声の切り替え、Gemini 側の時間切れ、brain の停止）。まず brain を調べ直す
                route = UNDECIDED;
                nextProbeMs = now;
            }else{
                // brain は動いているが、その先の Gemini とつながらない。すぐ戻っても同じなので、次に調べるまでを延ばす
                returnIntervalMs = min(returnIntervalMs * 2, RETURN_INTERVAL_MAX_MS);
                brainFailed("closed before setupComplete");
            }
        }
        break;

    case DIRECT:
        if(probe == PROBE_NONE){
            if(idle && reached(now, nextProbeMs) && now - lastBusyMs > RETURN_IDLE_MS) startProbe();
        }else if(probe == PROBE_FAILED){
            probe = PROBE_NONE;
            nextProbeMs = now + returnIntervalMs;
        }else if(probe == PROBE_OK){
            probe = PROBE_NONE;
            if(idle){
                failures = 0;
                ws->disconnect();
                connectBrain();
            }else{
                nextProbeMs = now + RETURN_IDLE_MS;
            }
        }
        break;
    }
    return route != UNDECIDED;
}

#endif  //REALTIME_API
