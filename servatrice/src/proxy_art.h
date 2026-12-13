#ifndef PROXY_ART_H
#define PROXY_ART_H

#include <QByteArray>
#include <QString>

/**
 * @brief Player-uploaded card art ("proxy art", DanFLewis/webatrice#277).
 *
 * An upload is checked (PNG or JPEG by its magic bytes, exactly 745x1040, at most 2 MB), decoded and re-encoded as a
 * JPEG, so only clean pixels are ever stored or served: no metadata, no trailing data, nothing a crafted file could
 * smuggle in. Its id is "proxy-" plus the first 32 hex digits of the re-encoded image's SHA-256, so the same picture
 * uploaded twice is stored once.
 */
namespace proxyart
{

struct Limits
{
    int maxBytes = 2 * 1024 * 1024;
    int width = 745;
    int height = 1040;
};

enum class Rejection
{
    None,
    NotAnImage, ///< not a PNG or JPEG, or it doesn't decode
    WrongSize,  ///< decodes, but isn't exactly width x height
    TooLarge    ///< more than maxBytes before decoding
};

struct Prepared
{
    Rejection rejection = Rejection::None;
    QByteArray jpeg; ///< the re-encoded image, set when accepted
    QString id;      ///< set when accepted
};

/** @brief Checks an upload and re-encodes it; nothing is decoded until the size and magic bytes pass. */
Prepared prepare(const QByteArray &upload, const Limits &limits = {});

/** @brief True for ids prepare() makes; anything else is never used as a file name. */
bool isValidId(const QString &id);

/** @brief A card name worth storing: 1-200 characters, no control characters. */
bool isValidCardName(const QString &name);

/** @brief The image files, one per id, in a single directory. */
class Store
{
public:
    explicit Store(const QString &directory);

    /** @brief False when no directory is configured or it can't be created. */
    bool isUsable() const;
    /** @brief Writes the file if it isn't there yet (the same id is the same picture). */
    bool write(const QString &id, const QByteArray &jpeg) const;
    /** @brief The stored image, or an empty array for an unknown or invalid id. */
    QByteArray read(const QString &id) const;
    bool remove(const QString &id) const;

private:
    QString pathFor(const QString &id) const;
    QString directory;
};

} // namespace proxyart

#endif
