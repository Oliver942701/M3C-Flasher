#ifndef OTA_UPDATE_H
#define OTA_UPDATE_H

// =====================================================================
// FIRMWARE UPDATE OVER THE AIR (from the SD card)
//
// The new firmware .bin (Arduino IDE: Sketch -> Export Compiled Binary,
// the plain app file, NOT the "...merged" one) is placed on the SD card
// in the /firmware/ folder. The ESP32 then copies it into its second
// app slot, verifies it, sets it as the boot slot and restarts. The old
// firmware stays in the other slot, so a failed update never bricks the
// board - it just keeps running the old version.
//
// SD card layout:
//   /                 - ECU tuning / dump files (262144 bytes)
//   /firmware/        - firmware update files (ESP32 app .bin, ~1.5 MB)
// The two never mix: the flasher SD list shows only root files, the
// firmware list shows only /firmware/. Extra safety: a firmware image
// must start with 0xE9 (ESP image magic) and a tune file must be exactly
// 262144 bytes, so one can never be used in place of the other.
//
// REQUIRES a dual-OTA partition table (partitions.csv in this sketch
// folder, or Partition Scheme "Minimal SPIFFS (... with OTA ...)").
// With the single-slot "Huge APP" layout there is no second slot, and
// OTA_UPDATE reports OTA:ERR:NO_OTA_PARTITION. Switching the partition
// layout needs the USB cable once; after that every update is SD + a
// button press.
//
// Commands:
//   FW_LIST              -> FWFILE:<name>:<size> ... FWLIST_DONE
//   OTA_UPDATE:<name>    -> OTA:BEGIN:<bytes>
//                          OTA:PROGRESS:<pct>        (every ~5%)
//                          OTA:DONE:REBOOT           (then restarts)
//                       or OTA:ERR:<reason>
//   OTA_INFO             -> OTA:SLOT:<running>:<next>  OTA:PART:<yes|no>
//
// Locked while a flash or diagnostics session is active (OTA:ERR:LOCKED).
// =====================================================================

#include <Update.h>
#include <esp_ota_ops.h>

#define FW_DIR "/firmware"

bool otaRunning = false;

// Create /firmware on the SD card if it is not there yet.
void otaEnsureDir() {
  if (sdReady && !SD.exists(FW_DIR)) SD.mkdir(FW_DIR);
}

// True if this firmware was built with a dual-OTA partition table.
bool otaHasPartition() {
  return esp_ota_get_next_update_partition(NULL) != NULL;
}

void otaInfo() {
  const esp_partition_t* run = esp_ota_get_running_partition();
  const esp_partition_t* nxt = esp_ota_get_next_update_partition(NULL);
  Out.print("OTA:SLOT:");
  Out.print(run ? run->label : "?");
  Out.print(":");
  Out.println(nxt ? nxt->label : "none");
  Out.print("OTA:PART:");
  Out.println(nxt ? "yes" : "no");
}

void otaListFirmware() {
  otaEnsureDir();
  File dir = SD.open(FW_DIR);
  if (!dir || !dir.isDirectory()) { Out.println("FWLIST_DONE"); return; }
  int count = 0;
  File f = dir.openNextFile();
  while (f) {
    if (!f.isDirectory()) {
      String n = f.name();
      // f.name() may be the full path on some cores - keep only the leaf
      int slash = n.lastIndexOf('/');
      if (slash >= 0) n = n.substring(slash + 1);
      if (n.endsWith(".bin") || n.endsWith(".BIN")) {
        Out.print("FWFILE:");
        Out.print(n);
        Out.print(":");
        Out.println(f.size());
        count++;
      }
    }
    f.close();
    f = dir.openNextFile();
  }
  dir.close();
  Out.print("STEP:FW_FILE_COUNT:");
  Out.println(count);
  Out.println("FWLIST_DONE");
}

// OTA_UPDATE:<name>  - name is inside /firmware (no path, no slashes).
void otaUpdate(String name) {
  if (otaRunning) { Out.println("OTA:ERR:ALREADY_RUNNING"); return; }
  // Safety lock: never update while talking to the ECU.
  if (flashSessionActive()) { Out.println("OTA:ERR:LOCKED:FLASH"); return; }
  if (diagActive())         { Out.println("OTA:ERR:LOCKED:DIAG"); return; }
  if (!sdReady)             { Out.println("OTA:ERR:SD_NOT_READY"); return; }

  name.trim();
  if (name.indexOf('/') >= 0 || name.indexOf('\\') >= 0) { Out.println("OTA:ERR:BAD_NAME"); return; }
  String path = String(FW_DIR) + "/" + name;

  File f = SD.open(path, FILE_READ);
  if (!f) { Out.println("OTA:ERR:FILE_NOT_FOUND"); return; }
  size_t sz = f.size();
  if (sz < 0x10000) { f.close(); Out.println("OTA:ERR:TOO_SMALL"); return; }

  // Quick sanity: an ESP32 app image starts with 0xE9.
  int magic = f.peek();
  if (magic != 0xE9) { f.close(); Out.println("OTA:ERR:NOT_ESP_IMAGE"); return; }

  if (!otaHasPartition()) {
    f.close();
    Out.println("OTA:ERR:NO_OTA_PARTITION");
    return;
  }

  otaRunning = true;
  Out.print("OTA:BEGIN:");
  Out.println((unsigned long)sz);

  if (!Update.begin(sz)) {
    f.close();
    otaRunning = false;
    Out.print("OTA:ERR:BEGIN_FAIL:");
    Out.println(Update.errorString());
    return;
  }

  uint8_t buf[1024];
  size_t written = 0;
  int lastPct = -1;
  bool ok = true;
  while (written < sz) {
    int n = f.read(buf, sizeof(buf));
    if (n <= 0) { ok = false; break; }
    if (Update.write(buf, n) != (size_t)n) { ok = false; break; }
    written += n;
    int pct = (int)((written * 100) / sz);
    if (pct >= lastPct + 5) {
      lastPct = pct;
      Out.print("OTA:PROGRESS:");
      Out.println(pct);
    }
    yield();
  }
  f.close();

  if (!ok) {
    Update.abort();
    otaRunning = false;
    Out.print("OTA:ERR:WRITE_FAIL:");
    Out.println(Update.errorString());
    return;
  }

  // end(true): finalize and set this image as the boot partition.
  if (!Update.end(true)) {
    otaRunning = false;
    Out.print("OTA:ERR:END_FAIL:");
    Out.println(Update.errorString());
    return;
  }

  Out.println("OTA:PROGRESS:100");
  Out.println("OTA:DONE:REBOOT");
  Serial.flush();
  delay(400);
  ESP.restart();
}

// Returns true if the line was an OTA command (handled here).
bool handleOtaCommand(const String& line) {
  if (line == "FW_LIST") { otaListFirmware(); return true; }
  if (line == "OTA_INFO") { otaInfo(); return true; }
  if (line.startsWith("OTA_UPDATE:")) { otaUpdate(line.substring(11)); return true; }
  return false;
}

#endif
