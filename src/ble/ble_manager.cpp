#include "ble_manager.h"
#include <esp_mac.h>
#include <esp_rom_crc.h>
#include "storage/storage_manager.h"

BleManager::BleManager()
    : _deviceName{0},
      _pServer(nullptr),
      _pService(nullptr),
      _pCharLive(nullptr),
      _pCharControl(nullptr),
      _pCharSync(nullptr),
      _pCharStatus(nullptr),
      _deviceConnected(false),
      _oldDeviceConnected(false),
      _justConnected(false),
      _disconnectTimeMs(0),
      _cmdSetTime(false),
      _pendingEpochUtc(0),
      _pendingTzMinutes(DEFAULT_TZ_MINUTES),
      _cmdSyncStart(false),
      _cmdSyncAck(false),
      _ackedSegmentId(0),
      _cmdSyncAbort(false),
      _cmdClearLog(false),
      _cmdSetTempOffset(false),
      _pendingTempOffsetX100(0),
      _cmdCalibrateTemp(false),
      _pendingRefTempX100(0),
      _syncState(SyncState::IDLE),
      _syncSegId(0),
      _syncChunkIdx(0),
      _syncTotalBytes(0),
      _syncCrc32(0),
      _lastChunkSentMs(0),
      _ackWaitStartMs(0),
      _lastSentStatus{},
      _lastStatusNotifyMs(0),
      _statusDirty(true),
      _storageMgr(nullptr),
      _timeSyncCallback(nullptr),
      _tempOffsetCallback(nullptr),
      _tempCalibrateCallback(nullptr) {}

bool BleManager::begin(const char* devicePrefix) {
    // 1. Giữ tên cố định `VC-DEMO-BN01` nếu được cấu hình, ngược lại dùng `VitalCare-XXXX` theo MAC
    if (BLE_FIXED_DEVICE_NAME != nullptr && BLE_FIXED_DEVICE_NAME[0] != '\0' &&
        (devicePrefix == nullptr || strcmp(devicePrefix, BLE_DEVICE_PREFIX) == 0)) {
        snprintf(_deviceName, sizeof(_deviceName), "%s", BLE_FIXED_DEVICE_NAME);
    } else {
        uint8_t mac[6] = {0};
        esp_read_mac(mac, ESP_MAC_BT);
        const char* prefix = (devicePrefix && devicePrefix[0] != '\0') ? devicePrefix : BLE_DEVICE_PREFIX;
        snprintf(_deviceName, sizeof(_deviceName), "%s-%02X%02X", prefix, mac[4], mac[5]);
    }

    if (Serial) {
        Serial.printf("[BLE] Initializing BLE Protocol v%u as '%s' (MTU=%u, TX=0dBm)\n",
                      BLE_PROTOCOL_VERSION, _deviceName, BLE_TARGET_MTU);
    }

    // 2. Khởi tạo BLE Stack, cấu hình MTU = 185 bytes & công suất phát 0 dBm tiết kiệm ~70% dòng đỉnh RF
    BLEDevice::init(_deviceName);
    BLEDevice::setMTU(BLE_TARGET_MTU);
    BLEDevice::setPower(ESP_PWR_LVL_N0, ESP_BLE_PWR_TYPE_DEFAULT);
    BLEDevice::setPower(ESP_PWR_LVL_N0, ESP_BLE_PWR_TYPE_ADV);

    // 3. Tạo GATT Server & Service (numHandles = 24 để chứa đủ 4 Characteristics + 3 BLE2902 Descriptors)
    _pServer = BLEDevice::createServer();
    _pServer->setCallbacks(this);
    _pService = _pServer->createService(BLEUUID(BLE_SERVICE_UUID), 24);

    // 4. Characteristic `live` (06b40002): READ, NOTIFY — 16 bytes realtime mỗi giây
    _pCharLive = _pService->createCharacteristic(
        BLE_CHAR_LIVE_UUID,
        BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY
    );
    _pCharLive->addDescriptor(new BLE2902());
    BleLivePacket initLive{};
    initLive.skinTemperatureX100 = BLE_TEMP_INVALID_VALUE;
    initLive.bodyTemperatureX100 = BLE_TEMP_INVALID_VALUE;
    initLive.flags = BleSampleFlags::TIME_INVALID  | BleSampleFlags::TEMP_INVALID |
                     BleSampleFlags::BIO_INVALID   | BleSampleFlags::SPO2_INVALID |
                     BleSampleFlags::TEMP_UNSTABLE | BleSampleFlags::TEMP_UNCALIBRATED;
    _pCharLive->setValue(reinterpret_cast<uint8_t*>(&initLive), sizeof(BleLivePacket));

    // 5. Characteristic `control` (06b40003): WRITE, WRITE_NR — Lệnh điều khiển từ App Flutter
    _pCharControl = _pService->createCharacteristic(
        BLE_CHAR_CTRL_UUID,
        BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR
    );
    _pCharControl->setCallbacks(this);

    // 6. Characteristic `sync` (06b40004): NOTIFY — Truyền dữ liệu đồng bộ batch CSV #v3
    _pCharSync = _pService->createCharacteristic(
        BLE_CHAR_SYNC_UUID,
        BLECharacteristic::PROPERTY_NOTIFY
    );
    _pCharSync->addDescriptor(new BLE2902());

    // 7. Characteristic `status` (06b40005): READ, NOTIFY — 19 bytes trạng thái thiết bị
    _pCharStatus = _pService->createCharacteristic(
        BLE_CHAR_STATUS_UUID,
        BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY
    );
    _pCharStatus->addDescriptor(new BLE2902());
    BleStatusPacket initStatus{};
    initStatus.protocolVersion = BLE_PROTOCOL_VERSION;
    initStatus.tzMinutes       = DEFAULT_TZ_MINUTES;
    if (_storageMgr) {
        StorageStats st = _storageMgr->getStats();
        initStatus.pendingSegments = st.pendingSegments;
        initStatus.pendingBytes    = st.pendingBytes;
        initStatus.fsFreeBytes     = static_cast<uint32_t>(st.freeBytes);
    }
    _pCharStatus->setValue(reinterpret_cast<uint8_t*>(&initStatus), sizeof(BleStatusPacket));
    _lastSentStatus = initStatus;

    // 8. Khởi chạy GATT Service & phát sóng Advertising tiết kiệm điện (160ms - 320ms)
    _pService->start();

    BLEAdvertising* pAdvertising = BLEDevice::getAdvertising();
    pAdvertising->addServiceUUID(BLE_SERVICE_UUID);
    pAdvertising->setScanResponse(true);
    pAdvertising->setMinInterval(0x0100); // 160ms
    pAdvertising->setMaxInterval(0x0200); // 320ms
    pAdvertising->setMinPreferred(0x0C);  // 15ms connection interval (tối ưu tốc độ đồng bộ 185-MTU)
    pAdvertising->setMaxPreferred(0x18);  // 30ms connection interval
    BLEDevice::startAdvertising();

    if (Serial) {
        Serial.printf("[OK] BLE Advertising active: '%s' | Service: %s\n", _deviceName, BLE_SERVICE_UUID);
    }
    return true;
}

