#include "storage_manager.h"
#include "algorithms/ews_engine.h"
#include <algorithm>

namespace {
// #v3: thêm cột tb100 (nhiệt độ cơ thể ước tính), đúng định dạng app đang đọc. Segment #v2 cũ trên Flash vẫn đồng bộ được.
constexpr const char* CSV_V2_HEADER = "#v3\nts,t100,tb100,hr,spo2,conf,flags\n";
constexpr size_t      CSV_V2_HEADER_LEN = 37;
} // namespace

StorageManager::StorageManager()
    : _fsReady(false),
      _logOverflow(false),
      _activeSegmentId(1),
      _activeSegmentBytes(0),
      _ramCount(0),
      _ramPendingBytes(0),
      _uiRingHead(0),
      _uiRingCount(0),
      _statsDirty(true) {}

String StorageManager::getSegmentPath(uint16_t segmentId) const {
    char buf[40];
    snprintf(buf, sizeof(buf), "%s/seg_%05u.csv", STORAGE_SEG_DIR, static_cast<unsigned>(segmentId));
    return String(buf);
}

size_t StorageManager::formatCsvRow(const CsvRecord& rec, char* outBuf, size_t bufSize) const {
    int n = snprintf(outBuf, bufSize, "%u,%d,%d,%u,%u,%u,%u\n",
                     rec.ts,
                     static_cast<int>(rec.t100),
                     static_cast<int>(rec.tb100),
                     static_cast<unsigned>(rec.hr),
                     static_cast<unsigned>(rec.spo2),
                     static_cast<unsigned>(rec.conf),
                     static_cast<unsigned>(rec.flags));
    return (n > 0 && static_cast<size_t>(n) < bufSize) ? static_cast<size_t>(n) : 0;
}

void StorageManager::pushToUiRing(const CsvRecord& rec, int16_t tzMinutes) {
    VitalPacket pkt{};
    // Quy đổi sang giờ địa phương nếu đã có giờ chuẩn để hiển thị khớp đồng hồ trên màn hình TFT
    if ((rec.flags & BleSampleFlags::TIME_INVALID) == 0 && rec.ts > 1700000000UL) {
        int64_t localSec = static_cast<int64_t>(rec.ts) + static_cast<int64_t>(tzMinutes) * 60;
        pkt.timestamp = static_cast<uint32_t>(localSec > 0 ? localSec : 0);
    } else {
        pkt.timestamp = rec.ts;
    }
    pkt.heartRate   = static_cast<uint8_t>(constrain(static_cast<int>(rec.hr), 0, 255));
    pkt.spO2        = rec.spo2;
    // Lịch sử trên màn hình hiện nhiệt độ cơ thể ước tính; chưa có thì hiện nhiệt độ da
    pkt.tempCenti   = rec.tb100 > 0 ? rec.tb100 : rec.t100;
    pkt.ewsScore    = rec.ewsScore;
    // Bỏ hai bit nhiệt độ của giao thức (0x40, 0x80): bit 0x80 trong _uiRing được dùng riêng cho hàng CRITICAL bên dưới
    pkt.statusFlags = rec.flags & 0x3F;
    // Bit 7 (0x80) chỉ dùng nội bộ trong _uiRing để phân biệt CRITICAL (Red Score / >=5) với WARNING (1-4)
    if (rec.alertLevel >= static_cast<uint8_t>(AlertLevel::CRITICAL) || rec.ewsScore >= 5) {
        pkt.statusFlags |= 0x80;
    }

    _uiRing[_uiRingHead] = pkt;
    _uiRingHead = (_uiRingHead + 1) % UI_RING_CAPACITY;
    if (_uiRingCount < UI_RING_CAPACITY) {
        _uiRingCount++;
    }
}

