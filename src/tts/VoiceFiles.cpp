#include "InkMuxBuild.h"
#if INKMUX_VOICE
#include <HalStorage.h>
#include <Logging.h>
#include <esp_heap_caps.h>
#include <esp_vfs.h>
#include <fcntl.h>
#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <string>

#include "tts/VoiceFiles.h"

namespace {
struct VoiceFile {
  const char* name;
  uint32_t size;  // scripts/metalio/get_offline_voice.py checks the contents as well
};
constexpr VoiceFile FILES[] = {{"atom.gguf", 242944}, {"lexicon.alx", 8254575}};
constexpr int FILE_COUNT = 2;
constexpr int MAX_OPEN = 4;
constexpr uint32_t PAGE_BYTES = 4096;
constexpr uint32_t PAGES = 256;  // 1 MB of PSRAM
constexpr uint32_t NO_PAGE = UINT32_MAX;

struct OpenFile {
  int file = -1;  // index in FILES, -1: free
  uint32_t pos = 0;
};
// Only the reading-aloud worker task uses these.
OpenFile openFiles[MAX_OPEN];
HalFile cards[FILE_COUNT];
uint8_t* cache = nullptr;
uint32_t cachedPage[PAGES];  // page number * FILE_COUNT + file, or NO_PAGE
bool mounted = false;

std::string pathOf(const int file) { return std::string(VOICE_DIR) + "/" + FILES[file].name; }

OpenFile* at(const int fd) {
  if (fd >= 0 && fd < MAX_OPEN && openFiles[fd].file >= 0) return &openFiles[fd];
  errno = EBADF;
  return nullptr;
}

const uint8_t* loadPage(const int file, const uint32_t page) {
  const uint32_t slot = (page * FILE_COUNT + file) % PAGES;
  const uint32_t id = page * FILE_COUNT + file;
  uint8_t* data = cache + slot * PAGE_BYTES;
  if (cachedPage[slot] == id) return data;
  cachedPage[slot] = NO_PAGE;
  const uint32_t offset = page * PAGE_BYTES;
  const int want = static_cast<int>(std::min(PAGE_BYTES, FILES[file].size - offset));
  if (!cards[file].seek(offset) || cards[file].read(data, want) != want) {
    LOG_ERR("TTS", "Cannot read %s at %u", FILES[file].name, static_cast<unsigned>(offset));
    return nullptr;
  }
  cachedPage[slot] = id;
  return data;
}

int vfsOpen(const char* path, const int flags, int) {
  while (*path == '/') ++path;
  if ((flags & O_ACCMODE) != O_RDONLY) {
    errno = EROFS;
    return -1;
  }
  for (int file = 0; file < FILE_COUNT; ++file) {
    if (strcmp(path, FILES[file].name) != 0) continue;
    if (!cards[file] && !Storage.openFileForRead("TTS", pathOf(file), cards[file])) break;
    for (int fd = 0; fd < MAX_OPEN; ++fd) {
      if (openFiles[fd].file >= 0) continue;
      openFiles[fd] = {file, 0};
      return fd;
    }
    errno = ENFILE;
    return -1;
  }
  errno = ENOENT;
  return -1;
}

ssize_t vfsRead(const int fd, void* dst, const size_t size) {
  OpenFile* f = at(fd);
  if (!f) return -1;
  auto* out = static_cast<uint8_t*>(dst);
  size_t done = 0;
  while (done < size && f->pos < FILES[f->file].size) {
    const uint8_t* page = loadPage(f->file, f->pos / PAGE_BYTES);
    if (!page) {
      errno = EIO;
      return -1;
    }
    const uint32_t in = f->pos % PAGE_BYTES;
    const size_t n = std::min<size_t>({size - done, PAGE_BYTES - in, FILES[f->file].size - f->pos});
    memcpy(out + done, page + in, n);
    done += n;
    f->pos += n;
  }
  return static_cast<ssize_t>(done);
}

off_t vfsLseek(const int fd, const off_t offset, const int whence) {
  OpenFile* f = at(fd);
  if (!f) return -1;
  const off_t size = static_cast<off_t>(FILES[f->file].size);
  const off_t to = offset + (whence == SEEK_CUR ? static_cast<off_t>(f->pos) : whence == SEEK_END ? size : 0);
  if (to < 0 || to > size) {
    errno = EINVAL;
    return -1;
  }
  f->pos = static_cast<uint32_t>(to);
  return to;
}

int vfsFstat(const int fd, struct stat* st) {
  const OpenFile* f = at(fd);
  if (!f) return -1;
  memset(st, 0, sizeof(*st));
  st->st_mode = S_IFREG | 0444;
  st->st_size = FILES[f->file].size;
  return 0;
}

int vfsClose(const int fd) {
  OpenFile* f = at(fd);
  if (!f) return -1;
  f->file = -1;
  return 0;
}
}  // namespace

bool voiceFilesPresent() {
  for (int file = 0; file < FILE_COUNT; ++file) {
    HalFile f;
    if (!Storage.exists(pathOf(file).c_str()) || !Storage.openFileForRead("TTS", pathOf(file), f) ||
        f.size() != FILES[file].size)
      return false;
  }
  return true;
}

bool voiceFilesMount() {
  if (!voiceFilesPresent()) return false;
  if (!cache) {
    cache = static_cast<uint8_t*>(heap_caps_malloc(PAGES * PAGE_BYTES, MALLOC_CAP_SPIRAM));
    if (!cache) return false;
    std::fill(std::begin(cachedPage), std::end(cachedPage), NO_PAGE);
  }
  if (mounted) return true;
  esp_vfs_t vfs = {};
  vfs.flags = ESP_VFS_FLAG_DEFAULT;
  vfs.open = vfsOpen;
  vfs.read = vfsRead;
  vfs.lseek = vfsLseek;
  vfs.fstat = vfsFstat;
  vfs.close = vfsClose;
  mounted = esp_vfs_register(VOICE_FS_BASE, &vfs, nullptr) == ESP_OK;
  if (!mounted) LOG_ERR("TTS", "Cannot mount the voice files");
  return mounted;
}

void voiceFilesRelease() {
  for (auto& card : cards) card = HalFile();
  heap_caps_free(cache);
  cache = nullptr;
}
#endif
