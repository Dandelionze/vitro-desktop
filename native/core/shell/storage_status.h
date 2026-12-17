// The drives' free space and the Recycle Bin's size, for the disks and Recycle Bin widgets: read
// on a worker thread every five seconds while such a widget is on the desktop. The worker also
// carries out what those widgets ask of the shell (eject a drive, empty the bin, recycle files),
// each of which can block on a dialog or the disk, and reads again after it.
#pragma once

#include <windows.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace vitro {

struct DriveSpace {
    wchar_t letter = 0;     // 'C'
    std::wstring label;     // the volume label, empty when it has none
    uint64_t total = 0;     // bytes
    uint64_t free = 0;      // bytes free to this user
    bool system = false;    // Windows is on it
    bool removable = false; // a USB drive, card or removable disk: can be ejected
};

struct RecycleBinSize {
    uint64_t bytes = 0;
    uint64_t items = 0;
};

// The system drive first, then the other fixed drives, then the removable ones, each by letter.
// Network, optical and empty drives are left out.
void SortDrives(std::vector<DriveSpace>& drives);
// "Windows (C:)", or "C:" with no label.
std::wstring DriveName(const DriveSpace& d);

class StorageStatus {
public:
    // `message` is posted to `notify` when Drives() or Bin() changes.
    StorageStatus(HWND notify, UINT message);
    ~StorageStatus();
    StorageStatus(const StorageStatus&) = delete;
    StorageStatus& operator=(const StorageStatus&) = delete;

    void SetActive(bool drives, bool bin);
    std::vector<DriveSpace> Drives();
    RecycleBinSize Bin();
    bool Read(); // false until the first reading

    // Done on the worker, then read again. Eject: the drive's own "Eject" (Explorer's); Windows
    // says when it is safe to remove. Empty: with Windows' confirmation unless `confirm` is off.
    // Recycle: the files to the Recycle Bin, undoable from Explorer.
    void Eject(wchar_t letter);
    void EmptyBin(bool confirm);
    void Recycle(std::vector<std::wstring> paths);

private:
    void Run();
    void Post(std::function<void()> job);
    HWND notify_;
    UINT message_;
    std::mutex lock_;
    std::condition_variable wake_;
    bool drivesOn_ = false, binOn_ = false, quit_ = false, read_ = false;
    std::deque<std::function<void()>> jobs_;
    std::vector<DriveSpace> drives_;
    RecycleBinSize bin_;
    std::thread thread_;
};

std::vector<DriveSpace> ReadDrives();
RecycleBinSize ReadRecycleBin();

} // namespace vitro