void StorageManager::loadRecentFromSegmentFile(const String& path) {
    File f = LittleFS.open(path, "r");
    if (!f) return;

    // Nếu file lớn, nhảy tới ~2KB cuối để nạp nhanh các dòng mới nhất vào _uiRing lúc khởi động
    if (f.size() > 2048) {
        f.seek(f.size() - 2048);
        f.readStringUntil('\n'); // Bỏ qua dòng bị cắt dở
    }

    while (f.available()) {
        String line = f.readStringUntil('\n');
        line.trim();
        if (line.length() == 0 || line[0] < '0' || line[0] > '9') continue;

        unsigned int ts = 0, hr = 0, spo2 = 0, conf = 0, flags = 0;
        int t100 = 0, tb100 = 0;
        // Dòng #v3 có 7 cột; dòng #v2 cũ có 6 cột và cột nhiệt độ của nó chính là nhiệt độ cơ thể ước tính
        bool parsed = sscanf(line.c_str(), "%u,%d,%d,%u,%u,%u,%u", &ts, &t100, &tb100, &hr, &spo2, &conf, &flags) == 7;
        if (!parsed) {
            parsed = sscanf(line.c_str(), "%u,%d,%u,%u,%u,%u", &ts, &t100, &hr, &spo2, &conf, &flags) == 6;
            tb100 = t100;
        }
        if (parsed) {
            CsvRecord rec{};
            rec.ts       = ts;
            rec.t100     = static_cast<int16_t>(t100);
            rec.tb100    = static_cast<int16_t>(tb100);
            rec.hr       = static_cast<uint16_t>(hr);
            rec.spo2     = static_cast<uint8_t>(spo2);
            rec.conf     = static_cast<uint8_t>(conf);
            rec.flags    = static_cast<uint8_t>(flags);
            bool tempStable = ((flags & BleSampleFlags::TEMP_UNSTABLE) == 0 && tb100 > 0);
            bool tempCal    = ((flags & BleSampleFlags::TEMP_UNCALIBRATED) == 0);
            float coreT     = tempStable ? (tb100 / 100.0f) : 0.0f;
            bool hrValid    = ((flags & BleSampleFlags::BIO_INVALID) == 0 && hr > 0);
            EWSResult ews   = EWSEngine::evaluate(static_cast<int>(hr), static_cast<int>(spo2), coreT, hrValid, tempCal);
            rec.ewsScore   = static_cast<uint8_t>(constrain(ews.score, 0, 255));
            rec.alertLevel = static_cast<uint8_t>(ews.level);
            pushToUiRing(rec, DEFAULT_TZ_MINUTES);
        }
    }
    f.close();
}

bool StorageManager::begin(bool formatIfFailed) {
    _fsReady = LittleFS.begin(formatIfFailed);
    if (!_fsReady) {
        if (Serial) Serial.println("[ERR] StorageManager: Failed to mount LittleFS!");
        return false;
    }

    if (!LittleFS.exists(STORAGE_SEG_DIR)) {
        LittleFS.mkdir(STORAGE_SEG_DIR);
    }

    // Dọn dẹp thư mục nhị phân cũ (/vitals) nếu còn sót từ phiên bản trước để giải phóng 100% Flash cho CSV #v2
    if (LittleFS.exists(STORAGE_LEGACY_DIR)) {
        File oldRoot = LittleFS.open(STORAGE_LEGACY_DIR);
        if (oldRoot && oldRoot.isDirectory()) {
            File f = oldRoot.openNextFile();
            while (f) {
                String p = String(STORAGE_LEGACY_DIR) + "/" + f.name();
                f.close();
                LittleFS.remove(p);
                f = oldRoot.openNextFile();
            }
            oldRoot.close();
        }
        LittleFS.rmdir(STORAGE_LEGACY_DIR);
    }

    scanExistingSegments();

    StorageStats stats = getStats();
    if (Serial) {
        Serial.printf("[INIT] StorageManager (CSV #v2 + 60s RAM Buffer): Free %u KB / %u KB | Pending: %u segs (%u B)\n",
                      static_cast<unsigned>(stats.freeBytes / 1024),
                      static_cast<unsigned>(stats.totalBytes / 1024),
                      static_cast<unsigned>(stats.pendingSegments),
                      static_cast<unsigned>(stats.pendingBytes));
    }
    return true;
}

