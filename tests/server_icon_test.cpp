#include "server_icon.h"

#include <QBuffer>
#include <QImage>
#include <gtest/gtest.h>

using namespace servericon;

namespace
{

QByteArray encode(const QImage &image, const char *format)
{
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, format);
    return buffer.data();
}

QImage square(int width, int height, QColor color = QColor(12, 120, 220, 128))
{
    QImage image(width, height, QImage::Format_ARGB32);
    image.fill(color);
    return image;
}

} // namespace

TEST(ServerIcon, AcceptsPngAndPreservesTransparency)
{
    const QImage input = square(64, 64, QColor(10, 200, 50, 96));
    const Prepared p = prepareImage(encode(input, "PNG"));
    ASSERT_EQ(p.rejection, Rejection::None);
    EXPECT_TRUE(p.png.startsWith(QByteArray("\x89PNG\r\n\x1a\n", 8)));
    EXPECT_EQ(p.hash.size(), 64);

    const QImage decoded = QImage::fromData(p.png);
    ASSERT_FALSE(decoded.isNull());
    EXPECT_EQ(decoded.size(), QSize(64, 64));
    EXPECT_EQ(decoded.pixelColor(32, 32).alpha(), 96);
}

TEST(ServerIcon, AcceptsJpegAndReencodesToPng)
{
    const Prepared p = prepareImage(encode(square(128, 96, Qt::blue), "JPEG"));
    ASSERT_EQ(p.rejection, Rejection::None);
    EXPECT_TRUE(p.png.startsWith(QByteArray("\x89PNG\r\n\x1a\n", 8)));
    EXPECT_EQ(QImage::fromData(p.png).size(), QSize(128, 96));
}

TEST(ServerIcon, ScalesOversizedValidImagesDownToTargetDimension)
{
    const Prepared p = prepareImage(encode(square(400, 300, Qt::red), "PNG"));
    ASSERT_EQ(p.rejection, Rejection::None);
    const QImage decoded = QImage::fromData(p.png);
    EXPECT_EQ(decoded.size(), QSize(256, 192));
}

TEST(ServerIcon, RefusesDimensionsOverMaxDimension)
{
    EXPECT_EQ(prepareImage(encode(square(513, 200), "PNG")).rejection, Rejection::TooLarge);
    EXPECT_EQ(prepareImage(encode(square(200, 513), "JPEG")).rejection, Rejection::TooLarge);
}

TEST(ServerIcon, RefusesBytesOverLimitBeforeDecoding)
{
    Limits small;
    small.maxBytes = 64;
    EXPECT_EQ(prepareImage(encode(square(128, 128), "PNG"), small).rejection, Rejection::TooLarge);
    EXPECT_EQ(prepareImage(QByteArray(512 * 1024 + 1, 'x')).rejection, Rejection::TooLarge);
}

TEST(ServerIcon, RefusesEmptyAndNonImagePayloads)
{
    EXPECT_EQ(prepareImage(QByteArray()).rejection, Rejection::NotAnImage);
    EXPECT_EQ(prepareImage(QByteArray("not an image")).rejection, Rejection::NotAnImage);
    EXPECT_EQ(prepareImage(encode(square(32, 32), "BMP")).rejection, Rejection::NotAnImage);
    EXPECT_EQ(prepareImage(QByteArray("\x89PNG\r\n\x1a\n", 8) + QByteArray(512, 'x')).rejection,
              Rejection::NotAnImage);
}

TEST(ServerIcon, StripsMetadataAndTrailingBytes)
{
    QImage image = square(64, 64, Qt::cyan);
    image.setText(QStringLiteral("Comment"), QStringLiteral("secret-metadata-marker"));
    QByteArray png = encode(image, "PNG");
    ASSERT_TRUE(png.contains("secret-metadata-marker"));
    png.append("trailing-payload-marker");
    const Prepared p = prepareImage(png);
    ASSERT_EQ(p.rejection, Rejection::None);
    EXPECT_FALSE(p.png.contains("secret-metadata-marker"));
    EXPECT_FALSE(p.png.contains("trailing-payload-marker"));
}

TEST(ServerIcon, AcceptsHttpAndHttpsUrlsAndProducesDeterministicHashes)
{
    const Prepared a = prepareUrl(QStringLiteral("  https://example.com/icon.png  "));
    ASSERT_EQ(a.rejection, Rejection::None);
    EXPECT_EQ(a.url, QStringLiteral("https://example.com/icon.png"));
    EXPECT_EQ(a.hash.size(), 64);

    const Prepared b = prepareUrl(QStringLiteral("https://example.com/icon.png"));
    EXPECT_EQ(a.hash, b.hash);

    const Prepared c = prepareUrl(QStringLiteral("http://example.com/icon.png"));
    ASSERT_EQ(c.rejection, Rejection::None);
    EXPECT_NE(a.hash, c.hash);
}

TEST(ServerIcon, RefusesInvalidOrUnsafeUrls)
{
    EXPECT_EQ(prepareUrl(QString()).rejection, Rejection::BadUrl);
    EXPECT_EQ(prepareUrl(QStringLiteral("   ")).rejection, Rejection::BadUrl);
    EXPECT_EQ(prepareUrl(QStringLiteral("javascript:alert(1)")).rejection, Rejection::BadUrl);
    EXPECT_EQ(prepareUrl(QStringLiteral("data:image/png;base64,iVBOR")).rejection, Rejection::BadUrl);
    EXPECT_EQ(prepareUrl(QStringLiteral("ftp://example.com/icon.png")).rejection, Rejection::BadUrl);
    EXPECT_EQ(prepareUrl(QStringLiteral("https://")).rejection, Rejection::BadUrl);
    EXPECT_EQ(prepareUrl(QStringLiteral("https://example.com/a b.png")).rejection, Rejection::BadUrl);
    EXPECT_EQ(prepareUrl(QStringLiteral("https://example.com/<script>")).rejection, Rejection::BadUrl);
    EXPECT_EQ(prepareUrl(QStringLiteral("https://example.com/") + QString(1020, QLatin1Char('a'))).rejection,
              Rejection::BadUrl);
}
