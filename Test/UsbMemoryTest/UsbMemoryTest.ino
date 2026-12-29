// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
//
// USBメモリの読み込みテスト。ESP32-S3 の USB 端子（GPIO19 = D-、GPIO20 = D+）を USB ホストにして、
// 挿した USBメモリ（FAT32/FAT16）の情報、音楽ファイルの一覧、読み込みの速さをシリアル（UART0、115200）に出す。
// USBメモリは読むだけで、書き込みもフォーマットもしない。内蔵Flash の FATFS も使わない。
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <strings.h>
#include <unistd.h>
#include <esp_timer.h>
#include <usb/usb_host.h>
#include <usb/usb_helpers.h>
#include <usb_host_msc.h>  // libraries/usb_host_msc

// ========== 設定 ==========
const char *MOUNT_PATH = "/usb";
const int MAX_DEPTH = 4;                          // 何階層下のフォルダまで探すか
const int MAX_AUDIO_FILES = 1000;                 // 数えるのをやめる曲数
const int MAX_PRINT_FILES = 30;                   // 一覧に出す曲数
const size_t READ_TEST_BYTES = 4 * 1024 * 1024;   // 速さを測るときに読む量の上限
const uint32_t WAIT_LOG_MS = 5000;                // 待っている間のログの間隔

SET_LOOP_TASK_STACK_SIZE(16 * 1024);  // FATFS は長いファイル名の作業領域をスタックに取る

// ========== 状態 ==========
static QueueHandle_t mscEvents;                   // ドライバのタスクから loop() への通知
static msc_host_device_handle_t mscDevice = NULL;
static msc_host_vfs_handle_t mscVfs = NULL;
static int audioCount = 0;
static String firstAudio;
static uint8_t readBuf[16 * 1024] __attribute__((aligned(4)));

// ========== 共通 ==========
// esp_err_to_name() が知らない MSC ドライバのエラーも、名前にする
static const char *errName(esp_err_t err) {
  switch (err) {
    case ESP_ERR_MSC_MOUNT_FAILED: return "ESP_ERR_MSC_MOUNT_FAILED";
    case ESP_ERR_MSC_INTERNAL: return "ESP_ERR_MSC_INTERNAL";
    case ESP_ERR_MSC_STALL: return "ESP_ERR_MSC_STALL";
    default: return esp_err_to_name(err);
  }
}

static bool succeeded(esp_err_t err, const char *what) {
  if (err != ESP_OK) Serial.printf("%s failed: %s (0x%x)\n", what, errName(err), (int)err);
  return err == ESP_OK;
}

// USB の文字列（UTF-16）を出す。ASCII 以外の文字は ? にする
static void printUsbString(const char *label, const wchar_t *text) {
  Serial.print(label);
  for (; *text; text++) Serial.write(*text >= 0x20 && *text < 0x7F ? (char)*text : '?');
  Serial.println();
}

// ========== USB ホスト ==========
static void usbLibTask(void *) {
  while (true) {
    uint32_t flags;
    usb_host_lib_handle_events(portMAX_DELAY, &flags);
  }
}

// ドライバのタスクから呼ばれる。ここで初期化や解放をすると USB の処理が止まるので、loop() に渡すだけにする
static void onMscEvent(const msc_host_event_t *event, void *) {
  if (xQueueSend(mscEvents, event, 0) != pdTRUE) Serial.println("USB event queue is full");
}

static bool startUsbHost() {
  mscEvents = xQueueCreate(16, sizeof(msc_host_event_t));
  if (!mscEvents) return false;

  usb_host_config_t hostConfig = {};
  hostConfig.intr_flags = ESP_INTR_FLAG_LEVEL1;
  if (!succeeded(usb_host_install(&hostConfig), "usb_host_install")) return false;
  if (xTaskCreate(usbLibTask, "usb_lib", 4096, NULL, 5, NULL) != pdPASS) return false;

  msc_host_driver_config_t mscConfig = {};
  mscConfig.create_backround_task = true;
  mscConfig.task_priority = 5;
  mscConfig.stack_size = 4096;
  mscConfig.core_id = tskNO_AFFINITY;
  mscConfig.callback = onMscEvent;
  return succeeded(msc_host_install(&mscConfig), "msc_host_install");
}