void StorageManager::scanExistingSegments() {
    _segments.clear();
    _uiRingHead = 0;
    _uiRingCount = 0;

    if (!_fsReady) return;

    File root = LittleFS.open(STORAGE_SEG_DIR);
    if (!root || !root.isDirectory()) return;

    std::vector<String> emptyFiles;
    File file = root.openNextFile();
    while (file) {
        String name = file.name();
        size_t sz = file.size();
        file.close();

        int pos = name.indexOf("seg_");
        if (pos >= 0) {
            uint16_t id = static_cast<uint16_t>(name.substring(pos + 4, pos + 9).toInt());
            if (id > 0 && sz > CSV_V2_HEADER_LEN) {
                SegmentMeta meta{};
                meta.id      = id;
                meta.bytes   = static_cast<uint32_t>(sz);
                meta.records = static_cast<uint16_t>((sz - CSV_V2_HEADER_LEN) / 26 + 1);
                _segments.push_back(meta);
            } else if (sz <= CSV_V2_HEADER_LEN) {
                emptyFiles.push_back(String(STORAGE_SEG_DIR) + "/" + name);
            }
        }
        file = root.openNextFile();
    }
    root.close();

    for (const auto& p : emptyFiles) {
        LittleFS.remove(p);
    }

    std::sort(_segments.begin(), _segments.end(), [](const SegmentMeta& a, const SegmentMeta& b) {
        return a.id < b.id;
    });

    if (!_segments.empty()) {
        // Nạp tối đa 2 segment mới nhất vào bộ đệm hiển thị màn hình TFT
        if (_segments.size() >= 2) {
            loadRecentFromSegmentFile(getSegmentPath(_segments[_segments.size() - 2].id));
        }
        loadRecentFromSegmentFile(getSegmentPath(_segments.back().id));

        // Đóng các segment phiên trước, cấp phát ID kế tiếp cho phiên mới
        uint16_t maxId = _segments.back().id;
        _activeSegmentId = (maxId < 65534) ? (maxId + 1) : 1;
        _activeSegmentBytes = 0;
    } else {
        _activeSegmentId = 1;
        _activeSegmentBytes = 0;
    }

    _statsDirty = true;
}

bool StorageManager::autoPurgeOldest() {
    if (!_fsReady || _segments.empty()) return false;

    // Không xóa segment đang mở ghi nếu nó là segment duy nhất
    if (_segments.size() == 1 && _segments.front().id == _activeSegmentId) {
        return false;
    }

    uint16_t oldestId = _segments.front().id;
    uint32_t freedBytes = _segments.front().bytes;
    String path = getSegmentPath(oldestId);

    if (LittleFS.remove(path)) {
        _segments.erase(_segments.begin());
        _logOverflow = true; // Bật cờ LOG_OVERFLOW theo mục 3.2 BLE_PROTOCOL.md
        _statsDirty = true;
        if (Serial) {
            Serial.printf("[STORAGE] FIFO Auto-Purge: Removed seg_%05u.csv (Freed %u B, LOG_OVERFLOW=1)\n",
                          static_cast<unsigned>(oldestId), static_cast<unsigned>(freedBytes));
        }
        return true;
    }
    return false;
}

bool StorageManager::appendCsvRecord(const CsvRecord& rec, int16_t tzMinutes, bool flushImmediately) {
    if (!_fsReady) return false;

    // 1. Cập nhật ngay lập tức vào Ring-Buffer hiển thị TFT trong RAM (0 đọc/ghi Flash)
    pushToUiRing(rec, tzMinutes);

    // 2. Nạp vào bộ đệm ghi RAM 60s
    char tmpRow[64];
    size_t rowLen = formatCsvRow(rec, tmpRow, sizeof(tmpRow));
    if (rowLen == 0) return false;

    if (_ramCount < CSV_RAM_FLUSH_ROWS) {
        _ramBuffer[_ramCount++] = rec;
        _ramPendingBytes += static_cast<uint32_t>(rowLen);
        _statsDirty = true;
    }

    // 3. Chỉ đánh thức Flash để ghi khi đã gom đủ 6 dòng (60 giây) hoặc có yêu cầu flush khẩn cấp
    if (_ramCount >= CSV_RAM_FLUSH_ROWS || flushImmediately) {
        return flushRamBuffer();
    }
    return true;
}

