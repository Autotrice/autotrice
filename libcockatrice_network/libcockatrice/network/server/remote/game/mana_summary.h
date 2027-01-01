#ifndef MANA_SUMMARY_H
#define MANA_SUMMARY_H

#include <QList>
#include <QString>
#include <tuple>

class ServerInfo_CardMana;

/// Why a mana ability can't be activated; the values of ServerInfo_CardMana::Refusal.
enum class ManaRefusal
{
    None = 0,
    SummoningSick = 1,
    ConditionFalse = 2,
    CannotPay = 3,
    LimitReached = 4,
    WrongTime = 5,
    Other = 6,
};

/// One mana ability of a battlefield permanent: ServerInfo_CardMana::Ability in Qt types.
struct ManaSummaryAbility
{
    int abilityIndex = -1;
    QString abilityKey;
    QString produces; ///< WUBRGC order
    bool choose = false;
    int amount = 1;
    bool combination = false;
    bool differentColors = false; ///< the colours picked for it must all differ
    QString manaCost;
    int lifeCost = 0;
    int selfDamage = 0;
    int triggerDamage = 0;
    bool sacrificesSelf = false;
    QString sacrificeCost;
    QString restriction;
    bool dynamic = false;
    bool taps = true;
    bool untaps = false;
    ManaRefusal refusalKind = ManaRefusal::None;

    bool operator==(const ManaSummaryAbility &other) const
    {
        const auto parts = [](const ManaSummaryAbility &a) {
            return std::tie(a.abilityIndex, a.abilityKey, a.produces, a.choose, a.amount, a.combination,
                            a.differentColors, a.manaCost, a.lifeCost, a.selfDamage, a.triggerDamage, a.sacrificesSelf,
                            a.sacrificeCost, a.restriction, a.dynamic, a.taps, a.untaps, a.refusalKind);
        };
        return parts(*this) == parts(other);
    }
};

/// What a battlefield permanent can add (ManaTapper::summary).
struct ManaSummary
{
    QList<ManaSummaryAbility> abilities;
    bool unmodelled = false; ///< the card has a mana ability the server does not model

    bool operator==(const ManaSummary &other) const
    {
        return unmodelled == other.unmodelled && abilities == other.abilities;
    }
    void fillProto(ServerInfo_CardMana *out) const;
};

#endif // MANA_SUMMARY_H
