#include "DashboardTheme.h"

#include <Bitmap.h>
#include <Epub.h>
#include <FontCacheManager.h>
#include <FreeInkUIGfxRenderer.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalClock.h>
#include <HalGPIO.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Xtc.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <optional>
#include <string>
#include <vector>

#include "CrossPointSettings.h"
#include "RecentBooksStore.h"
#include "activities/reader/BookReadingStats.h"
#include "activities/reader/BookStatsTracking.h"
#include "activities/reader/GlobalReadingStats.h"
#include "activities/reader/ReadingPace.h"
#include "activities/reader/ReadingStatsUtils.h"
#include "components/BugoutIcon.h"
#include "components/GamepadIcon.h"
#include "components/MiniMuxFace.h"
#include "components/TouchRegistry.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "components/icons/afternoon.h"
#include "components/icons/book24.h"
#include "components/icons/evening.h"
#include "components/icons/morning.h"
#include "components/icons/night.h"
#include "components/icons/streak.h"
#include "components/themes/minimal/CalibratedThemeLayout.h"
#include "fontIds.h"

namespace {
constexpr int kContentInsetX4 = 20;
constexpr int kContentInsetX3 = 75;
constexpr int kTopInset = 20;
constexpr int kCoverCornerRadius = 8;
constexpr int kStatsColumnWidth = 105;
constexpr int kStatsColumnWidthWide = 120;
constexpr int kCoverStatsGap = 15;
constexpr int kPairInwardShiftX3 = 15;
#if FREEINK_DEVICE_EEGO_A4
constexpr int kExtraContentInset = 20;
#else
constexpr int kExtraContentInset = 0;
#endif
constexpr int kTitleTopGap = 28;
constexpr int kTitleChapterGap = 8;
constexpr int kBookTitleMaxLines = 2;
constexpr int kBookChapterMaxLines = 2;
constexpr int kFooterIconSize = 24;
constexpr int kFooterIconTextGap = 18;
constexpr int kFooterBottomGap = 57;
constexpr int kFooterPairGap = 12;
constexpr int kStatsRowCount = 7;
constexpr int kStatsRowCountX4 = 6;
constexpr int kStatsValueLabelGap = 1;

bool isWideScreen(const GfxRenderer& renderer) { return renderer.getScreenWidth() >= 560; }

namespace fui = freeink::ui;

int readerTypeTextWidth(const int footerWidth) {
  return std::max(1, footerWidth / 2 - kFooterPairGap - kFooterIconSize - kFooterIconTextGap);
}

fui::TextStyle readerTypeTextStyle() {
  fui::TextStyle style{};
  style.font = fui::GfxRendererTarget::FONT_SMALL;
  style.maxLines = 16;
  style.align = fui::TextAlign::Center;
  return style;
}

int readerTypeFooterHeight(const GfxRenderer& renderer, const int footerWidth) {
  fui::GfxRendererTarget target(renderer);
  target.setFont(fui::GfxRendererTarget::FONT_SMALL, UI_10_FONT_ID);
  const auto style = readerTypeTextStyle();
  const auto width = static_cast<int16_t>(readerTypeTextWidth(footerWidth));
  // Reserve the tallest possible translated label, independent of reading statistics.
  // Changing the dominant reading time must not move a retained cover bitmap.
  constexpr std::array labels{StrId::STR_STATS_NEW_READER, StrId::STR_STATS_MORNING_READER,
                              StrId::STR_STATS_AFTERNOON_READER, StrId::STR_STATS_EVENING_READER,
                              StrId::STR_STATS_NIGHT_READER};
  return std::accumulate(labels.begin(), labels.end(), kFooterIconSize, [&](int height, StrId id) {
    return std::max(
        height, static_cast<int>(fui::measureWrappedText(target, I18n::getInstance().get(id), style, width).height));
  });
}

struct DashboardLayout {
  Rect cover;
  Rect stats;
  Rect text;
  Rect footer;
};

// Narrows `content` to Dashboard's left/right text columns.
Rect insetHorizontally(const GfxRenderer& renderer, Rect content) {
  const auto edges = renderer.getViewableInsets().rotated(static_cast<unsigned>(renderer.getOrientation())).edges;
  const int inset = isWideScreen(renderer) ? kContentInsetX3 : kContentInsetX4;
  const int shift = (gpio.deviceIsX3() ? kPairInwardShiftX3 : 0) + kExtraContentInset;
  const int left = std::max(content.x, inset) + shift;
  const int right =
      std::min(content.x + content.width, renderer.getScreenWidth() - std::max<int>(inset, edges[1])) - shift;
  content.x = left;
  content.width = std::max(0, right - left);
  return content;
}

DashboardLayout layoutForContent(const GfxRenderer& renderer, Rect content,
                                 const int footerBottomGap = kFooterBottomGap) {
  content = insetHorizontally(renderer, content);
  const int right = content.x + content.width;
  const int topInset = std::min(kTopInset, content.height);
  content.y += topInset;
  content.height -= topInset;

  const int footerH = halClock.isAvailable() ? readerTypeFooterHeight(renderer, content.width)
                                             : renderer.getLineHeight(UI_12_FONT_ID) + kStatsValueLabelGap +
                                                   renderer.getLineHeight(UI_10_FONT_ID);
  const int bottom = content.y + content.height;
  const int footerCenter = std::max(content.y + footerH / 2, bottom - std::max(footerBottomGap, (footerH + 1) / 2));
  const Rect footer{content.x, footerCenter - footerH / 2, content.width, footerH};
  // Tracking can change while Home retains its cover buffer. Keep the artwork
  // geometry stable; disabling stats only hides the footer, not its reserved space.
  const int textBottom = footer.y - kTitleChapterGap;
  const int textH =
      (kBookTitleMaxLines + kBookChapterMaxLines) * renderer.getLineHeight(renderer.filenameFontId(UI_12_FONT_ID)) +
      kTitleTopGap + kTitleChapterGap;
  const int blockH = std::max(0, std::min(DashboardMetrics::homeCoverImageHeight, textBottom - content.y - textH));
  const int statsW = std::min(content.width, isWideScreen(renderer) ? kStatsColumnWidthWide : kStatsColumnWidth);
  const Rect coverArea{content.x, content.y, std::max(0, content.width - statsW - kCoverStatsGap), blockH};
  const Rect cover = CalibratedThemeLayout::fitCover(coverArea, DashboardMetrics::homeCoverImageWidth,
                                                     DashboardMetrics::homeCoverImageHeight, false);
  const int statsLeft = cover.x + cover.width + kCoverStatsGap;
  const Rect stats{statsLeft, content.y, std::max(0, right - statsLeft), blockH};
  const int textY = content.y + blockH + kTitleTopGap;
  return {cover, stats, Rect{content.x, textY, content.width, std::max(0, textBottom - textY)}, footer};
}

Rect fittedBitmapRect(const Bitmap& bitmap, const Rect& target) {
  if (bitmap.getWidth() <= 0 || bitmap.getHeight() <= 0 || target.width <= 0 || target.height <= 0) {
    return target;
  }

  const float widthScale = static_cast<float>(target.width) / static_cast<float>(bitmap.getWidth());
  const float heightScale = static_cast<float>(target.height) / static_cast<float>(bitmap.getHeight());
  const float scale = std::min(1.0f, std::min(widthScale, heightScale));
  const int drawnW = std::min(target.width, std::max(1, static_cast<int>(std::ceil(bitmap.getWidth() * scale))));
  const int drawnH = std::min(target.height, std::max(1, static_cast<int>(std::ceil(bitmap.getHeight() * scale))));
  return Rect{target.x + (target.width - drawnW) / 2, target.y + (target.height - drawnH) / 2, drawnW, drawnH};
}

std::string coverPathForRect(const RecentBook& book, const Rect& coverRect) {
  if (book.coverBmpPath.empty()) {
    return {};
  }
  if (FsHelpers::hasEpubExtension(book.path)) {
    const std::string adaptivePath = Epub(book.path, "/.crosspoint")
                                         .getAdaptiveThumbBmpPath(UITheme::coverThumbPixels(coverRect.width),
                                                                  UITheme::coverThumbPixels(coverRect.height));
    if (Storage.exists(adaptivePath.c_str())) {
      return adaptivePath;
    }
  }
  return UITheme::getCoverThumbPath(book.coverBmpPath, coverRect.width, coverRect.height, false);
}

void drawMissingBookCover(const GfxRenderer& renderer, const Rect& coverRect, const RecentBook& book) {
  renderer.fillRoundedRect(coverRect.x, coverRect.y, coverRect.width, coverRect.height, kCoverCornerRadius,
                           Color::White);
  renderer.drawRoundedRect(coverRect.x, coverRect.y, coverRect.width, coverRect.height, 1, kCoverCornerRadius, true);

  constexpr int iconSize = 32;
  drawLucideIcon(renderer, icon_book_open_32, coverRect.x + (coverRect.width - iconSize) / 2, coverRect.y + 36);

  constexpr int textPadding = 14;
  const int textW = coverRect.width - textPadding * 2;
  const char* title = book.title.empty() ? book.path.c_str() : book.title.c_str();
  const int lineH = renderer.getLineHeight(renderer.filenameFontId(UI_12_FONT_ID));
  const int maxLines = std::max(0, std::min(4, (coverRect.height - 88) / lineH));
  if (maxLines == 0) return;
  auto titleLines =
      renderer.wrappedText(renderer.filenameFontId(UI_12_FONT_ID), title, textW, maxLines, EpdFontFamily::BOLD);
  int textY = coverRect.y + std::max(80, (coverRect.height - static_cast<int>(titleLines.size()) * lineH) / 2);
  for (const auto& line : titleLines) {
    const int lineW = renderer.getTextWidth(renderer.filenameFontId(UI_12_FONT_ID), line.c_str(), EpdFontFamily::BOLD);
    renderer.drawText(renderer.filenameFontId(UI_12_FONT_ID), coverRect.x + (coverRect.width - lineW) / 2, textY,
                      line.c_str(), true, EpdFontFamily::BOLD);
    textY += lineH;
  }
}

void drawBookCover(const GfxRenderer& renderer, const Rect& coverRect, const RecentBook& book,
                   const Color backgroundColor) {
  bool hasCover = false;
  const std::string coverBmpPath = coverPathForRect(book, coverRect);
  if (!coverBmpPath.empty() && Storage.exists(coverBmpPath.c_str())) {
    FsFile file;
    if (Storage.openFileForRead("HOME", coverBmpPath, file)) {
      Bitmap bitmap(file);
      if (bitmap.parseHeaders() == BmpReaderError::Ok) {
        const Rect bitmapRect = fittedBitmapRect(bitmap, coverRect);
        renderer.fillRoundedRect(coverRect.x, coverRect.y, coverRect.width, coverRect.height, kCoverCornerRadius,
                                 backgroundColor);
        renderer.fillRoundedRect(bitmapRect.x, bitmapRect.y, bitmapRect.width, bitmapRect.height, kCoverCornerRadius,
                                 Color::White);
        renderer.drawBitmap(bitmap, bitmapRect.x, bitmapRect.y, bitmapRect.width, bitmapRect.height);
        renderer.maskRoundedRectOutsideCorners(bitmapRect.x, bitmapRect.y, bitmapRect.width, bitmapRect.height,
                                               kCoverCornerRadius, backgroundColor);
        renderer.drawRoundedRect(bitmapRect.x, bitmapRect.y, bitmapRect.width, bitmapRect.height, 1, kCoverCornerRadius,
                                 true);
        hasCover = true;
      }
      file.close();
    }
  }

  if (!hasCover) {
    drawMissingBookCover(renderer, coverRect, book);
  }
}

void drawRightAlignedText(const GfxRenderer& renderer, const int fontId, const Rect& bounds, const int y,
                          const char* text, const bool bold = false, const bool black = true) {
  const EpdFontFamily::Style style = bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
  const auto visible = renderer.truncatedText(fontId, text, bounds.width, style);
  const int width = renderer.getTextWidth(fontId, visible.c_str(), style);
  renderer.drawText(fontId, bounds.x + bounds.width - width, y, visible.c_str(), black, style);
}

void formatCompactDuration(const uint32_t seconds, char* buf, const size_t len) {
  if (seconds < 60) {
    snprintf(buf, len, "%s", tr(STR_STATS_LESS_THAN_MIN));
    return;
  }
  const uint32_t minutes = (seconds + 30u) / 60u;
  if (minutes < 60) {
    snprintf(buf, len, "%lu%s", static_cast<unsigned long>(minutes), tr(STR_STATS_MINUTE_SUFFIX));
    return;
  }
  const uint32_t hours = minutes / 60u;
  const uint32_t remainder = minutes % 60u;
  if (remainder == 0) {
    snprintf(buf, len, "%luh", static_cast<unsigned long>(hours));
  } else {
    snprintf(buf, len, "%luh %lu%s", static_cast<unsigned long>(hours), static_cast<unsigned long>(remainder),
             tr(STR_STATS_MINUTE_SUFFIX));
  }
}

bool fallbackEstimatedTimeLeft(const BookReadingStats& stats, const float progressPercent, uint32_t& seconds) {
  seconds = 0;
  if (progressPercent <= 0.0f || progressPercent >= 100.0f || stats.totalReadingSeconds < 120) {
    return false;
  }
  const float progress = progressPercent / 100.0f;
  const float estimate = (static_cast<float>(stats.totalReadingSeconds) * (1.0f - progress)) / progress;
  if (estimate <= 0.0f) {
    return false;
  }
  seconds = static_cast<uint32_t>(estimate + 0.5f);
  return seconds > 0;
}

bool estimatedTimeLeft(const BookReadingStats& stats, const float progressPercent, uint32_t& seconds) {
  if (stats.estimatedTimeLeftSeconds > 0) {
    seconds = stats.estimatedTimeLeftSeconds;
    return true;
  }
  return fallbackEstimatedTimeLeft(stats, progressPercent, seconds);
}

bool estimateFinishDateFromDailyPace(const BookReadingStats& stats, const ReadingStatsDateTime& today,
                                     const uint32_t estimatedReadingSeconds, ReadingStatsDate& outDate) {
  outDate = {};
  if (!today.isValid() || !stats.startDate.isValid() || estimatedReadingSeconds == 0 ||
      stats.totalReadingSeconds == 0) {
    return false;
  }

  const uint16_t elapsedDays = readingSpanDaysElapsed(stats.startDate, today.date);
  const uint16_t readingDays = std::max<uint16_t>(1, elapsedDays);
  const uint64_t estimatedCalendarSeconds =
      (static_cast<uint64_t>(estimatedReadingSeconds) * static_cast<uint64_t>(readingDays) * 86400ULL +
       static_cast<uint64_t>(stats.totalReadingSeconds) / 2ULL) /
      static_cast<uint64_t>(stats.totalReadingSeconds);
  if (estimatedCalendarSeconds == 0) {
    return false;
  }

  ReadingStatsDateTime estimatedFinish = today;
  addSecondsToReadingStatsDateTime(estimatedFinish,
                                   static_cast<uint32_t>(std::min<uint64_t>(estimatedCalendarSeconds, UINT32_MAX)));
  outDate = estimatedFinish.date;
  return outDate.isValid();
}

float pagesPerMinute(const uint32_t totalPagesTurned, const uint32_t totalReadingSeconds) {
  if (totalReadingSeconds <= 60) {
    return 0.0f;
  }
  return static_cast<float>(totalPagesTurned) * 60.0f / static_cast<float>(totalReadingSeconds);
}

const char* dayCountText(const uint16_t days) { return days == 1 ? tr(STR_STATS_DAY) : tr(STR_STATS_DAYS); }

int statsBlockHeight(const GfxRenderer& renderer) {
  const int valueLineH = renderer.getLineHeight(UI_12_FONT_ID);
  const int labelLineH = renderer.getLineHeight(SMALL_FONT_ID);
  return valueLineH + kStatsValueLabelGap + labelLineH;
}

int statsBlockTop(const Rect& coverRect, const int index, const int blockH, const int rowCount) {
  const int remainingH = std::max(0, coverRect.height - blockH * rowCount);
  const int gapCount = rowCount - 1;
  const int gap = gapCount > 0 ? remainingH / gapCount : 0;
  const int remainder = gapCount > 0 ? remainingH % gapCount : 0;
  return coverRect.y + index * (blockH + gap) + std::min(index, remainder);
}

void drawStatsRow(const GfxRenderer& renderer, const Rect& bounds, const int y, const char* value, const char* label,
                  const bool black = true) {
  if (y < bounds.y || y + statsBlockHeight(renderer) > bounds.y + bounds.height) return;
  const int valueLineH = renderer.getLineHeight(UI_12_FONT_ID);
  drawRightAlignedText(renderer, UI_12_FONT_ID, bounds, y, value, true, black);
  drawRightAlignedText(renderer, SMALL_FONT_ID, bounds, y + valueLineH + kStatsValueLabelGap, label, false, black);
}

void drawDashboardStats(const GfxRenderer& renderer, const Rect& coverRect, const BookReadingStats* stats,
                        const float progressPercent, const bool showStats, const bool black,
                        const std::optional<uint32_t> dashboardWpm = std::nullopt) {
  const int blockH = statsBlockHeight(renderer);
  const bool showRtcStats = halClock.isAvailable();
  const int rowCount = showRtcStats ? kStatsRowCount : kStatsRowCountX4;
  const BookReadingStats emptyStats{};
  const BookReadingStats& bookStats = stats != nullptr ? *stats : emptyStats;
  char value[40];
  char label[40];
  char startedDate[24];
  char finishDate[24];
  uint32_t estimatedSeconds = 0;
  const bool hasEstimate = estimatedTimeLeft(bookStats, progressPercent, estimatedSeconds);
  if (!showStats) {
    if (hasEstimate) {
      formatCompactDuration(estimatedSeconds, value, sizeof(value));
      drawStatsRow(renderer, coverRect, coverRect.y + coverRect.height / 2 - blockH, value, tr(STR_TIME_LEFT_SHORT),
                   black);
    }
    if (progressPercent >= 0.0f) {
      snprintf(value, sizeof(value), "%d%%", static_cast<int>(progressPercent + 0.5f));
      const int progressY = hasEstimate ? coverRect.y + coverRect.height / 2 + blockH : coverRect.y;
      drawStatsRow(renderer, coverRect, progressY, value, tr(STR_STATS_PROGRESS_LBL), black);
    }
    return;
  }
  ReadingStatsDateTime today;
  const bool hasToday = showRtcStats && getCurrentLocalReadingStatsDateTime(today);
  const ReadingStatsDate endDate = bookStats.isCompleted && bookStats.finishedDate.isValid()
                                       ? bookStats.finishedDate
                                       : (hasToday ? today.date : ReadingStatsDate{});
  const bool hasDaySpan = bookStats.startDate.isValid() && endDate.isValid();
  const uint16_t daysReading = hasDaySpan ? readingSpanDaysElapsed(bookStats.startDate, endDate) : 0;

  int rowIndex = 0;
  int rowY = statsBlockTop(coverRect, rowIndex, blockH, rowCount);
  BookReadingStats::formatDuration(bookStats.totalReadingSeconds, value, sizeof(value));
  drawStatsRow(renderer, coverRect, rowY, value, tr(STR_STATS_TIME_LBL), black);

  rowY = statsBlockTop(coverRect, ++rowIndex, blockH, rowCount);
  if (hasEstimate && !bookStats.isCompleted) {
    formatCompactDuration(estimatedSeconds, value, sizeof(value));
  } else {
    snprintf(value, sizeof(value), "-");
  }
  drawStatsRow(renderer, coverRect, rowY, value, tr(STR_TIME_LEFT_SHORT), black);

  rowY = statsBlockTop(coverRect, ++rowIndex, blockH, rowCount);
  if (progressPercent >= 0.0f) {
    snprintf(value, sizeof(value), "%d%%", static_cast<int>(progressPercent + 0.5f));
  } else {
    snprintf(value, sizeof(value), "-");
  }
  drawStatsRow(renderer, coverRect, rowY, value, tr(STR_STATS_PROGRESS_LBL), black);

  if (showRtcStats) {
    rowY = statsBlockTop(coverRect, ++rowIndex, blockH, rowCount);
    if (hasDaySpan) {
      const uint16_t dailyAverageDays = std::max<uint16_t>(1, daysReading);
      BookReadingStats::formatDuration(bookStats.totalReadingSeconds / dailyAverageDays, value, sizeof(value));
    } else {
      snprintf(value, sizeof(value), "-");
    }
    drawStatsRow(renderer, coverRect, rowY, value, tr(STR_STATS_DAILY_AVG_LBL), black);
  }

  rowY = statsBlockTop(coverRect, ++rowIndex, blockH, rowCount);
  if (dashboardWpm) {
    if (*dashboardWpm > 0) {
      snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(*dashboardWpm));
    } else {
      snprintf(value, sizeof(value), "-");
    }
    drawStatsRow(renderer, coverRect, rowY, value, tr(STR_STATS_EST_WPM), black);
  } else {
    snprintf(value, sizeof(value), "%.2f", pagesPerMinute(bookStats.totalPagesTurned, bookStats.totalReadingSeconds));
    drawStatsRow(renderer, coverRect, rowY, value, tr(STR_STATS_PAGES_PER_MIN), black);
  }