bool StorageManager::flushRamBuffer() {
    if (!_fsReady || _ramCount == 0) return true;

    // Kiểm tra dung lượng an toàn trước khi ghi
    StorageStats st = getStats();
    if (st.usagePercent >= STORAGE_PURGE_THRESHOLD) {
        autoPurgeOldest();
    }

    // Format toàn bộ các dòng trong RAM (tối đa 6 dòng ~ 180 bytes) thành 1 khối duy nhất
    char batchBuf[CSV_RAM_FLUSH_ROWS * 48 + 8];
    size_t batchLen = 0;
    uint8_t rowsToFlush = _ramCount;

    for (uint8_t i = 0; i < rowsToFlush; i++) {
        size_t n = formatCsvRow(_ramBuffer[i], batchBuf + batchLen, sizeof(batchBuf) - batchLen);
        batchLen += n;
    }

    String path = getSegmentPath(_activeSegmentId);
    bool isNewSegment = (_activeSegmentBytes == 0 && !LittleFS.exists(path));

    File f = LittleFS.open(path, "a");
    if (!f) {
        if (Serial) Serial.printf("[ERR] StorageManager: Cannot open %s for append!\n", path.c_str());
        return false;
    }

    size_t written = 0;
    if (isNewSegment) {
        written += f.write(reinterpret_cast<const uint8_t*>(CSV_V2_HEADER), strlen(CSV_V2_HEADER));
    }
    written += f.write(reinterpret_cast<const uint8_t*>(batchBuf), batchLen);
    size_t finalSize = f.size();
    f.close();

    if (written == 0) return false;

    // Cập nhật metadata segment trong RAM
    _activeSegmentBytes = static_cast<uint32_t>(finalSize);
    bool foundMeta = false;
    for (auto& seg : _segments) {
        if (seg.id == _activeSegmentId) {
            seg.bytes = _activeSegmentBytes;
            seg.records += rowsToFlush;
            foundMeta = true;
            break;
        }
    }
    if (!foundMeta) {
        SegmentMeta meta{};
        meta.id      = _activeSegmentId;
        meta.bytes   = _activeSegmentBytes;
        meta.records = rowsToFlush;
        _segments.push_back(meta);
    }

    // Reset bộ đệm RAM 60s
    _ramCount = 0;
    _ramPendingBytes = 0;
    _statsDirty = true;

    // Nếu segment hiện tại chạm ngưỡng ~16 KB (~600 bản ghi) -> Đóng segment và sang ID mới
    if (_activeSegmentBytes >= CSV_SEGMENT_MAX_BYTES) {
        _activeSegmentId = (_activeSegmentId < 65534) ? (_activeSegmentId + 1) : 1;
        _activeSegmentBytes = 0;
    }

    return true;
}

void StorageManager::prepareForSync() {
    // 1. Đẩy hết các bản ghi còn nằm trong RAM 60s xuống segment hiện tại
    flushRamBuffer();

    // 2. Đóng (seal) segment đang ghi theo mục 4.2 BLE_PROTOCOL.md để truyền đi bất biến kèm CRC-32
    if (_activeSegmentBytes > 0) {
        _activeSegmentId = (_activeSegmentId < 65534) ? (_activeSegmentId + 1) : 1;
        _activeSegmentBytes = 0;
        _statsDirty = true;
    }
}

bool StorageManager::getOldestPendingSegment(uint16_t* outSegId, String* outPath, uint32_t* outBytes) const {
    for (const auto& seg : _segments) {
        // Chỉ lấy các segment đã đóng (hoặc bất kỳ segment hợp lệ nào trên đĩa sau khi prepareForSync)
        if (seg.id != _activeSegmentId || _activeSegmentBytes == 0) {
            if (outSegId)  *outSegId  = seg.id;
            if (outPath)   *outPath   = getSegmentPath(seg.id);
            if (outBytes)  *outBytes  = seg.bytes;
            return true;
        }
    }
    return false;
}

