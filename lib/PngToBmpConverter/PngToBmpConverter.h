#pragma once

#include <HalStorage.h>

#include "../GfxRenderer/ImageToneProfile.h"

class Print;

class PngToBmpConverter {
  static bool pngFileToBmpStreamInternal(FsFile& pngFile, Print& bmpOut, int targetWidth, int targetHeight, bool oneBit,
                                         bool crop = true, bool adaptiveContain = false,
                                         ImageToneProfile toneProfile = ImageToneProfile::Legacy,
                                         MonoDither monoDither = MonoDither::Atkinson, bool gray8 = false);

 public:
  static bool pngFileToBmpStream(FsFile& pngFile, Print& bmpOut, bool crop = true,
                                 ImageToneProfile toneProfile = ImageToneProfile::Legacy);
  // The same picture as 8-bit grayscale, with the same size and crop
  static bool pngFileToGray8BmpStream(FsFile& pngFile, Print& bmpOut, bool crop = true);
  static bool pngFileTo1BitBmpStreamWithSize(FsFile& pngFile, Print& bmpOut, int targetMaxWidth, int targetMaxHeight,
                                             bool adaptiveContain = false,
                                             MonoDither monoDither = MonoDither::Atkinson);
  // Convert to an 8-bit grayscale BMP with the 1-bit thumbnail's size and crop
  static bool pngFileToGray8BmpStreamWithSize(FsFile& pngFile, Print& bmpOut, int targetMaxWidth, int targetMaxHeight,
                                              bool adaptiveContain = false);
};
