#include "SDStorage.h"
#include <string.h>
#include "config.h"

namespace snapdoor {

SDStorage::SDStorage() : mutex_(xSemaphoreCreateMutex()), pending_(*this) {}

SDStorage::~SDStorage() {
    end();
    if (mutex_) vSemaphoreDelete(mutex_);
}

SdInitResult SDStorage::begin() {
    if (!mutex_) return SdInitResult::NoMemory;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    if (mounted_ && SD_MMC.cardType() != CARD_NONE) {
        xSemaphoreGive(mutex_); return SdInitResult::Ok;
    }
    if (mounted_) { SD_MMC.end(); mounted_ = false; }
    if (!SD_MMC.begin(cfg::SD_MOUNT_POINT, true, false)) {
        xSemaphoreGive(mutex_);
        return SdInitResult::MountFailed;
    }
    if (SD_MMC.cardType() == CARD_NONE) {
        SD_MMC.end();
        xSemaphoreGive(mutex_);
        return SdInitResult::NoCard;
    }
    const char* dirs[] = {"/pending", "/synced", "/logs"};
    for (const char* dir : dirs) {
        if (!SD_MMC.exists(dir) && !SD_MMC.mkdir(dir)) {
            SD_MMC.end();
            xSemaphoreGive(mutex_);
            return SdInitResult::DirectoryFailed;
        }
    }
    mounted_ = true;
    xSemaphoreGive(mutex_);
    return SdInitResult::Ok;
}

void SDStorage::end() {
    if (!mutex_) return;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    if (mounted_) { SD_MMC.end(); mounted_ = false; }
    xSemaphoreGive(mutex_);
}

bool SDStorage::available() {
    return mounted_ && SD_MMC.cardType() != CARD_NONE;
}

bool SDStorage::exists(const char* path) { return SD_MMC.exists(path); }

StorageIoResult SDStorage::writeNew(const char* path, const uint8_t* data, size_t length) {
    if (!available() || !data || !length || exists(path)) return StorageIoResult::Failed;
    File file = SD_MMC.open(path, FILE_WRITE);
    if (!file) return StorageIoResult::Failed;
    const size_t written = file.write(data, length);
    file.flush();
    file.close();
    if (written != length) {
        return StorageIoResult::Failed;
    }
    File verify = SD_MMC.open(path, FILE_READ);
    if (!verify) return StorageIoResult::Failed;
    const bool sizeOk = verify.size() == length;
    verify.close();
    return sizeOk ? StorageIoResult::Ok : StorageIoResult::Failed;
}

bool SDStorage::renameNew(const char* from, const char* to) {
    return available() && exists(from) && !exists(to) && SD_MMC.rename(from, to);
}

bool SDStorage::read(const char* path, uint8_t* out, size_t capacity, size_t& length) {
    length = 0;
    if (!available() || !out) return false;
    File file = SD_MMC.open(path, FILE_READ);
    if (!file) return false;
    const size_t size = file.size();
    if (size > capacity) { file.close(); return false; }
    length = file.read(out, size);
    file.close();
    return length == size;
}

bool SDStorage::jpegInfo(const char* path, size_t& length, uint8_t head[2], uint8_t tail[2]) {
    length = 0;
    if (!available()) return false;
    File file = SD_MMC.open(path, FILE_READ);
    if (!file) return false;
    length = file.size();
    if (length < 4 || length > cfg::CAMERA_MAX_JPEG_BYTES ||
        file.read(head, 2) != 2 || !file.seek(length - 2) ||
        file.read(tail, 2) != 2) {
        file.close();
        return false;
    }
    file.close();
    return true;
}

PendingResult SDStorage::savePending(const char* id, const char* metadata, ImageStatus status,
                                     const uint8_t* jpeg, size_t jpegLength) {
    if (!mutex_) return PendingResult::Unavailable;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    const PendingResult result = pending_.save(id, metadata, status, jpeg, jpegLength);
    xSemaphoreGive(mutex_);
    return result;
}

PendingResult SDStorage::inspectPending(const char* id) {
    if (!mutex_) return PendingResult::Unavailable;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    const PendingResult result = pending_.inspect(id);
    xSemaphoreGive(mutex_);
    return result;
}

PendingResult SDStorage::readMetadata(const char* id, char* out, size_t capacity, size_t& length) {
    if (!mutex_) return PendingResult::Unavailable;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    const PendingResult result = pending_.readMetadata(id, out, capacity, length);
    xSemaphoreGive(mutex_);
    return result;
}

PendingResult SDStorage::readImage(const char* id, uint8_t* out, size_t capacity, size_t& length) {
    if (!mutex_) return PendingResult::Unavailable;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    const PendingResult result = pending_.readImage(id, out, capacity, length);
    xSemaphoreGive(mutex_);
    return result;
}

PendingResult SDStorage::imageSize(const char* id, size_t& length) {
    if (!mutex_) return PendingResult::Unavailable;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    const PendingResult result = pending_.imageSize(id, length);
    xSemaphoreGive(mutex_);
    return result;
}

PendingResult SDStorage::acknowledge(const char* id, StorageProvider provider) {
    if (!mutex_) return PendingResult::Unavailable;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    const PendingResult result = pending_.acknowledge(id, provider);
    xSemaphoreGive(mutex_);
    return result;
}

PendingResult SDStorage::block(const char* id) {
    if (!mutex_) return PendingResult::Unavailable;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    const PendingResult result = pending_.block(id);
    xSemaphoreGive(mutex_);
    return result;
}

bool SDStorage::readyId(const char* filename, char* id, size_t capacity) {
    if (!filename || !id || capacity < 2) return false;
    const char* base = strrchr(filename, '/');
    base = base ? base + 1 : filename;
    const size_t length = strlen(base);
    if (length <= 6 || strcmp(base + length - 6, ".ready") != 0 ||
        length - 6 >= capacity) return false;
    memcpy(id, base, length - 6);
    id[length - 6] = 0;
    return PendingStore::validId(id);
}

RecoveryReport SDStorage::recover() {
    RecoveryReport report;
    if (!mutex_) return report;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    if (!available()) { xSemaphoreGive(mutex_); return report; }
    File dir = SD_MMC.open("/pending", FILE_READ);
    if (!dir || !dir.isDirectory()) {
        if (dir) dir.close();
        xSemaphoreGive(mutex_);
        return report;
    }
    File file = dir.openNextFile();
    while (file) {
        if (!file.isDirectory()) {
            char id[65]{};
            if (readyId(file.name(), id, sizeof(id))) {
                const PendingResult state = pending_.inspect(id);
                if (state != PendingResult::Ok) ++report.invalidReady;
                else if (pending_.acknowledged(id)) ++report.acknowledged;
                else if (pending_.blocked(id)) ++report.blocked;
                else ++report.ready;
            } else {
                const char* base = strrchr(file.name(), '/');
                base = base ? base + 1 : file.name();
                const size_t length = strlen(base);
                const char* suffix = length > 8 && strcmp(base + length - 8, ".blocked") == 0
                    ? ".blocked" : length > 4 && strcmp(base + length - 4, ".ack") == 0
                    ? ".ack" : nullptr;
                if (!suffix) ++report.unfinishedFiles;
                else {
                    const size_t idLength = length - strlen(suffix);
                    if (idLength >= sizeof(id)) ++report.unfinishedFiles;
                    else {
                        memcpy(id, base, idLength); id[idLength] = 0;
                        if (!PendingStore::validId(id) ||
                            (suffix[1] == 'a' ? !pending_.acknowledged(id) : !pending_.blocked(id)))
                            ++report.unfinishedFiles;
                    }
                }
            }
        }
        file.close();
        file = dir.openNextFile();
    }
    dir.close();
    report.complete = true;
    xSemaphoreGive(mutex_);
    return report;
}

PendingResult SDStorage::nextReady(const char* afterId, char* outId, size_t capacity) {
    if (!mutex_ || !outId || capacity < 2 ||
        (afterId && afterId[0] && !PendingStore::validId(afterId))) return PendingResult::InvalidId;
    outId[0] = 0;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    if (!available()) { xSemaphoreGive(mutex_); return PendingResult::Unavailable; }
    File dir = SD_MMC.open("/pending", FILE_READ);
    if (!dir || !dir.isDirectory()) {
        if (dir) dir.close();
        xSemaphoreGive(mutex_);
        return PendingResult::ReadFailed;
    }
    char candidate[65]{};
    File file = dir.openNextFile();
    while (file) {
        char id[65]{};
        if (!file.isDirectory() && readyId(file.name(), id, sizeof(id)) &&
            !pending_.acknowledged(id) &&
            !pending_.blocked(id) &&
            (!afterId || strcmp(id, afterId) > 0) &&
            (!candidate[0] || strcmp(id, candidate) < 0)) {
            strcpy(candidate, id);
        }
        file.close();
        file = dir.openNextFile();
    }
    dir.close();
    if (!candidate[0]) { xSemaphoreGive(mutex_); return PendingResult::Missing; }
    if (strlen(candidate) >= capacity) { xSemaphoreGive(mutex_); return PendingResult::InvalidId; }
    strcpy(outId, candidate);
    const PendingResult result = pending_.inspect(candidate);
    xSemaphoreGive(mutex_);
    return result;
}

#ifdef SNAPDOOR_HW_TEST_PROFILE
SdDiagnosticResult SDStorage::diagnosticWriteRead(const uint8_t* data, size_t length,
                                                   bool retain) {
    if (!data || !length || !mutex_ || begin() != SdInitResult::Ok)
        return SdDiagnosticResult::Unavailable;
    const char* path = retain ? cfg::HW_TEST_SD_JPEG_PATH : cfg::HW_TEST_SD_PROBE_PATH;
    xSemaphoreTake(mutex_, portMAX_DELAY);
    SdDiagnosticResult result = SdDiagnosticResult::Ok;
    if (!available()) result = SdDiagnosticResult::Unavailable;
    else if (!SD_MMC.exists(cfg::HW_TEST_SD_DIR) &&
             !SD_MMC.mkdir(cfg::HW_TEST_SD_DIR)) result = SdDiagnosticResult::DirectoryFailed;
    else if (SD_MMC.exists(path)) result = SdDiagnosticResult::ExistingFile;
    else {
        File out = SD_MMC.open(path, FILE_WRITE);
        if (!out) result = SdDiagnosticResult::WriteFailed;
        else {
            const size_t written = out.write(data, length);
            out.flush();
            out.close();
            if (written != length) result = SdDiagnosticResult::WriteFailed;
            else {
                File in = SD_MMC.open(path, FILE_READ);
                if (!in) result = SdDiagnosticResult::ReadFailed;
                else {
                    if (in.size() != length) result = SdDiagnosticResult::ContentMismatch;
                    uint8_t block[64]{};
                    for (size_t offset = 0; result == SdDiagnosticResult::Ok && offset < length;) {
                        const size_t wanted = length - offset < sizeof(block) ?
                            length - offset : sizeof(block);
                        if (in.read(block, wanted) != wanted)
                            result = SdDiagnosticResult::ReadFailed;
                        else if (memcmp(block, data + offset, wanted) != 0)
                            result = SdDiagnosticResult::ContentMismatch;
                        offset += wanted;
                    }
                    in.close();
                    if (result == SdDiagnosticResult::Ok && !retain && !SD_MMC.remove(path))
                        result = SdDiagnosticResult::RemoveFailed;
                }
            }
        }
    }
    xSemaphoreGive(mutex_);
    return result;
}
#endif

}  // namespace snapdoor
