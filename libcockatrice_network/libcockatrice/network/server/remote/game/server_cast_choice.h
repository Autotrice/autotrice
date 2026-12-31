#ifndef SERVER_CAST_CHOICE_H
#define SERVER_CAST_CHOICE_H

#include <QFlags>
#include <QString>
#include <QtGlobal>

/// How a spell was cast (#4657). The modes exclude each other: a spell has at most one of them.
enum class CastMode : quint8
{
    Normal,
    Alternative, ///< an alternative cost with no mode of its own (Force of Will, Prowl, Spectacle, ...)
    Mutate,
    Overload,
    Evoke,
    Surge,
    Impend,
    Bestow,
    WebSling,
    Warp,
    Prototype,
    Dash,
    Blitz,
    Escape,
    BackFace,
    FaceDown,
    Cleave
};

/// What can be added on top of any CastMode.
enum class CastOption : quint16
{
    Buyback = 1,
    Kicked = 2,
    Replicate = 4,
    Gift = 8,
    ExileInstead = 16
};
Q_DECLARE_FLAGS(CastOptions, CastOption)
Q_DECLARE_OPERATORS_FOR_FLAGS(CastOptions)

struct CastChoice
{
    CastMode mode = CastMode::Normal;
    CastOptions options;
    QString backFace;    ///< mode BackFace: the face that was cast
    QString altCostText; ///< the alternative cost as written

    bool operator==(const CastChoice &) const = default;
};

/// The alternative-cost keyword of @p mode; empty for Normal.
inline QString castModeName(CastMode mode)
{
    static constexpr const char *kNames[] = {"",          "Alternative", "Mutate", "Overload", "Evoke",
                                             "Surge",     "Impending",   "Bestow", "WebSlinging", "Warp",
                                             "Prototype", "Dash",        "Blitz",  "Escape",   "BackFace",
                                             "FaceDown",  "Cleave"};
    return QString::fromLatin1(kNames[static_cast<int>(mode)]);
}

/// The mode an alternative-cost keyword names; Alternative for one with no mode of its own, Normal for none.
inline CastMode castModeFromAltCost(const QString &keyword)
{
    if (keyword.isEmpty()) {
        return CastMode::Normal;
    }
    for (int i = static_cast<int>(CastMode::Alternative); i <= static_cast<int>(CastMode::Cleave); ++i) {
        const auto mode = static_cast<CastMode>(i);
        if (keyword.compare(castModeName(mode), Qt::CaseInsensitive) == 0) {
            return mode;
        }
    }
    return CastMode::Alternative;
}

#endif
