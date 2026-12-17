#include "shell/storage_status.h"

#include "log.h"
#include "shell/usb_volume.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <winrt/base.h>

#include <algorithm>
#include <chrono>

namespace vitro {

namespace {

constexpr auto kPeriod = std::chrono::seconds(5);

std::wstring RootOf(wchar_t letter) { return std::wstring(1, letter) + L":\\"; }

wchar_t SystemLetter()
{
    wchar_t windows[MAX_PATH] = {};
    return GetWindowsDirectoryW(windows, MAX_PATH) ? wchar_t(towupper(windows[0])) : L'C';
}

bool SameDrives(const std::vector<DriveSpace>& a, const std::vector<DriveSpace>& b)
{
    // Free space moves by a few bytes all the time: a change under a megabyte is not one.
    constexpr uint64_t kSlack = 1024 * 1024;
    return std::ranges::equal(a, b, [](const DriveSpace& x, const DriveSpace& y) {
        const uint64_t diff = x.free > y.free ? x.free - y.free : y.free - x.free;
        return x.letter == y.letter && x.label == y.label && x.total == y.total && x.removable == y.removable && diff < kSlack;
    });
}

} // namespace

void SortDrives(std::vector<DriveSpace>& drives)
{
    std::ranges::sort(drives, [](const DriveSpace& a, const DriveSpace& b) {
        const int ra = a.system ? 0 : a.removable ? 2 : 1, rb = b.system ? 0 : b.removable ? 2 : 1;
        return ra != rb ? ra < rb : a.letter < b.letter;
    });
}

std::wstring DriveName(const DriveSpace& d) { return VolumeName(d.label, d.letter); }

std::vector<DriveSpace> ReadDrives()
{
    std::vector<DriveSpace> drives;
    const std::optional<UsbVolumeSnapshot> usb = ReadUsbVolumeSnapshot();
    const DWORD present = usb ? usb->present : GetLogicalDrives();
    const wchar_t system = SystemLetter();
    for (wchar_t letter : RemovedLetters(present, 0)) {
        const std::wstring root = RootOf(letter);
        const UINT type = GetDriveTypeW(root.c_str());
        if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE)
            continue; // network drives can hang; optical ones are seldom of interest
        ULARGE_INTEGER avail{}, total{}, free{};
        if (!GetDiskFreeSpaceExW(root.c_str(), &avail, &total, &free) || !total.QuadPart)
            continue; // a card reader with no card
        DriveSpace d;
        d.letter = letter;
        d.total = total.QuadPart;
        d.free = avail.QuadPart;
        d.system = letter == system;
        const UsbVolume* volume = nullptr;
        if (usb)
            if (const auto it = usb->volumes.find(letter); it != usb->volumes.end())
                volume = &it->second;
        d.removable = !d.system && (type == DRIVE_REMOVABLE || volume);
        if (volume && volume->labelRead) {
            d.label = volume->label;
        } else {
            wchar_t name[MAX_PATH + 1] = {};
            if (GetVolumeInformationW(root.c_str(), name, MAX_PATH + 1, nullptr, nullptr, nullptr, nullptr, 0))
                d.label = name;
        }
        drives.push_back(std::move(d));
    }
    SortDrives(drives);
    return drives;
}

RecycleBinSize ReadRecycleBin()
{
    SHQUERYRBINFO info{sizeof(info)};
    if (FAILED(SHQueryRecycleBinW(nullptr, &info)))
        return {};
    return {uint64_t(info.i64Size), uint64_t(info.i64NumItems)};
}

StorageStatus::StorageStatus(HWND notify, UINT message) : notify_(notify), message_(message)
{
    thread_ = std::thread([this] { Run(); });
}

StorageStatus::~StorageStatus()
{
    {
        std::lock_guard g(lock_);
        quit_ = true;
        jobs_.clear();
    }
    wake_.notify_all();
    if (thread_.joinable())
        thread_.join();
}

void StorageStatus::SetActive(bool drives, bool bin)
{
    {
        std::lock_guard g(lock_);
        if (drives == drivesOn_ && bin == binOn_)
            return;
        drivesOn_ = drives;
        binOn_ = bin;
    }
    wake_.notify_all();
}

