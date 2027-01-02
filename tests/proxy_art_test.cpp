#include "proxy_art.h"

#include <QBuffer>
#include <QImage>
#include <QImageReader>
#include <QTemporaryDir>
#include <gtest/gtest.h>

using namespace proxyart;

namespace
{

QByteArray encode(const QImage &image, const char *format)
{
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, format);
    return buffer.data();
}

QImage card(QColor color = Qt::darkGreen, int width = 745, int height = 1040)
{
    QImage image(width, height, QImage::Format_ARGB32);
    image.fill(color);
    return image;
}

QImage decode(const QByteArray &bytes)
{
    return QImage::fromData(bytes);
}

} // namespace

TEST(ProxyArt, AcceptsAPngAndReturnsACleanJpeg)
{
    const Prepared p = prepare(encode(card(), "PNG"));
    ASSERT_EQ(p.rejection, Rejection::None);
    EXPECT_TRUE(p.jpeg.startsWith(QByteArray("\xff\xd8\xff", 3)));
    EXPECT_EQ(decode(p.jpeg).size(), QSize(745, 1040));
    EXPECT_TRUE(isValidId(p.pictureId)) << p.pictureId.toStdString();
}

TEST(ProxyArt, AcceptsAJpeg)
{
    const Prepared p = prepare(encode(card(Qt::blue), "JPEG"));
    EXPECT_EQ(p.rejection, Rejection::None);
}

TEST(ProxyArt, TheSamePictureGetsTheSameId)
{
    const QByteArray png = encode(card(Qt::red), "PNG");
    EXPECT_EQ(prepare(png).pictureId, prepare(png).pictureId);
    EXPECT_NE(prepare(png).pictureId, prepare(encode(card(Qt::yellow), "PNG")).pictureId);
}

// An upload belongs to one account and one card, so no other upload shares its id.
TEST(ProxyArt, AnUploadsIdIsItsOwn)
{
    const QByteArray red = prepare(encode(card(Qt::red), "PNG")).jpeg;
    const QByteArray blue = prepare(encode(card(Qt::blue), "PNG")).jpeg;
    const QString id = uploadId(red, 7, QStringLiteral("Forest"));
    EXPECT_TRUE(isValidId(id)) << id.toStdString();
    EXPECT_EQ(id, uploadId(red, 7, QStringLiteral("Forest")));
    EXPECT_EQ(id, uploadId(red, 7, QStringLiteral("  forest ")));
    EXPECT_NE(id, uploadId(red, 7, QStringLiteral("Snow-Covered Forest"))) << "the same picture for another card";
    EXPECT_NE(id, uploadId(red, 8, QStringLiteral("Forest"))) << "the same picture from another account";
    EXPECT_NE(id, uploadId(blue, 7, QStringLiteral("Forest")));
    EXPECT_NE(id, prepare(encode(card(Qt::red), "PNG")).pictureId);
    EXPECT_NE(uploadId(red, 1, QStringLiteral("1 Forest")), uploadId(red, 11, QStringLiteral("Forest")));
}

TEST(ProxyArt, SameCardName)
{
    EXPECT_TRUE(sameCardName(QStringLiteral("Sol Ring"), QStringLiteral(" sol  RING ")));
    EXPECT_FALSE(sameCardName(QStringLiteral("Forest"), QStringLiteral("Snow-Covered Forest")));
}

TEST(ProxyArt, RefusesTheWrongSize)
{
    EXPECT_EQ(prepare(encode(card(Qt::red, 744, 1040), "PNG")).rejection, Rejection::WrongSize);
    EXPECT_EQ(prepare(encode(card(Qt::red, 1040, 745), "JPEG")).rejection, Rejection::WrongSize);
    EXPECT_EQ(prepare(encode(card(Qt::red, 1490, 2080), "PNG")).rejection, Rejection::WrongSize);
}

TEST(ProxyArt, RefusesWhatIsNotAPngOrJpeg)
{
    EXPECT_EQ(prepare(QByteArray("hello, this is not an image")).rejection, Rejection::NotAnImage);
    EXPECT_EQ(prepare(encode(card(Qt::red, 64, 64), "BMP")).rejection, Rejection::NotAnImage);
    EXPECT_EQ(prepare(QByteArray()).rejection, Rejection::NotAnImage);
    // PNG magic bytes in front of garbage.
    EXPECT_EQ(prepare(QByteArray("\x89PNG\r\n\x1a\n", 8) + QByteArray(4096, 'x')).rejection, Rejection::NotAnImage);
}

TEST(ProxyArt, RefusesMoreThanTheByteLimitBeforeDecoding)
{
    Limits small;
    small.maxBytes = 100;
    EXPECT_EQ(prepare(encode(card(), "PNG"), small).rejection, Rejection::TooLarge);
    EXPECT_EQ(prepare(QByteArray(2 * 1024 * 1024 + 1, 'x')).rejection, Rejection::TooLarge);
}

