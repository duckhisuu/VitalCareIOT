#include "storage_manager.h"

StorageManager::StorageManager()
    : _fsReady(false),
      _currentFileIndex(1),
      _recordsInCurrentFile(0),
      _totalRecordCount(0) {}

String StorageManager::getFilePath(uint32_t index) const {
    char buf[48];
    snprintf(buf, sizeof(buf), "%s/rec_%05u.bin", STORAGE_DATA_DIR, index);
    return String(buf);
}

bool StorageManager::begin(bool formatIfFailed) {
    _fsReady = LittleFS.begin(formatIfFailed);
    if (!_fsReady) {
        Serial.println("[ERR] StorageManager: Failed to mount LittleFS!");
        return false;
    }

    // Đảm bảo thư mục lưu trữ tồn tại
    if (!LittleFS.exists(STORAGE_DATA_DIR)) {
        LittleFS.mkdir(STORAGE_DATA_DIR);
    }

    scanExistingFiles();

    StorageStats stats = getStats();
    Serial.printf("[INIT] StorageManager: LittleFS Mounted. Total: %u KB, Used: %u KB (%.1f%%), Records: %u, Files: %u\n",
                  stats.totalBytes / 1024, stats.usedBytes / 1024, stats.usagePercent,
                  stats.totalRecords, stats.fileCount);

    return true;
}

void StorageManager::scanExistingFiles() {
    if (!_fsReady) return;

    File root = LittleFS.open(STORAGE_DATA_DIR);
    if (!root || !root.isDirectory()) return;

    uint32_t maxIdx = 0;
    size_t totalBytes = 0;
    _totalRecordCount = 0;

    File file = root.openNextFile();
    while (file) {
        String name = file.name();
        // Kiểm tra định dạng rec_XXXXX.bin
        int pos = name.indexOf("rec_");
        if (pos >= 0) {
            String numStr = name.substring(pos + 4, pos + 9);
            uint32_t idx = numStr.toInt();
            if (idx > maxIdx) {
                maxIdx = idx;
            }
            size_t sz = file.size();
            totalBytes += sz;
            _totalRecordCount += (sz / sizeof(VitalPacket));
        }
        file = root.openNextFile();
    }

    if (maxIdx > 0) {
        _currentFileIndex = maxIdx;
        String curPath = getFilePath(_currentFileIndex);
        if (LittleFS.exists(curPath)) {
            File cur = LittleFS.open(curPath, "r");
            if (cur) {
                _recordsInCurrentFile = cur.size() / sizeof(VitalPacket);
                cur.close();
            }
        }
    } else {
        _currentFileIndex = 1;
        _recordsInCurrentFile = 0;
    }
}

bool StorageManager::autoPurgeOldest() {
    if (!_fsReady) return false;

    File root = LittleFS.open(STORAGE_DATA_DIR);
    if (!root || !root.isDirectory()) return false;

    uint32_t minIdx = 0xFFFFFFFF;
    String oldestFile = "";

    File file = root.openNextFile();
    while (file) {
        String name = file.name();
        int pos = name.indexOf("rec_");
        if (pos >= 0) {
            String numStr = name.substring(pos + 4, pos + 9);
            uint32_t idx = numStr.toInt();
            if (idx < minIdx) {
                minIdx = idx;
                oldestFile = String(STORAGE_DATA_DIR) + "/" + name;
            }
        }
        file = root.openNextFile();
    }

    // Không xóa file đang ghi hiện tại nếu đó là file duy nhất
    if (minIdx != 0xFFFFFFFF && minIdx < _currentFileIndex) {
        size_t sz = 0;
        File old = LittleFS.open(oldestFile, "r");
        if (old) {
            sz = old.size();
            old.close();
        }
        LittleFS.remove(oldestFile);
        if (_totalRecordCount >= (sz / sizeof(VitalPacket))) {
            _totalRecordCount -= (sz / sizeof(VitalPacket));
        }
        Serial.printf("[STORAGE] FIFO Auto-Purge: Removed oldest block %s (Freed %u B)\n",
                      oldestFile.c_str(), sz);
        return true;
    }

    return false;
}

bool StorageManager::saveRecord(const VitalPacket& packet) {
    if (!_fsReady) return false;

    // 1. Kiểm tra ngưỡng an toàn bộ nhớ (Auto-Purge Threshold 85%)
    StorageStats stats = getStats();
    if (stats.usagePercent >= STORAGE_PURGE_THRESHOLD) {
        autoPurgeOldest();
    }

    // 2. Chuyển sang block file mới nếu file hiện tại đã đầy số lượng bản ghi
    if (_recordsInCurrentFile >= STORAGE_RECORDS_PER_FILE) {
        _currentFileIndex++;
        _recordsInCurrentFile = 0;
    }

    // 3. Ghi 10 bytes vào cuối file nhị phân
    String path = getFilePath(_currentFileIndex);
    File f = LittleFS.open(path, "a");
    if (!f) {
        Serial.printf("[ERR] StorageManager: Failed to open %s for append!\n", path.c_str());
        return false;
    }

    size_t written = f.write(reinterpret_cast<const uint8_t*>(&packet), sizeof(VitalPacket));
    f.close();

    if (written == sizeof(VitalPacket)) {
        _recordsInCurrentFile++;
        _totalRecordCount++;
        return true;
    }

    return false;
}