std::vector<DriveSpace> StorageStatus::Drives()
{
    std::lock_guard g(lock_);
    return drives_;
}

RecycleBinSize StorageStatus::Bin()
{
    std::lock_guard g(lock_);
    return bin_;
}

bool StorageStatus::Read()
{
    std::lock_guard g(lock_);
    return read_;
}

void StorageStatus::Post(std::function<void()> job)
{
    {
        std::lock_guard g(lock_);
        jobs_.push_back(std::move(job));
    }
    wake_.notify_all();
}

void StorageStatus::Eject(wchar_t letter)
{
    Post([letter] {
        // The drive's own verb, as Explorer's "Eject": it finds the device to stop and says when it is safe.
        const std::wstring root = RootOf(letter);
        SHELLEXECUTEINFOW sei{sizeof(sei)};
        sei.fMask = SEE_MASK_INVOKEIDLIST | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        sei.lpVerb = L"eject";
        sei.lpFile = root.c_str();
        sei.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&sei))
            Log(L"storage: ejecting %c:", letter);
        else
            Log(L"storage: eject %c: failed (%lu)", letter, GetLastError());
    });
}

void StorageStatus::EmptyBin(bool confirm)
{
    Post([confirm] {
        const HRESULT hr = SHEmptyRecycleBinW(nullptr, nullptr, confirm ? 0 : SHERB_NOCONFIRMATION);
        Log(L"storage: empty the Recycle Bin: 0x%08lX", static_cast<unsigned long>(hr));
    });
}

void StorageStatus::Recycle(std::vector<std::wstring> paths)
{
    Post([paths = std::move(paths)] {
        winrt::com_ptr<IFileOperation> op;
        if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(op.put()))))
            return;
        op->SetOperationFlags(FOF_ALLOWUNDO | FOFX_RECYCLEONDELETE | FOFX_ADDUNDORECORD);
        size_t queued = 0;
        for (const std::wstring& p : paths) {
            winrt::com_ptr<IShellItem> item;
            if (SUCCEEDED(SHCreateItemFromParsingName(p.c_str(), nullptr, IID_PPV_ARGS(item.put()))) && SUCCEEDED(op->DeleteItem(item.get(), nullptr)))
                ++queued;
        }
        if (queued) {
            const HRESULT hr = op->PerformOperations();
            Log(L"storage: %zu item(s) to the Recycle Bin: 0x%08lX", queued, static_cast<unsigned long>(hr));
        }
    });
}

void StorageStatus::Run()
{
    // The shell's dialogs and verbs want a single-threaded apartment; no "insert a disk" boxes for empty drives.
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, nullptr);
    for (;;) {
        std::function<void()> job;
        bool drivesOn = false, binOn = false;
        {
            std::unique_lock g(lock_);
            wake_.wait(g, [&] { return quit_ || drivesOn_ || binOn_ || !jobs_.empty(); });
            if (quit_)
                break;
            if (!jobs_.empty()) {
                job = std::move(jobs_.front());
                jobs_.pop_front();
            }
            drivesOn = drivesOn_;
            binOn = binOn_;
        }
        if (job)
            job();
        std::vector<DriveSpace> drives = drivesOn ? ReadDrives() : std::vector<DriveSpace>{};
        const RecycleBinSize bin = binOn ? ReadRecycleBin() : RecycleBinSize{};
        bool changed = false;
        {
            std::lock_guard g(lock_);
            changed = !read_ || !SameDrives(drives, drives_) || bin.bytes != bin_.bytes || bin.items != bin_.items;
            drives_ = std::move(drives);
            bin_ = bin;
            read_ = true;
        }
        if (changed)
            PostMessageW(notify_, message_, 0, 0);
        std::unique_lock g(lock_);
        wake_.wait_for(g, kPeriod, [&] { return quit_ || !jobs_.empty() || drivesOn_ != drivesOn || binOn_ != binOn; });
        if (quit_)
            break;
    }
    if (SUCCEEDED(com))
        CoUninitialize();
}

} // namespace vitro