  if (!showRtcStats) {
    rowY = statsBlockTop(coverRect, ++rowIndex, blockH, rowCount);
    snprintf(value, sizeof(value), "%u", static_cast<unsigned>(bookStats.sessionCount));
    drawStatsRow(renderer, coverRect, rowY, value, tr(STR_STATS_SESSIONS_LBL), black);

    rowY = statsBlockTop(coverRect, ++rowIndex, blockH, rowCount);
    const uint32_t avgSeconds = bookStats.sessionCount > 0 ? bookStats.totalReadingSeconds / bookStats.sessionCount : 0;
    BookReadingStats::formatDuration(avgSeconds, value, sizeof(value));
    drawStatsRow(renderer, coverRect, rowY, value, tr(STR_STATS_AVG_SESSION_LBL), black);
    return;
  }

  rowY = statsBlockTop(coverRect, ++rowIndex, blockH, rowCount);
  if (hasDaySpan) {
    snprintf(value, sizeof(value), "%u %s", static_cast<unsigned>(daysReading), dayCountText(daysReading));
  } else {
    snprintf(value, sizeof(value), "-");
  }
  formatReadingStatsShortDate(bookStats.startDate, startedDate, sizeof(startedDate));
  snprintf(label, sizeof(label), "%s %s", tr(STR_STATS_STARTED), startedDate);
  drawStatsRow(renderer, coverRect, rowY, value, label, black);