bool StorageManager::deleteSegment(uint16_t segmentId) {
    if (!_fsReady) return false;

    String path = getSegmentPath(segmentId);
    bool removed = false;
    if (LittleFS.exists(path)) {
        removed = LittleFS.remove(path);
    }

    for (auto it = _segments.begin(); it != _segments.end(); ++it) {
        if (it->id == segmentId) {
            _segments.erase(it);
            removed = true;
            break;
        }
    }

    // BLE_PROTOCOL.md mục 3.2: Cờ LOG_OVERFLOW tự tắt khi đã đồng bộ hết toàn bộ segment
    if (_segments.empty() && _ramCount == 0) {
        _logOverflow = false;
    }

    _statsDirty = true;
    return removed;
}

size_t StorageManager::getRecentRecords(VitalPacket* buffer, size_t maxCount, size_t offset) const {
    if (!buffer || maxCount == 0 || offset >= _uiRingCount) return 0;

    size_t count = 0;
    // Duyệt ngược từ bản ghi mới nhất trong _uiRing trở về trước (O(1) RAM, 0 đọc Flash)
    for (size_t i = offset; i < _uiRingCount && count < maxCount; i++) {
        size_t idx = (_uiRingHead + UI_RING_CAPACITY - 1 - i) % UI_RING_CAPACITY;
        buffer[count++] = _uiRing[idx];
    }
    return count;
}

StorageStats StorageManager::getStats() {
    if (!_fsReady) return StorageStats();
    if (!_statsDirty) return _cachedStats;

    StorageStats stats;
    stats.totalBytes = LittleFS.totalBytes();
    stats.usedBytes  = LittleFS.usedBytes();
    stats.freeBytes  = (stats.totalBytes > stats.usedBytes) ? (stats.totalBytes - stats.usedBytes) : 0;
    stats.usagePercent = (stats.totalBytes > 0) ?
                         (static_cast<float>(stats.usedBytes) / static_cast<float>(stats.totalBytes) * 100.0f) : 0.0f;

    uint32_t diskPendingBytes = 0;
    size_t   diskRecords = 0;
    for (const auto& seg : _segments) {
        diskPendingBytes += seg.bytes;
        diskRecords      += seg.records;
    }

    stats.fileCount       = static_cast<uint16_t>(_segments.size());
    stats.pendingSegments = static_cast<uint16_t>(_segments.size() + ((_ramCount > 0 && _activeSegmentBytes == 0) ? 1 : 0));
    stats.pendingBytes    = diskPendingBytes + _ramPendingBytes +
                            ((_ramCount > 0 && _activeSegmentBytes == 0) ? static_cast<uint32_t>(strlen(CSV_V2_HEADER)) : 0);
    stats.totalRecords    = std::max<size_t>(diskRecords + _ramCount, _uiRingCount);

    // Ước tính số ngày lưu trữ (cửa sổ 10s = 8640 mẫu/ngày * ~34 bytes #v3 = ~294 KB/ngày nếu đeo 24/24)
    constexpr float BYTES_PER_DAY_24H = (86400.0f / 10.0f) * 34.0f;
    stats.estDaysRemaining = (stats.freeBytes > 0) ? (static_cast<float>(stats.freeBytes) / BYTES_PER_DAY_24H) : 0.0f;

    _cachedStats = stats;
    _statsDirty  = false;
    return _cachedStats;
}

bool StorageManager::clearAllData() {
    if (!_fsReady) return false;

    File root = LittleFS.open(STORAGE_SEG_DIR);
    if (root && root.isDirectory()) {
        File file = root.openNextFile();
        while (file) {
            String path = String(STORAGE_SEG_DIR) + "/" + file.name();
            file.close();
            LittleFS.remove(path);
            file = root.openNextFile();
        }
        root.close();
    }

    _segments.clear();
    _activeSegmentId    = 1;
    _activeSegmentBytes = 0;
    _ramCount           = 0;
    _ramPendingBytes    = 0;
    _uiRingHead         = 0;
    _uiRingCount        = 0;
    _logOverflow        = false;
    _statsDirty         = true;

    if (Serial) Serial.println("[STORAGE] CLEAR_LOG: All CSV segments & RAM buffers cleared.");
    return true;
}
