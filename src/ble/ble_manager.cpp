#include "ble_manager.h"
#include "storage/storage_manager.h"

BleManager::BleManager()
    : _pServer(nullptr),
      _pService(nullptr),
      _pCharLive(nullptr),
      _pCharControl(nullptr),
      _pCharTime(nullptr),
      _deviceConnected(false),
      _oldDeviceConnected(false),
      _justConnected(false),
      _pendingHistorySync(false),
      _storageMgr(nullptr),
      _timeSyncCallback(nullptr) {}

bool BleManager::begin(const char* deviceName) {
    Serial.printf("[BLE] Initializing BLE Server with name: %s\n", deviceName);

    // 1. Khởi tạo thiết bị Bluetooth Low Energy
    BLEDevice::init(deviceName);

    // 2. Tạo GATT Server & gán Callbacks
    _pServer = BLEDevice::createServer();
    _pServer->setCallbacks(this);

    // 3. Tạo Custom IoMT Service (128-bit UUID)
    _pService = _pServer->createService(BLE_SERVICE_UUID);

    // 4. Tạo Characteristic 1: Adaptive Telemetry (10-byte VitalPacket: 5 phút bình thường / 1 giây khẩn cấp)
    _pCharLive = _pService->createCharacteristic(
        BLE_CHAR_LIVE_UUID,
        BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY
    );
    _pCharLive->addDescriptor(new BLE2902());

    // 5. Tạo Characteristic 2: History Sync & Control (Lệnh Store-and-Forward & Batch dump)
    _pCharControl = _pService->createCharacteristic(
        BLE_CHAR_CTRL_UUID,
        BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_NOTIFY
    );
    _pCharControl->addDescriptor(new BLE2902());
    _pCharControl->setCallbacks(this);

    // 6. Tạo Characteristic 3: Time Sync (Đồng bộ thời gian Unix Epoch từ điện thoại)
    _pCharTime = _pService->createCharacteristic(
        BLE_CHAR_TIME_UUID,
        BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY
    );
    _pCharTime->addDescriptor(new BLE2902());
    _pCharTime->setCallbacks(this);

    // 7. Khởi chạy GATT Service
    _pService->start();

    // 8. Cấu hình & Bắt đầu Advertising tương thích iOS
    BLEAdvertising* pAdvertising = BLEDevice::getAdvertising();
    pAdvertising->addServiceUUID(BLE_SERVICE_UUID);
    pAdvertising->setScanResponse(true);
    pAdvertising->setMinPreferred(0x06); // Thông số tối ưu tương thích kết nối iOS
    pAdvertising->setMinPreferred(0x12);
    BLEDevice::startAdvertising();

    Serial.println("[OK] BLE Advertising active. Ready for iOS / nRF Connect pairing.");
    return true;
}

void BleManager::stop() {
    Serial.println("[BLE] Stopping BLE stack before shutdown...");
    if (_pServer) {
        BLEDevice::getAdvertising()->stop();
    }
    BLEDevice::deinit(true);
    _deviceConnected = false;
    _oldDeviceConnected = false;
}

void BleManager::onConnect(BLEServer* pServer) {
    _deviceConnected = true;
    _justConnected = true;
    Serial.println("\n[BLE] >>> Mobile Client (iOS / Android) Connected! <<<");
    Serial.println("[BLE] Connection ready. Initial vital packet will be dispatched immediately.");
}

void BleManager::onDisconnect(BLEServer* pServer) {
    _deviceConnected = false;
    Serial.println("\n[BLE] >>> iOS Client Disconnected. <<<");
}