// ========== USBメモリとして使えない機器 ==========
static void ignoreClientEvent(const usb_host_client_event_msg_t *, void *) {}

// つながっている機器の番号と、インターフェースの種類（クラス/サブクラス/プロトコル）を出す。使えるのは 08/06/50 だけ
static void printOtherDevices() {
  usb_host_client_config_t config = {};
  config.max_num_event_msg = 5;
  config.async.client_event_callback = ignoreClientEvent;
  usb_host_client_handle_t client;
  if (!succeeded(usb_host_client_register(&config, &client), "usb_host_client_register")) return;

  uint8_t addresses[8];
  int count = 0;
  usb_host_device_addr_list_fill(sizeof(addresses), addresses, &count);
  for (int i = 0; i < count; i++) {
    usb_device_handle_t device;
    if (usb_host_device_open(client, addresses[i], &device) != ESP_OK) continue;
    const usb_device_desc_t *desc;
    const usb_config_desc_t *configDesc;
    if (usb_host_get_device_descriptor(device, &desc) == ESP_OK &&
        usb_host_get_active_config_descriptor(device, &configDesc) == ESP_OK) {
      Serial.printf("USB device %04X:%04X is attached but not usable as a USB memory. Interfaces:", desc->idVendor, desc->idProduct);
      int offset = 0;
      const usb_standard_desc_t *next = (const usb_standard_desc_t *)configDesc;
      while ((next = usb_parse_next_descriptor_of_type(next, configDesc->wTotalLength, USB_B_DESCRIPTOR_TYPE_INTERFACE, &offset))) {
        const usb_intf_desc_t *intf = (const usb_intf_desc_t *)next;
        Serial.printf(" %02X/%02X/%02X", intf->bInterfaceClass, intf->bInterfaceSubClass, intf->bInterfaceProtocol);
      }
      Serial.println(" (needs 08/06/50)");
    }
    usb_host_device_close(client, device);
  }
  succeeded(usb_host_client_deregister(client), "usb_host_client_deregister");
}

// ========== 読み込みのテスト ==========
static bool isAudioFile(const char *name) {
  const char *ext = strrchr(name, '.');
  if (!ext) return false;
  for (const char *audioExt : { ".mp3", ".flac", ".aac", ".m4a" }) {
    if (strcasecmp(ext, audioExt) == 0) return true;
  }
  return false;
}

// フォルダの中の音楽ファイルを数えて、最初の MAX_PRINT_FILES 曲のパスを出す
static void scanFolder(const String &folder, int depth) {
  DIR *dir = opendir(folder.c_str());
  if (!dir) {
    Serial.printf("Cannot open folder: %s\n", folder.c_str());
    return;
  }
  while (audioCount < MAX_AUDIO_FILES) {
    errno = 0;
    const struct dirent *entry = readdir(dir);
    if (!entry) {
      if (errno) Serial.printf("Cannot read folder: %s (errno %d)\n", folder.c_str(), errno);
      break;
    }
    if (entry->d_name[0] == '.' || strcasecmp(entry->d_name, "System Volume Information") == 0) continue;
    const String path = folder + "/" + entry->d_name;
    if (entry->d_type == DT_DIR) {
      if (depth < MAX_DEPTH) scanFolder(path, depth + 1);
    } else if (isAudioFile(entry->d_name)) {
      if (audioCount == 0) firstAudio = path;
      if (audioCount++ < MAX_PRINT_FILES) Serial.println(path);
    }
  }
  closedir(dir);
}

