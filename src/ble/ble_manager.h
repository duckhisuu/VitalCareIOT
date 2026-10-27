#pragma once
#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <functional>
#include "config.h"
#include "types.h"

class StorageManager;

/**
 * @brief Lớp quản trị kết nối và đồng bộ dữ liệu Bluetooth Low Energy (BLE GATT Server)
 * Tuân thủ kiến trúc IoMT Bedside/Wearable Node:
 * - Characteristic 1 (Live Telemetry): Đẩy trực tiếp gói tin 10 bytes VitalPacket mỗi giây qua NOTIFY
 * - Characteristic 2 (History Control): Giao tiếp Store-and-Forward (nhận lệnh 0x01 để dump dữ liệu từ Flash)
 * - Characteristic 3 (Time Sync): Nhận Unix Timestamp từ điện thoại để cập nhật RTC DS3231
 */
class BleManager : public BLEServerCallbacks, public BLECharacteristicCallbacks {
public:
    BleManager();

    /**
     * @brief Khởi tạo BLE Device, GATT Service và bắt đầu Advertising
     * @param deviceName Tên thiết bị hiển thị khi quét BLE (Mặc định: "VitalCare-Node")
     * @return true nếu khởi tạo thành công
     */
    bool begin(const char* deviceName = BLE_DEVICE_NAME);

    /**
     * @brief Điều phối các tác vụ BLE nền (truyền tải dữ liệu lịch sử nếu có lệnh yêu cầu)
     */
    void update();

    /**
     * @brief Dừng dịch vụ BLE và giải phóng tài nguyên trước khi Deep Sleep
     */
    void stop();

    /**
     * @brief Kiểm tra xem có thiết bị (iPhone/Android) đang kết nối hay không
     */
    bool isConnected() const { return _deviceConnected; }

    /**
     * @brief Gửi gói tin sinh tồn trực tiếp (10 bytes VitalPacket) lên thiết bị kết nối
     * @param packet Gói tin sinh tồn chuẩn nhị phân 10 bytes
     * @return true nếu gửi thành công
     */
    bool sendLivePacket(const VitalPacket& packet);

    /**
     * @brief Gán callback khi nhận được timestamp từ điện thoại (đồng bộ giờ RTC)
     */
    void setTimeSyncCallback(std::function<void(uint32_t unixTime)> callback) {
        _timeSyncCallback = callback;
    }

    /**
     * @brief Liên kết với StorageManager để hỗ trợ dump lịch sử Store-and-Forward
     */
    void setStorageManager(StorageManager* storageMgr) {
        _storageMgr = storageMgr;
    }

    /**
     * @brief Kiểm tra xem vừa mới kết nối thiết bị hay không (để bắn gói tin ban đầu ngay lập tức)
     */
    bool checkAndClearJustConnected() {
        if (_justConnected) {
            _justConnected = false;
            return true;
        }
        return false;
    }

    // Callbacks từ BLEServer
    void onConnect(BLEServer* pServer) override;
    void onDisconnect(BLEServer* pServer) override;

    // Callbacks từ BLECharacteristic (xử lý khi client ghi dữ liệu)
    void onWrite(BLECharacteristic* pCharacteristic) override;

private:
    void processHistorySync();

    BLEServer*         _pServer;
    BLEService*        _pService;
    BLECharacteristic* _pCharLive;
    BLECharacteristic* _pCharControl;
    BLECharacteristic* _pCharTime;

    bool     _deviceConnected;
    bool     _oldDeviceConnected;
    bool     _justConnected;
    bool     _pendingHistorySync;

    StorageManager* _storageMgr;
    std::function<void(uint32_t)> _timeSyncCallback;
};