TEST(ProxyArt, DropsMetadataAndTrailingData)
{
    QImage image = card(Qt::cyan);
    image.setText(QStringLiteral("Comment"), QStringLiteral("secret-metadata-marker"));
    QByteArray png = encode(image, "PNG");
    ASSERT_TRUE(png.contains("secret-metadata-marker"));
    png.append("trailing-payload-marker");
    const Prepared p = prepare(png);
    ASSERT_EQ(p.rejection, Rejection::None);
    EXPECT_FALSE(p.jpeg.contains("secret-metadata-marker"));
    EXPECT_FALSE(p.jpeg.contains("trailing-payload-marker"));
}

TEST(ProxyArt, FlattensTransparencyOntoWhite)
{
    const Prepared p = prepare(encode(card(Qt::transparent), "PNG"));
    ASSERT_EQ(p.rejection, Rejection::None);
    const QColor pixel = decode(p.jpeg).pixelColor(372, 520);
    EXPECT_GT(pixel.red(), 245);
    EXPECT_GT(pixel.green(), 245);
    EXPECT_GT(pixel.blue(), 245);
}

TEST(ProxyArt, OnlyItsOwnIdsAreValid)
{
    EXPECT_TRUE(isValidId(QStringLiteral("proxy-0123456789abcdef0123456789abcdef")));
    EXPECT_FALSE(isValidId(QStringLiteral("proxy-0123456789ABCDEF0123456789abcdef")));
    EXPECT_FALSE(isValidId(QStringLiteral("proxy-0123")));
    EXPECT_FALSE(isValidId(QStringLiteral("../../etc/passwd")));
    EXPECT_FALSE(isValidId(QStringLiteral("proxy-0123456789abcdef0123456789abcdef/../x")));
}

TEST(ProxyArt, AnIdFitsTheDeckBannerColumnAndComesBackWhole)
{
    for (const QString &id : {QStringLiteral("proxy-0123456789abcdef0123456789abcdef"),
                              QStringLiteral("proxy-ffffffffffffffffffffffffffffffff"),
                              QStringLiteral("proxy-00000000000000000000000000000000"),
                              uploadId(QByteArrayLiteral("picture"), 7, QStringLiteral("Forest"))}) {
        const QString shortId = toShortId(id);
        EXPECT_FALSE(shortId.isEmpty());
        EXPECT_LE(shortId.size(), 32);
        EXPECT_EQ(fromShortId(shortId), id);
    }
}

TEST(ProxyArt, OtherBannerIdsHaveNoShortForm)
{
    for (const QString &id :
         {QString(), QStringLiteral("0a1b2c3d4e5f60718293a4b5c6d7e8f9"),
          QStringLiteral("0a1b2c3d-4e5f-6071-8293-a4b5c6d7e8f9"), QStringLiteral("my-pack-forest-1"),
          QStringLiteral("proxy-0123456789abcdef0123456789"), QStringLiteral("proxy:"),
          QStringLiteral("proxy:ASNFZ4mrze8BI0VniavN"), QStringLiteral("proxy:!!!!!!!!!!!!!!!!!!!!!!"),
          QStringLiteral("proxy:______________________")}) {
        EXPECT_TRUE(toShortId(id).isEmpty()) << id.toStdString();
        EXPECT_TRUE(fromShortId(id).isEmpty()) << id.toStdString();
    }
}

TEST(ProxyArt, CardNames)
{
    EXPECT_TRUE(isValidCardName(QStringLiteral("Sol Ring")));
    EXPECT_TRUE(isValidCardName(QStringLiteral("Jötun Grunt // Back")));
    EXPECT_FALSE(isValidCardName(QStringLiteral("   ")));
    EXPECT_FALSE(isValidCardName(QString(201, QLatin1Char('a'))));
    EXPECT_FALSE(isValidCardName(QStringLiteral("Bad\nName")));
}

TEST(ProxyArtStore, WritesReadsAndRemovesByIdOnly)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const Store store(dir.filePath(QStringLiteral("proxies")));
    ASSERT_TRUE(store.isUsable());
    const Prepared p = prepare(encode(card(Qt::magenta), "PNG"));
    ASSERT_TRUE(store.write(p.pictureId, p.jpeg));
    EXPECT_TRUE(store.write(p.pictureId, p.jpeg)) << "writing the same picture again is fine";
    EXPECT_EQ(store.read(p.pictureId), p.jpeg);
    EXPECT_TRUE(store.read(QStringLiteral("../proxies/") + p.pictureId).isEmpty());
    EXPECT_FALSE(store.write(QStringLiteral("../escape"), p.jpeg));
    EXPECT_TRUE(store.remove(p.pictureId));
    EXPECT_TRUE(store.read(p.pictureId).isEmpty());
}

TEST(ProxyArtStore, NeverReplacesAnotherPicture)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    const Store store(dir.path());
    const Prepared first = prepare(encode(card(Qt::magenta), "PNG"));
    const Prepared second = prepare(encode(card(Qt::blue), "PNG"));
    ASSERT_TRUE(store.write(first.pictureId, first.jpeg));
    EXPECT_FALSE(store.write(first.pictureId, second.jpeg));
    EXPECT_EQ(store.read(first.pictureId), first.jpeg);
}

TEST(ProxyArtStore, AnUnconfiguredStoreIsNotUsable)
{
    const Store store{QString()};
    EXPECT_FALSE(store.isUsable());
    EXPECT_TRUE(store.read(QStringLiteral("proxy-0123456789abcdef0123456789abcdef")).isEmpty());
}
