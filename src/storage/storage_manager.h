#pragma once
#include <Arduino.h>
#include <LittleFS.h>
#include <vector>
#include "config.h"
#include "types.h"

/**
 * @brief Bộ quản trị lưu trữ Segment CSV #v3 chuẩn BLE_PROTOCOL.md v2 kết hợp Đệm RAM 60s siêu tiết kiệm điện
 * - Gom 6 bản ghi trung bình 10s (= 60 giây) trong RAM rồi mới ghi xuống LittleFS 1 lần (giảm 12x tiêu hao điện Flash).
 * - Ghi đầy đủ mọi cửa sổ 10 giây (kể cả khi không đeo hoặc lỗi cảm biến, kèm cờ chất lượng; chỉ bỏ qua lúc DEMO_MODE).
 * - Quản lý danh mục Segment trong RAM (O(1) truy xuất status, pendingSegments, pendingBytes).
 * - Hỗ trợ đóng gói bất biến khi SYNC_START và xóa cuốn chiếu an toàn khi nhận SYNC_ACK(segmentId).
 * - Duy trì Ring-Buffer 64 mẫu trong RAM phục vụ vẽ biểu đồ Xu hướng & Lịch sử trên màn hình TFT không tốn đọc Flash.
 */
class StorageManager {
public:
    StorageManager();

    bool begin(bool formatIfFailed = true);

    /**
     * @brief Đưa 1 bản ghi trung bình 10s vào bộ đệm RAM 60s (và tự động flush xuống Flash khi đủ 6 dòng hoặc khẩn cấp)
     * @param rec Bản ghi cửa sổ 10s chuẩn CSV #v3
     * @param tzMinutes Múi giờ hiện tại để quy đổi giờ hiển thị trên màn hình TFT
     * @param flushImmediately true nếu cần ép ghi xuống Flash ngay lập tức (cảnh báo EWS, vừa tháo tay...)
     */
    bool appendCsvRecord(const CsvRecord& rec, int16_t tzMinutes = DEFAULT_TZ_MINUTES, bool flushImmediately = false);

    /**
     * @brief Đẩy toàn bộ các dòng đang chờ trong bộ đệm RAM 60s xuống file segment CSV trên Flash
     */
    bool flushRamBuffer();

    /**
     * @brief Chuẩn bị cho phiên đồng bộ BLE (SYNC_START): Flush đệm RAM và đóng (seal) segment đang ghi
     */
    void prepareForSync();

    /**
     * @brief Lấy segment cũ nhất đang chờ đồng bộ để phát qua BLE Characteristic `sync`
     */
    bool getOldestPendingSegment(uint16_t* outSegId, String* outPath, uint32_t* outBytes) const;

    /**
     * @brief Xóa vĩnh viễn segment sau khi App Flutter xác nhận SYNC_ACK(segmentId) hợp lệ
     */
    bool deleteSegment(uint16_t segmentId);

    /**
     * @brief Lấy N bản ghi gần nhất từ RAM Ring-Buffer phục vụ màn hình Lịch sử & Đồ thị xu hướng TFT
     */
    size_t getRecentRecords(VitalPacket* buffer, size_t maxCount, size_t offset = 0) const;

    /**
     * @brief Lấy thống kê bộ nhớ & số lượng segment/byte chờ đồng bộ (O(1) từ RAM cache)
     */
    StorageStats getStats();

    /**
     * @brief Cờ LOG_OVERFLOW (0x08 trong gói status): bật khi từng phải xóa FIFO do đầy bộ nhớ
     */
    bool hasLogOverflow() const { return _logOverflow; }
    void clearLogOverflow()     { _logOverflow = false; }

    /**
     * @brief Tự động xóa segment cũ nhất khi Flash chạm ngưỡng 85%
     */
    bool autoPurgeOldest();

    /**
     * @brief Xóa toàn bộ dữ liệu lịch sử (lệnh CLEAR_LOG 0x05)
     */
    bool clearAllData();

    String getSegmentPath(uint16_t segmentId) const;

private:
    struct SegmentMeta {
        uint16_t id;
        uint32_t bytes;
        uint16_t records;
    };

    static constexpr size_t UI_RING_CAPACITY = 64;

    bool                     _fsReady;
    bool                     _logOverflow;
    uint16_t                 _activeSegmentId;
    uint32_t                 _activeSegmentBytes;
    std::vector<SegmentMeta> _segments;

    // Bộ đệm ghi RAM 60s (6 bản ghi x 10s)
    CsvRecord                _ramBuffer[CSV_RAM_FLUSH_ROWS];
    uint8_t                  _ramCount;
    uint32_t                 _ramPendingBytes;

    // Bộ đệm vòng RAM cho giao diện màn hình TFT (0 đọc Flash khi xem biểu đồ/lịch sử)
    VitalPacket              _uiRing[UI_RING_CAPACITY];
    size_t                   _uiRingHead;
    size_t                   _uiRingCount;

    StorageStats             _cachedStats;
    bool                     _statsDirty;

    void   scanExistingSegments();
    void   pushToUiRing(const CsvRecord& rec, int16_t tzMinutes);
    void   loadRecentFromSegmentFile(const String& path);
    size_t formatCsvRow(const CsvRecord& rec, char* outBuf, size_t bufSize) const;
};