  rowY = statsBlockTop(coverRect, ++rowIndex, blockH, rowCount);
  ReadingStatsDate finishDisplayDate;
  if (bookStats.isCompleted) {
    finishDisplayDate = bookStats.finishedDate;
  } else if (hasToday && hasEstimate) {
    if (!estimateFinishDateFromDailyPace(bookStats, today, estimatedSeconds, finishDisplayDate)) {
      ReadingStatsDateTime estimatedFinish = today;
      addSecondsToReadingStatsDateTime(estimatedFinish, estimatedSeconds);
      finishDisplayDate = estimatedFinish.date;
    }
  }
  formatReadingStatsShortDate(finishDisplayDate, finishDate, sizeof(finishDate));
  drawStatsRow(renderer, coverRect, rowY, finishDate,
               bookStats.isCompleted ? tr(STR_STATS_FINISHED_DATE) : tr(STR_STATS_EST_FINISH_DATE), black);
}

bool showBookStatsForPath(const std::string& path) {
  if (!SETTINGS.shouldTrackReadingStats()) return false;
  if (FsHelpers::hasEpubExtension(path))
    return BookStatsTracking::isBookEnabled(Epub::cachePathForFilePath(path, "/.crosspoint"));
  if (FsHelpers::hasXtcExtension(path))
    return BookStatsTracking::isBookEnabled(Xtc(path, "/.crosspoint").getCachePath());
  return false;
}