void BleManager::onWrite(BLECharacteristic* pCharacteristic) {
    std::string rxValue = pCharacteristic->getValue();
    size_t len = rxValue.length();
    if (len == 0) return;

    // 1. Nhận lệnh điều khiển qua Control Characteristic
    if (pCharacteristic == _pCharControl) {
        uint8_t cmd = static_cast<uint8_t>(rxValue[0]);
        Serial.printf("[BLE] Received Control Command: 0x%02X\n", cmd);

        if (cmd == 0x01) {
            // Lệnh 0x01: Yêu cầu đồng bộ toàn bộ lịch sử (CMD_SYNC_HISTORY)
            _pendingHistorySync = true;
            Serial.println("[BLE] Triggered Store-and-Forward History Sync.");
        } else if (cmd == 0x02 && _storageMgr) {
            // Lệnh 0x02: Yêu cầu lấy thông số bộ nhớ (CMD_GET_STATS)
            StorageStats stats = _storageMgr->getStats();
            uint8_t resp[6];
            resp[0] = 0x02;
            resp[1] = static_cast<uint8_t>(stats.usagePercent);
            uint32_t recs = static_cast<uint32_t>(stats.totalRecords);
            memcpy(&resp[2], &recs, 4);
            _pCharControl->setValue(resp, 6);
            _pCharControl->notify();
        } else if (cmd == 0x03 && _storageMgr) {
            // Lệnh 0x03: Xóa lịch sử (CMD_CLEAR_HISTORY)
            _storageMgr->clearAllData();
            uint8_t resp[2] = {0x03, 0x00}; // 0x00: Thành công
            _pCharControl->setValue(resp, 2);
            _pCharControl->notify();
            Serial.println("[BLE] History cleared via BLE command.");
        }
    }
    // 2. Nhận đồng bộ thời gian từ iPhone qua Time Sync Characteristic
    else if (pCharacteristic == _pCharTime) {
        uint32_t unixTime = 0;

        // Trường hợp A: Nhận chuỗi ký tự ASCII (VD test qua nRF Connect Text mode "1730045678" hoặc JS Date.now() "1730045678000")
        if (len >= 10 && rxValue[0] >= '0' && rxValue[0] <= '9') {
            uint64_t val = strtoull(rxValue.c_str(), nullptr, 10);
            if (val > 1000000000000ULL) {
                unixTime = static_cast<uint32_t>(val / 1000ULL); // Đổi milliseconds -> seconds
            } else if (val >= 1700000000ULL) {
                unixTime = static_cast<uint32_t>(val);
            }
        }
        // Trường hợp B: Nhận 4 bytes nhị phân uint32 (Hỗ trợ cả Little-Endian và Big-Endian)
        else if (len >= 4) {
            uint32_t rawVal = 0;
            memcpy(&rawVal, rxValue.data(), 4);

            // Năm 2024 - 2035 có Unix timestamp trong khoảng 0x65xxxxxx đến 0x7Axxxxxx.
            // Nếu byte đầu tiên (b0) nằm trong dải 0x60 - 0x80 -> Client gửi theo Big-Endian (Network Byte Order)
            uint8_t b0 = static_cast<uint8_t>(rxValue[0]);

            if (b0 >= 0x60 && b0 <= 0x80) {
                unixTime = (static_cast<uint32_t>(static_cast<uint8_t>(rxValue[0])) << 24) |
                           (static_cast<uint32_t>(static_cast<uint8_t>(rxValue[1])) << 16) |
                           (static_cast<uint32_t>(static_cast<uint8_t>(rxValue[2])) << 8)  |
                           (static_cast<uint32_t>(static_cast<uint8_t>(rxValue[3])));
            } else {
                unixTime = rawVal; // Little-Endian thông thường
            }
        }

        if (unixTime >= 1700000000 && unixTime <= 2100000000) {
            Serial.printf("[BLE] Valid Unix Timestamp parsed from client: %u\n", unixTime);
            if (_timeSyncCallback) {
                _timeSyncCallback(unixTime);
            }
            // Ghi lại timestamp đã đồng bộ vào characteristic để Client có thể Read kiểm tra
            _pCharTime->setValue(reinterpret_cast<uint8_t*>(&unixTime), 4);
        } else {
            Serial.printf("[BLE] [WARN] Invalid Time Sync payload received (length=%u bytes)\n", (unsigned int)len);
        }
    }
}

bool BleManager::sendLivePacket(const VitalPacket& packet) {
    if (!_deviceConnected || !_pCharLive) return false;

    uint8_t pktBuf[sizeof(VitalPacket)];
    memcpy(pktBuf, &packet, sizeof(VitalPacket));
    _pCharLive->setValue(pktBuf, sizeof(VitalPacket));
    _pCharLive->notify();

    bool isRealtime = (packet.statusFlags & (1 << 6)) != 0;
    bool isPeriodic = (packet.statusFlags & (1 << 7)) != 0;

    if (isRealtime) {
        Serial.printf("[BLE-NOTIFY] [ALERT-REALTIME 1Hz] Sent: HR=%d bpm | SpO2=%d%% | Temp=%.2fC | EWS=%d\n",
                      packet.heartRate, packet.spO2, packet.tempCenti / 100.0f, packet.ewsScore);
    } else if (isPeriodic) {
        Serial.printf("[BLE-NOTIFY] [5-MIN PERIODIC] Sent snapshot to Mobile App -> Spring Boot BE (HR=%d, SpO2=%d%%, Temp=%.2fC)\n",
                      packet.heartRate, packet.spO2, packet.tempCenti / 100.0f);
    }
    return true;
}

void BleManager::processHistorySync() {
    if (!_deviceConnected || !_storageMgr || !_pCharControl) {
        _pendingHistorySync = false;
        return;
    }

    Serial.println("[BLE] Initiating Store-and-Forward binary dump over BLE...");

    size_t sentCount = _storageMgr->dumpAllRecords([this](const VitalPacket& pkt) -> bool {
        if (!_deviceConnected) return false;

        uint8_t pktBuf[sizeof(VitalPacket)];
        memcpy(pktBuf, &pkt, sizeof(VitalPacket));
        _pCharControl->setValue(pktBuf, sizeof(VitalPacket));
        _pCharControl->notify();
        delay(15); // Nhịp nghỉ 15ms chống tràn bộ đệm BLE stack trên ESP32
        return true;
    });

    // Gửi gói kết thúc (EOF flag: 0xFF)
    if (_deviceConnected) {
        uint8_t eof[2] = {0xFF, 0x00};
        _pCharControl->setValue(eof, 2);
        _pCharControl->notify();
    }

    Serial.printf("[BLE] History sync completed. Streamed %u records to client.\n", sentCount);
    _pendingHistorySync = false;
}

void BleManager::update() {
    // 1. Quản lý tự động khởi động lại Advertising khi ngắt kết nối
    if (!_deviceConnected && _oldDeviceConnected) {
        delay(500); // Cho BLE stack giải phóng phiên kết nối cũ
        _pServer->startAdvertising();
        Serial.println("[BLE] Restarted Advertising. Waiting for reconnection...");
        _oldDeviceConnected = _deviceConnected;
    }

    if (_deviceConnected && !_oldDeviceConnected) {
        _oldDeviceConnected = _deviceConnected;
    }

    // 2. Xử lý đồng bộ lịch sử chạy nền nếu có lệnh từ ứng dụng
    if (_pendingHistorySync) {
        processHistorySync();
    }
}
