#if defined(ENABLE_POWER_DIAG)

#include <Arduino.h>
#include <M5Unified.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_system.h>
#include <rom/rtc.h>
#include "PowerDiag.h"

// M5Unified が AXP192 を持つのは無印 ESP32 のビルドだけ（S3 / C3 には M5.Power.Axp192 がない）
#if !defined(CONFIG_IDF_TARGET_ESP32S3) && !defined(CONFIG_IDF_TARGET_ESP32C3)
#define PD_HAS_AXP192 1
#endif

namespace {
  constexpr uint32_t kMagic = 0x50443031;   // "PD01"
  constexpr int kRing = 64;
  constexpr int kHist = 8;
  constexpr uint32_t kIntervalMs = 100;

  enum : uint8_t {
    F_ACIN = 0x01, F_CHARGING = 0x02, F_SPK = 0x04, F_MIC = 0x08, F_WIFI = 0x10,
  };

  struct Sample {
    uint16_t bat_mV;
    uint16_t aps_mV;
    int16_t  bat_mA;     // 放電が正、充電が負
    uint8_t  flags;
    uint8_t  heapK;      // 内蔵 RAM の空き（KB、255 で飽和）
  };

  struct RtcLog {
    uint32_t magic;
    uint32_t bootNo;
    uint32_t uptime_ms;
    uint32_t samples;
    uint16_t minBat_mV;
    uint16_t minAps_mV;
    int16_t  maxDis_mA;
    uint16_t head;        // 次に書く位置
    uint32_t minHeap;
    Sample ring[kRing];
  };

  struct HistEntry {
    uint32_t bootNo;
    uint8_t  reason;      // esp_reset_reason()
    uint8_t  rtcReason;   // rtc_get_reset_reason(0)
    uint8_t  prevValid;   // 直前の実行の RTC 記録が残っていたか
    uint8_t  reserved;
    uint32_t prevUptime_s;
    uint16_t prevLastBat_mV;
    uint16_t prevMinBat_mV;
    uint16_t prevMinAps_mV;
    int16_t  prevMaxDis_mA;
  };

  RTC_NOINIT_ATTR RtcLog rtcLog;
  RtcLog prevLog;                 // 直前の実行の記録（起動時に退避）
  bool prevValid = false;
  HistEntry hist[kHist];
  int histCount = 0;
  uint32_t bootNo = 0;
  esp_reset_reason_t reason = ESP_RST_UNKNOWN;
  uint8_t rtcReason = 0;
  bool hasAxp192 = false;
  volatile Sample latest = {};
  TaskHandle_t taskHandle = nullptr;

  const char* reasonName(uint8_t r)
  {
    switch(r){
    case ESP_RST_POWERON:   return "POWERON";
    case ESP_RST_EXT:       return "EXT";
    case ESP_RST_SW:        return "SW";
    case ESP_RST_PANIC:     return "PANIC";
    case ESP_RST_INT_WDT:   return "INT_WDT";
    case ESP_RST_TASK_WDT:  return "TASK_WDT";
    case ESP_RST_WDT:       return "WDT";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:  return "BROWNOUT";
    case ESP_RST_SDIO:      return "SDIO";
    default:                return "UNKNOWN";
    }
  }

  Sample lastSampleOf(const RtcLog& log)
  {
    return log.ring[(log.head + kRing - 1) % kRing];
  }

  void resetRtcLog()
  {
    memset(&rtcLog, 0, sizeof(rtcLog));
    rtcLog.bootNo = bootNo;
    rtcLog.minBat_mV = 0xFFFF;
    rtcLog.minAps_mV = 0xFFFF;
    rtcLog.minHeap = 0xFFFFFFFF;
    rtcLog.magic = kMagic;
  }

#if defined(PD_HAS_AXP192)
  void sampleOnce()
  {
    Sample s = {};
    auto& axp = M5.Power.Axp192;
    s.bat_mV = (uint16_t)(axp.getBatteryVoltage() * 1000.0f);
    s.aps_mV = (uint16_t)(axp.getAPSVoltage() * 1000.0f);
    float dis = axp.getBatteryDischargeCurrent();
    float chg = axp.getBatteryChargeCurrent();
    s.bat_mA = (int16_t)(dis - chg);
    if(axp.isACIN())     s.flags |= F_ACIN;
    if(axp.isCharging()) s.flags |= F_CHARGING;
    if(M5.Speaker.isPlaying())  s.flags |= F_SPK;
    if(M5.Mic.isRecording())    s.flags |= F_MIC;
    if(WiFi.status() == WL_CONNECTED) s.flags |= F_WIFI;
    uint32_t heap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    s.heapK = (heap / 1024 > 255) ? 255 : (uint8_t)(heap / 1024);

    rtcLog.ring[rtcLog.head] = s;
    rtcLog.head = (rtcLog.head + 1) % kRing;
    rtcLog.samples++;
    rtcLog.uptime_ms = millis();
    if(s.bat_mV && s.bat_mV < rtcLog.minBat_mV) rtcLog.minBat_mV = s.bat_mV;
    if(s.aps_mV && s.aps_mV < rtcLog.minAps_mV) rtcLog.minAps_mV = s.aps_mV;
    if(s.bat_mA > rtcLog.maxDis_mA) rtcLog.maxDis_mA = s.bat_mA;
    if(heap < rtcLog.minHeap) rtcLog.minHeap = heap;
    memcpy((void*)&latest, &s, sizeof(s));
  }

