#pragma once

#include <CrossInkHalFrontlight.h>
#include <HalClock.h>
#include <HalGPIO.h>
#include <HalTiltSensor.h>
#include <I18n.h>
#include <SdCardFontRegistry.h>
#include <WifiTransmitPower.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "ButtonNames.h"
#include "CrossPointSettings.h"
#include "DeviceCapabilities.h"
#include "InkMuxBuild.h"
#include "KOReaderCredentialStore.h"
#include "QuickActions.h"
#include "activities/settings/SettingsActivity.h"
#include "components/UITheme.h"
#include "util/Dictionary.h"
#include "util/DictionaryRegistry.h"
#include "util/FontFamilyLabel.h"
#include "util/FrontlightSchedule.h"

// Only this board has the header: the simulator brings its own HAL.
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <HalPanelVcom.h>
#endif

inline std::string fontSizePointLabel(const uint8_t pointSize) { return std::to_string(pointSize) + " pt"; }

inline SettingInfo buildBuiltinFontSizeSetting() {
  SettingInfo s;
  s.nameId = StrId::STR_FONT_SIZE;
  s.type = SettingType::ENUM;
  s.valuePtr = &CrossPointSettings::readerFontPointSize;
  s.key = "fontSize";
  s.category = StrId::STR_CAT_READER;
  s.enumStringValues.reserve(std::size(BUILTIN_READER_FONT_SIZES));
  s.enumRawValues.reserve(std::size(BUILTIN_READER_FONT_SIZES));
  for (uint8_t size : BUILTIN_READER_FONT_SIZES) {
    s.enumStringValues.push_back(fontSizePointLabel(size));
    s.enumRawValues.push_back(size);
  }

  return s;
}

inline SettingInfo buildSdFontSizeSetting(const SdCardFontFamilyInfo& family) {
  SettingInfo s;
  s.nameId = StrId::STR_FONT_SIZE;
  s.type = SettingType::ENUM;
  s.valuePtr = &CrossPointSettings::readerFontPointSize;
  s.key = "fontSize";
  s.category = StrId::STR_CAT_READER;

  const std::vector<uint8_t> sizes = family.availableSizes();
  s.enumStringValues.reserve(sizes.size());
  s.enumRawValues.reserve(sizes.size());
  for (size_t i = 0; i < sizes.size(); i++) {
    s.enumStringValues.push_back(fontSizePointLabel(sizes[i]));
    s.enumRawValues.push_back(sizes[i]);
  }
  return s;
}

// Long-press Time: how long a finger rests on a word before the reader selects
// it. Stored in tenths of a second; the labels are numbers with the unit's
// symbol, so they need no translation.
inline SettingInfo buildWordHoldTimeSetting() {
  static constexpr uint8_t TENTHS[] = {3, 5, 7, 10};
  SettingInfo s;
  s.nameId = StrId::STR_WORD_HOLD_TIME;
  s.type = SettingType::ENUM;
  s.valuePtr = &CrossPointSettings::wordHoldTenths;
  s.key = "wordHoldTenths";
  s.category = StrId::STR_CAT_CONTROLS;
  s.enumStringValues.reserve(std::size(TENTHS));
  s.enumRawValues.reserve(std::size(TENTHS));
  for (const uint8_t tenths : TENTHS) {
    char label[8];
    snprintf(label, sizeof(label), "%u.%u s", static_cast<unsigned>(tenths / 10), static_cast<unsigned>(tenths % 10));
    s.enumStringValues.emplace_back(label);
    s.enumRawValues.push_back(tenths);
  }
  return s;
}

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
inline std::string panelVcomLabel(const uint16_t millivolts) { return std::to_string(millivolts) + " mV"; }

// Panel VCOM choices: the automatic value first (the factory's panel record if
// the reader has one, else the driver's default), then fixed values to compare
// by eye, 1000..2000 mV like the vendor firmware's "black depth" levels.
inline SettingInfo buildPanelVcomSetting() {
  constexpr uint16_t FIRST_MV = 1000;
  constexpr uint16_t LAST_MV = 2000;
  constexpr uint16_t STEP_MV = 100;
  SettingInfo s;
  s.nameId = StrId::STR_PANEL_VCOM;
  s.type = SettingType::ENUM;
  s.valuePtr = &CrossPointSettings::panelVcom;
  s.key = "panelVcom";
  s.category = StrId::STR_CAT_DISPLAY;

  const size_t count = 1 + (LAST_MV - FIRST_MV) / STEP_MV + 1;
  s.enumStringValues.reserve(count);
  s.enumRawValues.reserve(count);
  const bool fromRecord = SETTINGS.hasPanelVcomRecord();
  const uint16_t automatic = fromRecord ? SETTINGS.panelVcomRecordMv : HalPanelVcom::DEFAULT_MV;
  const StrId automaticName = fromRecord ? StrId::STR_PANEL_VCOM_LABEL : StrId::STR_DEFAULT_VALUE;
  s.enumStringValues.push_back(std::string(I18N.get(automaticName)) + " (" + panelVcomLabel(automatic) + ")");
  s.enumRawValues.push_back(CrossPointSettings::PANEL_VCOM_AUTO);
  for (uint16_t mv = FIRST_MV; mv <= LAST_MV; mv += STEP_MV) {
    s.enumStringValues.push_back(panelVcomLabel(mv));
    s.enumRawValues.push_back(static_cast<uint8_t>(mv / 10));
  }
  return s;
}
#endif

inline void removeEnumRawValue(SettingInfo& setting, const uint8_t rawValue) {
  const auto it = std::find(setting.enumRawValues.begin(), setting.enumRawValues.end(), rawValue);
  if (it == setting.enumRawValues.end()) {
    return;
  }

  const size_t index = static_cast<size_t>(std::distance(setting.enumRawValues.begin(), it));
  setting.enumRawValues.erase(it);
  if (index < setting.enumValues.size()) {
    setting.enumValues.erase(setting.enumValues.begin() + index);
  }
}

inline bool settingKeyIs(const SettingInfo& setting, const char* key) {
  return setting.key && std::strcmp(setting.key, key) == 0;
}

inline bool isTiltPageTurnSetting(const SettingInfo& setting) {
  return settingKeyIs(setting, "tiltPageTurn") || settingKeyIs(setting, "tiltPageTurnDirection") ||
         settingKeyIs(setting, "tiltNextPageOnly") || settingKeyIs(setting, "tiltSensitivity");
}

inline bool isPageGestureSettingDisabled(const SettingInfo& setting) {
  return SETTINGS.disablePageTurnGestures && (setting.valuePtr == &CrossPointSettings::pageTurnGesture ||
                                              setting.valuePtr == &CrossPointSettings::previousPageGesture);
}

inline bool isSideButtonActionSetting(const SettingInfo& setting) {
  return settingKeyIs(setting, "sideButtonUpShort") || settingKeyIs(setting, "sideButtonUpLong") ||
         settingKeyIs(setting, "sideButtonDownShort") || settingKeyIs(setting, "sideButtonDownLong");
}

inline bool isFrontButtonActionSetting(const SettingInfo& setting) {
  // The short- and double-press keys exist on the Metalio E-Ink 4 Plus alone.
  return settingKeyIs(setting, "frontButtonLeftLong") || settingKeyIs(setting, "frontButtonRightLong") ||
         settingKeyIs(setting, "frontButtonLeftShort") || settingKeyIs(setting, "frontButtonRightShort") ||
         settingKeyIs(setting, "selectButtonShort") || settingKeyIs(setting, "selectButtonDouble");
}

inline std::string sideButtonOptionLabel(const SettingInfo& setting, const uint8_t displayIndex) {
  if ((settingKeyIs(setting, "shortPwrBtn") || settingKeyIs(setting, "longPwrBtn")) &&
      displayIndex < setting.enumRawValues.size() && setting.enumRawValues[displayIndex] == CrossPointSettings::SLEEP) {
    return std::string(tr(STR_SLEEP)) + "/" + tr(STR_WAKE);
  }
  if ((isSideButtonActionSetting(setting) || isFrontButtonActionSetting(setting)) &&
      displayIndex < setting.enumRawValues.size()) {
    const uint8_t action = setting.enumRawValues[displayIndex];
    if (action == CrossPointSettings::SIDE_ROTATE_COUNTERCLOCKWISE ||
        action == CrossPointSettings::SIDE_ROTATE_CLOCKWISE || action == CrossPointSettings::SIDE_ROTATE_FLIP) {
      if (action == CrossPointSettings::SIDE_ROTATE_CLOCKWISE) return tr(STR_ROTATE_CW);
      if (action == CrossPointSettings::SIDE_ROTATE_FLIP) return tr(STR_ROTATE_FLIP);
      return tr(STR_ROTATE_CCW);
    }
  }
  return settingEnumOptionLabel(setting, displayIndex);
}

// Title of the side-button settings. On the Metalio E-Ink 4 Plus they act on the
// volume keys alone, and the Select and power keys sit on the same edge.
inline StrId sideButtonsTitleId() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  return StrId::STR_VOLUME_BUTTONS;
#else
  return StrId::STR_SIDE_BUTTONS;
#endif
}

inline std::string sideButtonGroupLabel(const bool up) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // These settings act on the volume keys alone here; the bezel's left and
  // right keys have their own (MappedInputManager::bezelKeysActAsFrontPair).
  return up ? tr(STR_DIR_UP) : tr(STR_DIR_DOWN);
#else
  return std::string(up ? tr(STR_DIR_LEFT) : tr(STR_DIR_RIGHT)) + "/" + (up ? tr(STR_DIR_UP) : tr(STR_DIR_DOWN));
#endif
}

inline SettingInfo buildFontSizeSetting(const SdCardFontRegistry* registry) {
  if (registry && SETTINGS.sdFontFamilyName[0] != '\0') {
    const SdCardFontFamilyInfo* family = registry->findFamily(SETTINGS.sdFontFamilyName);
    if (family && !family->files.empty()) {
      return buildSdFontSizeSetting(*family);
    }
  }
  return buildBuiltinFontSizeSetting();
}

inline uint8_t closestPointSizeIndex(const std::vector<uint8_t>& sizes, const uint8_t targetPointSize) {
  if (sizes.empty()) return 0;

  uint8_t bestIndex = 0;
  uint8_t bestDiff = UINT8_MAX;
  for (size_t i = 0; i < sizes.size(); i++) {
    const uint8_t size = sizes[i];
    const uint8_t diff = size > targetPointSize ? size - targetPointSize : targetPointSize - size;
    if (diff < bestDiff || (diff == bestDiff && size < sizes[bestIndex])) {
      bestIndex = static_cast<uint8_t>(i);
      bestDiff = diff;
    }
  }
  return bestIndex;
}

