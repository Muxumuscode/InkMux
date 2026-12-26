#pragma once
// The SD card as a folder on this computer, so renames and leftovers behave as on a real file system.
// stopAfter: every change to the card after that many fails, as if the power had gone.
#include <climits>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;
inline fs::path cardRoot;
inline int stopAfter = INT_MAX;
inline bool mayChange() { return stopAfter > 0 && stopAfter-- > 0; }

class HalFile {
 public:
  HalFile() = default;
  explicit HalFile(const fs::path& p, const char* mode = "rb") : path_(p) {
    if (fs::is_directory(p)) {
      folder_ = true;
      for (const auto& e : fs::directory_iterator(p)) entries_.push_back(e.path());
    } else {
      f_.reset(std::fopen(p.string().c_str(), mode));
    }
  }
  explicit operator bool() const { return folder_ || f_; }
  bool isDirectory() const { return folder_; }
  size_t fileSize() const { return fs::file_size(path_); }
  int read(void* out, size_t n) { return static_cast<int>(std::fread(out, 1, n, f_.get())); }
  size_t write(const uint8_t* in, size_t n) { return std::fwrite(in, 1, n, f_.get()); }
  size_t getName(char* out, size_t n) { return std::snprintf(out, n, "%s", path_.filename().string().c_str()); }
  HalFile openNextFile() { return next_ < entries_.size() ? HalFile(entries_[next_++]) : HalFile(); }
  bool close() {
    f_.reset();
    folder_ = false;
    return true;
  }

 private:
  struct Closer {
    void operator()(FILE* f) const { std::fclose(f); }
  };
  fs::path path_;
  std::unique_ptr<FILE, Closer> f_;
  bool folder_ = false;
  std::vector<fs::path> entries_;
  size_t next_ = 0;
};

struct HalStorage {
  static fs::path at(const std::string& p) { return cardRoot / p.substr(1); }
  bool exists(const char* p) { return fs::exists(at(p)); }
  bool mkdir(const char* p, bool = true) { return mayChange() && fs::create_directories(at(p)); }
  bool remove(const char* p) {
    std::error_code e;
    return exists(p) && mayChange() && fs::is_regular_file(at(p)) && fs::remove(at(p), e);
  }
  bool rmdir(const char* p) {
    std::error_code e;
    return exists(p) && mayChange() && fs::is_directory(at(p)) && fs::remove(at(p), e) && !e;
  }
  bool rename(const char* a, const char* b) {
    if (!exists(a) || exists(b) || !mayChange()) return false;  // SdFat never replaces
    std::error_code e;
    fs::rename(at(a), at(b), e);
    return !e;
  }
  HalFile open(const char* p) { return HalFile(at(p)); }
  bool openFileForRead(const char*, const std::string& p, HalFile& f) {
    f = HalFile(at(p));
    return static_cast<bool>(f);
  }
  bool openFileForWrite(const char*, const std::string& p, HalFile& f) {
    f = HalFile(at(p), "wb");
    return static_cast<bool>(f);
  }
  bool readFileToString(const char*, const std::string& p, size_t cap, std::string& out) {
    HalFile f(at(p));
    if (!f || f.isDirectory() || f.fileSize() > cap) return false;
    out.resize(f.fileSize());
    return f.read(out.data(), out.size()) == static_cast<int>(out.size());
  }
};
inline HalStorage Storage;