  void samplerTask(void*)
  {
    TickType_t last = xTaskGetTickCount();
    for(;;){
      sampleOnce();
      vTaskDelayUntil(&last, pdMS_TO_TICKS(kIntervalMs));
    }
  }
#endif

  void appendSample(String& out, const Sample& s)
  {
    char buf[64];
    snprintf(buf, sizeof(buf), "[%u,%u,%d,%u,%u]", s.bat_mV, s.aps_mV, s.bat_mA, s.flags, s.heapK);
    out += buf;
  }

  void appendLog(String& out, const RtcLog& log, bool withRing)
  {
    char buf[200];
    snprintf(buf, sizeof(buf),
      "{\"boot\":%u,\"uptime_ms\":%u,\"samples\":%u,\"min_bat_mV\":%u,\"min_aps_mV\":%u,\"max_discharge_mA\":%d,\"min_heap\":%u",
      (unsigned)log.bootNo, (unsigned)log.uptime_ms, (unsigned)log.samples,
      log.minBat_mV, log.minAps_mV, log.maxDis_mA, (unsigned)log.minHeap);
    out += buf;
    if(withRing){
      // 古い順。1 点 = [bat_mV, aps_mV, bat_mA(放電が正), flags, heapKB]、間隔 100ms
      out += ",\"ring\":[";
      int n = log.samples < (uint32_t)kRing ? (int)log.samples : kRing;
      int start = (log.head + kRing - n) % kRing;
      for(int i = 0; i < n; i++){
        if(i) out += ",";
        appendSample(out, log.ring[(start + i) % kRing]);
      }
      out += "]";
    }
    out += "}";
  }
}