// Build the font family setting dynamically. When registry is non-null, SD card fonts
// are appended after the built-in fonts. Otherwise only built-in fonts are listed.
inline SettingInfo buildFontFamilySetting(const SdCardFontRegistry* registry) {
  // Built-in font labels (StrId)
  std::vector<StrId> enumValues = {StrId::STR_LEXEND_DECA, StrId::STR_BITTER};
  // Runtime string labels for SD card fonts
  std::vector<std::string> enumStringValues;

  // Reserve: first CrossPointSettings::BUILTIN_FONT_COUNT entries use StrId, rest use strings
  if (registry) {
    const auto& families = registry->getFamilies();
    enumStringValues.reserve(families.size());
    std::transform(families.begin(), families.end(), std::back_inserter(enumStringValues),
                   [](const SdCardFontFamilyInfo& f) { return fontFamilyLabel(f.name, fontFamilyPointSizeRange(f)); });
  }

  // Capture the SD font count for the lambdas
  const int sdFontCount = static_cast<int>(enumStringValues.size());

  // Total option count = built-in + SD card families
  // For the combined enumStringValues: we need all entries as strings (built-in names + SD names)
  // The render code checks enumStringValues first, then enumValues. So we build enumStringValues
  // with all options when SD fonts are present.
  std::vector<std::string> allStringValues;
  if (sdFontCount > 0) {
    constexpr auto builtinRange = BUILTIN_FONT_POINT_SIZE_RANGE;
    allStringValues.push_back(fontFamilyLabel(I18N.get(StrId::STR_LEXEND_DECA), builtinRange));
    allStringValues.push_back(fontFamilyLabel(I18N.get(StrId::STR_BITTER), builtinRange));
    allStringValues.insert(allStringValues.end(), enumStringValues.begin(), enumStringValues.end());
  }

  SettingInfo s;
  s.nameId = StrId::STR_FONT_FAMILY;
  s.type = SettingType::ENUM;
  s.enumValues = std::move(enumValues);
  s.enumStringValues = std::move(allStringValues);
  s.key = "fontFamily";
  s.category = StrId::STR_CAT_READER;

  // Capture registry families by copy for the lambdas
  std::vector<std::string> sdFamilyNames;

  if (registry) {
    const auto& families = registry->getFamilies();
    sdFamilyNames.reserve(families.size());

    std::transform(families.begin(), families.end(), std::back_inserter(sdFamilyNames),
                   [](const SdCardFontFamilyInfo& f) { return f.name; });
  }

  s.valueGetter = [sdFamilyNames]() -> uint8_t {
    // If an SD card font is selected, find its index
    if (SETTINGS.sdFontFamilyName[0] != '\0') {
      for (int i = 0; i < static_cast<int>(sdFamilyNames.size()); i++) {
        if (sdFamilyNames[i] == SETTINGS.sdFontFamilyName) {
          return static_cast<uint8_t>(CrossPointSettings::BUILTIN_FONT_COUNT + i);
        }
      }
      // SD font name not found in registry â€” fall through to built-in
    }
    return SETTINGS.fontFamily < CrossPointSettings::BUILTIN_FONT_COUNT ? SETTINGS.fontFamily : 0;
  };

  s.valueSetter = [sdFamilyNames, registry](uint8_t v) {
    const uint8_t targetPointSize = SETTINGS.readerFontPointSize;

    if (v < CrossPointSettings::BUILTIN_FONT_COUNT) {
      SETTINGS.fontFamily = v;
      SETTINGS.sdFontFamilyName[0] = '\0';
      SETTINGS.readerFontPointSize = closestBuiltinReaderPointSize(targetPointSize);
    } else {
      int sdIdx = v - CrossPointSettings::BUILTIN_FONT_COUNT;
      if (sdIdx < static_cast<int>(sdFamilyNames.size())) {
        const auto* family = registry ? registry->findFamily(sdFamilyNames[sdIdx]) : nullptr;
        const auto sizes = family ? family->availableSizes() : std::vector<uint8_t>{};
        if (sizes.empty()) return;
        SETTINGS.readerFontPointSize = sizes[closestPointSizeIndex(sizes, targetPointSize)];
        strncpy(SETTINGS.sdFontFamilyName, sdFamilyNames[sdIdx].c_str(), sizeof(SETTINGS.sdFontFamilyName) - 1);
        SETTINGS.sdFontFamilyName[sizeof(SETTINGS.sdFontFamilyName) - 1] = '\0';
      }
    }
  };

  return s;
}

inline SettingInfo buildDictionaryFontFamilySetting(const SdCardFontRegistry* registry) {
  SettingInfo s;
  s.nameId = StrId::STR_DICTIONARY_FONT;
  s.type = SettingType::ENUM;
  s.key = "dictionaryFont";
  s.category = StrId::STR_CAT_READER;
  s.enumStringValues.push_back(I18N.get(StrId::STR_USE_READER_FONT));

  std::vector<std::string> familyNames;
  if (registry) {
    const auto& families = registry->getFamilies();
    familyNames.reserve(families.size());
    s.enumStringValues.reserve(families.size() + 1);
    for (const auto& family : families) {
      familyNames.push_back(family.name);
      s.enumStringValues.push_back(family.name);
    }
  }

  s.valueGetter = [familyNames]() -> uint8_t {
    for (size_t i = 0; i < familyNames.size(); ++i) {
      if (familyNames[i] == SETTINGS.dictionarySdFontFamilyName) return static_cast<uint8_t>(i + 1);
    }
    return 0;
  };
  s.valueSetter = [familyNames](const uint8_t value) {
    if (value == 0 || value > familyNames.size()) {
      SETTINGS.dictionarySdFontFamilyName[0] = '\0';
      SETTINGS.dictionaryFontPointSize = 0;
      return;
    }
    strncpy(SETTINGS.dictionarySdFontFamilyName, familyNames[value - 1].c_str(),
            sizeof(SETTINGS.dictionarySdFontFamilyName) - 1);
    SETTINGS.dictionarySdFontFamilyName[sizeof(SETTINGS.dictionarySdFontFamilyName) - 1] = '\0';
  };
  return s;
}

inline SettingInfo buildDictionaryFontSizeSetting(const SdCardFontRegistry* registry) {
  SettingInfo s;
  s.nameId = StrId::STR_DICTIONARY_FONT_SIZE;
  s.type = SettingType::ENUM;
  s.valuePtr = &CrossPointSettings::dictionaryFontPointSize;
  s.key = "dictionaryFontSize";
  s.category = StrId::STR_CAT_READER;
  s.enumStringValues.push_back(I18N.get(StrId::STR_USE_READER_FONT_SIZE));
  s.enumRawValues.push_back(0);

  if (!registry) return s;
  // With no dedicated dictionary family, a non-zero dictionary size applies
  // to the reader's SD-card family. Built-in reader fonts have no selectable
  // files, so they deliberately retain just the "use reader size" entry.
  const char* familyName =
      SETTINGS.dictionarySdFontFamilyName[0] != '\0' ? SETTINGS.dictionarySdFontFamilyName : SETTINGS.sdFontFamilyName;
  if (familyName[0] == '\0') return s;
  const auto* family = registry->findFamily(familyName);
  if (!family) return s;

  const auto sizes = family->availableSizes();
  s.enumStringValues.reserve(sizes.size() + 1);
  s.enumRawValues.reserve(sizes.size() + 1);
  for (const uint8_t pointSize : sizes) {
    s.enumStringValues.push_back(fontSizePointLabel(pointSize));
    s.enumRawValues.push_back(pointSize);
  }
  return s;
}

inline SettingInfo buildDictionarySetting(const DictionaryRegistry& dictRegistry) {
  SettingInfo s;
  s.nameId = StrId::STR_DICTIONARY;
  s.type = SettingType::ENUM;
  s.key = "dictionary";
  s.category = StrId::STR_CAT_READER;
  s.enumStringValues.push_back(I18N.get(StrId::STR_NONE_OPT));

  const auto& entries = dictRegistry.getEntries();
  std::vector<std::string> paths;
  paths.reserve(entries.size());
  s.enumStringValues.reserve(entries.size() + 1);
  for (const auto& entry : entries) {
    paths.push_back(entry.basePath);
    s.enumStringValues.push_back(entry.name);
  }

  s.valueGetter = [paths]() -> uint8_t {
    const auto path = Dictionary::readConfiguredDictPath();
    const auto it = std::find(paths.begin(), paths.end(), path);
    return it == paths.end() ? 0 : static_cast<uint8_t>(std::distance(paths.begin(), it) + 1);
  };
  s.valueSetter = [paths = std::move(paths)](uint8_t value) {
    if (value <= paths.size()) {
      Dictionary::saveGlobalDictPath(value == 0 ? "" : paths[value - 1].c_str());
    }
  };

  return s;
}

inline SettingInfo buildSleepScreenSetting() {
  SettingInfo s = SettingInfo::Enum(
      StrId::STR_SLEEP_SCREEN, &CrossPointSettings::sleepScreen,
      {StrId::STR_NONE_OPT, StrId::STR_DARK, StrId::STR_LIGHT, StrId::STR_CUSTOM, StrId::STR_COVER,
       StrId::STR_COVER_CUSTOM, StrId::STR_COVER_TRANSPARENT, StrId::STR_PAGE_OVERLAY, StrId::STR_READING_STATS,
       StrId::STR_THEME_MINIMAL, StrId::STR_THEME_MINIMAL_STATS, StrId::STR_THEME_DASHBOARD, StrId::STR_QUICK_RESUME},
      "sleepScreen", StrId::STR_CAT_DISPLAY);
  s.withEnumRawValues({
      static_cast<uint8_t>(CrossPointSettings::BLANK),
      static_cast<uint8_t>(CrossPointSettings::DARK),
      static_cast<uint8_t>(CrossPointSettings::LIGHT),
      static_cast<uint8_t>(CrossPointSettings::CUSTOM),
      static_cast<uint8_t>(CrossPointSettings::COVER),
      static_cast<uint8_t>(CrossPointSettings::COVER_CUSTOM),
      static_cast<uint8_t>(CrossPointSettings::COVER_OVERLAY),
      static_cast<uint8_t>(CrossPointSettings::OVERLAY),
      static_cast<uint8_t>(CrossPointSettings::READING_STATS_SLEEP),
      static_cast<uint8_t>(CrossPointSettings::MINIMAL_SLEEP),
      static_cast<uint8_t>(CrossPointSettings::MINIMAL_STATS_SLEEP),
      static_cast<uint8_t>(CrossPointSettings::DASHBOARD_SLEEP),
      static_cast<uint8_t>(CrossPointSettings::QUICK_RESUME),
  });
  if (kTallPortraitScreen) {
    // Custom images leave a band below them on the T5's taller screen.
    constexpr size_t afterCustom = 4;  // BLANK, DARK, LIGHT, CUSTOM
    s.enumValues.insert(s.enumValues.begin() + afterCustom, StrId::STR_CUSTOM_READING_STRIP);
    s.enumRawValues.insert(s.enumRawValues.begin() + afterCustom,
                           static_cast<uint8_t>(CrossPointSettings::CUSTOM_STRIP_SLEEP));
  }
  return s;
}

