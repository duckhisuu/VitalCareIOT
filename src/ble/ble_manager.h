#pragma once
#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <LittleFS.h>
#include <functional>
#include "config.h"
#include "types.h"

class StorageManager;

/**
 * @brief Lớp quản trị BLE GATT Server chuẩn BLE_PROTOCOL.md v2 (Tương thích 100% App Flutter của nhóm)
 * - Tên quảng bá động: `VitalCare-XXXX` (4 ký tự hex cuối địa chỉ MAC Bluetooth)
 * - Service UUID: `06b40001-765e-4d79-a126-f95ef3affd61` (MTU đề nghị: 185 bytes, 0 dBm Low-Power)
 *   + `live`    (`06b40002`): READ, NOTIFY — Gói 16 bytes realtime mỗi 1 giây
 *   + `control` (`06b40003`): WRITE, WRITE_NR — Lệnh 0x01..0x07 (SET_TIME, SYNC_START/ACK/ABORT, CLEAR_LOG, SET_TEMP_OFFSET, CALIBRATE_TEMP)
 *   + `sync`    (`06b40004`): NOTIFY — Truyền batch CSV #v3 theo chunk (MTU - 8) kèm tổng byte & CRC-32 IEEE
 *   + `status`  (`06b40005`): READ, NOTIFY — Gói 19 bytes trạng thái thiết bị (notify khi đổi hoặc mỗi 5 giây)
 */
class BleManager : public BLEServerCallbacks, public BLECharacteristicCallbacks {
public:
    BleManager();

    /**
     * @brief Khởi tạo BLE Stack, GATT Service 4 Characteristics và bắt đầu Advertising `VitalCare-XXXX`
     */
    bool begin(const char* devicePrefix = BLE_DEVICE_PREFIX);

    /**
     * @brief Điều phối bất đồng bộ (non-blocking) máy trạng thái truyền Segment CSV & lệnh điều khiển trên loopTask
     */
    void update();

    /**
     * @brief Dừng dịch vụ BLE và giải phóng tài nguyên trước khi vào Deep Sleep
     */
    void stop();

    bool        isConnected() const  { return _deviceConnected; }
    bool        isSyncing() const    { return _syncState != SyncState::IDLE; }
    const char* getDeviceName() const { return _deviceName; }

    /**
     * @brief Cập nhật và gửi notify gói `live` 16 bytes (mỗi 1 giây khi có điện thoại kết nối)
     */
    bool sendLivePacket(const BleLivePacket& packet);

    /**
     * @brief Cập nhật giá trị READ cho `status` 19 bytes, tự động gửi notify khi đổi trạng thái hoặc đủ 5 giây
     */
    bool updateStatusPacket(const BleStatusPacket& status, bool forceNotify = false);

    /**
     * @brief Đăng ký callback nhận lệnh chỉnh giờ chuẩn UTC + múi giờ (`SET_TIME` 0x01)
     */
    void setTimeSyncCallback(std::function<void(uint32_t epochUtc, int16_t tzMinutes)> callback) {
        _timeSyncCallback = callback;
    }

    /**
     * @brief Đăng ký callback lệnh `SET_TEMP_OFFSET` (0x06): i16 offsetX100 (-32768 = về mặc định)
     */
    void setTempOffsetCallback(std::function<void(int16_t offsetX100)> callback) {
        _tempOffsetCallback = callback;
    }

    /**
     * @brief Đăng ký callback lệnh `CALIBRATE_TEMP` (0x07): i16 refX100 (nhiệt kế miệng)
     */
    void setTempCalibrateCallback(std::function<void(int16_t referenceX100)> callback) {
        _tempCalibrateCallback = callback;
    }

    /**
     * @brief Liên kết với StorageManager để đọc/xóa cuốn chiếu các Segment CSV #v3
     */
    void setStorageManager(StorageManager* storageMgr) {
        _storageMgr = storageMgr;
    }

    /**
     * @brief Kiểm tra và xóa cờ vừa kết nối mới (để bắn ngay gói status & live đầu tiên)
     */
    bool checkAndClearJustConnected() {
        if (_justConnected) {
            _justConnected = false;
            return true;
        }
        return false;
    }

    // Callbacks từ BLEServer & BLECharacteristic (chạy trên ngữ cảnh Bluedroid BTC_TASK)
    void onConnect(BLEServer* pServer) override;
    void onDisconnect(BLEServer* pServer) override;
    void onWrite(BLECharacteristic* pCharacteristic) override;

private:
    enum class SyncState : uint8_t {
        IDLE      = 0,
        STREAMING = 1,
        WAIT_ACK  = 2
    };

    void startNextSegmentOrFinish();
    void streamNextChunk();
    void abortActiveSync(const char* reason);

    char               _deviceName[24];
    BLEServer*         _pServer;
    BLEService*        _pService;
    BLECharacteristic* _pCharLive;
    BLECharacteristic* _pCharControl;
    BLECharacteristic* _pCharSync;
    BLECharacteristic* _pCharStatus;

    volatile bool      _deviceConnected;
    bool               _oldDeviceConnected;
    volatile bool      _justConnected;
    uint32_t           _disconnectTimeMs;

    // Cờ lệnh nhẹ chuyển tiếp an toàn luồng từ BTC_TASK -> loopTask
    volatile bool      _cmdSetTime;
    volatile uint32_t  _pendingEpochUtc;
    volatile int16_t   _pendingTzMinutes;
    volatile bool      _cmdSyncStart;
    volatile bool      _cmdSyncAck;
    volatile uint16_t  _ackedSegmentId;
    volatile bool      _cmdSyncAbort;
    volatile bool      _cmdClearLog;
    volatile bool      _cmdSetTempOffset;
    volatile int16_t   _pendingTempOffsetX100;
    volatile bool      _cmdCalibrateTemp;
    volatile int16_t   _pendingRefTempX100;

    // Trạng thái máy truyền tải Batch Sync CSV #v3
    SyncState          _syncState;
    File               _syncFile;
    uint16_t           _syncSegId;
    uint16_t           _syncChunkIdx;
    uint32_t           _syncTotalBytes;
    uint32_t           _syncCrc32;
    uint32_t           _lastChunkSentMs;
    uint32_t           _ackWaitStartMs;

    // Theo dõi trạng thái gói `status` 19 bytes
    BleStatusPacket    _lastSentStatus;
    uint32_t           _lastStatusNotifyMs;
    bool               _statusDirty;

    StorageManager* _storageMgr;
    std::function<void(uint32_t, int16_t)> _timeSyncCallback;
    std::function<void(int16_t)>           _tempOffsetCallback;
    std::function<void(int16_t)>           _tempCalibrateCallback;
};