bool dominantReaderTypeBucket(const GlobalReadingStats& globalStats, ReadingTimeBucket& bucketOut) {
  const auto& values = globalStats.timeOfDaySeconds;
  const uint32_t totalSeconds = std::accumulate(values.begin(), values.end(), 0u);
  if (totalSeconds == 0) {
    return false;
  }

  const size_t dominantIndex =
      static_cast<size_t>(std::distance(values.begin(), std::max_element(values.begin(), values.end())));
  bucketOut = static_cast<ReadingTimeBucket>(dominantIndex);
  return true;
}

const char* readerTypeLabel(const GlobalReadingStats* globalStats) {
  if (globalStats == nullptr) {
    return tr(STR_STATS_NEW_READER);
  }

  ReadingTimeBucket bucket = ReadingTimeBucket::Night;
  if (!dominantReaderTypeBucket(*globalStats, bucket)) {
    return tr(STR_STATS_NEW_READER);
  }

  switch (bucket) {
    case ReadingTimeBucket::Morning:
      return tr(STR_STATS_MORNING_READER);
    case ReadingTimeBucket::Afternoon:
      return tr(STR_STATS_AFTERNOON_READER);
    case ReadingTimeBucket::Evening:
      return tr(STR_STATS_EVENING_READER);
    case ReadingTimeBucket::Night:
    default:
      return tr(STR_STATS_NIGHT_READER);
  }
}

const uint8_t* readerTypeIcon(const GlobalReadingStats* globalStats) {
  if (globalStats == nullptr) {
    return Book24Icon;
  }

  ReadingTimeBucket bucket = ReadingTimeBucket::Night;
  if (!dominantReaderTypeBucket(*globalStats, bucket)) {
    return Book24Icon;
  }

  switch (bucket) {
    case ReadingTimeBucket::Morning:
      return MorningReaderIcon;
    case ReadingTimeBucket::Afternoon:
      return AfternoonReaderIcon;
    case ReadingTimeBucket::Evening:
      return EveningReaderIcon;
    case ReadingTimeBucket::Night:
    default:
      return NightReaderIcon;
  }
}

void formatStreakStat(const GlobalReadingStats* globalStats, char* buf, const size_t len) {
  if (len == 0) {
    return;
  }
  if (globalStats == nullptr) {
    snprintf(buf, len, "%s", tr(STR_STATS_NO_STREAK));
    return;
  }

  ReadingStatsDateTime today;
  const uint16_t streak =
      getCurrentLocalReadingStatsDateTime(today) ? globalStats->currentReadingStreak(&today.date) : 0;
  if (streak == 0) {
    snprintf(buf, len, "%s", tr(STR_STATS_NO_STREAK));
    return;
  }
  snprintf(buf, len, tr(STR_STATS_DAY_STREAK_FORMAT), static_cast<unsigned>(streak));
}

void drawIconLabel(const GfxRenderer& renderer, const uint8_t* icon, const int iconX, const int centerY,
                   const char* label, const int maxTextW, const bool inverted = false) {
  const std::string visibleLabel = renderer.truncatedText(UI_10_FONT_ID, label, maxTextW);
  const int lineH = renderer.getLineHeight(UI_10_FONT_ID);
  if (inverted) {
    renderer.drawIconInverted(icon, iconX, centerY - kFooterIconSize / 2, kFooterIconSize, kFooterIconSize);
  } else {
    renderer.drawIcon(icon, iconX, centerY - kFooterIconSize / 2, kFooterIconSize, kFooterIconSize);
  }
  renderer.drawText(UI_10_FONT_ID, iconX + kFooterIconSize + kFooterIconTextGap, centerY - lineH / 2,
                    visibleLabel.c_str(), !inverted);
}

void drawRightAlignedIconLabel(const GfxRenderer& renderer, const uint8_t* icon, const int rightX, const int centerY,
                               const char* label, const int maxTextW, const bool inverted = false) {
  fui::GfxRendererTarget target(renderer);
  target.setFont(fui::GfxRendererTarget::FONT_SMALL, UI_10_FONT_ID);
  const auto style = readerTypeTextStyle();
  const auto textWidth = static_cast<int16_t>(maxTextW);
  const auto measured = fui::measureWrappedText(target, label, style, textWidth);
  const int textX = rightX - measured.width;
  const int iconX = textX - kFooterIconTextGap - kFooterIconSize;
  if (inverted) {
    renderer.drawIconInverted(icon, iconX, centerY - kFooterIconSize / 2, kFooterIconSize, kFooterIconSize);
  } else {
    renderer.drawIcon(icon, iconX, centerY - kFooterIconSize / 2, kFooterIconSize, kFooterIconSize);
  }
  // Wrap at the available width, then center each line within the measured text
  // block. Do not rewrap at the narrower measured width.
  const auto top = static_cast<int16_t>(centerY - measured.height / 2);
  fui::layoutText(target, fui::Rect{0, top, textWidth, measured.height}, label, style,
                  [&](const char* line, fui::Rect run) {
                    renderer.drawText(UI_10_FONT_ID, textX + (measured.width - run.width) / 2, run.y, line, !inverted);
                  });
}

void drawLeftAnchoredFooterStat(const GfxRenderer& renderer, const int labelX, const int centerY, const int maxTextW,
                                const char* value, const char* label, const bool inverted = false) {
  const int valueLineH = renderer.getLineHeight(UI_12_FONT_ID);
  const int labelLineH = renderer.getLineHeight(UI_10_FONT_ID);
  const int totalH = valueLineH + kStatsValueLabelGap + labelLineH;
  const auto visibleValue = renderer.truncatedText(UI_12_FONT_ID, value, maxTextW, EpdFontFamily::BOLD);
  const int valueW = renderer.getTextWidth(UI_12_FONT_ID, visibleValue.c_str(), EpdFontFamily::BOLD);
  const std::string visibleLabel = renderer.truncatedText(UI_10_FONT_ID, label, maxTextW);
  const int labelW = renderer.getTextWidth(UI_10_FONT_ID, visibleLabel.c_str());
  const int topY = centerY - totalH / 2;
  const int blockW = std::max(labelW, valueW);
  renderer.drawText(UI_12_FONT_ID, labelX + (blockW - valueW) / 2, topY, visibleValue.c_str(), !inverted,
                    EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, labelX + (blockW - labelW) / 2, topY + valueLineH + kStatsValueLabelGap,
                    visibleLabel.c_str(), !inverted);
}

void drawRightAnchoredFooterStat(const GfxRenderer& renderer, const int labelRightX, const int centerY,
                                 const int maxTextW, const char* value, const char* label,
                                 const bool inverted = false) {
  const int valueLineH = renderer.getLineHeight(UI_12_FONT_ID);
  const int labelLineH = renderer.getLineHeight(UI_10_FONT_ID);
  const int totalH = valueLineH + kStatsValueLabelGap + labelLineH;
  const auto visibleValue = renderer.truncatedText(UI_12_FONT_ID, value, maxTextW, EpdFontFamily::BOLD);
  const int valueW = renderer.getTextWidth(UI_12_FONT_ID, visibleValue.c_str(), EpdFontFamily::BOLD);
  const std::string visibleLabel = renderer.truncatedText(UI_10_FONT_ID, label, maxTextW);
  const int labelW = renderer.getTextWidth(UI_10_FONT_ID, visibleLabel.c_str());
  const int labelX = labelRightX - std::max(labelW, valueW);
  const int topY = centerY - totalH / 2;
  const int blockW = std::max(labelW, valueW);
  renderer.drawText(UI_12_FONT_ID, labelX + (blockW - valueW) / 2, topY, visibleValue.c_str(), !inverted,
                    EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, labelX + (blockW - labelW) / 2, topY + valueLineH + kStatsValueLabelGap,
                    visibleLabel.c_str(), !inverted);
}

