#if defined(REALTIME_API)

#ifndef _REALTIME_LLM_BASE_H
#define _REALTIME_LLM_BASE_H

#include <Arduino.h>
#include <M5Unified.h>
#include "StackchanExConfig.h"
#include "SpiRamJsonDocument.h"
#include "ChatHistory.h"
#include "LLMBase.h"
#include <WebSocketsClient.h>

//#define REALTIME_API_RECORD_TEST

#define GEMINI_PROMPT_MAX_SIZE   (1024*50)

#define RT_REC_LENGTH       (2000)      //0.125s 
#define RT_REC_SAMPLE_RATE  (16000)

// 受信音声（24kHz PCM）をスピーカーへ渡すときのサンプルレート。24000 より大きくすると、その比率だけ声が高く・速くなる
// （例: 27000 で約 +2 半音、1.125 倍速）。口パク・LED バーの時間軸もこの値から決まる。
#ifndef RT_PLAY_RATE
#define RT_PLAY_RATE        (24000)
#endif

#define RT_RECONNECT_INTERVAL_MS        (5000)  // 接続失敗・切断後に張り直すまでの間隔
#define RT_RECONNECT_INTERVAL_FAST_MS   (100)   // 声の切り替えで自分から切ったときの間隔

#ifdef REALTIME_API_RECORD_TEST
#define REALTIME_RECORD_TIMEOUT     (4 * 1000)      //ms  ※録音テスト再生用バッファのサイズに合わせる
#else
#define REALTIME_RECORD_TIMEOUT     (30 * 1000)      //ms
#endif

extern String InitBuffer;
extern const String json_ChatString;

class RealtimeLLMBase: public LLMBase{
//private:
public:   //本当はprivateにしたいところだがコールバック関数にthisポインタを渡して使うためにpublicとした
    WebSocketsClient webSocket;
    SpiRamJsonDocument msgDoc;

    // for record
    //
    //int16_t* rtRecBuf;
    int rtRecSamplerate;
    int rtRecLength;
    bool realtime_recording;
    bool response_done;
    portTickType startTime;

#ifdef REALTIME_API_RECORD_TEST
    int16_t* recTestBuf;
    int recTestLenMax;
    int recTestLenCnt;
#endif

    // for play
    //
    // Base64をデコードして得た音声データを格納するリングバッファ（PSRAM）。
    // M5Unified の Speaker は 1 チャンネルあたり「再生中＋次」の 2 スロットを持ち、playRaw() は次スロットが埋まっていると空くまでブロックする。
    // そのため待ち合わせなしで playRaw() を呼び続けても、同時に参照されるバッファは最大 2 面。4 面あれば書き込み面が再生中になることはない。
    static const int audioBufNum  = 4;
    static const int audioBufSize = 120 * 1024;
    uint8_t* audioBuf[audioBufNum];
    int nextBufIdx;          // 次回データを格納するバッファ面

    // 再生中チャンクの音量推定（口パク・LED バー用）。チャンクを積んだ時刻から再生位置を推定し、20ms ブロックごとの RMS を返す
    static const int levelBlockSamples = RT_PLAY_RATE / 50;   // 再生時間で 20ms 分（getAudioLevel() が 20ms 刻みで引く）
    static const int levelBlockMax = audioBufSize / 2 / levelBlockSamples;
    struct ChunkLevel { uint32_t startMs; uint32_t endMs; uint16_t nBlocks; uint16_t rms[levelBlockMax]; };
    ChunkLevel chunkLevel[audioBufNum];
    uint32_t playClockEndMs;

    // 声の切り替え要求。切断は WebSocket タスク自身が webSocketProcess() の中で行う。
    // 別タスクから webSocket.disconnect() を呼ぶと、TLS 接続の最中だった場合に SSL クライアントを横から壊してクラッシュする
    volatile bool voiceChangeRequested = false;
    String requestedVoice;
    bool fastReconnect = false;

    // 待機中のセッション維持。0 なら何もしない。Gemini Live は音声入力が 120 秒途切れると
    // 1008 "Session closed due to client inactivity" で切断する（WebSocket の ping では延命できない）ので、
    // 録音も発話もしていない間、この間隔で短い無音を送る。
    uint32_t idleKeepAliveMs = 0;
    uint32_t lastAudioTxMs = 0;
    bool wasConnected = false;
    void sendIdleKeepAlive();

    // 接続先を自分で管理するクラス用。false を返す間は webSocket.loop() を呼ばない
    virtual bool prepareConnection() { return true; }
    // 遅延ログに出す接続経路の名前
    virtual const char* routeName() { return "direct"; }

    // 話し終わり（録音の音量が最後に閾値を超えた時刻）から、最初の音声を再生に回すまでの時間のログ用
    bool firstAudioPending = false;
    bool toolCalledInTurn = false;
    uint32_t speechEndMs = 0;
    void noteToolCall();

    String idleText;         // 待機中の吹き出し（既定 "Please touch"。ウェイクワード有効時に差し替える）
    uint32_t lastLoudMs;     // 録音チャンクの RMS が閾値を超えた最後の時刻（ウェイクワード空振りの判定用）
    uint32_t getLastLoudMs() { return lastLoudMs; }

public:
    RealtimeLLMBase(llm_param_t param);

    virtual void chat(String text, const char *base64_buf = NULL) {};   //dummy
    virtual String& buildInputAudioJson(String& jsonBuf, String& base64) = 0;

    void invokeWebSocketLoopTask(void);
    void suspendWebSocketLoopTask(void);
    void resumeWebSocketLoopTask(void);
    void webSocketProcess();
    int getAudioLevel();
    void startRealtimeRecord();
    void stopRealtimeRecord();
    void resetRealtimeRecordStartTime();
    portTickType checkRealtimeRecordTimeout();
    bool isRealtimeRecording() {return realtime_recording;};

    int base64_decode(const char* input, int size, char* output);
    void hexdump(const void *mem, uint32_t len, uint8_t cols = 16);
    void streamAudioDelta(String& delta);
    void streamAudioDelta(const char* base64, int base64Size);
    // JSON を全解析せずに、afterToken の後ろにある key の文字列値（base64）をその場で再生する。見つからなければ false
    bool streamBase64FieldInPlace(char* payload, size_t length, const char* afterToken, const char* key);
    static const char* findSub(const char* hay, size_t n, const char* needle);
    void setIdleText(const String& text) { idleText = text; }
    // 声を変えてセッションを張り直す（声は setup 時に固定されるため）。再接続はライブラリが自動で行う
    void changeVoice(const String& voice);
    String getVoice() { return voiceChangeRequested ? requestedVoice : param.llm_conf.voice; }

    // for TTS
    //
    String outputText;

};


#endif  //_REALTIME_LLM_BASE_H

#endif  //REALTIME_API