#include "server_icon.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QImage>
#include <QImageReader>
#include <QUrl>
#include <cstring>

namespace servericon
{

namespace
{

bool looksLikePngOrJpeg(const QByteArray &bytes)
{
    static const QByteArray png("\x89PNG\r\n\x1a\n", 8);
    return bytes.startsWith(png) || bytes.startsWith(QByteArray("\xff\xd8\xff", 3));
}

bool hasUnsafeUrlChar(const QString &s)
{
    for (const QChar c : s) {
        if (c.unicode() < 0x20 || c.unicode() == 0x7f || c.isSpace()) {
            return true;
        }
        if (c == QLatin1Char('<') || c == QLatin1Char('>') || c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            return true;
        }
    }
    return false;
}

} // namespace

Prepared prepareImage(const QByteArray &upload, const Limits &limits)
{
    Prepared result;
    if (upload.isEmpty()) {
        result.rejection = Rejection::NotAnImage;
        return result;
    }
    if (upload.size() > limits.maxBytes) {
        result.rejection = Rejection::TooLarge;
        return result;
    }
    if (!looksLikePngOrJpeg(upload)) {
        result.rejection = Rejection::NotAnImage;
        return result;
    }

    QBuffer buffer;
    buffer.setData(upload);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setDecideFormatFromContent(true);
    const QByteArray format = reader.format();
    if (format != "png" && format != "jpeg") {
        result.rejection = Rejection::NotAnImage;
        return result;
    }

    const QSize headerSize = reader.size();
    if (!headerSize.isValid() || headerSize.width() <= 0 || headerSize.height() <= 0) {
        result.rejection = Rejection::NotAnImage;
        return result;
    }
    if (headerSize.width() > limits.maxDimension || headerSize.height() > limits.maxDimension) {
        result.rejection = Rejection::TooLarge;
        return result;
    }

    QImage image = reader.read();
    if (image.isNull() || image.width() <= 0 || image.height() <= 0) {
        result.rejection = Rejection::NotAnImage;
        return result;
    }
    if (image.width() > limits.maxDimension || image.height() > limits.maxDimension) {
        result.rejection = Rejection::TooLarge;
        return result;
    }

    if (image.width() > limits.targetDimension || image.height() > limits.targetDimension) {
        image = image.scaled(limits.targetDimension, limits.targetDimension, Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
    }

    // Copy pixels into a fresh ARGB32 surface so PNG text chunks / metadata are stripped while alpha is preserved.
    const QImage src = image.convertToFormat(QImage::Format_ARGB32);
    QImage clean(src.size(), QImage::Format_ARGB32);
    const size_t rowBytes = static_cast<size_t>(clean.width()) * 4;
    for (int y = 0; y < clean.height(); ++y) {
        std::memcpy(clean.scanLine(y), src.constScanLine(y), rowBytes);
    }

    QBuffer out;
    out.open(QIODevice::WriteOnly);
    if (!clean.save(&out, "PNG")) {
        result.rejection = Rejection::NotAnImage;
        return result;
    }
    if (out.data().size() > limits.maxBytes) {
        result.rejection = Rejection::TooLarge;
        return result;
    }

    result.png = out.data();
    result.hash = QString::fromLatin1(QCryptographicHash::hash(result.png, QCryptographicHash::Sha256).toHex());
    return result;
}

Prepared prepareUrl(const QString &rawUrl, const Limits &limits)
{
    Prepared result;
    const QString trimmed = rawUrl.trimmed();
    if (trimmed.isEmpty() || trimmed.size() > limits.maxUrlLength || hasUnsafeUrlChar(trimmed)) {
        result.rejection = Rejection::BadUrl;
        return result;
    }

    const QUrl parsed(trimmed, QUrl::StrictMode);
    const QString scheme = parsed.scheme().toLower();
    if (!parsed.isValid() || (scheme != QStringLiteral("https") && scheme != QStringLiteral("http")) ||
        parsed.host().isEmpty()) {
        result.rejection = Rejection::BadUrl;
        return result;
    }

    const QString normalized = parsed.toString();
    if (normalized.size() > limits.maxUrlLength) {
        result.rejection = Rejection::BadUrl;
        return result;
    }

    result.url = normalized;
    result.hash = QString::fromLatin1(
        QCryptographicHash::hash(QByteArray("url:") + normalized.toUtf8(), QCryptographicHash::Sha256).toHex());
    return result;
}

Prepared prepareClear()
{
    Prepared result;
    result.clear = true;
    return result;
}

} // namespace servericon