void drawFooterStats(const GfxRenderer& renderer, const Rect& footer, const GlobalReadingStats* globalStats,
                     const bool inverted = false) {
  const int centerY = footer.y + footer.height / 2;
  const int halfW = footer.width / 2;

  if (!halClock.isAvailable()) {
    char totalTime[40];
    char booksRead[16];
    const uint32_t totalReadingSeconds = globalStats != nullptr ? globalStats->totalReadingSeconds : 0;
    const uint32_t completedBooks = globalStats != nullptr ? globalStats->completedBooks : 0;
    BookReadingStats::formatDuration(totalReadingSeconds, totalTime, sizeof(totalTime));
    snprintf(booksRead, sizeof(booksRead), "%lu", static_cast<unsigned long>(completedBooks));

    const int maxTextW = std::max(1, halfW - kFooterPairGap);
    drawLeftAnchoredFooterStat(renderer, footer.x, centerY, maxTextW, totalTime,
                               tr(STR_STATS_TOTAL_READING_TIME_LBL_SHORT), inverted);
    const int rightX = footer.x + footer.width;
    drawRightAnchoredFooterStat(renderer, rightX, centerY, maxTextW, booksRead, tr(STR_STATS_COMPLETED_LBL), inverted);
    return;
  }

  char streakBuf[48];
  formatStreakStat(globalStats, streakBuf, sizeof(streakBuf));

  const int leftTextW = halfW - kFooterPairGap - kFooterIconSize - kFooterIconTextGap;
  drawIconLabel(renderer, StreakIcon, footer.x, centerY, streakBuf, leftTextW, inverted);

  const char* readerLabel = readerTypeLabel(globalStats);
  const int rightX = footer.x + footer.width;
  const int maxReaderTextW = readerTypeTextWidth(footer.width);
  drawRightAlignedIconLabel(renderer, readerTypeIcon(globalStats), rightX, centerY, readerLabel, maxReaderTextW,
                            inverted);
}

// Recent reading pace beside the title on Home: the same pace time left uses, as pages/min, with
// an arrow when it differs from the book's lifetime average by more than 10%.
struct PaceReadout {
  char text[32] = {};
  int arrow = 0;  // +1 faster than the book's average, -1 slower, 0 about the same
  bool valid = false;
};

PaceReadout recentPaceReadout(const BookReadingStats* stats) {
  PaceReadout readout;
  if (stats == nullptr || stats->paceSampleCount < ReadingPace::kWarmupSamples) return readout;
  const uint32_t paceMillis = stats->averageForwardPageMillis();
  if (paceMillis == 0) return readout;
  const float recent = 60000.0f / static_cast<float>(paceMillis);
  snprintf(readout.text, sizeof(readout.text), "%.2f %s", recent, tr(STR_STATS_PAGES_PER_MIN));
  const float lifetime = pagesPerMinute(stats->totalPagesTurned, stats->totalReadingSeconds);
  if (lifetime > 0.0f && std::fabs(recent - lifetime) > lifetime * 0.10f) readout.arrow = recent > lifetime ? 1 : -1;
  readout.valid = true;
  return readout;
}

constexpr int kPaceArrowSize = 8;
constexpr int kPaceArrowGap = 4;
constexpr int kPaceTitleGap = 16;

// Draws the readout right-aligned in a line of height lineH starting at y, only when it fits
// beside the title line. A title that needs the room keeps it.
void drawPaceReadout(const GfxRenderer& renderer, const Rect& text, const int y, const int lineH, const int titleW,
                     const PaceReadout& pace, const bool black) {
  const int textW = renderer.getTextWidth(SMALL_FONT_ID, pace.text);
  const int arrowW = pace.arrow != 0 ? kPaceArrowGap + kPaceArrowSize : 0;
  const int readoutW = textW + arrowW;
  if (titleW + kPaceTitleGap + readoutW > text.width) return;
  const int right = text.x + text.width;
  const int smallH = renderer.getLineHeight(SMALL_FONT_ID);
  renderer.drawText(SMALL_FONT_ID, right - readoutW, y + (lineH - smallH) / 2, pace.text, black);
  if (pace.arrow != 0) {
    const int ax = right - kPaceArrowSize;
    const int midY = y + lineH / 2;
    const int top = midY - kPaceArrowSize / 2;
    const int bottom = top + kPaceArrowSize;
    // Up: point at the top. Down: point at the bottom.
    const int xs[3] = {ax, ax + kPaceArrowSize, ax + kPaceArrowSize / 2};
    const int ys[3] = {pace.arrow > 0 ? bottom : top, pace.arrow > 0 ? bottom : top, pace.arrow > 0 ? top : bottom};
    renderer.fillPolygon(xs, ys, 3, black);
  }
}

// Returns the y just below the last drawn line, so callers can lay out below it.
int drawBookText(const GfxRenderer& renderer, const Rect& text, const RecentBook& book, const char* currentChapterTitle,
                 const bool black = true, const PaceReadout* pace = nullptr) {
  const int textW = text.width;
  const char* title = book.title.empty() ? book.path.c_str() : book.title.c_str();
  auto titleLines = renderer.wrappedText(renderer.filenameFontId(UI_12_FONT_ID), title, textW, kBookTitleMaxLines,
                                         EpdFontFamily::BOLD);
  int textY = text.y;
  const int titleLineH = renderer.getLineHeight(renderer.filenameFontId(UI_12_FONT_ID));
  if (pace != nullptr && pace->valid && titleLines.size() == 1) {
    const int titleW =
        renderer.getTextWidth(renderer.filenameFontId(UI_12_FONT_ID), titleLines[0].c_str(), EpdFontFamily::BOLD);
    drawPaceReadout(renderer, text, text.y, titleLineH, titleW, *pace, black);
  }
  for (const auto& line : titleLines) {
    if (textY + titleLineH > text.y + text.height) break;
    renderer.drawText(renderer.filenameFontId(UI_12_FONT_ID), text.x, textY, line.c_str(), black, EpdFontFamily::BOLD);
    textY += titleLineH;
  }

  const char* subtitle =
      (currentChapterTitle != nullptr && currentChapterTitle[0] != '\0') ? currentChapterTitle : book.author.c_str();
  if (subtitle != nullptr && subtitle[0] != '\0') {
    auto subtitleLines =
        renderer.wrappedText(renderer.filenameFontId(UI_12_FONT_ID), subtitle, textW, kBookChapterMaxLines);
    int subtitleY = textY + kTitleChapterGap;
    for (const auto& line : subtitleLines) {
      if (subtitleY + titleLineH > text.y + text.height) break;
      renderer.drawText(renderer.filenameFontId(UI_12_FONT_ID), text.x, subtitleY, line.c_str(), black);
      subtitleY += titleLineH;
    }
    textY = subtitleY;
  }
  return textY;
}

// ---------------------------------------------------------------------------
// Tall-screen extras: one row of lifetime totals.
//
// Screens taller than the X3/X4 (e.g. LilyGo T5 S3, 540x960) leave a band in
// the text rect below the book title/chapter. Fill it from data already loaded
// for Home (GlobalReadingStats), so this adds no SD reads. X3/X4 never reach
// the height threshold, so their layout is unchanged. The row is skipped when
// a long title/chapter leaves too little room.
// ---------------------------------------------------------------------------
constexpr int kExtrasMinScreenHeight = 801;
constexpr int kExtrasTopGap = 20;
constexpr int kExtrasBottomGap = 16;  // Extra clearance above the footer.
constexpr int kTotalsCount = 4;
constexpr int kTotalsLabelPadding = 4;

// Labels use the stats column's SMALL font: the wider UI_10 footer font
// truncates "Reading Time" / "Longest Streak" in a ~126 px column.
int totalsRowHeight(const GfxRenderer& renderer) {
  return renderer.getLineHeight(UI_12_FONT_ID) + kStatsValueLabelGap + renderer.getLineHeight(SMALL_FONT_ID);
}

