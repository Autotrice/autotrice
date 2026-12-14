#ifndef SERVATRICE_SERVER_ICON_H
#define SERVATRICE_SERVER_ICON_H

#include <QByteArray>
#include <QString>

/**
 * Validates and normalizes the configurable server default icon (used for browser tab favicon and
 * unloaded card placeholder). Accepts uploaded PNG/JPEG images (re-encoded to clean PNG up to
 * targetDimension x targetDimension preserving alpha) or validated http/https URLs.
 */
namespace servericon
{

struct Limits
{
    int maxBytes = 512 * 1024;
    int maxDimension = 512;
    int targetDimension = 256;
    int maxUrlLength = 1024;
};

enum class Rejection
{
    None,
    NotAnImage, ///< Empty, non-PNG/JPEG, or undecodable image data
    TooLarge,   ///< Exceeds maxBytes or maxDimension
    BadUrl      ///< Invalid, non-http/https, oversized, or unsafe URL
};

struct Prepared
{
    Rejection rejection = Rejection::None;
    QByteArray png; ///< Clean re-encoded PNG bytes (set when accepted from image upload)
    QString url;    ///< Validated http/https URL (set when accepted from URL)
    QString hash;   ///< 64-char SHA-256 hex digest (empty when clear is true)
    bool clear = false;
};

/** @brief Checks an uploaded PNG/JPEG and re-encodes it to a clean PNG with transparency preserved. */
Prepared prepareImage(const QByteArray &upload, const Limits &limits = {});

/** @brief Validates an http/https icon URL and computes its hash. */
Prepared prepareUrl(const QString &rawUrl, const Limits &limits = {});

/** @brief Returns a Prepared clearing the custom server icon back to client built-in default. */
Prepared prepareClear();

} // namespace servericon

#endif
