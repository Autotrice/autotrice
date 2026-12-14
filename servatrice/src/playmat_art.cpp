#include "playmat_art.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QImage>
#include <QImageReader>
#include <QRegularExpression>

namespace playmatart
{

namespace
{

constexpr int kJpegQuality = 90;

bool looksLikePngOrJpeg(const QByteArray &bytes)
{
    static const QByteArray png("\x89PNG\r\n\x1a\n", 8);
    return bytes.startsWith(png) || bytes.startsWith(QByteArray("\xff\xd8\xff", 3));
}

} // namespace

Prepared prepare(const QByteArray &upload, const Limits &limits)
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

    if (image.width() > limits.targetWidth || image.height() > limits.targetHeight) {
        image = image.scaled(limits.targetWidth, limits.targetHeight, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

    // Flatten transparency onto the dark table background (#0d1117) and strip any metadata chunks.
    const QImage source = image.convertToFormat(QImage::Format_ARGB32);
    QImage flat(source.size(), QImage::Format_RGB32);
    constexpr int bgR = 13;
    constexpr int bgG = 17;
    constexpr int bgB = 23;
    for (int y = 0; y < flat.height(); ++y) {
        const QRgb *in = reinterpret_cast<const QRgb *>(source.constScanLine(y));
        QRgb *out = reinterpret_cast<QRgb *>(flat.scanLine(y));
        for (int x = 0; x < flat.width(); ++x) {
            const int a = qAlpha(in[x]);
            const int inv = 255 - a;
            out[x] = qRgb((qRed(in[x]) * a + bgR * inv) / 255, (qGreen(in[x]) * a + bgG * inv) / 255,
                          (qBlue(in[x]) * a + bgB * inv) / 255);
        }
    }

    QBuffer out;
    out.open(QIODevice::WriteOnly);
    if (!flat.save(&out, "JPEG", kJpegQuality)) {
        result.rejection = Rejection::NotAnImage;
        return result;
    }
    if (out.data().size() > limits.maxBytes) {
        result.rejection = Rejection::TooLarge;
        return result;
    }

    result.jpeg = out.data();
    result.id = QStringLiteral("playmat-") +
                QString::fromLatin1(QCryptographicHash::hash(result.jpeg, QCryptographicHash::Sha256).toHex().left(32));
    return result;
}

bool isValidId(const QString &id)
{
    static const QRegularExpression pattern(QStringLiteral("^playmat-[0-9a-f]{32}$"));
    return pattern.match(id).hasMatch();
}

bool isValidName(const QString &name, int maxLength)
{
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty() || trimmed.size() > maxLength) {
        return false;
    }
    for (const QChar c : trimmed) {
        if (c.unicode() < 0x20 || c.unicode() == 0x7f) {
            return false;
        }
    }
    return true;
}

} // namespace playmatart