void drawCenteredStat(const GfxRenderer& renderer, const int centerX, const int topY, const int maxW, const char* value,
                      const char* label, const bool black) {
  const int valueW = renderer.getTextWidth(UI_12_FONT_ID, value, EpdFontFamily::BOLD);
  renderer.drawText(UI_12_FONT_ID, centerX - valueW / 2, topY, value, black, EpdFontFamily::BOLD);
  const std::string visibleLabel = renderer.truncatedText(SMALL_FONT_ID, label, maxW);
  const int labelW = renderer.getTextWidth(SMALL_FONT_ID, visibleLabel.c_str());
  renderer.drawText(SMALL_FONT_ID, centerX - labelW / 2,
                    topY + renderer.getLineHeight(UI_12_FONT_ID) + kStatsValueLabelGap, visibleLabel.c_str(), black);
}

// Lays the four totals out side by side in equal columns.
void drawLifetimeTotals(const GfxRenderer& renderer, const int x, const int width, const int topY,
                        const GlobalReadingStats& stats, const bool black) {
  char booksRead[16];
  char readingTime[24];
  char pagesTurned[16];
  char longestStreak[16];
  snprintf(booksRead, sizeof(booksRead), "%lu", static_cast<unsigned long>(stats.completedBooks));
  formatCompactReadingDuration(stats.totalReadingSeconds, readingTime, sizeof(readingTime));
  snprintf(pagesTurned, sizeof(pagesTurned), "%lu", static_cast<unsigned long>(stats.totalPagesTurned));
  snprintf(longestStreak, sizeof(longestStreak), "%u", static_cast<unsigned>(stats.displayLongestReadingStreak()));

  const char* values[kTotalsCount] = {booksRead, readingTime, pagesTurned, longestStreak};
  const char* labels[kTotalsCount] = {tr(STR_STATS_COMPLETED_LBL), tr(STR_STATS_TOTAL_READING_TIME_LBL_SHORT),
                                      tr(STR_STATS_PAGES_LBL), tr(STR_STATS_LONGEST_STREAK_LBL)};
  const int columnW = width / kTotalsCount;
  const int maxLabelW = std::max(1, columnW - kTotalsLabelPadding);
  for (int i = 0; i < kTotalsCount; ++i) {
    drawCenteredStat(renderer, x + columnW * i + columnW / 2, topY, maxLabelW, values[i], labels[i], black);
  }
}

// `text` is the layout's text rect (title/chapter area that runs down to the
// footer); `textBottomY` is where drawBookText actually stopped.
void drawTallScreenExtras(const GfxRenderer& renderer, const Rect& text, const int textBottomY,
                          const GlobalReadingStats* globalStats, const bool black) {
  if (globalStats == nullptr || renderer.getScreenHeight() < kExtrasMinScreenHeight) {
    return;
  }
  const int x = text.x;
  const int width = text.width;
  const int y = textBottomY + kExtrasTopGap;
  const int bandBottom = text.y + text.height - kExtrasBottomGap;
  const int bandH = bandBottom - y;
  const int rowH = totalsRowHeight(renderer);
  if (bandH >= rowH) {
    drawLifetimeTotals(renderer, x, width, y + (bandH - rowH) / 2, *globalStats, black);
  }
}

// ---------------------------------------------------------------------------
// Home dock (DashboardTheme::hasHomeDock() only): a row of shortcut icons
// anchored to the bottom of the safe area, with a hairline above it. Home's
// content (cover, text, footer) is laid out in the space above it.
// ---------------------------------------------------------------------------
constexpr int kDockIconSize = 32;  // LyraTheme::iconForName() has these at 32 px.
constexpr int kDockIconPad = 14;   // Tile height = 60, matching the Carousel strip.
constexpr int kDockTileH = kDockIconPad + kDockIconSize + kDockIconPad;
constexpr int kDockBottomGap = 10;
constexpr int kDockTopGap = 8;            // Between Home content and the hairline.
constexpr int kDockFooterBottomGap = 22;  // Footer centre above the content bottom.
constexpr int kDockHighlightPad = 8;
constexpr int kDockCornerRadius = 6;

Rect homeDockRect(const GfxRenderer& renderer) {
  const auto safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const Rect columns = insetHorizontally(renderer, safe);
  return Rect{columns.x, safe.y + safe.height - kDockBottomGap - kDockTileH, columns.width, kDockTileH};
}

// Home's content rect for the requested tile, ending above the dock when shown.
Rect homeContentRect(const GfxRenderer& renderer, const Rect& requested) {
  Rect content = CalibratedThemeLayout::content(renderer, requested, true);
  if (DashboardTheme::hasHomeDock()) {
    const int dockTop = homeDockRect(renderer).y - kDockTopGap;
    content.height = std::max(0, std::min(content.height, dockTop - content.y));
  }
  return content;
}

DashboardLayout homeLayout(const GfxRenderer& renderer, const Rect& requested) {
  return layoutForContent(renderer, homeContentRect(renderer, requested),
                          DashboardTheme::hasHomeDock() ? kDockFooterBottomGap : kFooterBottomGap);
}

// The bookmark ribbon has no 32 px bitmap; draw it the way the Carousel strip does.
void drawDockBookmarkIcon(const GfxRenderer& renderer, const int x, const int y, const bool black) {
  constexpr int ribbonWidth = 16;
  constexpr int ribbonHeight = 22;
  constexpr int notchSize = 6;
  const int iconX = x + (kDockIconSize - ribbonWidth) / 2;
  const int iconY = y + 4;
  const int centerX = iconX + ribbonWidth / 2;
  const int polyX[5] = {iconX, iconX + ribbonWidth, iconX + ribbonWidth, centerX, iconX};
  const int polyY[5] = {iconY, iconY, iconY + ribbonHeight, iconY + ribbonHeight - notchSize, iconY + ribbonHeight};
  renderer.fillPolygon(polyX, polyY, 5, black);
}

// ---------------------------------------------------------------------------
// Home stats band (list-style themes on tall screens): the space the menu
// leaves under its last row. Row 1 is the lifetime totals; row 2, when it fits
// and the clock is trusted, is a 4-week reading calendar with the streak.
// ---------------------------------------------------------------------------
constexpr int kBandTopPad = 10;  // Between the hairline and the first row.
constexpr int kBandRowGap = 14;
constexpr int kBandHistoryDays = 28;
constexpr int kBandCell = 12;
constexpr int kBandCellGap = 4;
constexpr int kBandLabelGap = 5;

int historyRowHeight(const GfxRenderer& renderer) {
  return renderer.getLineHeight(SMALL_FONT_ID) + kBandLabelGap + kBandCell;
}

// Bit k of the history is the day k days before the anchor (see ReadingStatsUtils).
bool readOnDay(const GlobalReadingStats& stats, const uint32_t dayIndex) {
  if (stats.readingHistoryAnchorDay == 0 || dayIndex > stats.readingHistoryAnchorDay) return false;
  const uint32_t age = stats.readingHistoryAnchorDay - dayIndex;
  if (age >= READING_HISTORY_DAYS) return false;
  return (stats.readingHistoryBits[age / 8] & static_cast<uint8_t>(1u << (age % 8))) != 0;
}