enum class ShortcutOptionCatalog { PowerButton, ButtonChord, LongPress, HomeButton, SideButton };

constexpr uint8_t SHORTCUT_OPTION_UNAVAILABLE = UINT8_MAX;

inline uint8_t shortcutRawValue(const ShortcutOptionCatalog catalog, const CrossPointSettings::SHORT_PWRBTN action) {
  using Action = CrossPointSettings::SHORT_PWRBTN;
  using LongPress = CrossPointSettings::LONG_PRESS_MENU_ACTION;
  using Chord = CrossPointSettings::POWER_CHORD_ACTION;

  switch (catalog) {
    case ShortcutOptionCatalog::SideButton:
      if (action == Action::ROTATE_FLIP) return CrossPointSettings::SIDE_ROTATE_FLIP;
      return static_cast<uint8_t>(action);
    case ShortcutOptionCatalog::PowerButton:
      return static_cast<uint8_t>(action);
    case ShortcutOptionCatalog::ButtonChord:
      switch (action) {
        case Action::IGNORE:
          return Chord::CHORD_DISABLED;
        case Action::SLEEP:
          return Chord::CHORD_SLEEP;
        case Action::PAGE_TURN:
          return Chord::CHORD_PAGE_TURN;
        case Action::PREVIOUS_PAGE:
          return Chord::CHORD_PREVIOUS_PAGE;
        case Action::TOGGLE_BOOKMARK:
          return Chord::CHORD_TOGGLE_BOOKMARK;
        case Action::READING_STATS:
          return Chord::CHORD_READING_STATS;
        case Action::MARK_FINISHED:
          return Chord::CHORD_MARK_FINISHED;
        case Action::FORCE_REFRESH:
          return Chord::CHORD_FORCE_REFRESH;
        case Action::TOGGLE_FONT:
          return Chord::CHORD_TOGGLE_FONT;
        case Action::TOGGLE_GUIDE_DOTS:
          return Chord::CHORD_TOGGLE_GUIDE_DOTS;
        case Action::TOGGLE_FOCUS_READING:
          return Chord::CHORD_TOGGLE_FOCUS_READING;
        case Action::CYCLE_PAGE_TURN:
          return Chord::CHORD_CYCLE_PAGE_TURN;
        case Action::SYNC_PROGRESS:
          return Chord::CHORD_SYNC_PROGRESS;
        case Action::NEARBY_POSITION_SYNC:
          return Chord::CHORD_NEARBY_POSITION_SYNC;
        case Action::LIBRARY:
          return Chord::CHORD_LIBRARY;
        case Action::SELECT_CHAPTER:
          return Chord::CHORD_SELECT_CHAPTER;
        case Action::ROTATE_FLIP:
          return Chord::CHORD_ROTATE_FLIP;
        case Action::FILE_TRANSFER:
          return Chord::CHORD_FILE_TRANSFER;
        case Action::CALIBRE_WIRELESS:
          return Chord::CHORD_CALIBRE_WIRELESS;
        case Action::JOIN_NETWORK:
          return Chord::CHORD_JOIN_NETWORK;
        case Action::CREATE_HOTSPOT:
          return Chord::CHORD_CREATE_HOTSPOT;
        case Action::SCREENSHOT:
          return Chord::CHORD_SCREENSHOT;
        case Action::TOGGLE_DARK_MODE:
          return Chord::CHORD_TOGGLE_DARK_MODE;
        case Action::FOOTNOTES:
          return Chord::CHORD_FOOTNOTES;
        case Action::FILE_BROWSER:
          return Chord::CHORD_FILE_BROWSER;
        case Action::CREATE_CLIPPING:
          return Chord::CHORD_CREATE_CLIPPING;
        case Action::LOOKUP_WORD:
          return Chord::CHORD_LOOKUP_WORD;
        case Action::TOGGLE_HOME_BUTTON_IN_READER:
          return Chord::CHORD_TOGGLE_HOME_BUTTON;
        case Action::QUICK_ACTIONS:
          return Chord::CHORD_QUICK_ACTIONS;
        case Action::TOGGLE_FRONTLIGHT:
          return Chord::CHORD_TOGGLE_FRONTLIGHT;
        case Action::TOGGLE_TOUCHSCREEN:
          return Chord::CHORD_TOGGLE_TOUCHSCREEN;
        case Action::TOGGLE_PAGE_TURN_GESTURES:
          return Chord::CHORD_TOGGLE_PAGE_TURN_GESTURES;
        case Action::ASK_MINIMUX:
          return Chord::CHORD_ASK_MINIMUX;
        case Action::QUICK_LOCK:
          return Chord::CHORD_QUICK_LOCK;
        case Action::HOME_READER:
          return Chord::CHORD_HOME_READER;
        case Action::BACK_HOME:
          return Chord::CHORD_BACK_HOME;
        case Action::TOGGLE_TILT_PAGE_TURN:
          return SHORTCUT_OPTION_UNAVAILABLE;
        default:
          return SHORTCUT_OPTION_UNAVAILABLE;
      }
      break;
    case ShortcutOptionCatalog::LongPress:
      switch (action) {
        case Action::IGNORE:
          return LongPress::LONG_MENU_OFF;
        case Action::SLEEP:
          return LongPress::LONG_MENU_SLEEP;
        case Action::TOGGLE_BOOKMARK:
          return LongPress::LONG_MENU_TOGGLE_BOOKMARK;
        case Action::READING_STATS:
          return LongPress::LONG_MENU_READING_STATS;
        case Action::MARK_FINISHED:
          return LongPress::LONG_MENU_MARK_FINISHED;
        case Action::FORCE_REFRESH:
          return LongPress::LONG_MENU_REFRESH_SCREEN;
        case Action::TOGGLE_FONT:
          return LongPress::LONG_MENU_CHANGE_FONT;
        case Action::TOGGLE_GUIDE_DOTS:
          return LongPress::LONG_MENU_TOGGLE_GUIDE_DOTS;
        case Action::TOGGLE_FOCUS_READING:
          return LongPress::LONG_MENU_TOGGLE_FOCUS;
        case Action::CYCLE_PAGE_TURN:
          return LongPress::LONG_MENU_CYCLE_PAGE_TURN;
        case Action::TOGGLE_TILT_PAGE_TURN:
          return LongPress::LONG_MENU_TOGGLE_TILT_PAGE_TURN;
        case Action::SYNC_PROGRESS:
          return LongPress::LONG_MENU_SYNC_PROGRESS;
        case Action::FILE_TRANSFER:
          return LongPress::LONG_MENU_FILE_TRANSFER;
        case Action::CALIBRE_WIRELESS:
          return LongPress::LONG_MENU_CALIBRE_WIRELESS;
        case Action::JOIN_NETWORK:
          return LongPress::LONG_MENU_JOIN_NETWORK;
        case Action::CREATE_HOTSPOT:
          return LongPress::LONG_MENU_CREATE_HOTSPOT;
        case Action::SCREENSHOT:
          return LongPress::LONG_MENU_SCREENSHOT;
        case Action::TOGGLE_DARK_MODE:
          return LongPress::LONG_MENU_TOGGLE_DARK_MODE;
        case Action::FOOTNOTES:
          return LongPress::LONG_MENU_FOOTNOTES;
        case Action::FILE_BROWSER:
          return LongPress::LONG_MENU_FILE_BROWSER;
        case Action::CREATE_CLIPPING:
          return LongPress::LONG_MENU_CREATE_CLIPPING;
        case Action::LOOKUP_WORD:
          return LongPress::LONG_MENU_LOOKUP_WORD;
        case Action::QUICK_ACTIONS:
          return LongPress::LONG_MENU_QUICK_ACTIONS;
        case Action::QUICK_LOCK:
          return LongPress::LONG_MENU_QUICK_LOCK;
        case Action::LIBRARY:
          return LongPress::LONG_MENU_LIBRARY;
        case Action::HOME_READER:
          return LongPress::LONG_MENU_HOME_READER;
        case Action::BACK_HOME:
          return LongPress::LONG_MENU_BACK_HOME;
        case Action::SELECT_CHAPTER:
          return LongPress::LONG_MENU_SELECT_CHAPTER;
        case Action::ROTATE_FLIP:
          return LongPress::LONG_MENU_ROTATE_FLIP;
        case Action::TOGGLE_PAGE_TURN_GESTURES:
          return LongPress::LONG_MENU_TOGGLE_PAGE_TURN_GESTURES;
#if INKMUX_DEVICE
        case Action::ASK_MINIMUX:
          return LongPress::LONG_MENU_ASK_MINIMUX;
#endif
        case Action::PAGE_TURN:
        case Action::PREVIOUS_PAGE:
        case Action::NEARBY_POSITION_SYNC:
        case Action::TOGGLE_HOME_BUTTON_IN_READER:
        case Action::TOGGLE_FRONTLIGHT:
        case Action::TOGGLE_TOUCHSCREEN:
          return SHORTCUT_OPTION_UNAVAILABLE;
        default:
          return SHORTCUT_OPTION_UNAVAILABLE;
      }
      break;
    case ShortcutOptionCatalog::HomeButton:
      switch (action) {
        case Action::BACK_HOME:
          return CrossPointSettings::HOME_BUTTON_BACK_HOME;
        case Action::TOGGLE_TILT_PAGE_TURN:
        case Action::TOGGLE_HOME_BUTTON_IN_READER:
        case Action::TOGGLE_FRONTLIGHT:
          return SHORTCUT_OPTION_UNAVAILABLE;
        default:
          return static_cast<uint8_t>(action);
      }
  }

  return SHORTCUT_OPTION_UNAVAILABLE;
}

