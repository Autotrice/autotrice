#include "playmat_art.h"

#include <QBuffer>
#include <QImage>
#include <gtest/gtest.h>

using namespace playmatart;

namespace
{

QByteArray encode(const QImage &image, const char *format)
{
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, format);
    return buffer.data();
}

QImage mat(int width, int height, QColor color = Qt::darkBlue)
{
    QImage image(width, height, QImage::Format_ARGB32);
    image.fill(color);
    return image;
}

} // namespace

TEST(PlaymatArt, AcceptsPngAndJpegAndGeneratesDeterministicId)
{
    const QByteArray png = encode(mat(800, 450, Qt::darkGreen), "PNG");
    const Prepared p = prepare(png);
    ASSERT_EQ(p.rejection, Rejection::None);
    EXPECT_TRUE(p.jpeg.startsWith(QByteArray("\xff\xd8\xff", 3)));
    EXPECT_EQ(QImage::fromData(p.jpeg).size(), QSize(800, 450));
    EXPECT_TRUE(isValidId(p.id)) << p.id.toStdString();
    EXPECT_EQ(prepare(png).id, p.id);

    const Prepared j = prepare(encode(mat(800, 450, Qt::darkRed), "JPEG"));
    ASSERT_EQ(j.rejection, Rejection::None);
    EXPECT_NE(j.id, p.id);
}

TEST(PlaymatArt, ScalesDownImagesLargerThanTargetDimensionsKeepingAspectRatio)
{
    const Prepared p = prepare(encode(mat(2560, 1440, Qt::cyan), "PNG"));
    ASSERT_EQ(p.rejection, Rejection::None);
    EXPECT_EQ(QImage::fromData(p.jpeg).size(), QSize(1920, 1080));
}

TEST(PlaymatArt, FlattensTransparencyOntoDarkTableBackgroundAndDropsMetadata)
{
    QImage transparent = mat(64, 36, Qt::transparent);
    transparent.setText(QStringLiteral("Comment"), QStringLiteral("secret-playmat-metadata"));
    QByteArray png = encode(transparent, "PNG");
    ASSERT_TRUE(png.contains("secret-playmat-metadata"));
    png.append("trailing-playmat-bytes");

    const Prepared p = prepare(png);
    ASSERT_EQ(p.rejection, Rejection::None);
    EXPECT_FALSE(p.jpeg.contains("secret-playmat-metadata"));
    EXPECT_FALSE(p.jpeg.contains("trailing-playmat-bytes"));

    const QColor pixel = QImage::fromData(p.jpeg).pixelColor(32, 18);
    EXPECT_LT(pixel.red(), 25);
    EXPECT_LT(pixel.green(), 25);
    EXPECT_LT(pixel.blue(), 35);
}

TEST(PlaymatArt, RejectsOversizedDimensionsAndOversizedPayloads)
{
    EXPECT_EQ(prepare(encode(mat(4097, 100), "PNG")).rejection, Rejection::TooLarge);
    EXPECT_EQ(prepare(encode(mat(100, 4097), "JPEG")).rejection, Rejection::TooLarge);
    EXPECT_EQ(prepare(QByteArray(2 * 1024 * 1024 + 1, 'x')).rejection, Rejection::TooLarge);

    Limits tiny;
    tiny.maxBytes = 100;
    EXPECT_EQ(prepare(encode(mat(64, 36), "PNG"), tiny).rejection, Rejection::TooLarge);
}

TEST(PlaymatArt, RejectsEmptyAndNonImagePayloads)
{
    EXPECT_EQ(prepare(QByteArray()).rejection, Rejection::NotAnImage);
    EXPECT_EQ(prepare(QByteArray("not an image")).rejection, Rejection::NotAnImage);
    EXPECT_EQ(prepare(encode(mat(64, 36), "BMP")).rejection, Rejection::NotAnImage);
    EXPECT_EQ(prepare(QByteArray("\x89PNG\r\n\x1a\n", 8) + QByteArray(512, 'x')).rejection, Rejection::NotAnImage);
}

TEST(PlaymatArt, ValidatesIdsAndNames)
{
    EXPECT_TRUE(isValidId(QStringLiteral("playmat-0123456789abcdef0123456789abcdef")));
    EXPECT_FALSE(isValidId(QStringLiteral("playmat-0123")));
    EXPECT_FALSE(isValidId(QStringLiteral("proxy-0123456789abcdef0123456789abcdef")));

    EXPECT_TRUE(isValidName(QStringLiteral("  Forest Sunset  ")));
    EXPECT_FALSE(isValidName(QString()));
    EXPECT_FALSE(isValidName(QStringLiteral("   ")));
    EXPECT_FALSE(isValidName(QStringLiteral("bad\nname")));
    EXPECT_FALSE(isValidName(QString(201, QLatin1Char('a'))));
}