void BleManager::stop() {
    abortActiveSync("System shutdown");
    if (Serial) Serial.println("[BLE] Stopping BLE stack before Deep Sleep...");
    if (_pServer) {
        BLEDevice::getAdvertising()->stop();
    }
    BLEDevice::deinit(true);
    _deviceConnected = false;
    _oldDeviceConnected = false;
}

void BleManager::onConnect(BLEServer* pServer) {
    _deviceConnected = true;
    _justConnected   = true;
    _statusDirty     = true;
    if (Serial) {
        Serial.println("\n[BLE] >>> Flutter App / Mobile Client Connected! <<<");
    }
}

void BleManager::onDisconnect(BLEServer* pServer) {
    _deviceConnected  = false;
    _disconnectTimeMs = millis();
    if (Serial) {
        Serial.println("\n[BLE] >>> Mobile Client Disconnected. <<<");
    }
}

void BleManager::onWrite(BLECharacteristic* pCharacteristic) {
    if (!pCharacteristic) return;

    std::string rxValue = pCharacteristic->getValue();
    size_t len = rxValue.length();
    if (len == 0) return;

    const uint8_t* data = reinterpret_cast<const uint8_t*>(rxValue.data());
    uint8_t opcode = data[0];

    switch (static_cast<BleCtrlOpcode>(opcode)) {
        case BleCtrlOpcode::SET_TIME: {
            // Mục 3.3: [0x01][u32 epochUtc LE][i16 tzMinutes LE] (7 bytes)
            // Hỗ trợ mở rộng nếu gửi 5 bytes [0x01][u32 epochUtc LE] khi debug bằng nRF Connect
            if (len >= 7) {
                uint32_t epochUtc = 0;
                int16_t  tzMin    = DEFAULT_TZ_MINUTES;
                memcpy(&epochUtc, data + 1, sizeof(uint32_t));
                memcpy(&tzMin,    data + 5, sizeof(int16_t));
                _pendingEpochUtc  = epochUtc;
                _pendingTzMinutes = tzMin;
                _cmdSetTime       = true;
            } else if (len >= 5) {
                uint32_t epochUtc = 0;
                memcpy(&epochUtc, data + 1, sizeof(uint32_t));
                _pendingEpochUtc  = epochUtc;
                _pendingTzMinutes = DEFAULT_TZ_MINUTES;
                _cmdSetTime       = true;
            }
            break;
        }

        case BleCtrlOpcode::SYNC_START:
            _cmdSyncStart = true;
            break;

        case BleCtrlOpcode::SYNC_ACK:
            // Mục 3.3: [0x03][u16 segmentId LE] (3 bytes)
            if (len >= 3) {
                uint16_t segId = 0;
                memcpy(&segId, data + 1, sizeof(uint16_t));
                _ackedSegmentId = segId;
                _cmdSyncAck     = true;
            }
            break;

        case BleCtrlOpcode::SYNC_ABORT:
            _cmdSyncAbort = true;
            break;

        case BleCtrlOpcode::CLEAR_LOG:
            _cmdClearLog = true;
            break;

        case BleCtrlOpcode::SET_TEMP_OFFSET: {
            // Mục 3.3: [0x06][i16 offsetX100 LE] (3 bytes; -32768 = về mặc định)
            if (len >= 3) {
                int16_t val = 0;
                memcpy(&val, data + 1, sizeof(int16_t));
                _pendingTempOffsetX100 = val;
                _cmdSetTempOffset      = true;
            }
            break;
        }

        case BleCtrlOpcode::CALIBRATE_TEMP: {
            // Mục 3.3: [0x07][i16 referenceX100 LE] (3 bytes; nhiệt kế miệng)
            if (len >= 3) {
                int16_t val = 0;
                memcpy(&val, data + 1, sizeof(int16_t));
                _pendingRefTempX100 = val;
                _cmdCalibrateTemp   = true;
            }
            break;
        }

        default:
            if (Serial) {
                Serial.printf("[BLE] Unknown control opcode: 0x%02X (len=%u)\n", opcode, static_cast<unsigned>(len));
            }
            break;
    }
}