// ファイルを先頭から順に読んで、速さと、いちばん遅かった1回の時間を出す
static void readSpeedTest(const String &path) {
  Serial.printf("Read test: %s\n", path.c_str());
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0) {
    Serial.printf("Cannot open file (errno %d)\n", errno);
    return;
  }
  size_t total = 0;
  int64_t totalUs = 0, slowestUs = 0;
  while (total < READ_TEST_BYTES) {
    const int64_t startUs = esp_timer_get_time();
    const ssize_t got = read(fd, readBuf, sizeof(readBuf));
    const int64_t tookUs = esp_timer_get_time() - startUs;
    if (got < 0) Serial.printf("Read error after %u bytes (errno %d)\n", (unsigned)total, errno);
    if (got <= 0) break;
    total += got;
    totalUs += tookUs;
    slowestUs = max(slowestUs, tookUs);
  }
  close(fd);
  if (total == 0) {
    Serial.println("No data was read");
    return;
  }
  Serial.printf("Read %u bytes in %.0f ms: %.0f KB/s, slowest read %.1f ms\n", (unsigned)total, totalUs / 1000.0,
                total / 1024.0 / (totalUs / 1000000.0), slowestUs / 1000.0);
}

// ========== 抜き差し ==========
static void onConnected(uint8_t address) {
  if (mscDevice) {
    Serial.println("Another USB memory is already in use. Ignored");
    return;
  }
  Serial.println("USB memory connected");
  if (!succeeded(msc_host_install_device(address, &mscDevice), "msc_host_install_device")) {
    mscDevice = NULL;
    return;
  }

  msc_host_device_info_t info;
  if (succeeded(msc_host_get_device_info(mscDevice, &info), "msc_host_get_device_info")) {
    printUsbString("Vendor: ", info.iManufacturer);
    printUsbString("Product: ", info.iProduct);
    Serial.printf("ID: %04X:%04X\n", info.idVendor, info.idProduct);
    Serial.printf("Capacity: %llu MB, sector size: %lu bytes\n",
                  (unsigned long long)info.sector_count * info.sector_size / 1000000, (unsigned long)info.sector_size);
  }

  esp_vfs_fat_mount_config_t mountConfig = {};
  mountConfig.format_if_mount_failed = false;  // 読めないUSBメモリでも、絶対にフォーマットしない
  mountConfig.max_files = 2;
  if (!succeeded(msc_host_vfs_register(mscDevice, MOUNT_PATH, &mountConfig, &mscVfs), "Mount")) {
    mscVfs = NULL;
    Serial.println("Only FAT32/FAT16 is supported (not exFAT/NTFS). The USB memory was not changed");
    return;
  }

  audioCount = 0;
  firstAudio = "";
  scanFolder(MOUNT_PATH, 0);
  Serial.printf("Audio files: %d%s\n", audioCount, audioCount >= MAX_AUDIO_FILES ? " (stopped counting)" : "");
  if (audioCount > 0) readSpeedTest(firstAudio);
  Serial.println("Test finished. Unplug the USB memory to test again");
}

static void onDisconnected(msc_host_device_handle_t device) {
  if (!mscDevice || device != mscDevice) return;  // 初期化の途中で抜かれた機器は、ドライバが解放済み
  if (mscVfs) succeeded(msc_host_vfs_unregister(mscVfs), "msc_host_vfs_unregister");
  mscVfs = NULL;
  succeeded(msc_host_uninstall_device(mscDevice), "msc_host_uninstall_device");
  mscDevice = NULL;
  // 抜き差しを繰り返しても減り続けなければ、メモリは漏れていない
  Serial.printf("USB memory disconnected. Free heap: %lu bytes\n", (unsigned long)ESP.getFreeHeap());
}

// ========== 初期化・メインループ ==========
void setup() {
  Serial.begin(115200);
  Serial.println("\nUSB memory test");
  if (!startUsbHost()) {
    Serial.println("USB host initialization failed. Stopped");
    while (true) delay(1000);
  }
}

void loop() {
  msc_host_event_t event;
  if (xQueueReceive(mscEvents, &event, pdMS_TO_TICKS(WAIT_LOG_MS)) == pdTRUE) {
    if (event.event == msc_host_event_t::MSC_DEVICE_CONNECTED) onConnected(event.device.address);
    else if (event.event == msc_host_event_t::MSC_DEVICE_DISCONNECTED) onDisconnected(event.device.handle);
    return;
  }
  if (mscDevice) return;
  usb_host_lib_info_t info = {};
  usb_host_lib_info(&info);
  if (info.num_devices > 0) printOtherDevices();
  else Serial.println("Waiting for a USB memory...");
}
