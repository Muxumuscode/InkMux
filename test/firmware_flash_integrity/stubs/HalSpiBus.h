#pragma once
// The flasher takes the bus lock so its flash reads take turns with the screen.
// A host test has neither, so the lock does nothing here.
class HalSpiBus {
 public:
  class Lock {
   public:
    Lock() {}
    ~Lock() {}
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
  };
};