bool BleManager::sendLivePacket(const BleLivePacket& packet) {
    if (!_pCharLive) return false;

    uint8_t buf[sizeof(BleLivePacket)];
    memcpy(buf, &packet, sizeof(BleLivePacket));
    _pCharLive->setValue(buf, sizeof(BleLivePacket));

    if (!_deviceConnected) return false;
    _pCharLive->notify();
    return true;
}

bool BleManager::updateStatusPacket(const BleStatusPacket& status, bool forceNotify) {
    if (!_pCharStatus) return false;

    // Luôn cập nhật giá trị nền để lệnh READ status (19 bytes) từ App trả về tức thì
    uint8_t buf[sizeof(BleStatusPacket)];
    memcpy(buf, &status, sizeof(BleStatusPacket));
    _pCharStatus->setValue(buf, sizeof(BleStatusPacket));

    if (!_deviceConnected) return false;

    uint32_t now = millis();
    bool stateChanged = (status.flags           != _lastSentStatus.flags) ||
                        (status.pendingSegments != _lastSentStatus.pendingSegments) ||
                        (status.battery         != _lastSentStatus.battery) ||
                        (status.tzMinutes       != _lastSentStatus.tzMinutes);

    // Mục 3.2 BLE_PROTOCOL.md: Gửi notify khi trạng thái thay đổi, và ít nhất 5 giây một lần
    if (forceNotify || _statusDirty || stateChanged || (now - _lastStatusNotifyMs >= BLE_STATUS_INTERVAL_MS)) {
        _pCharStatus->notify();
        _lastSentStatus     = status;
        _lastStatusNotifyMs = now;
        _statusDirty        = false;
        return true;
    }
    return false;
}

void BleManager::abortActiveSync(const char* reason) {
    if (_syncFile) {
        _syncFile.close();
    }
    if (_syncState != SyncState::IDLE) {
        if (Serial && reason) {
            Serial.printf("[BLE-SYNC] Sync stopped (%s). Un-ACKed segments preserved.\n", reason);
        }
        _syncState   = SyncState::IDLE;
        _statusDirty = true;
    }
}

