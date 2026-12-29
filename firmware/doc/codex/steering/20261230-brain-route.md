# Gemini Live の接続先を中継サーバー（brain）へ切り替える

## 目的

家の LAN に置く中継サーバー（brain）経由で Gemini Live と会話できるようにする。brain が使えないときは、これまでどおり Google へ直結する。
会話の電文は変えない。brain は Gemini Live と同じ電文を話す。

## 対象範囲

- Gemini Live（`llm.type: 3`）だけ。OpenAI Realtime は変えない。
- 設定がなければ直結のままで、動きは変わらない。

## 設定

`SC_ExConfig.yaml` の `llm`。Web 画面（`/config.html` の Realtime AI Service）からも変えられる。

| キー | 値 | 既定 |
| --- | --- | --- |
| `realtimeRoute` | `direct` か `brain` | `direct` |
| `realtimeHost` | brain のホスト名か IP | 空 |
| `realtimePort` | brain のポート | 8765 |

## 主な変更ファイル

- `src/llm/Gemini/BrainRoute.{h,cpp}`（新規）: brain の生死の確認、経路の切り替え。
- `src/llm/Gemini/GeminiLive.cpp`: 直結の処理を `connectDirect()` に分け、切断・受信・`setupComplete` を `BrainRoute` に伝える。
- `src/llm/RealtimeLLMBase.{h,cpp}`: `webSocket.loop()` の前に `prepareConnection()` を呼ぶ。話し終わりから最初の音声までの時間をログに出す。
- `src/StackchanExConfig.{h,cpp}`、`src/WebAPI.cpp`、`incbin/config.{html,js}`: 設定項目。

## 経路の選び方

1. brain の `GET /healthz` を確かめ、応答があれば brain へつなぐ。
2. 続けて 2 回、「応答がない」か「`setupComplete` の前に切れた」なら、直結へ切り替える。
3. 使えていた接続が切れたときは、1 からやり直す。
4. 直結へ切り替えたあとは、待機が 30 秒続いているときだけ 60 秒ごとに brain を確かめ、応答があれば戻る。brain に届いても会話を始められなかったときは、間隔を最長 10 分まで延ばす。

経路が変わるとセッションを張り直すので、会話の文脈は消える。

## 設計上の注意点

- brain へは平文の `ws` でつなぐ。**API キーは送らない**。直結用のキーは本体に残す。
- 名前解決は失敗までに十数秒かかることがある。録音と送信を止めないよう、確認は別タスクで行う。`webSocket` には WebSocket タスク以外から触らない。
- 相手の電源が落ちると切断の合図が来ない。4 秒ごとに ping を送り、6 秒なにも届かなければ切れたとみなす。ライブラリの heartbeat は、返事の再生中に受信が止まる間も時間を数え、長い返事で誤って切るので使わない。
- `WebSocketsClient` は既定で `Origin: file://` を付ける。brain は Origin の付いた接続をブラウザとみなして断るので、別のヘッダーで上書きする。

## 確認方法

- `m5stack-core2aws-realtime-servo` でビルドする。
- 実機で、brain 経由の会話、会話中に brain を止めたとき、起動時に brain がないとき、存在しないホスト名、brain を起動し直したときの復帰を確かめる。
- シリアルの `[Latency]` を、直結と brain 経由で比べる。
