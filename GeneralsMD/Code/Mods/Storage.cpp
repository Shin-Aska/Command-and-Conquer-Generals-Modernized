// SPDX-License-Identifier: GPL-3.0-or-later
#include "Storage.h"
#include "Package.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <tuple>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace Mods::Storage {
using Package::require;

void plain(const fs::path &path)
{
    require(!fs::is_symlink(fs::symlink_status(path)), "Mod storage cannot use a link.");
#ifdef _WIN32
    auto flags = GetFileAttributesW(path.c_str());
    require(flags == INVALID_FILE_ATTRIBUTES || !(flags & FILE_ATTRIBUTE_REPARSE_POINT),
          "Mod storage cannot use a junction.");
#endif
}

FileInfo fileInfo(const fs::path &file)
{
#ifdef _WIN32
    HANDLE handle = CreateFileW(file.c_str(),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    require(handle != INVALID_HANDLE_VALUE, "Cannot read package file information.");
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_STANDARD_INFO storage{};
    const bool valid = GetFileInformationByHandle(handle,&info) &&
                       GetFileInformationByHandleEx(handle,FileStandardInfo,&storage,sizeof(storage));
    CloseHandle(handle);
    require(valid && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT), "Invalid package file.");
    const uint64_t device = info.dwVolumeSerialNumber;
    const uint64_t index = (uint64_t(info.nFileIndexHigh)<<32) | info.nFileIndexLow;
    const uint64_t count = info.nNumberOfLinks, bytes = storage.AllocationSize.QuadPart;
#else
    struct stat info{};
    require(::lstat(file.c_str(),&info)==0 && S_ISREG(info.st_mode), "Cannot read package file information.");
    const uint64_t device = info.st_dev, index = info.st_ino;
    const uint64_t count = info.st_nlink, bytes = uint64_t(info.st_blocks)*512;
#endif
    return {{device,index},count,bytes};
}

namespace {
void poll(const Progress &progress)
{
    require(!progress.cancel, "Move cancelled. The original mod is unchanged.");
}

struct Inventory {
    std::set<fs::path> folders;
    std::map<fs::path,std::tuple<FileId,uint64_t,uintmax_t,fs::file_time_type>> files;

    Inventory(const fs::path &source, const std::vector<fs::path> &trees, const Progress &progress)
    {
        for (const auto &tree : trees) {
            const auto root = source/tree;
            plain(root.parent_path());
            plain(root);
            if (!fs::exists(root)) continue;
            require(fs::is_directory(root), "Invalid mod folder.");
            folders.insert(tree);
            for (const auto &entry : fs::recursive_directory_iterator(root)) {
                poll(progress);
                plain(entry.path());
                const auto relative = entry.path().lexically_relative(source);
                if (entry.is_directory()) folders.insert(relative);
                else {
                    require(entry.is_regular_file(), "Unsupported file in the mod or profile.");
                    const auto file = fileInfo(entry.path());
                    files.emplace(relative,std::make_tuple(file.id,file.links,entry.file_size(),entry.last_write_time()));
                }
            }
        }
    }
};

// Stream in bounded chunks so a multi-gigabyte BIG can be cancelled. Read
// back the destination before publishing it, including saves and settings.
void copyVerified(const fs::path &from, const fs::path &to, uintmax_t length, Progress &progress,
                  std::vector<char> &buffer, std::vector<char> &copy)
{
    std::ifstream input(from,std::ios::binary);
    std::ofstream output(to,std::ios::binary);
    require(input && output, "Cannot open a file for the move.");
    for (auto remaining=length; remaining;) {
        poll(progress);
        const auto n = std::min<uintmax_t>(remaining,buffer.size());
        require(input.read(buffer.data(),n) && output.write(buffer.data(),n), "Could not copy mod files. Check free space.");
        Package::advance(progress,n);
        remaining -= n;
    }
    output.close();
    require(output && fs::file_size(to)==length, "Could not finish writing mod files.");
    input.seekg(0);
    std::ifstream check(to,std::ios::binary);
    require(bool(check), "Cannot verify the copied files.");
    for (auto remaining=length; remaining;) {
        poll(progress);
        const auto n = std::min<uintmax_t>(remaining,buffer.size());
        require(input.read(buffer.data(),n) && check.read(copy.data(),n) &&
                std::memcmp(buffer.data(),copy.data(),n)==0, "The copied mod failed verification.");
        remaining -= n;
    }
}
} // namespace

bool transfer(const fs::path &source, const fs::path &destination,
              const std::vector<fs::path> &trees, Progress &progress,
              const std::function<void()> &publish)
{
    poll(progress);
    const Inventory before(source,trees,progress);
    std::map<FileId,fs::path> copies;
    uintmax_t needed = 0;
    for (const auto &[path,info] : before.files) {
        const auto &[identity,links,length,modified] = info;
        if (links<=1 || copies.emplace(identity,path).second) needed += length;
    }
    require(fs::space(destination.parent_path()).available >= needed, "Not enough free space to move this mod.");
    require(fs::create_directory(destination), "That folder already contains this mod. Choose another folder.");
    try {
        for (const auto *name : {"mods","profiles","packages"}) fs::create_directory(destination/name);
        for (const auto &path : before.folders) {
            poll(progress);
            require(fs::create_directory(destination/path), "The destination cannot preserve distinct folder names.");
        }
        std::vector<char> buffer(1024*1024), copy(buffer.size());
        for (const auto &[path,info] : before.files) {
            poll(progress);
            const auto &[identity,links,length,modified] = info;
            const auto to = destination/path;
            require(!fs::exists(to), "The destination cannot preserve distinct file names.");
            if (links>1 && copies.at(identity)!=path) {
                std::error_code error;
                fs::create_hard_link(destination/copies.at(identity),to,error);
                if (!error) continue;
                require(fs::space(destination).available >= length, "Not enough free space for shared files.");
            }
            copyVerified(source/path,to,length,progress,buffer,copy);
            fs::last_write_time(to,modified);
        }
        const Inventory after(source,trees,progress);
        require(before.files==after.files && before.folders==after.folders, "Mod files changed during the move. Try again.");
        poll(progress);
        publish();
    } catch (...) {
        std::error_code error;
        fs::remove_all(destination,error);
        throw;
    }

    // The new location is committed. A cleanup failure must never roll it
    // back, and files created since the scan must never be deleted.
    bool clean = true;
    std::error_code error;
    for (const auto &[path,info] : before.files) {
        if (fs::last_write_time(source/path,error)!=std::get<3>(info) || error) {
            clean = false;
            continue;
        }
        fs::remove(source/path,error);
        if (error) clean = false;
    }
    for (auto it=before.folders.rbegin(); it!=before.folders.rend(); ++it) {
        fs::remove(source / *it,error);
        if (error) clean = false;
    }
    return clean;
}
} // namespace Mods::Storage