void BleManager::startNextSegmentOrFinish() {
    if (!_deviceConnected || !_storageMgr || !_pCharSync) {
        abortActiveSync("Not ready");
        return;
    }

    uint16_t segId    = 0;
    String   segPath;
    uint32_t segBytes = 0;

    while (_storageMgr->getOldestPendingSegment(&segId, &segPath, &segBytes)) {
        if (_syncFile) {
            _syncFile.close();
        }
        _syncFile = LittleFS.open(segPath, "r");
        if (!_syncFile) {
            // Phòng vệ nếu file rỗng/lỗi metadata -> bỏ qua để không kẹt hàng đợi
            _storageMgr->deleteSegment(segId);
            continue;
        }

        _syncSegId      = segId;
        _syncChunkIdx   = 0;
        _syncTotalBytes = 0;
        _syncCrc32      = 0;
        _syncState      = SyncState::STREAMING;
        _statusDirty    = true;

        if (Serial) {
            Serial.printf("[BLE-SYNC] Streaming %s (segId=%u, expected=%u B)...\n",
                          segPath.c_str(), static_cast<unsigned>(segId), static_cast<unsigned>(segBytes));
        }
        return;
    }

    // Đã gửi hết toàn bộ các segment chờ đồng bộ -> Gửi gói SYNC_DONE (type = 2, 5 bytes)
    BleSyncHeader doneHdr{
        0,
        0,
        static_cast<uint8_t>(BleSyncChunkType::SYNC_DONE)
    };
    _pCharSync->setValue(reinterpret_cast<uint8_t*>(&doneHdr), sizeof(BleSyncHeader));
    _pCharSync->notify();

    _syncState   = SyncState::IDLE;
    _statusDirty = true;
    if (Serial) {
        Serial.println("[BLE-SYNC] All segments synced -> Sent SYNC_DONE.");
    }
}

void BleManager::streamNextChunk() {
    if (!_deviceConnected || !_pCharSync || !_syncFile) {
        abortActiveSync("Connection/file lost during stream");
        return;
    }

    uint32_t now = millis();
    if (now - _lastChunkSentMs < 8) {
        return; // Điều tiết nhịp notify >= 8ms chống nghẽn hàng đợi Bluedroid TX
    }

    // Mục 3.4: Payload DATA tối đa (MTU - 8) bytes = MTU - 3 (ATT Notify) - 5 (BleSyncHeader)
    uint16_t peerMtu = _pServer ? _pServer->getPeerMTU(_pServer->getConnId()) : 23;
    if (peerMtu < 23) peerMtu = 23;
    if (peerMtu > BLE_TARGET_MTU) peerMtu = BLE_TARGET_MTU;
    size_t maxPayload = static_cast<size_t>(peerMtu - 8);

    uint8_t txBuf[BLE_TARGET_MTU];
    size_t bytesRead = _syncFile.read(txBuf + sizeof(BleSyncHeader), maxPayload);

    if (bytesRead > 0) {
        BleSyncHeader hdr{
            _syncSegId,
            _syncChunkIdx,
            static_cast<uint8_t>(BleSyncChunkType::DATA)
        };
        memcpy(txBuf, &hdr, sizeof(BleSyncHeader));

        // Cộng dồn CRC-32 chuẩn IEEE 802.3 / zlib bằng bảng tra phần cứng ROM ESP32-S3
        _syncCrc32 = esp_rom_crc32_le(_syncCrc32, txBuf + sizeof(BleSyncHeader), static_cast<uint32_t>(bytesRead));
        _syncTotalBytes += static_cast<uint32_t>(bytesRead);
        _syncChunkIdx++;

        _pCharSync->setValue(txBuf, sizeof(BleSyncHeader) + bytesRead);
        _pCharSync->notify();
        _lastChunkSentMs = now;
    } else {
        // Đã đọc hết file segment -> Đóng file và gửi gói SEGMENT_END (5B header + 4B totalBytes + 4B crc32 = 13B)
        _syncFile.close();

        uint8_t endPkt[sizeof(BleSyncHeader) + 8];
        BleSyncHeader endHdr{
            _syncSegId,
            _syncChunkIdx,
            static_cast<uint8_t>(BleSyncChunkType::SEGMENT_END)
        };
        memcpy(endPkt,     &endHdr,          sizeof(BleSyncHeader));
        memcpy(endPkt + 5, &_syncTotalBytes, sizeof(uint32_t));
        memcpy(endPkt + 9, &_syncCrc32,      sizeof(uint32_t));

        _pCharSync->setValue(endPkt, sizeof(endPkt));
        _pCharSync->notify();

        _lastChunkSentMs = now;
        _ackWaitStartMs  = now;
        _syncState       = SyncState::WAIT_ACK;

        if (Serial) {
            Serial.printf("[BLE-SYNC] Sent SEGMENT_END (seg=%u, chunks=%u, bytes=%u, crc32=0x%08X). Waiting ACK...\n",
                          static_cast<unsigned>(_syncSegId),
                          static_cast<unsigned>(_syncChunkIdx),
                          static_cast<unsigned>(_syncTotalBytes),
                          _syncCrc32);
        }
    }
}

