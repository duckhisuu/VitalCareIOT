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

    // 4. Tạo Characteristic 1: Live Telemetry (10-byte VitalPacket qua NOTIFY)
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

    // 6. Tạo Characteristic 3: Time Sync (Nhận Unix Timestamp từ iPhone)
    _pCharTime = _pService->createCharacteristic(
        BLE_CHAR_TIME_UUID,
        BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_READ
    );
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

void BleManager::onConnect(BLEServer* pServer) {
    _deviceConnected = true;
    Serial.println("\n[BLE] >>> iOS Client Connected! <<<");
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
        if (len >= 4) {
            uint32_t unixTime = 0;
            memcpy(&unixTime, rxValue.data(), 4);
            Serial.printf("[BLE] Received Unix Timestamp from iOS: %u\n", unixTime);
            if (_timeSyncCallback) {
                _timeSyncCallback(unixTime);
            }
        }
    }
}

bool BleManager::sendLivePacket(const VitalPacket& packet) {
    if (!_deviceConnected || !_pCharLive) return false;

    uint8_t pktBuf[sizeof(VitalPacket)];
    memcpy(pktBuf, &packet, sizeof(VitalPacket));
    _pCharLive->setValue(pktBuf, sizeof(VitalPacket));
    _pCharLive->notify();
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