inline void appendShortcutOptions(SettingInfo& setting, const ShortcutOptionCatalog catalog) {
  const size_t extraOptions = catalog == ShortcutOptionCatalog::PowerButton ? 2 : 0;
  setting.enumValues.reserve(QuickActions::shortcutActionOrder.size() + 3 + extraOptions);
  setting.enumRawValues.reserve(QuickActions::shortcutActionOrder.size() + 3 + extraOptions);

  if (catalog == ShortcutOptionCatalog::HomeButton) {
    setting.enumValues.push_back(StrId::STR_BACK_HOME);
    setting.enumRawValues.push_back(CrossPointSettings::HOME_BUTTON_BACK_HOME);
    setting.enumValues.push_back(StrId::STR_HOME_READER);
    setting.enumRawValues.push_back(CrossPointSettings::HOME_READER);
    if (Frontlight.present()) {
      setting.enumValues.push_back(StrId::STR_TOGGLE_FRONTLIGHT);
      setting.enumRawValues.push_back(CrossPointSettings::HOME_BUTTON_TOGGLE_FRONTLIGHT);
    }
    setting.enumValues.push_back(StrId::STR_READER_MENU);
    setting.enumRawValues.push_back(CrossPointSettings::HOME_BUTTON_READER_MENU);
  }

  for (const auto action : QuickActions::shortcutActionOrder) {
    if (catalog == ShortcutOptionCatalog::HomeButton &&
        (action == CrossPointSettings::HOME_READER || action == CrossPointSettings::BACK_HOME))
      continue;
    // Persist a saved stats shortcut even while tracking is disabled. The UI
    // removes it in getSettingsList(); availability must not invalidate storage.
    if (action != CrossPointSettings::READING_STATS && !QuickActions::isActionAvailable(static_cast<uint8_t>(action)))
      continue;
    const uint8_t rawValue = shortcutRawValue(catalog, action);
    if (rawValue == SHORTCUT_OPTION_UNAVAILABLE) continue;
    setting.enumValues.push_back(QuickActions::actionLabel(static_cast<uint8_t>(action)));
    setting.enumRawValues.push_back(rawValue);
    if (catalog == ShortcutOptionCatalog::PowerButton && action == CrossPointSettings::SLEEP) {
      setting.enumValues.push_back(StrId::STR_SLEEP);
      setting.enumRawValues.push_back(CrossPointSettings::SLEEP_ONLY);
      setting.enumValues.push_back(StrId::STR_WAKE);
      setting.enumRawValues.push_back(CrossPointSettings::WAKE_ONLY);
    }
  }
}

inline SettingInfo buildShortcutSetting(const StrId nameId, uint8_t CrossPointSettings::* const valuePtr,
                                        const char* const key, const ShortcutOptionCatalog catalog) {
  SettingInfo setting = SettingInfo::Enum(nameId, valuePtr, std::vector<StrId>{}, key, StrId::STR_CAT_CONTROLS);
  appendShortcutOptions(setting, catalog);
  return setting;
}

inline SettingInfo buildHomeButtonActionSetting(const StrId nameId, uint8_t CrossPointSettings::* const valuePtr,
                                                const char* const key) {
  return buildShortcutSetting(nameId, valuePtr, key, ShortcutOptionCatalog::HomeButton);
}

inline SettingInfo buildSideButtonActionSetting(const StrId nameId, uint8_t CrossPointSettings::* const valuePtr,
                                                const char* const key) {
  SettingInfo setting = buildShortcutSetting(nameId, valuePtr, key, ShortcutOptionCatalog::SideButton);
  constexpr std::pair<CrossPointSettings::SIDE_BUTTON_ACTION, StrId> readerActions[] = {
      {CrossPointSettings::SIDE_PREVIOUS_CHAPTER, StrId::STR_PREVIOUS_CHAPTER},
      {CrossPointSettings::SIDE_NEXT_CHAPTER, StrId::STR_NEXT_CHAPTER},
      {CrossPointSettings::SIDE_INCREASE_FONT, StrId::STR_INCREASE_FONT_SIZE},
      {CrossPointSettings::SIDE_DECREASE_FONT, StrId::STR_DECREASE_FONT_SIZE},
      {CrossPointSettings::SIDE_ROTATE_COUNTERCLOCKWISE, StrId::STR_LONG_PRESS_BEHAVIOR_ORIENTATION},
      {CrossPointSettings::SIDE_ROTATE_CLOCKWISE, StrId::STR_LONG_PRESS_BEHAVIOR_ORIENTATION},
  };
  for (const auto& [action, label] : readerActions) {
    setting.enumValues.push_back(label);
    setting.enumRawValues.push_back(action);
  }
  return setting;
}

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
// Short-press action of a bezel page key or of the Select key. Quick Actions
// and Quick Lock each belong to one shortcut that the firmware tracks by name
// (QuickActions::Trigger, QuickLockTrigger), so they stay with the long presses.
inline SettingInfo buildPlusShortPressSetting(uint8_t CrossPointSettings::* const valuePtr, const char* const key,
                                              const bool withReaderMenu,
                                              const StrId nameId = StrId::STR_SHORT_PWR_BTN) {
  SettingInfo setting = buildSideButtonActionSetting(nameId, valuePtr, key);
  removeEnumRawValue(setting, CrossPointSettings::QUICK_ACTIONS);
  removeEnumRawValue(setting, CrossPointSettings::QUICK_LOCK);
  if (withReaderMenu) {
    // After Ignore, which stays first.
    setting.enumValues.insert(setting.enumValues.begin() + 1, StrId::STR_READER_MENU);
    setting.enumRawValues.insert(setting.enumRawValues.begin() + 1, CrossPointSettings::SIDE_READER_MENU);
  }
  return setting;
}
#endif

// Shared settings list used by both the device settings UI and the web settings API.
// Each entry has a key (for JSON API) and category (for grouping).
// ACTION-type entries and entries without a key are device-only.
//
// UI consumers own their descriptors; persistence visits and releases each entry.
// Counts include conditional publisher-font, touch and slide-switch entries.
#if CROSSINK_SCALABLE_FONTS
inline constexpr size_t BASE_SETTINGS_CAPACITY = 114 + (CROSSINK_APP_CAP_TOUCH ? 5 : 0);
#else
inline constexpr size_t BASE_SETTINGS_CAPACITY = 113 + (CROSSINK_APP_CAP_TOUCH ? 5 : 0);
#endif

#if FREEINK_DEVICE_PICCO
inline constexpr size_t SLIDE_SWITCH_SETTINGS_COUNT = 1;
#else
inline constexpr size_t SLIDE_SWITCH_SETTINGS_COUNT = 0;
#endif

// LilyGo T5: "When Time Runs Out" (sleep or power off through the charger's ship mode).
#if defined(FREEINK_DEVICE_LILYGO) && FREEINK_DEVICE_LILYGO
inline constexpr size_t SHIP_MODE_SETTINGS_COUNT = 1;
#else
inline constexpr size_t SHIP_MODE_SETTINGS_COUNT = 0;
#endif

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
inline constexpr size_t PANEL_VCOM_SETTINGS_COUNT = 2;
inline constexpr size_t PAGE_TURN_ANIMATION_SETTINGS_COUNT = 1;
// Short presses of the two bezel keys and of the Select key, the Select key's
// double press, and the bezel keys' Orientation Aware.
inline constexpr size_t PLUS_BUTTON_SETTINGS_COUNT = 5;
#else
inline constexpr size_t PANEL_VCOM_SETTINGS_COUNT = 0;
inline constexpr size_t PAGE_TURN_ANIMATION_SETTINGS_COUNT = 0;
inline constexpr size_t PLUS_BUTTON_SETTINGS_COUNT = 0;
#endif

inline size_t getBaseSettingsCapacity() {
  return BASE_SETTINGS_CAPACITY + 14 + SLIDE_SWITCH_SETTINGS_COUNT + SHIP_MODE_SETTINGS_COUNT +
         PANEL_VCOM_SETTINGS_COUNT + PAGE_TURN_ANIMATION_SETTINGS_COUNT + PLUS_BUTTON_SETTINGS_COUNT + INKMUX_VOICE;
}

using SettingVisitor = void (*)(SettingInfo&&, void*);
// Inspect or move each descriptor during the callback; borrowed references expire on return.
void forEachBaseSetting(SettingVisitor visitor, void* context);

template <typename Visitor>
void forEachBaseSetting(Visitor&& visitor) {
  forEachBaseSetting(
      [](SettingInfo&& setting, void* context) {
        (*static_cast<std::remove_reference_t<Visitor>*>(context))(std::move(setting));
      },
      &visitor);
}

std::vector<SettingInfo> getBaseSettingsList();

