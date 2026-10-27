#pragma once
#include <Arduino.h>
#include <LittleFS.h>
#include <vector>
#include <functional>
#include "config.h"
#include "types.h"

/**
 * @brief Lớp quản lý lưu trữ ngoại tuyến Flash LittleFS theo cơ chế Store-and-Forward
 * Tích hợp kiến trúc Segmented Ring-Buffer (khối file nhị phân xoay vòng)
 * và thuật toán Auto-Purge FIFO tự động dọn dẹp các bản ghi cũ nhất khi bộ nhớ đầy.
 */
class StorageManager {
public:
    StorageManager();

    /**
     * @brief Khởi tạo hệ thống tệp LittleFS và quét các block file hiện có
     * @param formatIfFailed Tự động format lại phân vùng nếu mount thất bại
     * @return true nếu khởi tạo thành công
     */
    bool begin(bool formatIfFailed = true);

    /**
     * @brief Lưu một bản ghi sinh tồn 10-byte vào Flash
     * @param packet Gói tin VitalPacket 10 bytes
     * @return true nếu ghi thành công
     */
    bool saveRecord(const VitalPacket& packet);

    /**
     * @brief Lấy danh sách N bản ghi mới nhất (phục vụ hiển thị trên màn hình Lịch sử)
     * @param buffer Mảng chứa các bản ghi đọc được
     * @param maxCount Số lượng bản ghi tối đa cần lấy
     * @param offset Số lượng bản ghi mới nhất cần bỏ qua (phục vụ phân trang cuộn)
     * @return Số lượng bản ghi thực tế đọc được
     */
    size_t getRecentRecords(VitalPacket* buffer, size_t maxCount, size_t offset = 0);

    /**
     * @brief Duyệt và xuất toàn bộ bản ghi lịch sử qua callback (phục vụ BLE Store-and-Forward sync)
     * @param packetCallback Hàm xử lý gói tin, trả về false nếu muốn ngắt giữa chừng
     * @return Tổng số bản ghi đã đọc
     */
    size_t dumpAllRecords(std::function<bool(const VitalPacket&)> packetCallback);

    /**
     * @brief Lấy thông số thống kê dung lượng bộ nhớ và thời gian lưu trữ ước tính
     */
    StorageStats getStats();

    /**
     * @brief Tự động xóa các file block cũ nhất (FIFO Purge) khi bộ nhớ chạm ngưỡng
     * @return true nếu đã giải phóng thành công ít nhất 1 block
     */
    bool autoPurgeOldest();

    /**
     * @brief Xóa toàn bộ dữ liệu lịch sử đo (Factory Reset Storage)
     */
    bool clearAllData();

private:
    bool     _fsReady;
    uint32_t _currentFileIndex;
    uint16_t _recordsInCurrentFile;
    size_t   _totalRecordCount;

    String getFilePath(uint32_t index) const;
    void   scanExistingFiles();
};
