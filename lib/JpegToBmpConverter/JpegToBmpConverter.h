#pragma once

#include <HalStorage.h>

#include "../GfxRenderer/ImageToneProfile.h"

class Print;
struct JpegThumbnailTarget {
  Print& output;
  int width;
  int height;
};

class JpegToBmpConverter {
  static bool jpegFileToBmpStreamInternal(FsFile& jpegFile, Print& bmpOut, int targetWidth, int targetHeight,
                                          bool oneBit, bool crop = true, bool adaptiveContain = false,
                                          ImageToneProfile toneProfile = ImageToneProfile::Legacy,
                                          const JpegThumbnailTarget* second = nullptr,
                                          MonoDither monoDither = MonoDither::Atkinson, bool gray8 = false);

 public:
  static bool jpegFileToThumbnailPair(FsFile& jpegFile, const JpegThumbnailTarget& first,
                                      const JpegThumbnailTarget& second);
  static bool jpegFileToBmpStream(FsFile& jpegFile, Print& bmpOut, bool crop = true,
                                  ImageToneProfile toneProfile = ImageToneProfile::Legacy);
  // The same picture as 8-bit grayscale, with the same size and crop
  static bool jpegFileToGray8BmpStream(FsFile& jpegFile, Print& bmpOut, bool crop = true);
  // Convert with custom target size (for thumbnails)
  // Convert to 1-bit BMP (black and white only, no grays) for fast home screen rendering
  static bool jpegFileTo1BitBmpStreamWithSize(FsFile& jpegFile, Print& bmpOut, int targetMaxWidth, int targetMaxHeight,
                                              bool adaptiveContain = false,
                                              MonoDither monoDither = MonoDither::Atkinson);
  // Convert to an 8-bit grayscale BMP with the 1-bit thumbnail's size and crop
  static bool jpegFileToGray8BmpStreamWithSize(FsFile& jpegFile, Print& bmpOut, int targetMaxWidth, int targetMaxHeight,
                                               bool adaptiveContain = false);
};