inline std::vector<SettingInfo> getSettingsList(const SdCardFontRegistry* registry = nullptr,
                                                const DictionaryRegistry* dictRegistry = nullptr) {
  std::vector<SettingInfo> v = getBaseSettingsList();
  // Availability controls the UI, never whether preferences survive a save.
  if (!QuickActions::supportsTiltPageTurn()) {
    v.erase(std::remove_if(v.begin(), v.end(), isTiltPageTurnSetting), v.end());
    for (auto& setting : v) {
      if (settingKeyIs(setting, "shortPwrBtn") || settingKeyIs(setting, "longPwrBtn")) {
        removeEnumRawValue(setting, static_cast<uint8_t>(CrossPointSettings::TOGGLE_TILT_PAGE_TURN));
      } else if (setting.nameId == StrId::STR_LONG_PRESS_MENU_ACTION ||
                 setting.nameId == StrId::STR_LONG_PRESS_BACK_ACTION) {
        removeEnumRawValue(setting, static_cast<uint8_t>(CrossPointSettings::LONG_MENU_TOGGLE_TILT_PAGE_TURN));
      }
    }
  }
  if (!SETTINGS.shouldTrackReadingStats()) {
    for (auto& setting : v) {
      if (setting.valuePtr == &CrossPointSettings::sleepScreen) {
        removeEnumRawValue(setting, static_cast<uint8_t>(CrossPointSettings::READING_STATS_SLEEP));
        removeEnumRawValue(setting, static_cast<uint8_t>(CrossPointSettings::MINIMAL_STATS_SLEEP));
      } else if (setting.valuePtr == &CrossPointSettings::shortPwrBtn ||
                 setting.valuePtr == &CrossPointSettings::longPwrBtn ||
                 setting.valuePtr == &CrossPointSettings::homeButtonTapAction ||
                 setting.valuePtr == &CrossPointSettings::homeButtonDoubleTapAction ||
                 setting.valuePtr == &CrossPointSettings::homeButtonLongPressAction ||
                 isSideButtonActionSetting(setting) || isFrontButtonActionSetting(setting)) {
        removeEnumRawValue(setting, CrossPointSettings::READING_STATS);
      } else if (setting.valuePtr == &CrossPointSettings::powerChordAction ||
                 setting.valuePtr == &CrossPointSettings::sideButtonChordAction) {
        removeEnumRawValue(setting,
                           shortcutRawValue(ShortcutOptionCatalog::ButtonChord, CrossPointSettings::READING_STATS));
      } else if (setting.valuePtr == &CrossPointSettings::longPressMenuAction ||
                 setting.valuePtr == &CrossPointSettings::longPressBackAction) {
        removeEnumRawValue(setting, static_cast<uint8_t>(CrossPointSettings::LONG_MENU_READING_STATS));
      }
    }
  }
  if (!deviceHasFrontButtons()) {
    v.erase(
        std::remove_if(v.begin(), v.end(), [](const SettingInfo& s) { return s.nameId == StrId::STR_MENU_NAVIGATION; }),
        v.end());
  }
  const bool hasTouch = gpio.hasTouch();
  if (!hasTouch) {
    v.erase(std::remove_if(v.begin(), v.end(),
                           [](const SettingInfo& s) {
                             return s.nameId == StrId::STR_WORD_HOLD_ACTION || s.nameId == StrId::STR_WORD_HOLD_TIME ||
                                    s.nameId == StrId::STR_DISABLE_TOUCHSCREEN || s.nameId == StrId::STR_NEXT_PAGE ||
                                    s.nameId == StrId::STR_PREV_PAGE || s.nameId == StrId::STR_TAP_HIDE_STATUS_BAR ||
                                    s.nameId == StrId::STR_PINCH_FONT_RESIZE ||
                                    s.nameId == StrId::STR_TWO_FINGER_ROTATION ||
                                    s.nameId == StrId::STR_TWO_FINGER_SWIPE_UP ||
                                    s.nameId == StrId::STR_TWO_FINGER_SWIPE_DOWN ||
                                    s.nameId == StrId::STR_TWO_FINGER_SWIPE_LEFT ||
                                    s.nameId == StrId::STR_TWO_FINGER_SWIPE_RIGHT ||
                                    s.nameId == StrId::STR_LEFT_EDGE_UP || s.nameId == StrId::STR_LEFT_EDGE_DOWN ||
                                    s.nameId == StrId::STR_RIGHT_EDGE_UP || s.nameId == StrId::STR_RIGHT_EDGE_DOWN;
                           }),
            v.end());
  }
  if (!gpio.supportsMultiTouch()) {
    v.erase(std::remove_if(v.begin(), v.end(),
                           [](const SettingInfo& s) {
                             return s.nameId == StrId::STR_PINCH_FONT_RESIZE ||
                                    s.nameId == StrId::STR_TWO_FINGER_ROTATION ||
                                    s.nameId == StrId::STR_TWO_FINGER_SWIPE_UP ||
                                    s.nameId == StrId::STR_TWO_FINGER_SWIPE_DOWN ||
                                    s.nameId == StrId::STR_TWO_FINGER_SWIPE_LEFT ||
                                    s.nameId == StrId::STR_TWO_FINGER_SWIPE_RIGHT;
                           }),
            v.end());
  }
  for (auto& setting : v) {
    const bool isConfigurableSwipe =
        setting.nameId == StrId::STR_TWO_FINGER_SWIPE_UP || setting.nameId == StrId::STR_TWO_FINGER_SWIPE_DOWN ||
        setting.nameId == StrId::STR_TWO_FINGER_SWIPE_LEFT || setting.nameId == StrId::STR_TWO_FINGER_SWIPE_RIGHT ||
        setting.nameId == StrId::STR_LEFT_EDGE_UP || setting.nameId == StrId::STR_LEFT_EDGE_DOWN ||
        setting.nameId == StrId::STR_RIGHT_EDGE_UP || setting.nameId == StrId::STR_RIGHT_EDGE_DOWN;
    if (!isConfigurableSwipe) continue;
    if (!Frontlight.present()) {
      removeEnumRawValue(setting, CrossPointSettings::TWO_FINGER_SWIPE_INCREASE_BRIGHTNESS);
      removeEnumRawValue(setting, CrossPointSettings::TWO_FINGER_SWIPE_DECREASE_BRIGHTNESS);
      removeEnumRawValue(setting, CrossPointSettings::TWO_FINGER_SWIPE_INCREASE_WARMTH);
      removeEnumRawValue(setting, CrossPointSettings::TWO_FINGER_SWIPE_DECREASE_WARMTH);
    } else if (!Frontlight.hasColorTemperature()) {
      removeEnumRawValue(setting, CrossPointSettings::TWO_FINGER_SWIPE_INCREASE_WARMTH);
      removeEnumRawValue(setting, CrossPointSettings::TWO_FINGER_SWIPE_DECREASE_WARMTH);
    }
  }
  if (!UITheme::supportsCoverGrid()) {
    const auto themeIt =
        std::find_if(v.begin(), v.end(), [](const SettingInfo& s) { return s.nameId == StrId::STR_UI_THEME; });
    if (themeIt != v.end()) {
      removeEnumRawValue(*themeIt, static_cast<uint8_t>(CrossPointSettings::UI_THEME::COVER_GRID));
    }
  }
  if (hasTouch) {
    v.erase(std::remove_if(v.begin(), v.end(),
                           [](const SettingInfo& s) {
                             return s.nameId == StrId::STR_FRONT_BTN_FOLLOW_ORIENTATION ||
                                    s.nameId == StrId::STR_SUNLIGHT_FADING_FIX;
                           }),
            v.end());

    const auto themeIt =
        std::find_if(v.begin(), v.end(), [](const SettingInfo& s) { return s.nameId == StrId::STR_UI_THEME; });
    if (themeIt != v.end()) {
      removeEnumRawValue(*themeIt, static_cast<uint8_t>(CrossPointSettings::UI_THEME::CLASSIC));
      removeEnumRawValue(*themeIt, static_cast<uint8_t>(CrossPointSettings::UI_THEME::ROUNDEDRAFF));
    }
  }
  if (!gpio.hasHomeKey()) {
    v.erase(std::remove_if(v.begin(), v.end(),
                           [](const SettingInfo& s) {
                             return s.nameId == StrId::STR_IN_READER || s.nameId == StrId::STR_HOME_BUTTON_TAP ||
                                    s.nameId == StrId::STR_HOME_BUTTON_DOUBLE_TAP ||
                                    settingKeyIs(s, "homeButtonLongPressAction");
                           }),
            v.end());
    for (auto& setting : v) {
      if (settingKeyIs(setting, "shortPwrBtn") || settingKeyIs(setting, "longPwrBtn")) {
        removeEnumRawValue(setting, CrossPointSettings::TOGGLE_HOME_BUTTON_IN_READER);
      } else if (settingKeyIs(setting, "powerChordAction") || settingKeyIs(setting, "sideButtonChordAction")) {
        removeEnumRawValue(setting, shortcutRawValue(ShortcutOptionCatalog::ButtonChord,
                                                     CrossPointSettings::TOGGLE_HOME_BUTTON_IN_READER));
      }
    }
  }
  if (!Frontlight.present() || !gpio.hasTouch()) {
    for (auto& setting : v) {
      if (!settingKeyIs(setting, "shortPwrBtn") && !settingKeyIs(setting, "longPwrBtn") &&
          !settingKeyIs(setting, "powerChordAction") && !settingKeyIs(setting, "sideButtonChordAction")) {
        continue;
      }
      const auto catalog = settingKeyIs(setting, "powerChordAction") || settingKeyIs(setting, "sideButtonChordAction")
                               ? ShortcutOptionCatalog::ButtonChord
                               : ShortcutOptionCatalog::PowerButton;
      if (!Frontlight.present()) {
        removeEnumRawValue(setting, shortcutRawValue(catalog, CrossPointSettings::TOGGLE_FRONTLIGHT));
      }
      if (!gpio.hasTouch()) {
        removeEnumRawValue(setting, shortcutRawValue(catalog, CrossPointSettings::TOGGLE_TOUCHSCREEN));
      }
    }
  }
  if (!CrossPointSettings::isRefreshNeverAvailable()) {
    for (auto& setting : v) {
      if (setting.nameId == StrId::STR_REFRESH_FREQ) {
        removeEnumRawValue(setting, CrossPointSettings::REFRESH_NEVER);
      }
    }
  }
  if (registry && registry->getFamilyCount() > 0) {
    auto it = std::find_if(v.begin(), v.end(), [](const SettingInfo& s) { return s.nameId == StrId::STR_FONT_FAMILY; });
    if (it != v.end()) {
      *it = buildFontFamilySetting(registry);
    }
    auto fontSizeIt =
        std::find_if(v.begin(), v.end(), [](const SettingInfo& s) { return s.nameId == StrId::STR_FONT_SIZE; });
    if (fontSizeIt != v.end()) {
      *fontSizeIt = buildFontSizeSetting(registry);
    }
  }
  if (dictRegistry) {
    if (dictRegistry->count() > 0) {
      auto fontSizeIt =
          std::find_if(v.begin(), v.end(), [](const SettingInfo& s) { return s.nameId == StrId::STR_FONT_SIZE; });
      const size_t insertIndex =
          fontSizeIt == v.end() ? v.size() : static_cast<size_t>(std::distance(v.begin(), fontSizeIt) + 1);
      v.insert(v.begin() + insertIndex, buildDictionaryFontFamilySetting(registry));
      v.insert(v.begin() + insertIndex + 1, buildDictionaryFontSizeSetting(registry));
    }
    auto guideIt =
        std::find_if(v.begin(), v.end(), [](const SettingInfo& s) { return s.nameId == StrId::STR_GUIDE_READING; });
    const auto insertPos = guideIt == v.end() ? v.end() : guideIt + 1;
    v.insert(insertPos, buildDictionarySetting(*dictRegistry));
  }
  return v;
}

inline void addSettingByName(std::vector<SettingInfo>& target, const std::vector<SettingInfo>& allSettings,
                             StrId nameId) {
  const auto it = std::find_if(allSettings.begin(), allSettings.end(),
                               [nameId](const auto& setting) { return setting.nameId == nameId; });
  if (it != allSettings.end()) {
    target.push_back(*it);
  }
}

