#ifndef STRING_LIMITS_H
#define STRING_LIMITS_H

#include <QString>
#include <algorithm>
#include <string>

/** @brief Max size for short strings, like names and things that are generally a single phrase. */
constexpr int MAX_NAME_LENGTH = 0xff;
/** @brief Max size for chat messages and text contents. */
constexpr int MAX_TEXT_LENGTH = 0xfff;
/** @brief Max size for deck files and pictures (about 2 megabytes). */
constexpr int MAX_FILE_LENGTH = 0x1fffff;

/** @brief How many leading bytes of UTF-8 text fit in @p maxBytes without cutting a character in half. */
inline int utf8PrefixLength(const std::string &_string, int maxBytes)
{
    if (int(_string.size()) <= maxBytes) {
        return int(_string.size());
    }
    int end = maxBytes;
    // a character is at most four bytes, so at most three continuation bytes precede a boundary
    for (int back = 0; back < 3 && end > 0 && (static_cast<unsigned char>(_string[end]) & 0xC0) == 0x80; ++back) {
        --end;
    }
    return end;
}
/** @brief Returns a QString from a std::string, truncated to at most MAX_NAME_LENGTH bytes. */
inline QString nameFromStdString(const std::string &_string)
{
    return QString::fromUtf8(_string.data(), utf8PrefixLength(_string, MAX_NAME_LENGTH));
}
/** @brief Returns a QString from a std::string, truncated to at most MAX_TEXT_LENGTH bytes. */
inline QString textFromStdString(const std::string &_string)
{
    return QString::fromUtf8(_string.data(), utf8PrefixLength(_string, MAX_TEXT_LENGTH));
}
/** @brief Returns a QString from a std::string, truncated to at most MAX_TEXT_LENGTH bytes, keeping the tail. */
inline QString textTailFromStdString(const std::string &_string)
{
    if (int(_string.size()) <= MAX_TEXT_LENGTH) {
        return QString::fromUtf8(_string.data(), int(_string.size()));
    }

    int start = int(_string.size()) - MAX_TEXT_LENGTH;
    while (start < int(_string.size()) && (static_cast<unsigned char>(_string[start]) & 0xC0) == 0x80) {
        ++start;
    }
    return QString::fromUtf8(_string.data() + start, int(_string.size()) - start);
}
/** @brief Returns a QString from a std::string, truncated to at most MAX_FILE_LENGTH bytes. */
inline QString fileFromStdString(const std::string &_string)
{
    return QString::fromUtf8(_string.data(), utf8PrefixLength(_string, MAX_FILE_LENGTH));
}

#endif // STRING_LIMITS_H
