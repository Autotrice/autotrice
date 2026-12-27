#ifndef SERVATRICE_IMAGE_MAGIC_H
#define SERVATRICE_IMAGE_MAGIC_H

#include <QByteArray>

namespace servatrice
{

/// True when @p bytes start with a PNG or JPEG signature.
inline bool looksLikePngOrJpeg(const QByteArray &bytes)
{
    static const QByteArray png("\x89PNG\r\n\x1a\n", 8);
    return bytes.startsWith(png) || bytes.startsWith(QByteArray("\xff\xd8\xff", 3));
}

} // namespace servatrice

#endif