inline std::vector<SettingInfo> buildReaderSettingsParentList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> readerSettings;
  readerSettings.reserve(11);
  readerSettings.push_back(SettingInfo::Submenu(StrId::STR_READER_FONT_OPTIONS, SettingAction::ReaderFontOptions));
  readerSettings.push_back(SettingInfo::Submenu(StrId::STR_READER_PAGE_LAYOUT, SettingAction::ReaderPageLayout));
  readerSettings.push_back(SettingInfo::Action(StrId::STR_STATUS_BARS, SettingAction::CustomiseStatusBar));
  addSettingByName(readerSettings, allSettings, StrId::STR_PUBLISHER_PAGE_NUMBERS);
  addSettingByName(readerSettings, allSettings, StrId::STR_DISABLE_TOUCHSCREEN);
  addSettingByName(readerSettings, allSettings, StrId::STR_EMBEDDED_STYLE);
  addSettingByName(readerSettings, allSettings, StrId::STR_IMAGES);
  addSettingByName(readerSettings, allSettings, StrId::STR_DICTIONARY);
  addSettingByName(readerSettings, allSettings, StrId::STR_INDEXING_METHOD);
  return readerSettings;
}

// InkMux: Settings > MiniMux. Its switches, then Sync Now, Forget This Book's Story and MiniMux Status.
inline std::vector<SettingInfo> buildMiniMuxSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  settings.reserve(14);
  for (const auto& setting : allSettings) {
    // the OpenRouter key and model id are typed on the web settings page only
    if (setting.category == StrId::STR_CAT_MINIMUX && setting.type != SettingType::STRING) settings.push_back(setting);
  }
  settings.push_back(SettingInfo::Action(StrId::STR_MINIMUX_SYNC_NOW, SettingAction::MiniMuxSyncNow));
  settings.push_back(SettingInfo::Action(StrId::STR_MINIMUX_CHECK_KEY, SettingAction::MiniMuxCheckKey));
  settings.push_back(SettingInfo::Action(StrId::STR_MINIMUX_FORGET, SettingAction::MiniMuxForgetStory));
  settings.push_back(SettingInfo::Action(StrId::STR_MINIMUX_STATUS, SettingAction::MiniMuxStatus));
  return settings;
}

inline std::vector<SettingInfo> buildBookReaderSettingsParentList(const std::vector<SettingInfo>& allSettings) {
  auto settings = buildReaderSettingsParentList(allSettings);
  settings.erase(
      std::remove_if(settings.begin(), settings.end(),
                     [](const SettingInfo& setting) { return setting.nameId == StrId::STR_DISABLE_TOUCHSCREEN; }),
      settings.end());
  return settings;
}

inline std::vector<SettingInfo> buildReaderFontSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  settings.reserve(16);
  addSettingByName(settings, allSettings, StrId::STR_FONT_FAMILY);
  addSettingByName(settings, allSettings, StrId::STR_FONT_SIZE);
  addSettingByName(settings, allSettings, StrId::STR_PUBLISHER_FONTS);
  addSettingByName(settings, allSettings, StrId::STR_DICTIONARY_FONT);
  addSettingByName(settings, allSettings, StrId::STR_DICTIONARY_FONT_SIZE);
  addSettingByName(settings, allSettings, StrId::STR_LINE_SPACING);
  addSettingByName(settings, allSettings, StrId::STR_WORD_SPACING);
  addSettingByName(settings, allSettings, StrId::STR_CHARACTER_SPACING);
  addSettingByName(settings, allSettings, StrId::STR_TEXT_AA);
#if FREEINK_DEVICE_EEGO_A4
  addSettingByName(settings, allSettings, StrId::STR_TWO_TONE_TEXT_AA);
#endif
  addSettingByName(settings, allSettings, StrId::STR_TEXT_DARKNESS);
  addSettingByName(settings, allSettings, StrId::STR_FOCUS_READING);
  addSettingByName(settings, allSettings, StrId::STR_GUIDE_READING);
  addSettingByName(settings, allSettings, StrId::STR_RULED_LINES);
  settings.push_back(SettingInfo::Action(StrId::STR_DOWNLOAD_FONTS, SettingAction::DownloadFonts));
  addSettingByName(settings, allSettings, StrId::STR_SD_FONT_SIZE_RANGE);
  return settings;
}

inline std::vector<SettingInfo> buildReaderPageLayoutSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  settings.reserve(7);
  addSettingByName(settings, allSettings, StrId::STR_ORIENTATION);
  addSettingByName(settings, allSettings, StrId::STR_SCREEN_MARGIN);
  addSettingByName(settings, allSettings, StrId::STR_PARA_ALIGNMENT);
  addSettingByName(settings, allSettings, StrId::STR_HYPHENATION);
  settings.push_back(SettingInfo::Action(StrId::STR_HYPHENATION_PACKS, SettingAction::ManageHyphenation));
  addSettingByName(settings, allSettings, StrId::STR_EXTRA_SPACING);
  addSettingByName(settings, allSettings, StrId::STR_FORCE_PARAGRAPH_INDENTS);
  return settings;
}

inline std::vector<SettingInfo> buildReaderScreenMarginSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  settings.reserve(2);
  addSettingByName(settings, allSettings, StrId::STR_TOP_BOTTOM);
  addSettingByName(settings, allSettings, StrId::STR_LEFT_RIGHT);
  return settings;
}

inline void addSettingByKey(std::vector<SettingInfo>& target, const std::vector<SettingInfo>& allSettings,
                            const char* key) {
  const auto it = std::find_if(allSettings.begin(), allSettings.end(),
                               [key](const auto& setting) { return settingKeyIs(setting, key); });
  if (it != allSettings.end()) {
    target.push_back(*it);
  }
}

inline bool hasSettingByName(const std::vector<SettingInfo>& allSettings, StrId nameId) {
  return std::any_of(allSettings.begin(), allSettings.end(),
                     [nameId](const auto& setting) { return setting.nameId == nameId; });
}

inline bool hasSideButtonChordSetting(const std::vector<SettingInfo>& allSettings) {
  return deviceSupportsSideButtonChord(gpio) && hasSettingByName(allSettings, StrId::STR_SIDE_BUTTON_CHORD);
}

// Controls submenus that only the Metalio E-Ink 4 Plus has (Select Button and
// Front Buttons for its bezel keys), and their row counts.
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
inline constexpr size_t PLUS_CONTROLS_SUBMENU_COUNT = 2;
inline constexpr size_t PLUS_CONTROLS_HAPTIC_ROW_COUNT = 2;
inline constexpr size_t PLUS_FRONT_BUTTON_ROW_COUNT = 7;
inline constexpr size_t PLUS_SELECT_BUTTON_ROW_COUNT = 3;
#else
inline constexpr size_t PLUS_CONTROLS_SUBMENU_COUNT = 0;
inline constexpr size_t PLUS_CONTROLS_HAPTIC_ROW_COUNT = 0;
#endif

// Submenus whose rows are grouped under one section header per button.
inline bool controlsSubmenuGroupsByButton(const SettingAction submenu) {
  return submenu == SettingAction::ControlsSideButtons ||
         (PLUS_CONTROLS_SUBMENU_COUNT != 0 && submenu == SettingAction::ControlsFrontButtons);
}

// A short paragraph under a Controls submenu's title, for what its rows cannot
// say. Only the Metalio E-Ink 4 Plus has one: its touch controller reads two
// fingers at the same height as one, which Two-finger Swipe has to tell.
template <typename Screen>
void drawControlsSubmenuNote(Screen& screen, const SettingAction submenu, const int16_t sidePadding,
                             const int16_t gap) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (submenu != SettingAction::ControlsTwoFingerSwipe) return;
  auto style = screen.theme().smallText;
  const char* text = tr(STR_TWO_FINGER_SWIPE_NOTE);
  const int width = screen.body().width - sidePadding * 2;
  if (width <= 0) return;
  // Wrapping at words needs a little more room than the bare width divided out.
  const int textWidth = screen.target().measureText(style.font, text, style).width;
  const int lines = std::clamp((textWidth + textWidth / 8 + width - 1) / width, 1, 4);
  style.maxLines = static_cast<uint8_t>(lines);
  auto rect = screen.takeTop(static_cast<int16_t>(lines * screen.target().lineHeight(style.font)), gap);
  rect.x = static_cast<int16_t>(rect.x + sidePadding);
  rect.width = static_cast<int16_t>(width);
  screen.target().text(rect, text, style);
#else
  (void)screen;
  (void)submenu;
  (void)sidePadding;
  (void)gap;
#endif
}

// A copy of a setting under another row label, for a submenu whose section or
// title already says which button the row belongs to.
inline void addSettingByKeyAs(std::vector<SettingInfo>& target, const std::vector<SettingInfo>& allSettings,
                              const char* key, const StrId displayNameId) {
  const size_t before = target.size();
  addSettingByKey(target, allSettings, key);
  if (target.size() != before) target.back().nameId = displayNameId;
}