void drawReadingHistoryRow(const GfxRenderer& renderer, const Rect& row, const GlobalReadingStats& stats,
                           const ReadingStatsDate& today) {
  char streakBuf[32];
  const uint16_t streak = stats.currentReadingStreak(&today);
  if (streak > 0) {
    snprintf(streakBuf, sizeof(streakBuf), tr(STR_STATS_DAY_STREAK_FORMAT), static_cast<unsigned>(streak));
  } else {
    snprintf(streakBuf, sizeof(streakBuf), "%s", tr(STR_STATS_NO_STREAK));
  }
  const int gridW = kBandHistoryDays * kBandCell + (kBandHistoryDays - 1) * kBandCellGap;
  const int gridX = row.x + std::max(0, (row.width - gridW) / 2);
  // Label line spans the grid: "Last 4 weeks" left, the streak right.
  renderer.drawText(SMALL_FONT_ID, gridX, row.y, tr(STR_HOME_LAST_4_WEEKS));
  const int streakW = renderer.getTextWidth(SMALL_FONT_ID, streakBuf, EpdFontFamily::BOLD);
  renderer.drawText(SMALL_FONT_ID, gridX + gridW - streakW, row.y, streakBuf, true, EpdFontFamily::BOLD);

  // Oldest day on the left, today on the right: filled = read that day,
  // outlined = not, today gets a double outline so it reads as "now".
  const uint32_t todayIndex = readingStatsDayIndex(today);
  const int cellY = row.y + renderer.getLineHeight(SMALL_FONT_ID) + kBandLabelGap;
  for (int i = 0; i < kBandHistoryDays; ++i) {
    const uint32_t dayIndex = todayIndex - static_cast<uint32_t>(kBandHistoryDays - 1 - i);
    const int cellX = gridX + i * (kBandCell + kBandCellGap);
    if (readOnDay(stats, dayIndex)) {
      renderer.fillRect(cellX, cellY, kBandCell, kBandCell, true);
    } else {
      renderer.drawRect(cellX, cellY, kBandCell, kBandCell, true);
    }
    if (i == kBandHistoryDays - 1) {
      renderer.drawRect(cellX - 2, cellY - 2, kBandCell + 4, kBandCell + 4, true);
    }
  }
}
}  // namespace

int DashboardTheme::homeStatsBandMinHeight(const GfxRenderer& renderer) {
  return kBandTopPad + totalsRowHeight(renderer);
}

int DashboardTheme::homeStatsBandFullHeight(const GfxRenderer& renderer) {
  return homeStatsBandMinHeight(renderer) + kBandRowGap + historyRowHeight(renderer);
}

void DashboardTheme::drawHomeStatsBand(const GfxRenderer& renderer, const Rect& band, const GlobalReadingStats& stats) {
  if (band.height < homeStatsBandMinHeight(renderer)) return;
  constexpr int kSidePad = 16;
  const Rect inner{band.x + kSidePad, band.y, std::max(0, band.width - 2 * kSidePad), band.height};
  renderer.drawLine(inner.x, band.y, inner.x + inner.width - 1, band.y, true);

  ReadingStatsDateTime now;
  const int totalsH = totalsRowHeight(renderer);
  const int historyH = historyRowHeight(renderer);
  const bool showHistory =
      getCurrentLocalReadingStatsDateTime(now) && band.height >= kBandTopPad + totalsH + kBandRowGap + historyH;
  const int contentH = totalsH + (showHistory ? kBandRowGap + historyH : 0);
  // Centre the rows in the band below the hairline.
  const int top = band.y + kBandTopPad + std::max(0, (band.height - kBandTopPad - contentH) / 2);
  drawLifetimeTotals(renderer, inner.x, inner.width, top, stats, true);
  if (showHistory) {
    drawReadingHistoryRow(renderer, Rect{inner.x, top + totalsH + kBandRowGap, inner.width, historyH}, stats, now.date);
  }
}

void DashboardTheme::drawHomeDock(const GfxRenderer& renderer, const UIIcon* icons, const int count,
                                  const int pressedIndex) {
  if (icons == nullptr || count <= 0) return;
  const Rect dock = homeDockRect(renderer);
  const int tileW = dock.width / count;
  if (tileW <= 0) return;

  renderer.drawLine(dock.x, dock.y, dock.x + dock.width - 1, dock.y, true);
  for (int i = 0; i < count; ++i) {
    const int tileX = dock.x + i * tileW;
    const int iconX = tileX + (tileW - kDockIconSize) / 2;
    const int iconY = dock.y + kDockIconPad;
    const bool pressed = (i == pressedIndex);
    if (pressed) {
      const int size = kDockIconSize + 2 * kDockHighlightPad;
      renderer.fillRoundedRect(iconX - kDockHighlightPad, iconY - kDockHighlightPad, size, size, kDockCornerRadius,
                               Color::Black);
    }
    if (icons[i] == UIIcon::BookmarkIcon) {
      drawDockBookmarkIcon(renderer, iconX, iconY, !pressed);
    } else if (icons[i] == UIIcon::Games) {
      drawGamepadIcon(renderer, iconX, iconY, kDockIconSize, !pressed);
    } else if (icons[i] == UIIcon::MiniMux) {
      drawMiniMuxIcon(renderer, iconX, iconY, kDockIconSize, !pressed);
    } else if (icons[i] == UIIcon::Bugout) {
      drawBugoutIcon(renderer, iconX, iconY, kDockIconSize, !pressed);
    } else if (const freeink::Icon* bitmap = iconForName(icons[i], kDockIconSize)) {
      drawLucideIcon(renderer, *bitmap, iconX, iconY, !pressed);
    }
    // The whole tile is the touch target, not just the 32 px icon.
    TouchRegistry::getInstance().add(Rect{tileX, dock.y, tileW, dock.height + kDockBottomGap}, i, TouchRegistry::Item);
  }
}

namespace {
// The strip is 60 px (480x800 images stay flush at 540x900). One line of text in
// the largest built-in face that fits above the bar: Lexend Deca 16 where it fits,
// falling back to 14, then the UI font.
constexpr int kSleepStripSidePadding = 12;
constexpr int kSleepStripBarHeight = 6;
// The T5 panel is recessed: its last few rows sit in the bezel's shadow, so
// the bar is lifted clear of the bottom edge.
constexpr int kSleepStripBarLift = 6;
constexpr int kSleepStripItemGap = 16;   // between items in the right-hand group
constexpr int kSleepStripTitleGap = 20;  // minimum space between the title and the group
constexpr int kSleepStripIconGap = 4;    // flame icon to its number
constexpr int kSleepStripIconSize = 24;

int pickSleepStripFont(const GfxRenderer& renderer, const int textAreaH) {
  for (const int fontId : {LEXENDDECA_16_FONT_ID, LEXENDDECA_14_FONT_ID}) {
    // cppcheck-suppress useStlAlgorithm ; a two-font preference list reads better as a loop
    if (renderer.getLineHeight(fontId) <= textAreaH) return fontId;
  }
  return UI_12_FONT_ID;
}
}  // namespace

