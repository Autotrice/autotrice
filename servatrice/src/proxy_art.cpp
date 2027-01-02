#include "proxy_art.h"

#include "image_magic.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QRegularExpression>
#include <QSaveFile>

namespace proxyart
{

namespace
{

constexpr int kJpegQuality = 92;

const QLatin1String kIdPrefix("proxy-");
const QLatin1String kShortIdPrefix("proxy:");
constexpr QByteArray::Base64Options kShortIdEncoding = QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals;

QString idFromHash(const QByteArray &sha256)
{
    return kIdPrefix + QString::fromLatin1(sha256.toHex().left(32));
}

QString cardKey(const QString &name)
{
    return name.simplified().toLower();
}

} // namespace

Prepared prepare(const QByteArray &upload, const Limits &limits)
{
    Prepared result;
    if (upload.size() > limits.maxBytes) {
        result.rejection = Rejection::TooLarge;
        return result;
    }
    if (!servatrice::looksLikePngOrJpeg(upload)) {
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
    // The header's size, before decoding anything: a tiny file can claim a huge image.
    if (reader.size() != QSize(limits.width, limits.height)) {
        result.rejection = reader.size().isValid() ? Rejection::WrongSize : Rejection::NotAnImage;
        return result;
    }
    QImage image = reader.read();
    if (image.isNull()) {
        result.rejection = Rejection::NotAnImage;
        return result;
    }
    if (image.size() != QSize(limits.width, limits.height)) {
        result.rejection = Rejection::WrongSize;
        return result;
    }

    // Flatten any transparency onto white, as a printed card would be, then re-encode.
    QImage flat(image.size(), QImage::Format_RGB32);
    flat.fill(Qt::white);
    {
        const QImage source = image.convertToFormat(QImage::Format_ARGB32);
        for (int y = 0; y < flat.height(); ++y) {
            const QRgb *in = reinterpret_cast<const QRgb *>(source.constScanLine(y));
            QRgb *out = reinterpret_cast<QRgb *>(flat.scanLine(y));
            for (int x = 0; x < flat.width(); ++x) {
                const int a = qAlpha(in[x]);
                out[x] = qRgb((qRed(in[x]) * a + 255 * (255 - a)) / 255, (qGreen(in[x]) * a + 255 * (255 - a)) / 255,
                              (qBlue(in[x]) * a + 255 * (255 - a)) / 255);
            }
        }
    }
    QBuffer out;
    out.open(QIODevice::WriteOnly);
    if (!flat.save(&out, "JPEG", kJpegQuality)) {
        result.rejection = Rejection::NotAnImage;
        return result;
    }
    result.jpeg = out.data();
    result.pictureId = idFromHash(QCryptographicHash::hash(result.jpeg, QCryptographicHash::Sha256));
    return result;
}

QString uploadId(const QByteArray &jpeg, int ownerId, const QString &cardName)
{
    // The picture goes in as its fixed-length hash and the name last, so no two different inputs read the same.
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QCryptographicHash::hash(jpeg, QCryptographicHash::Sha256));
    hash.addData(QByteArray::number(ownerId) + '\n' + cardKey(cardName).toUtf8());
    return idFromHash(hash.result());
}

bool sameCardName(const QString &a, const QString &b)
{
    return cardKey(a) == cardKey(b);
}

bool isValidId(const QString &id)
{
    static const QRegularExpression pattern(QStringLiteral("^proxy-[0-9a-f]{32}$"));
    return pattern.match(id).hasMatch();
}

QString toShortId(const QString &id)
{
    if (!isValidId(id)) {
        return {};
    }
    const QByteArray hash = QByteArray::fromHex(id.mid(kIdPrefix.size()).toLatin1());
    return kShortIdPrefix + QString::fromLatin1(hash.toBase64(kShortIdEncoding));
}

QString fromShortId(const QString &shortId)
{
    if (!shortId.startsWith(kShortIdPrefix)) {
        return {};
    }
    const QByteArray hash = QByteArray::fromBase64(shortId.mid(kShortIdPrefix.size()).toLatin1(), kShortIdEncoding);
    const QString id = kIdPrefix + QString::fromLatin1(hash.toHex());
    return toShortId(id) == shortId ? id : QString();
}

bool isValidCardName(const QString &name)
{
    if (name.trimmed().isEmpty() || name.size() > 200) {
        return false;
    }
    for (const QChar c : name) {
        if (c.category() == QChar::Other_Control) {
            return false;
        }
    }
    return true;
}

Store::Store(const QString &_directory) : directory(_directory)
{
}

bool Store::isUsable() const
{
    return !directory.isEmpty() && QDir().mkpath(directory);
}

QString Store::pathFor(const QString &id) const
{
    return QDir(directory).filePath(id + QStringLiteral(".jpg"));
}

bool Store::write(const QString &id, const QByteArray &jpeg) const
{
    if (!isValidId(id) || !isUsable()) {
        return false;
    }
    if (QFile::exists(pathFor(id))) {
        return read(id) == jpeg;
    }
    QSaveFile file(pathFor(id));
    if (!file.open(QIODevice::WriteOnly) || file.write(jpeg) != jpeg.size()) {
        return false;
    }
    return file.commit();
}

QByteArray Store::read(const QString &id) const
{
    if (!isValidId(id) || directory.isEmpty()) {
        return {};
    }
    QFile file(pathFor(id));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return file.readAll();
}

bool Store::remove(const QString &id) const
{
    return isValidId(id) && !directory.isEmpty() && QFile::remove(pathFor(id));
}

} // namespace proxyart