inline std::vector<SettingInfo> buildControlsSettingsParentList(const std::vector<SettingInfo>& allSettings) {
  const bool hasTiltPageTurnSetting = hasSettingByName(allSettings, StrId::STR_TILT_PAGE_TURN);
  const bool hasTiltPageTurnDirectionSetting = hasSettingByName(allSettings, StrId::STR_TILT_PAGE_TURN_DIRECTION);
  const bool hasTiltNextPageOnlySetting = hasSettingByName(allSettings, StrId::STR_TILT_NEXT_PAGE_ONLY);
  const bool hasTiltSensitivitySetting = hasSettingByName(allSettings, StrId::STR_TILT_SENSITIVITY);
  const bool hasTapsGestures = hasSettingByName(allSettings, StrId::STR_NEXT_PAGE);
  const bool hasFrontButtons = deviceHasFrontButtons();
  const bool hasHomeKey = gpio.hasHomeKey();

  std::vector<SettingInfo> settings;
  settings.reserve(3 + SLIDE_SWITCH_SETTINGS_COUNT + PLUS_CONTROLS_SUBMENU_COUNT + PLUS_CONTROLS_HAPTIC_ROW_COUNT +
                   (hasHomeKey ? 1u : 0u) + (hasFrontButtons ? 2u : 0u) + (hasTiltPageTurnSetting ? 1u : 0u) +
                   (hasTiltPageTurnDirectionSetting ? 1u : 0u) + (hasTiltNextPageOnlySetting ? 1u : 0u) +
                   (hasTiltSensitivitySetting ? 1u : 0u) + (hasTapsGestures ? 1u : 0u));
  if (hasHomeKey) {
    settings.push_back(SettingInfo::Submenu(StrId::STR_HOME_BUTTON, SettingAction::ControlsHomeButton));
  }
  settings.push_back(SettingInfo::Submenu(powerButtonNameId(), SettingAction::ControlsPowerButton));
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // The Select key above the volume keys, then the bezel's two page keys.
  settings.push_back(SettingInfo::Submenu(StrId::STR_SELECT_BUTTON, SettingAction::ControlsSelectButton));
  settings.push_back(SettingInfo::Submenu(StrId::STR_FRONT_BUTTONS, SettingAction::ControlsFrontButtons));
#endif
  if (hasFrontButtons) {
    settings.push_back(SettingInfo::Submenu(StrId::STR_FRONT_BUTTONS, SettingAction::ControlsFrontButtons));
  }
  settings.push_back(SettingInfo::Submenu(sideButtonsNameId(), SettingAction::ControlsSideButtons));
  settings.push_back(SettingInfo::Action(StrId::STR_QUICK_ACTIONS, SettingAction::QuickActions));
  if (hasTapsGestures) {
    settings.push_back(SettingInfo::Submenu(StrId::STR_TAPS_AND_GESTURES, SettingAction::ControlsTapsGestures));
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  addSettingByKey(settings, allSettings, "hapticFeedback");
  addSettingByKey(settings, allSettings, "hapticIntensity");
#endif
  if (hasTiltPageTurnSetting) addSettingByName(settings, allSettings, StrId::STR_TILT_PAGE_TURN);
  if (hasTiltPageTurnDirectionSetting) addSettingByName(settings, allSettings, StrId::STR_TILT_PAGE_TURN_DIRECTION);
  if (hasTiltSensitivitySetting) addSettingByName(settings, allSettings, StrId::STR_TILT_SENSITIVITY);
  if (hasTiltNextPageOnlySetting) addSettingByName(settings, allSettings, StrId::STR_TILT_NEXT_PAGE_ONLY);
  if (hasFrontButtons) addSettingByKey(settings, allSettings, "menuNavigation");
#if FREEINK_DEVICE_PICCO
  addSettingByKey(settings, allSettings, "slideSwitchAction");
#endif
  return settings;
}

inline std::vector<SettingInfo> buildControlsTapsGesturesSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  const bool hasPinch = hasSettingByName(allSettings, StrId::STR_PINCH_FONT_RESIZE);
  const bool hasRotation = hasSettingByName(allSettings, StrId::STR_TWO_FINGER_ROTATION);
  const bool hasTwoFingerSwipe = hasSettingByName(allSettings, StrId::STR_TWO_FINGER_SWIPE_UP);
  const bool hasEdgeGestures = hasSettingByName(allSettings, StrId::STR_LEFT_EDGE_UP);
  settings.reserve(6 + (hasPinch ? 1u : 0u) + (hasRotation ? 1u : 0u) + (hasTwoFingerSwipe ? 1u : 0u) +
                   (hasEdgeGestures ? 1u : 0u));
  addSettingByName(settings, allSettings, StrId::STR_NEXT_PAGE);
  addSettingByName(settings, allSettings, StrId::STR_PREV_PAGE);
  addSettingByName(settings, allSettings, StrId::STR_WORD_HOLD_ACTION);
  addSettingByName(settings, allSettings, StrId::STR_WORD_HOLD_TIME);
  if (hasPinch) addSettingByName(settings, allSettings, StrId::STR_PINCH_FONT_RESIZE);
  if (hasRotation) addSettingByName(settings, allSettings, StrId::STR_TWO_FINGER_ROTATION);
  addSettingByName(settings, allSettings, StrId::STR_TAP_HIDE_STATUS_BAR);
  if (hasTwoFingerSwipe) {
    settings.push_back(SettingInfo::Submenu(StrId::STR_TWO_FINGER_SWIPE, SettingAction::ControlsTwoFingerSwipe));
  }
  if (hasEdgeGestures) {
    settings.push_back(SettingInfo::Submenu(StrId::STR_EDGE_GESTURES, SettingAction::ControlsEdgeGestures));
  }
  return settings;
}

inline std::vector<SettingInfo> buildControlsTwoFingerSwipeSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  settings.reserve(4);
  addSettingByName(settings, allSettings, StrId::STR_TWO_FINGER_SWIPE_UP);
  addSettingByName(settings, allSettings, StrId::STR_TWO_FINGER_SWIPE_DOWN);
  addSettingByName(settings, allSettings, StrId::STR_TWO_FINGER_SWIPE_LEFT);
  addSettingByName(settings, allSettings, StrId::STR_TWO_FINGER_SWIPE_RIGHT);
  return settings;
}

inline std::vector<SettingInfo> buildControlsEdgeGestureSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  if (!hasSettingByName(allSettings, StrId::STR_LEFT_EDGE_UP)) return settings;
  settings.reserve(6);
  settings.push_back(SettingInfo::SectionHeader(StrId::STR_LEFT_EDGE));
  addSettingByName(settings, allSettings, StrId::STR_LEFT_EDGE_UP);
  addSettingByName(settings, allSettings, StrId::STR_LEFT_EDGE_DOWN);
  settings.push_back(SettingInfo::SectionHeader(StrId::STR_RIGHT_EDGE));
  addSettingByName(settings, allSettings, StrId::STR_RIGHT_EDGE_UP);
  addSettingByName(settings, allSettings, StrId::STR_RIGHT_EDGE_DOWN);
  return settings;
}

inline std::vector<SettingInfo> buildControlsHomeButtonSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  settings.reserve(4);
  addSettingByName(settings, allSettings, StrId::STR_IN_READER);
  addSettingByName(settings, allSettings, StrId::STR_HOME_BUTTON_TAP);
  addSettingByName(settings, allSettings, StrId::STR_HOME_BUTTON_DOUBLE_TAP);
  addSettingByKey(settings, allSettings, "homeButtonLongPressAction");
  return settings;
}

inline std::vector<SettingInfo> buildControlsPowerSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  settings.reserve(4);
  addSettingByKey(settings, allSettings, "shortPwrBtn");
  addSettingByKey(settings, allSettings, "longPwrBtn");
  if (SETTINGS.shortPwrBtn == CrossPointSettings::SHORT_PWRBTN::FOOTNOTES ||
      SETTINGS.longPwrBtn == CrossPointSettings::SHORT_PWRBTN::FOOTNOTES ||
      SETTINGS.longPressMenuAction == CrossPointSettings::LONG_PRESS_MENU_ACTION::LONG_MENU_FOOTNOTES ||
      SETTINGS.longPressBackAction == CrossPointSettings::LONG_PRESS_MENU_ACTION::LONG_MENU_FOOTNOTES) {
    addSettingByName(settings, allSettings, StrId::STR_PWR_BTN_FOOTNOTE_BACK);
  }
  addSettingByName(settings, allSettings, powerChordNameId());
  return settings;
}

// The Select key (Metalio E-Ink 4 Plus). Empty on every other board.
inline std::vector<SettingInfo> buildControlsSelectButtonSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  settings.reserve(PLUS_SELECT_BUTTON_ROW_COUNT);
  addSettingByKey(settings, allSettings, "selectButtonShort");
  addSettingByKey(settings, allSettings, "selectButtonDouble");
  // The key is read as Confirm, so its long press is the reader's long-press Confirm action.
  addSettingByKeyAs(settings, allSettings, "longPressMenuAction", StrId::STR_LONG_PRESS_ACTION);
#else
  (void)allSettings;
#endif
  return settings;
}

inline std::vector<SettingInfo> buildControlsFrontButtonSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // The bezel's two page keys. Nothing to remap: each has a short and a long action.
  settings.reserve(PLUS_FRONT_BUTTON_ROW_COUNT);
  addSettingByKey(settings, allSettings, "bezelKeysOrientationAware");
  settings.push_back(SettingInfo::SectionHeader(StrId::STR_DIR_LEFT));
  addSettingByKey(settings, allSettings, "frontButtonLeftShort");
  addSettingByKeyAs(settings, allSettings, "frontButtonLeftLong", StrId::STR_LONG_PRESS_ACTION);
  settings.push_back(SettingInfo::SectionHeader(StrId::STR_DIR_RIGHT));
  addSettingByKey(settings, allSettings, "frontButtonRightShort");
  addSettingByKeyAs(settings, allSettings, "frontButtonRightLong", StrId::STR_LONG_PRESS_ACTION);
  return settings;
#else
  settings.reserve(7);
  settings.push_back(SettingInfo::Action(StrId::STR_REMAP_FRONT_BUTTONS, SettingAction::RemapFrontButtons));
  settings.push_back(
      SettingInfo::Action(StrId::STR_REMAP_FRONT_BUTTONS_READER, SettingAction::RemapFrontButtonsReader));
  addSettingByKey(settings, allSettings, "frontButtonOrientationAware");
  addSettingByKey(settings, allSettings, "frontButtonLeftLong");
  addSettingByKey(settings, allSettings, "frontButtonRightLong");
  addSettingByName(settings, allSettings, StrId::STR_LONG_PRESS_BACK_ACTION);
  addSettingByName(settings, allSettings, StrId::STR_LONG_PRESS_MENU_ACTION);
  return settings;
#endif
}

inline std::vector<SettingInfo> buildControlsSideButtonSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  if (deviceUsesTwoKeyNavigation()) {
    // IO48 is the T5's only side key, delivered as Down: no Up section, no
    // orientation swap (it would turn IO48 into Up), no Up + Down chord.
    settings.reserve(2);
    addSettingByKey(settings, allSettings, "sideButtonDownShort");
    addSettingByKey(settings, allSettings, "sideButtonDownLong");
    return settings;
  }
  const bool hasChord = hasSideButtonChordSetting(allSettings);
  settings.reserve(8 + (hasChord ? 1u : 0u));
  addSettingByKey(settings, allSettings, "sideButtonOrientationAware");
  if (hasChord) {
    addSettingByName(settings, allSettings, StrId::STR_SIDE_BUTTON_CHORD);
  }
  settings.push_back(SettingInfo::SectionHeader(StrId::STR_DIR_LEFT));
  addSettingByKey(settings, allSettings, "sideButtonUpShort");
  addSettingByKey(settings, allSettings, "sideButtonUpLong");
  settings.push_back(SettingInfo::SectionHeader(StrId::STR_DIR_RIGHT));
  addSettingByKey(settings, allSettings, "sideButtonDownShort");
  addSettingByKey(settings, allSettings, "sideButtonDownLong");
  return settings;
}

