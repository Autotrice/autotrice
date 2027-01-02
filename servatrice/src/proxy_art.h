#ifndef PROXY_ART_H
#define PROXY_ART_H

#include <QByteArray>
#include <QString>

/**
 * @brief Player-uploaded card art ("proxy art").
 *
 * An upload is checked (PNG or JPEG by its magic bytes, exactly 745x1040, at most 2 MB), decoded and re-encoded as a
 * JPEG, so only clean pixels are ever stored or served: no metadata, no trailing data, nothing a crafted file could
 * smuggle in. An upload belongs to one account and one card: its id is "proxy-" plus 32 hex digits of a SHA-256 over
 * the re-encoded image, the account and the card name (uploadId()), so no other upload can share its file, and the same
 * picture for the same card is stored once.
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
    /// The id of the picture alone, set when accepted. Older uploads are stored under it.
    QString pictureId;
};

/** @brief Checks an upload and re-encodes it; nothing is decoded until the size and magic bytes pass. */
Prepared prepare(const QByteArray &upload, const Limits &limits = {});

/** @brief The id of @p ownerId's upload of @p jpeg for @p cardName. */
QString uploadId(const QByteArray &jpeg, int ownerId, const QString &cardName);

/** @brief Whether two card names are the same card's: case and spacing aside, as the client matches them. */
bool sameCardName(const QString &a, const QString &b);

/** @brief True for ids made here; anything else is never used as a file name. */
bool isValidId(const QString &id);

/**
 * @brief An upload id in 28 characters instead of 38, for the 32-character deck banner column: "proxy:" and the hash in
 * base64url. Empty when @p id isn't an upload id.
 */
QString toShortId(const QString &id);

/** @brief The upload id toShortId() shortened; empty when @p shortId isn't one of its results. */
QString fromShortId(const QString &shortId);

/** @brief A card name worth storing: 1-200 characters, no control characters. */
bool isValidCardName(const QString &name);

/** @brief The image files, one per id, in a single directory. */
class Store
{
public:
    explicit Store(const QString &directory);

    /** @brief False when no directory is configured or it can't be created. */
    bool isUsable() const;
    /** @brief Writes the file if it isn't there yet. False when the id already holds another picture: never replaced.
     */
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