void BleManager::update() {
    uint32_t now = millis();

    // 1. Xử lý ngắt kết nối & tự động phát lại Advertising (không dùng delay() làm khựng vòng lặp chính)
    if (!_deviceConnected && _oldDeviceConnected) {
        if (_syncState != SyncState::IDLE || _syncFile) {
            abortActiveSync("Client disconnected");
        }
        if (now - _disconnectTimeMs >= 300) {
            _pServer->startAdvertising();
            _oldDeviceConnected = false;
            if (Serial) {
                Serial.printf("[BLE] Restarted Advertising as '%s'. Waiting for reconnection...\n", _deviceName);
            }
        }
    } else if (_deviceConnected && !_oldDeviceConnected) {
        _oldDeviceConnected = true;
    }

    // 2. Xử lý các lệnh điều khiển từ Characteristic `control` an toàn trên loopTask
    if (_cmdSetTime) {
        _cmdSetTime      = false;
        uint32_t utc     = _pendingEpochUtc;
        int16_t  tzMin   = _pendingTzMinutes;
        if (_timeSyncCallback) {
            _timeSyncCallback(utc, tzMin);
        }
        _statusDirty = true;
    }

    if (_cmdClearLog) {
        _cmdClearLog = false;
        abortActiveSync("CLEAR_LOG command");
        if (_storageMgr) {
            _storageMgr->clearAllData();
        }
        _statusDirty = true;
    }

    if (_cmdSetTempOffset) {
        _cmdSetTempOffset = false;
        int16_t offX100 = _pendingTempOffsetX100;
        if (_tempOffsetCallback) {
            _tempOffsetCallback(offX100);
        }
        _statusDirty = true;
    }

    if (_cmdCalibrateTemp) {
        _cmdCalibrateTemp = false;
        int16_t refX100 = _pendingRefTempX100;
        if (_tempCalibrateCallback) {
            _tempCalibrateCallback(refX100);
        }
        _statusDirty = true;
    }

    if (_cmdSyncAbort) {
        _cmdSyncAbort = false;
        abortActiveSync("SYNC_ABORT from App");
    }

    if (_cmdSyncStart) {
        _cmdSyncStart = false;
        abortActiveSync(nullptr);
        if (_deviceConnected && _storageMgr) {
            // Mục 4.2 BLE_PROTOCOL.md: Flush bộ đệm RAM 60s & đóng (seal) segment đang ghi trước khi gửi
            _storageMgr->prepareForSync();
            _statusDirty = true;
            startNextSegmentOrFinish();
        }
    }

    if (_cmdSyncAck) {
        _cmdSyncAck    = false;
        uint16_t ackId = _ackedSegmentId;
        if (_syncState == SyncState::WAIT_ACK && ackId == _syncSegId && _storageMgr) {
            _storageMgr->deleteSegment(_syncSegId);
            _statusDirty = true;
            if (Serial) {
                Serial.printf("[BLE-SYNC] Received SYNC_ACK(%u) -> Deleted seg_%05u.csv.\n",
                              static_cast<unsigned>(ackId), static_cast<unsigned>(ackId));
            }
            startNextSegmentOrFinish();
        } else if (Serial) {
            Serial.printf("[BLE-SYNC] Ignored unexpected SYNC_ACK(%u) (state=%u, activeSeg=%u)\n",
                          static_cast<unsigned>(ackId),
                          static_cast<unsigned>(_syncState),
                          static_cast<unsigned>(_syncSegId));
        }
    }

    // 3. Tiến trình máy trạng thái Batch Sync (Non-blocking: gói `live` 1Hz vẫn gửi song song bình thường!)
    if (_syncState == SyncState::STREAMING) {
        streamNextChunk();
    } else if (_syncState == SyncState::WAIT_ACK) {
        // Mục 4.2 BLE_PROTOCOL.md: Chờ ACK tối đa 10 giây, quá hạn dừng đồng bộ và giữ nguyên segment
        if (now - _ackWaitStartMs >= BLE_SYNC_ACK_TIMEOUT_MS) {
            abortActiveSync("SYNC_ACK timeout (10s)");
        }
    }
}