size_t StorageManager::getRecentRecords(VitalPacket* buffer, size_t maxCount) {
    if (!_fsReady || buffer == nullptr || maxCount == 0) return 0;

    size_t recordsCollected = 0;
    uint32_t fileIdx = _currentFileIndex;

    // Đọc lùi từ block file mới nhất trở về trước
    while (recordsCollected < maxCount && fileIdx >= 1) {
        String path = getFilePath(fileIdx);
        if (LittleFS.exists(path)) {
            File f = LittleFS.open(path, "r");
            if (f) {
                size_t numInFile = f.size() / sizeof(VitalPacket);
                if (numInFile > 0) {
                    size_t needed = maxCount - recordsCollected;
                    size_t readCount = (numInFile >= needed) ? needed : numInFile;
                    size_t startRecord = numInFile - readCount;

                    f.seek(startRecord * sizeof(VitalPacket));
                    for (size_t i = 0; i < readCount; i++) {
                        VitalPacket pkt;
                        if (f.read(reinterpret_cast<uint8_t*>(&pkt), sizeof(VitalPacket)) == sizeof(VitalPacket)) {
                            // Đặt vào buffer theo thứ tự mới nhất nằm trước
                            buffer[recordsCollected++] = pkt;
                        }
                    }
                }
                f.close();
            }
        }
        if (fileIdx == 1) break;
        fileIdx--;
    }

    return recordsCollected;
}

size_t StorageManager::dumpAllRecords(std::function<bool(const VitalPacket&)> packetCallback) {
    if (!_fsReady || !packetCallback) return 0;

    size_t count = 0;
    for (uint32_t i = 1; i <= _currentFileIndex; i++) {
        String path = getFilePath(i);
        if (LittleFS.exists(path)) {
            File f = LittleFS.open(path, "r");
            if (f) {
                while (f.available() >= sizeof(VitalPacket)) {
                    VitalPacket pkt;
                    if (f.read(reinterpret_cast<uint8_t*>(&pkt), sizeof(VitalPacket)) == sizeof(VitalPacket)) {
                        count++;
                        if (!packetCallback(pkt)) {
                            f.close();
                            return count;
                        }
                    }
                }
                f.close();
            }
        }
    }
    return count;
}

StorageStats StorageManager::getStats() {
    StorageStats stats;
    if (!_fsReady) return stats;

    stats.totalBytes = LittleFS.totalBytes();
    stats.usedBytes  = LittleFS.usedBytes();
    stats.freeBytes  = (stats.totalBytes > stats.usedBytes) ? (stats.totalBytes - stats.usedBytes) : 0;
    stats.usagePercent = (stats.totalBytes > 0) ? 
                         (static_cast<float>(stats.usedBytes) / static_cast<float>(stats.totalBytes) * 100.0f) : 0.0f;
    stats.totalRecords = _totalRecordCount;

    // Tính toán thời gian còn lưu trữ được (dựa trên chu kỳ lưu thông thường STORAGE_INTERVAL_NORMAL)
    // Mỗi bản ghi: 10 bytes. Số bản ghi mỗi ngày = 86400 / (chu kỳ tính bằng giây)
    float samplesPerDay = 86400.0f / (static_cast<float>(STORAGE_INTERVAL_NORMAL) / 1000.0f);
    float bytesPerDay = samplesPerDay * sizeof(VitalPacket);
    stats.estDaysRemaining = (bytesPerDay > 0) ? (static_cast<float>(stats.freeBytes) / bytesPerDay) : 0.0f;

    // Đếm số block file hiện có
    File root = LittleFS.open(STORAGE_DATA_DIR);
    if (root && root.isDirectory()) {
        File f = root.openNextFile();
        while (f) {
            stats.fileCount++;
            f = root.openNextFile();
        }
    }

    return stats;
}

bool StorageManager::clearAllData() {
    if (!_fsReady) return false;

    File root = LittleFS.open(STORAGE_DATA_DIR);
    if (!root || !root.isDirectory()) return false;

    File file = root.openNextFile();
    while (file) {
        String path = String(STORAGE_DATA_DIR) + "/" + file.name();
        LittleFS.remove(path);
        file = root.openNextFile();
    }

    _currentFileIndex = 1;
    _recordsInCurrentFile = 0;
    _totalRecordCount = 0;
    Serial.println("[STORAGE] All vital records cleared from LittleFS.");
    return true;
}
