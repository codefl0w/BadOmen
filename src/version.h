#pragma once

#include <cstdint>
#include <cstring>
#include <string>

namespace badomen {

// App version and build ID metadata.
inline constexpr const wchar_t* kAppName = L"BadOmen";
inline constexpr const wchar_t* kAppVersion = L"v0.3.0";
inline constexpr const wchar_t* kBuildIdPrefix = L"1108"; // Let all see, a symbol to me, one that keeps me here, but for how much longer?
inline constexpr const wchar_t* kAuthorName = L"fl0w";
inline constexpr const wchar_t* kAuthorWebsite = L"https://codefl0w.xyz";
inline constexpr const wchar_t* kDonateUrl = L"https://buymeacoffee.com/fl0w";

// 5-click easter egg popup on the About tab version badge.
inline constexpr int kEasterEggClicksRequired = 5;
inline constexpr const wchar_t* kEasterEggTitle = L"I miss you";
inline constexpr const wchar_t* kEasterEggMessage =
    L"I must apologize for everything, even for those I cannot control\n"
    L"If one day, a speck of our memories bring joy once more,\n"
    L"You know where to find me\n"
    L"For you'll always be\n"
    L"my honey";

// Parses C++ __DATE__ ("Mmm DD YYYY", e.g. "Dec 29 2026") into "1108YYMMDD" ("1108261229").
inline std::wstring BuildIdFromDate(const char* date_str) {
    if (!date_str || std::strlen(date_str) < 11) return std::wstring(kBuildIdPrefix) + L"000000";

    auto is_digit = [](char c) { return c >= '0' && c <= '9'; };
    if ((date_str[4] != ' ' && !is_digit(date_str[4])) || !is_digit(date_str[5]) ||
        !is_digit(date_str[9]) || !is_digit(date_str[10])) {
        return std::wstring(kBuildIdPrefix) + L"000000";
    }

    const char* months[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    int mm = 1;
    for (int i = 0; i < 12; ++i) {
        if (date_str[0] == months[i][0] &&
            date_str[1] == months[i][1] &&
            date_str[2] == months[i][2]) {
            mm = i + 1;
            break;
        }
    }

    int dd = (date_str[4] == ' ' ? 0 : (date_str[4] - '0') * 10) + (date_str[5] - '0');
    int yy = (date_str[9] - '0') * 10 + (date_str[10] - '0');

    wchar_t buf[16]{};
    swprintf_s(buf, L"%s%02d%02d%02d", kBuildIdPrefix, yy, mm, dd);
    return buf;
}

inline std::wstring GetAppBuildId() {
    return BuildIdFromDate(__DATE__);
}

}  // namespace badomen