namespace PowerDiag {

void begin()
{
  reason = esp_reset_reason();
  rtcReason = (uint8_t)rtc_get_reset_reason(0);
#if defined(PD_HAS_AXP192)
  hasAxp192 = (M5.Power.getType() == m5::Power_Class::pmic_t::pmic_axp192);
#endif

  // 直前の実行の記録を退避（電源が落ちていなければ RTC メモリに残っている）
  if(reason != ESP_RST_POWERON && rtcLog.magic == kMagic && rtcLog.head < kRing){
    memcpy(&prevLog, &rtcLog, sizeof(prevLog));
    prevValid = true;
  }

  Preferences prefs;
  if(prefs.begin("pdiag", false)){
    bootNo = prefs.getUInt("boots", 0) + 1;
    prefs.putUInt("boots", bootNo);
    size_t len = prefs.getBytesLength("hist");
    if(len > 0 && len <= sizeof(hist) && (len % sizeof(HistEntry)) == 0){
      prefs.getBytes("hist", hist, len);
      histCount = len / sizeof(HistEntry);
    }
    if(histCount == kHist){
      memmove(&hist[0], &hist[1], sizeof(HistEntry) * (kHist - 1));
      histCount--;
    }
    HistEntry& e = hist[histCount++];
    memset(&e, 0, sizeof(e));
    e.bootNo = bootNo;
    e.reason = (uint8_t)reason;
    e.rtcReason = rtcReason;
    e.prevValid = prevValid ? 1 : 0;
    if(prevValid){
      e.prevUptime_s = prevLog.uptime_ms / 1000;
      e.prevLastBat_mV = prevLog.samples ? lastSampleOf(prevLog).bat_mV : 0;
      e.prevMinBat_mV = prevLog.minBat_mV;
      e.prevMinAps_mV = prevLog.minAps_mV;
      e.prevMaxDis_mA = prevLog.maxDis_mA;
    }
    prefs.putBytes("hist", hist, sizeof(HistEntry) * histCount);
    prefs.end();
  }

  resetRtcLog();

  Serial.printf("[PowerDiag] boot #%u reset=%s (rtc %u)", (unsigned)bootNo, reasonName(reason), rtcReason);
  if(prevValid){
    Serial.printf(" prev: uptime %us, last bat %umV, min bat %umV, min aps %umV, max discharge %dmA",
      (unsigned)(prevLog.uptime_ms / 1000), prevLog.samples ? lastSampleOf(prevLog).bat_mV : 0,
      prevLog.minBat_mV, prevLog.minAps_mV, prevLog.maxDis_mA);
  }
  Serial.println();
}

void startSampler()
{
#if defined(PD_HAS_AXP192)
  if(!hasAxp192 || taskHandle) return;
  // スピーカー(APP_CPU, 優先度 5)の邪魔をしないよう PRO_CPU・低優先度で回す
  xTaskCreatePinnedToCore(samplerTask, "powerDiag", 3 * 1024, nullptr, 2, &taskHandle, PRO_CPU_NUM);
#endif
}

const char* resetReasonName() { return reasonName(reason); }
uint32_t bootCount() { return bootNo; }

String json()
{
  String out;
  out.reserve(4096);
  char buf[256];
  snprintf(buf, sizeof(buf),
    "{\"boot\":%u,\"reset\":\"%s\",\"rtc_reset\":%u,\"uptime_ms\":%u,\"axp192\":%s,"
    "\"heap_internal\":%u,\"heap_internal_largest\":%u,\"heap_psram\":%u",
    (unsigned)bootNo, reasonName(reason), rtcReason, (unsigned)millis(), hasAxp192 ? "true" : "false",
    (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
    (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
    (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
  out += buf;

#if defined(PD_HAS_AXP192)
  if(hasAxp192){
    Sample s;
    memcpy(&s, (const void*)&latest, sizeof(s));
    snprintf(buf, sizeof(buf),
      ",\"now\":{\"bat_mV\":%u,\"aps_mV\":%u,\"bat_mA\":%d,\"acin\":%s,\"charging\":%s,\"spk\":%s,\"mic\":%s,\"level\":%d}",
      s.bat_mV, s.aps_mV, s.bat_mA,
      (s.flags & F_ACIN) ? "true" : "false", (s.flags & F_CHARGING) ? "true" : "false",
      (s.flags & F_SPK) ? "true" : "false", (s.flags & F_MIC) ? "true" : "false",
      (int)M5.Power.getBatteryLevel());
    out += buf;
    // 設定値の生レジスタ: 30h VBUS 経路, 31h 遮断電圧(VOFF), 33h 充電設定, 36h PEK, 12h 出力 ON/OFF, 00h/01h 状態
    auto& axp = M5.Power.Axp192;
    snprintf(buf, sizeof(buf),
      ",\"reg\":{\"00\":%u,\"01\":%u,\"12\":%u,\"30\":%u,\"31\":%u,\"33\":%u,\"36\":%u}",
      axp.readRegister8(0x00), axp.readRegister8(0x01), axp.readRegister8(0x12),
      axp.readRegister8(0x30), axp.readRegister8(0x31), axp.readRegister8(0x33), axp.readRegister8(0x36));
    out += buf;
    out += ",\"this_run\":";
    RtcLog snap;
    memcpy(&snap, &rtcLog, sizeof(snap));
    appendLog(out, snap, true);
  }
#endif

  out += ",\"prev_run\":";
  if(prevValid) appendLog(out, prevLog, true); else out += "null";

  out += ",\"history\":[";
  for(int i = 0; i < histCount; i++){
    const HistEntry& e = hist[i];
    snprintf(buf, sizeof(buf),
      "%s{\"boot\":%u,\"reset\":\"%s\",\"rtc_reset\":%u,\"prev_valid\":%s,\"prev_uptime_s\":%u,"
      "\"prev_last_bat_mV\":%u,\"prev_min_bat_mV\":%u,\"prev_min_aps_mV\":%u,\"prev_max_discharge_mA\":%d}",
      i ? "," : "", (unsigned)e.bootNo, reasonName(e.reason), e.rtcReason, e.prevValid ? "true" : "false",
      (unsigned)e.prevUptime_s, e.prevLastBat_mV, e.prevMinBat_mV, e.prevMinAps_mV, e.prevMaxDis_mA);
    out += buf;
  }
  out += "]}";
  return out;
}

} // namespace PowerDiag

#endif // ENABLE_POWER_DIAG