void DashboardTheme::drawSleepReadingStrip(const GfxRenderer& renderer, const Rect& strip, const SleepStripInfo& info) {
  renderer.fillRect(strip.x, strip.y, strip.width, strip.height, false);
  renderer.drawLine(strip.x, strip.y, strip.x + strip.width - 1, strip.y, true);

  // Progress bar near the strip's bottom edge, always on white so it shows even
  // under a dark image: solid for read, a 1 px track for the rest.
  int percent = -1;
  const int barY = strip.y + strip.height - kSleepStripBarLift - kSleepStripBarHeight;
  if (info.progressPercent >= 0.0f) {
    percent = std::clamp(static_cast<int>(info.progressPercent + 0.5f), 0, 100);
    const int fillW = (strip.width * percent) / 100;
    if (fillW > 0) renderer.fillRect(strip.x, barY, fillW, kSleepStripBarHeight, true);
    if (fillW < strip.width) {
      const int trackY = barY + kSleepStripBarHeight - 1;
      renderer.drawLine(strip.x + fillW, trackY, strip.x + strip.width - 1, trackY, true);
    }
  }

  // Right-hand group, in reading order: time left, streak, progress.
  char progress[8] = "";
  if (percent >= 0) snprintf(progress, sizeof(progress), "%d%%", percent);
  char timeLeft[40] = "";
  uint32_t secondsLeft = 0;
  if (info.stats != nullptr && info.stats->isCompleted) {
    snprintf(timeLeft, sizeof(timeLeft), "%s", tr(STR_SLEEP_STRIP_FINISHED));
  } else if (info.stats != nullptr && estimatedTimeLeft(*info.stats, info.progressPercent, secondsLeft)) {
    // Just the duration ("3h 26m"): the word "left" cost the streak its room.
    formatCompactDuration(secondsLeft, timeLeft, sizeof(timeLeft));
  }
  char streak[8] = "";
  if (info.streakDays > 0) snprintf(streak, sizeof(streak), "%u", static_cast<unsigned>(info.streakDays));

  const char* title = (info.title != nullptr && info.title[0] != ' ') ? info.title : "-";

  // The large faces are compressed reader fonts: their glyphs exist only after
  // a prewarm, so prepare exactly this strip's text (regular + bold) before any
  // measuring or drawing. If the face still measures nothing, use the UI font.
  // 1 px separator above, 1 px air above the bar.
  const int textAreaH = strip.height - kSleepStripBarLift - kSleepStripBarHeight - 2;
  int font = pickSleepStripFont(renderer, textAreaH);
  if (font != UI_12_FONT_ID) {
    std::string glyphs = std::string(title) + " " + timeLeft + " " + streak + " " + progress + " â¦";
    auto* fonts = renderer.getFontCacheManager();
    if (fonts == nullptr || !fonts->prewarmCache(font, glyphs.c_str(), 0x03) ||
        renderer.getTextWidth(font, "M", EpdFontFamily::BOLD) <= 0) {
      LOG_ERR("SLP", "Sleep strip font unavailable; using the UI font");
      font = UI_12_FONT_ID;
    }
  }
  const int lineH = renderer.getLineHeight(font);
  const int y = strip.y + 1 + std::max(0, (textAreaH - lineH) / 2);
  const int left = strip.x + kSleepStripSidePadding;
  const int right = strip.x + strip.width - kSleepStripSidePadding;

  const int progressW = progress[0] ? renderer.getTextWidth(font, progress, EpdFontFamily::BOLD) : 0;
  const int timeW = timeLeft[0] ? renderer.getTextWidth(font, timeLeft) : 0;
  const int streakW = streak[0] ? kSleepStripIconSize + kSleepStripIconGap + renderer.getTextWidth(font, streak) : 0;

  const int titleW = renderer.getTextWidth(font, title, EpdFontFamily::BOLD);
  const auto groupWidth = [&](const bool withTime, const bool withStreak) {
    int w = progressW;
    for (const int itemW : {withTime ? timeW : 0, withStreak ? streakW : 0}) {
      // cppcheck-suppress useStlAlgorithm ; gaps only between present items, clearer as a loop
      if (itemW > 0) w += (w > 0 ? kSleepStripItemGap : 0) + itemW;
    }
    return w;
  };
  // Never shorten the title to make room: drop the streak, then time left.
  bool showTime = timeW > 0;
  bool showStreak = streakW > 0;
  const int available = right - left;
  if (showStreak && titleW + kSleepStripTitleGap + groupWidth(showTime, true) > available) showStreak = false;
  if (showTime && titleW + kSleepStripTitleGap + groupWidth(true, showStreak) > available) showTime = false;
  const int groupW = groupWidth(showTime, showStreak);

  int x = right;
  if (progressW > 0) {
    x -= progressW;
    renderer.drawText(font, x, y, progress, true, EpdFontFamily::BOLD);
  }
  if (showStreak) {
    const int numW = streakW - kSleepStripIconSize - kSleepStripIconGap;
    x -= (x < right ? kSleepStripItemGap : 0) + numW;
    renderer.drawText(font, x, y, streak, true);
    x -= kSleepStripIconGap + kSleepStripIconSize;
    renderer.drawIcon(StreakIcon, x, y + (lineH - kSleepStripIconSize) / 2, kSleepStripIconSize, kSleepStripIconSize);
  }
  if (showTime) {
    x -= (x < right ? kSleepStripItemGap : 0) + timeW;
    renderer.drawText(font, x, y, timeLeft, true);
  }

  const int titleMaxW = std::max(1, available - (groupW > 0 ? groupW + kSleepStripTitleGap : 0));
  const auto visibleTitle = renderer.truncatedText(font, title, titleMaxW, EpdFontFamily::BOLD);
  renderer.drawText(font, left, y, visibleTitle.c_str(), true, EpdFontFamily::BOLD);
}

Rect DashboardTheme::getHomeCoverRect(const GfxRenderer& renderer) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const int top = metrics.homeTopPadding + UITheme::getHeaderRect(renderer, 0).y - metrics.topPadding;
  return homeLayout(renderer, Rect{safe.x, top, safe.width, metrics.homeCoverTileHeight}).cover;
}

Rect DashboardTheme::getSleepCoverRect(const GfxRenderer& renderer) {
  return layoutForContent(renderer, CalibratedThemeLayout::sleep(renderer, DashboardMetrics::values.homeTopPadding))
      .cover;
}

void DashboardTheme::drawRecentBookCover(GfxRenderer& renderer, Rect rect, const std::vector<RecentBook>& recentBooks,
                                         int selectorIndex, bool& coverRendered, bool& coverBufferStored,
                                         bool& bufferRestored, const std::function<bool()>& storeCoverBuffer,
                                         const BookReadingStats* stats, const float progressPercent,
                                         const GlobalReadingStats* globalStats, const char* currentChapterTitle) const {
  (void)selectorIndex;
  (void)bufferRestored;

  const auto layout = homeLayout(renderer, rect);
  const Rect& coverRect = layout.cover;
  if (coverRect.width <= 0 || coverRect.height <= 0) return;
  if (recentBooks.empty()) {
    renderer.drawRoundedRect(coverRect.x, coverRect.y, coverRect.width, coverRect.height, 1, kCoverCornerRadius, true);
    coverRendered = false;
    coverBufferStored = false;
    return;
  }

  if (!coverRendered) {
    drawBookCover(renderer, coverRect, recentBooks[0], Color::White);
    coverBufferStored = storeCoverBuffer();
    coverRendered = coverBufferStored;
  }
  TouchRegistry::getInstance().add(coverRect, 0, TouchRegistry::Cover);

  const auto& bookPath = recentBooks[0].path;
  std::optional<uint32_t> estimatedWpm;
  if (FsHelpers::hasEpubExtension(bookPath)) estimatedWpm = stats ? stats->readingSpeed.wordsPerMinute() : 0;
  drawDashboardStats(renderer, layout.stats, stats, progressPercent, showBookStatsForPath(bookPath), true,
                     estimatedWpm);
  const PaceReadout pace =
      SETTINGS.shouldTrackReadingStats() && showBookStatsForPath(bookPath) ? recentPaceReadout(stats) : PaceReadout{};
  const int textBottomY = drawBookText(renderer, layout.text, recentBooks[0], currentChapterTitle, true, &pace);
  if (SETTINGS.shouldTrackReadingStats()) {
    drawTallScreenExtras(renderer, layout.text, textBottomY, globalStats, true);
    drawFooterStats(renderer, layout.footer, globalStats);
  }
}

void DashboardTheme::drawSleepScreen(const GfxRenderer& renderer, const RecentBook& book, const BookReadingStats* stats,
                                     const GlobalReadingStats* globalStats, const float progressPercent,
                                     const char* currentChapterTitle, const bool inverted) const {
  renderer.clearScreen(inverted ? 0xFF : 0x00);

  const auto layout =
      layoutForContent(renderer, CalibratedThemeLayout::sleep(renderer, DashboardMetrics::values.homeTopPadding));
  const Rect& coverRect = layout.cover;
  if (coverRect.width <= 0 || coverRect.height <= 0) return;
  drawBookCover(renderer, coverRect, book, inverted ? Color::White : Color::Black);
  drawDashboardStats(renderer, layout.stats, stats, progressPercent, showBookStatsForPath(book.path), inverted);
  const int textBottomY = drawBookText(renderer, layout.text, book, currentChapterTitle, inverted);
  if (SETTINGS.shouldTrackReadingStats()) {
    // drawBookText's `black` is `inverted` here, so the extras follow the same colour.
    drawTallScreenExtras(renderer, layout.text, textBottomY, globalStats, inverted);
    drawFooterStats(renderer, layout.footer, globalStats, !inverted);
  }
}