inline std::vector<SettingInfo> buildGroupedDisplaySettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> displaySettings;
  displaySettings.reserve(10 +
                          (SETTINGS.slideSwitchControlsDarkMode() ? 0
                           : SETTINGS.darkModeScheduleEnabled     ? 3
                                                                  : 1) +
                          (PANEL_VCOM_SETTINGS_COUNT ? 1 : 0) + PAGE_TURN_ANIMATION_SETTINGS_COUNT);

  auto addDisplaySetting = [&](StrId nameId) {
    const auto it = std::find_if(allSettings.begin(), allSettings.end(),
                                 [nameId](const auto& setting) { return setting.nameId == nameId; });
    if (it != allSettings.end()) {
      displaySettings.push_back(*it);
    }
  };

  displaySettings.push_back(SettingInfo::Submenu(StrId::STR_SLEEP_SCREEN, SettingAction::DisplaySleepScreen));
  if (Frontlight.present()) {
    displaySettings.push_back(SettingInfo::Submenu(StrId::STR_FRONTLIGHT, SettingAction::DisplayFrontlight));
  }
  displaySettings.push_back(SettingInfo::Action(StrId::STR_STATUS_BAR, SettingAction::DisplayStatusBar));
  displaySettings.push_back(SettingInfo::Action(StrId::STR_SCREEN_CALIBRATION, SettingAction::ScreenCalibration));
  addDisplaySetting(StrId::STR_REFRESH_FREQ);
  addDisplaySetting(StrId::STR_READER_DARK_MODE);
  if (!SETTINGS.slideSwitchControlsDarkMode()) {
    addDisplaySetting(StrId::STR_DARK_MODE_SCHEDULE);
    if (SETTINGS.darkModeScheduleEnabled) {
      addDisplaySetting(StrId::STR_DARK_MODE_ON_AT);
      addDisplaySetting(StrId::STR_DARK_MODE_OFF_AT);
    }
  }
  addDisplaySetting(StrId::STR_UI_THEME);
  if (SETTINGS.supportsLibraryFileBrowserSwap()) {
    addDisplaySetting(StrId::STR_SWAP_LIBRARY_FILE_BROWSER);
  }
  addDisplaySetting(StrId::STR_UI_SCALE);
  addDisplaySetting(StrId::STR_SUNLIGHT_FADING_FIX);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  addSettingByKey(displaySettings, allSettings, "pageTurnAnimation");
  addSettingByKey(displaySettings, allSettings, "panelVcom");
#endif

  return displaySettings;
}

inline std::vector<SettingInfo> buildDisplayFrontlightSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  settings.reserve(4);

  auto addDisplaySetting = [&](const StrId nameId) {
    const auto it = std::find_if(allSettings.begin(), allSettings.end(),
                                 [nameId](const auto& setting) { return setting.nameId == nameId; });
    if (it != allSettings.end()) settings.push_back(*it);
  };

  addDisplaySetting(StrId::STR_RESTORE_LIGHT_ON_WAKE);
  if (halClock.isAvailable()) {
    addDisplaySetting(StrId::STR_FRONTLIGHT_SCHEDULE);
    addDisplaySetting(StrId::STR_START);
    addDisplaySetting(StrId::STR_END);
  }
  return settings;
}

inline std::vector<SettingInfo> buildDisplaySleepSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> sleepSettings;
  sleepSettings.reserve(4);

  auto addSleepSetting = [&](StrId nameId, StrId displayNameId) {
    const auto it = std::find_if(allSettings.begin(), allSettings.end(),
                                 [nameId](const auto& setting) { return setting.nameId == nameId; });
    if (it != allSettings.end()) {
      sleepSettings.push_back(*it);
      sleepSettings.back().nameId = displayNameId;
    }
  };

  addSleepSetting(StrId::STR_SLEEP_SCREEN, StrId::STR_SLEEP_SCREEN_WALLPAPER);
  addSleepSetting(StrId::STR_SLEEP_COVER_MODE, StrId::STR_SLEEP_COVER_MODE);
  addSleepSetting(StrId::STR_SLEEP_COVER_FILTER, StrId::STR_SLEEP_COVER_FILTER);
  addSleepSetting(StrId::STR_QUICK_RESUME_TIMEOUT, StrId::STR_QUICK_RESUME_TIMEOUT);

  return sleepSettings;
}

inline std::vector<SettingInfo> buildSystemSettingsParentList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> systemSettings;
  systemSettings.reserve(13);
  systemSettings.push_back(SettingInfo::Submenu(StrId::STR_SYSTEM_DEVICE, SettingAction::SystemDevice));
  systemSettings.push_back(SettingInfo::Submenu(StrId::STR_SYSTEM_FILES_CACHE, SettingAction::SystemFilesCache));
  systemSettings.push_back(SettingInfo::Submenu(StrId::STR_READING_STATS, SettingAction::SystemReadingStats));
  systemSettings.push_back(SettingInfo::Submenu(StrId::STR_SYSTEM_ADVANCED, SettingAction::SystemAdvanced));
  if (deviceSupportsChargePreparation())
    systemSettings.push_back(
        SettingInfo::Action(StrId::STR_PREPARE_BOOKS_CHARGING, SettingAction::PrepareBooksCharging));
  systemSettings.push_back(SettingInfo::Action(StrId::STR_WIFI_NETWORKS, SettingAction::Network));
  systemSettings.push_back(SettingInfo::Action(StrId::STR_SYNC_SERVER, SettingAction::KOReaderSync));
  systemSettings.push_back(SettingInfo::Action(StrId::STR_OPDS_SERVERS, SettingAction::OPDSBrowser));
  systemSettings.push_back(SettingInfo::Action(StrId::STR_PLUGINS, SettingAction::Plugins));
#if !FREEINK_DEVICE_PICCO
  // Picco retains the vendor recovery slot and has no spare application slot.
  systemSettings.push_back(SettingInfo::Action(StrId::STR_CHECK_UPDATES, SettingAction::CheckForUpdates));
  systemSettings.push_back(SettingInfo::Action(StrId::STR_SD_FIRMWARE_UPDATE, SettingAction::SdFirmwareUpdate));
#endif
  systemSettings.push_back(SettingInfo::Action(StrId::STR_RELEASE_NOTES, SettingAction::ReleaseNotes));
#if INKMUX_DEVICE
  // BQ27220 fuel-gauge readings (BatteryInfoActivity).
  systemSettings.push_back(SettingInfo::Action(StrId::STR_BATTERY, SettingAction::BatteryInfo));
#endif
  systemSettings.push_back(SettingInfo::Action(StrId::STR_ABOUT, SettingAction::About));
  return systemSettings;
}

inline std::vector<SettingInfo> buildSystemAdvancedSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
#if FREEINK_DEVICE_EEGO_A4
  settings.reserve(3);
#else
  settings.reserve(2);
#endif
  addSettingByKey(settings, allSettings, "wifiTransmitPower");
  addSettingByKey(settings, allSettings, "batteryLogging");
#if FREEINK_DEVICE_EEGO_A4
  settings.push_back(SettingInfo::Action(StrId::STR_EEGO_DISPLAY_CALIBRATION, SettingAction::EegoDisplayCalibration));
#endif
  return settings;
}

inline std::vector<SettingInfo> buildSystemDeviceSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  settings.reserve(11);
  addSettingByName(settings, allSettings, StrId::STR_DEVICE_NAME);
  addSettingByName(settings, allSettings, StrId::STR_TIME_TO_SLEEP);
  addSettingByName(settings, allSettings, StrId::STR_CUSTOM_BOOTSCREEN);
#if defined(FREEINK_DEVICE_LILYGO) && FREEINK_DEVICE_LILYGO
  addSettingByName(settings, allSettings, StrId::STR_TIMEOUT_ACTION);
#endif
  settings.push_back(SettingInfo::Action(StrId::STR_LANGUAGE, SettingAction::Language));
  settings.push_back(SettingInfo::Action(StrId::STR_DOWNLOAD_LANGUAGES, SettingAction::DownloadLanguages));
#if CROSSINK_SCALABLE_FONTS
  settings.push_back(SettingInfo::Action(StrId::STR_FILENAME_FALLBACK_FONT, SettingAction::FilenameFallbackFont));
#endif
  settings.push_back(SettingInfo::Action(StrId::STR_KEYBOARD_LAYOUTS, SettingAction::KeyboardLayouts));
  if (halClock.isAvailable()) {
    addSettingByName(settings, allSettings, StrId::STR_CLOCK_FORMAT);
    addSettingByName(settings, allSettings, StrId::STR_CLOCK_UTC_OFFSET);
    addSettingByName(settings, allSettings, StrId::STR_DATE_FORMAT);
    addSettingByName(settings, allSettings, StrId::STR_DATE_SEPARATOR);
    settings.push_back(SettingInfo::Action(StrId::STR_CLOCK_SYNC_NOW, SettingAction::ClockSync));
  }
  return settings;
}

inline std::vector<SettingInfo> buildSystemFilesCacheSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  settings.reserve(6);
  addSettingByName(settings, allSettings, StrId::STR_SHOW_HIDDEN_FILES);
  addSettingByName(settings, allSettings, StrId::STR_HIDE_FILE_EXTENSION);
  addSettingByName(settings, allSettings, StrId::STR_FILE_BROWSER_DISPLAY);
  addSettingByName(settings, allSettings, StrId::STR_REMOVE_READ_FROM_RECENTS);
  addSettingByName(settings, allSettings, StrId::STR_MOVE_FINISHED_TO_READ);
  settings.push_back(SettingInfo::Action(StrId::STR_CLEAR_READING_CACHE, SettingAction::ClearCache));
  return settings;
}

inline std::vector<SettingInfo> buildFileBrowserSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  settings.reserve(3);
  addSettingByName(settings, allSettings, StrId::STR_SHOW_HIDDEN_FILES);
  addSettingByName(settings, allSettings, StrId::STR_HIDE_FILE_EXTENSION);
  addSettingByName(settings, allSettings, StrId::STR_FILE_BROWSER_DISPLAY);
  return settings;
}

inline std::vector<SettingInfo> buildSystemReadingStatsSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  settings.reserve(3);
  addSettingByName(settings, allSettings, StrId::STR_TRACK_READING_STATS);
  if (!SETTINGS.shouldTrackReadingStats()) return settings;
  settings.push_back(SettingInfo::Submenu(StrId::STR_ALL_TIME_STATS, SettingAction::SystemGlobalStats));
  addSettingByName(settings, allSettings, StrId::STR_IDLE_TIME_THRESHOLD);
  return settings;
}

inline std::vector<SettingInfo> buildSystemGlobalStatsSettingsList(const std::vector<SettingInfo>& allSettings) {
  std::vector<SettingInfo> settings;
  settings.reserve(3);
  if (halClock.isAvailable()) {
    addSettingByName(settings, allSettings, StrId::STR_AUTO_BACKUP_STATS);
  }
  settings.push_back(SettingInfo::Action(StrId::STR_BACKUP_NOW, SettingAction::BackupStats));
  settings.push_back(SettingInfo::Action(StrId::STR_RESET_ALL_TIME_STATS, SettingAction::ResetGlobalStats));
  return settings;
}
