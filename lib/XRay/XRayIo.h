#pragma once

#include <cstddef>
#include <cstdint>

namespace xray {

// Byte access to the sidecar and its index, so this library needs no storage layer.
class Source {
 public:
  virtual ~Source() = default;
  // Bytes read; 0 at the end, negative on error.
  virtual int read(uint8_t* buffer, size_t length) = 0;
  virtual bool seek(uint32_t position) = 0;
};

class Sink {
 public:
  virtual ~Sink() = default;
  virtual bool write(const uint8_t* data, size_t length) = 0;
};

enum class Status : uint8_t { Ok, NotFound, WrongFormat, Malformed, IoError, LowMemory };

}  // namespace xray
