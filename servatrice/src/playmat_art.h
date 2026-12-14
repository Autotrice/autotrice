#ifndef SERVATRICE_PLAYMAT_ART_H
#define SERVATRICE_PLAYMAT_ART_H

#include <QByteArray>
#include <QString>

/**
 * Validates and normalizes player-uploaded playmat images for Servatrice.
 * Uploads must be PNG or JPEG (at most maxBytes and maxDimension), re-encoded as clean JPEG up to
 * targetWidth x targetHeight, with alpha flattened onto #0d1117 and id "playmat-" + 32 hex chars of SHA-256.
 */
namespace playmatart
{

struct Limits
{
    int maxBytes = 2 * 1024 * 1024;
    int maxDimension = 4096;
    int targetWidth = 1920;
    int targetHeight = 1080;
    int maxNameLength = 200;
};

enum class Rejection
{
    None,
    NotAnImage,
    TooLarge
};

struct Prepared
{
    Rejection rejection = Rejection::None;
    QByteArray jpeg;
    QString id;
};

/** @brief Checks an uploaded PNG/JPEG, scales if larger than target, flattens alpha onto #0d1117, and re-encodes as JPEG. */
Prepared prepare(const QByteArray &upload, const Limits &limits = {});

/** @brief True for ids prepare() makes: "playmat-" followed by 32 lowercase hex digits. */
bool isValidId(const QString &id);

/** @brief Trimmed display name between 1 and maxNameLength chars with no control characters. */
bool isValidName(const QString &name, int maxLength = 200);

} // namespace playmatart

#endif
