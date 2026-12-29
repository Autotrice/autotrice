// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "autotap.h"

#include <QHash>
#include <algorithm>
#include <array>
#include <climits>

namespace rules
{

namespace
{

constexpr int kTypeCount = ManaPool::TypeCount;
constexpr int kColorCount = 5; // WUBRG
constexpr int kWubrgMask = (1 << kColorCount) - 1;
constexpr int kAllTypesMask = (1 << kTypeCount) - 1;
constexpr int kMaxDemands = 64;
constexpr int kMaxBnbNodes = 4096;

int popcount5(int mask)
{
    int count = 0;
    for (int i = 0; i < kColorCount; ++i) {
        if ((mask & (1 << i)) != 0) {
            ++count;
        }
    }
    return count;
}

int lowestBit(int mask)
{
    for (int i = 0; i < kTypeCount; ++i) {
        if ((mask & (1 << i)) != 0) {
            return i;
        }
    }
    return -1;
}

int curveValue(int k)
{
    if (k <= 0) {
        return 0;
    }
    switch (k) {
        case 1:
            return 100;
        case 2:
            return 140;
        case 3:
            return 165;
        case 4:
            return 180;
        default:
            return 180 + 5 * (k - 4);
    }
}

struct ColorSpaceCounts
{
    std::array<int, kTypeCount> freeUnrestricted{};
    std::array<int, kTypeCount> freeRestricted{};
    std::array<int, kColorCount> anyTierUnrestricted{};
};

qint64 colorSpaceScore(const ColorSpaceCounts &cs)
{
    qint64 score = 0;
    for (int c = 0; c < kColorCount; ++c) {
        const int u = cs.freeUnrestricted[c];
        const int r = cs.freeRestricted[c];
        const int freeScore = 100 * curveValue(u) + 25 * (curveValue(u + r) - curveValue(u));
        const int anyScore = 60 * curveValue(cs.anyTierUnrestricted[c]);
        score += freeScore + anyScore;
    }
    score += 10 * curveValue(cs.freeUnrestricted[5]);
    return score;
}

qint64 floatingColorSpaceScore(const ManaPool &rem)
{
    qint64 score = 0;
    for (int c = 0; c < kColorCount; ++c) {
        score += 100 * curveValue(rem.at(c));
    }
    score += 10 * curveValue(rem.c);
    return score;
}

int optionProduceMask(const AutoTapOption &opt)
{
    int mask = 0;
    for (int i = 0; i < kTypeCount; ++i) {
        if (opt.fixed.at(i) > 0) {
            mask |= (1 << i);
        }
    }
    if (opt.chooseCount > 0) {
        mask |= (opt.chooseMask & kAllTypesMask);
    }
    if (opt.anyColorBonusPicks > 0) {
        mask |= kWubrgMask;
    }
    return mask;
}

int optionEffectiveProduced(const AutoTapOption &opt)
{
    const int choosePicks = (opt.chooseCount > 0 && (opt.chooseMask & kAllTypesMask) != 0) ? opt.chooseCount : 0;
    return opt.fixed.total() + choosePicks * (1 + opt.reflectBonusCopies) + opt.anyColorBonusPicks;
}

struct ConcreteDemand
{
    ManaPool fixed;
    int snow = 0;
    int generic = 0;
    int phyrexianLife = 0;

    [[nodiscard]] int manaTotal() const
    {
        return fixed.total() + snow + generic;
    }
    bool operator==(const ConcreteDemand &o) const
    {
        return fixed == o.fixed && snow == o.snow && generic == o.generic && phyrexianLife == o.phyrexianLife;
    }
};

QList<ConcreteDemand> expandDemands(const Cost &effectiveCost, int baseLife, int maxPayableLife, bool canLoseLife)
{
    QList<ConcreteDemand> alts{ConcreteDemand{}};
    auto applyOptions = [&alts](const QList<ConcreteDemand> &options) {
        QList<ConcreteDemand> next;
        for (const ConcreteDemand &base : std::as_const(alts)) {
            for (const ConcreteDemand &opt : options) {
                ConcreteDemand d = base;
                for (int i = 0; i < kTypeCount; ++i) {
                    d.fixed.at(i) += opt.fixed.at(i);
                }
                d.snow += opt.snow;
                d.generic += opt.generic;
                d.phyrexianLife += opt.phyrexianLife;
                if (!next.contains(d)) {
                    next.append(d);
                }
            }
        }
        if (next.size() > 256) {
            std::sort(next.begin(), next.end(), [](const ConcreteDemand &a, const ConcreteDemand &b) {
                if (a.phyrexianLife != b.phyrexianLife) {
                    return a.phyrexianLife < b.phyrexianLife;
                }
                return a.manaTotal() < b.manaTotal();
            });
            next.resize(256);
        }
        alts = std::move(next);
    };

    auto colorAlts = [](const QString &colors, bool &valid) {
        QList<ConcreteDemand> options;
        for (const QChar c : colors) {
            const int idx = ManaPool::indexOf(c);
            if (idx < 0) {
                valid = false;
                continue;
            }
            ConcreteDemand d;
            d.fixed.at(idx) = 1;
            options.append(d);
        }
        return options;
    };

    bool valid = true;
    for (const ManaShard &s : effectiveCost.mana.shards) {
        switch (s.kind) {
            case ManaShard::Generic: {
                ConcreteDemand d;
                d.generic = s.generic;
                applyOptions({d});
                break;
            }
            case ManaShard::Colored:
            case ManaShard::Colorless: {
                const QList<ConcreteDemand> opts = colorAlts(s.colors.left(1), valid);
                if (opts.isEmpty()) {
                    return {};
                }
                applyOptions(opts);
                break;
            }
            case ManaShard::Hybrid: {
                const QList<ConcreteDemand> opts = colorAlts(s.colors, valid);
                if (s.colors.size() != 2 || opts.isEmpty()) {
                    return {};
                }
                applyOptions(opts);
                break;
            }
            case ManaShard::TwoBrid: {
                QList<ConcreteDemand> opts = colorAlts(s.colors, valid);
                ConcreteDemand two;
                two.generic = s.generic;
                opts.append(two);
                applyOptions(opts);
                break;
            }
            case ManaShard::Phyrexian: {
                QList<ConcreteDemand> opts = colorAlts(s.colors, valid);
                ConcreteDemand life;
                life.phyrexianLife = 2;
                opts.append(life);
                applyOptions(opts);
                break;
            }
            case ManaShard::Snow: {
                ConcreteDemand d;
                d.snow = 1;
                applyOptions({d});
                break;
            }
            default:
                return {};
        }
        if (!valid) {
            return {};
        }
    }

    QList<ConcreteDemand> result;
    result.reserve(alts.size());
    for (ConcreteDemand d : std::as_const(alts)) {
        if (effectiveCost.minimumMana > 0) {
            d.generic += qMax(0, effectiveCost.minimumMana - d.manaTotal());
        }
        if (effectiveCost.genericPaid > 0) {
            d.generic -= effectiveCost.genericPaid;
            if (d.generic < 0) {
                continue;
            }
        }
        const int totalCostLife = baseLife + d.phyrexianLife;
        if (totalCostLife > 0 && (!canLoseLife || totalCostLife > maxPayableLife)) {
            continue;
        }
        if (!result.contains(d)) {
            result.append(d);
        }
    }

    std::sort(result.begin(), result.end(), [](const ConcreteDemand &a, const ConcreteDemand &b) {
        if (a.phyrexianLife != b.phyrexianLife) {
            return a.phyrexianLife < b.phyrexianLife;
        }
        if (a.manaTotal() != b.manaTotal()) {
            return a.manaTotal() < b.manaTotal();
        }
        for (int i = 0; i < kTypeCount; ++i) {
            if (a.fixed.at(i) != b.fixed.at(i)) {
                return a.fixed.at(i) < b.fixed.at(i);
            }
        }
        if (a.snow != b.snow) {
            return a.snow < b.snow;
        }
        return a.generic < b.generic;
    });

    if (result.size() > kMaxDemands) {
        result.resize(kMaxDemands);
    }
    return result;
}

bool optionLess(const AutoTapOption &a, const AutoTapOption &b)
{
    if (a.abilityIndex != b.abilityIndex) {
        return a.abilityIndex < b.abilityIndex;
    }
    if (a.abilityKey != b.abilityKey) {
        return a.abilityKey < b.abilityKey;
    }
    for (int i = 0; i < kTypeCount; ++i) {
        if (a.fixed.at(i) != b.fixed.at(i)) {
            return a.fixed.at(i) < b.fixed.at(i);
        }
    }
    if (a.chooseCount != b.chooseCount) {
        return a.chooseCount < b.chooseCount;
    }
    if (a.chooseMask != b.chooseMask) {
        return a.chooseMask < b.chooseMask;
    }
    if (a.reflectBonusCopies != b.reflectBonusCopies) {
        return a.reflectBonusCopies < b.reflectBonusCopies;
    }
    if (a.reflectBonusChoiceCount != b.reflectBonusChoiceCount) {
        return a.reflectBonusChoiceCount < b.reflectBonusChoiceCount;
    }
    if (a.anyColorBonusPicks != b.anyColorBonusPicks) {
        return a.anyColorBonusPicks < b.anyColorBonusPicks;
    }
    if (a.lifeLoss != b.lifeLoss) {
        return a.lifeLoss < b.lifeLoss;
    }
    if (a.drawbackScore != b.drawbackScore) {
        return a.drawbackScore < b.drawbackScore;
    }
    if (a.restricted != b.restricted) {
        return a.restricted < b.restricted;
    }
    if (a.grantsUsefulKeyword != b.grantsUsefulKeyword) {
        return a.grantsUsefulKeyword < b.grantsUsefulKeyword;
    }
    if (a.grantsUnusedKeyword != b.grantsUnusedKeyword) {
        return a.grantsUnusedKeyword < b.grantsUnusedKeyword;
    }
    if (a.sorcerySpeedOnly != b.sorcerySpeedOnly) {
        return a.sorcerySpeedOnly < b.sorcerySpeedOnly;
    }
    return a.warning < b.warning;
}

bool optionEqual(const AutoTapOption &a, const AutoTapOption &b)
{
    return a.abilityIndex == b.abilityIndex && a.abilityKey == b.abilityKey && a.fixed == b.fixed &&
           a.chooseCount == b.chooseCount && a.chooseMask == b.chooseMask &&
           a.reflectBonusCopies == b.reflectBonusCopies && a.reflectBonusChoiceCount == b.reflectBonusChoiceCount &&
           a.anyColorBonusPicks == b.anyColorBonusPicks && a.lifeLoss == b.lifeLoss &&
           a.drawbackScore == b.drawbackScore && a.restricted == b.restricted &&
           a.grantsUsefulKeyword == b.grantsUsefulKeyword && a.grantsUnusedKeyword == b.grantsUnusedKeyword &&
           a.sorcerySpeedOnly == b.sorcerySpeedOnly && a.warning == b.warning;
}

struct BucketKey
{
    bool isLand = false;
    bool isCreature = false;
    bool isBasic = false;
    bool isSnow = false;
    bool hasNonManaTapAbility = false;
    QList<AutoTapOption> sortedOptions;

    bool operator==(const BucketKey &o) const
    {
        if (isLand != o.isLand || isCreature != o.isCreature || isBasic != o.isBasic || isSnow != o.isSnow ||
            hasNonManaTapAbility != o.hasNonManaTapAbility || sortedOptions.size() != o.sortedOptions.size()) {
            return false;
        }
        for (qsizetype i = 0; i < sortedOptions.size(); ++i) {
            if (!optionEqual(sortedOptions[i], o.sortedOptions[i])) {
                return false;
            }
        }
        return true;
    }
};

struct PermEntry
{
    int cardId = -1;
    QString cardName;
    int origIndex = 0;
};

struct Bucket
{
    bool isLand = false;
    bool isCreature = false;
    bool isBasic = false;
    bool isSnow = false;
    bool hasNonManaTapAbility = false;
    int allColorsMask = 0;           ///< 5-bit WUBRG mask across ALL options
    int freeUnrestrictedMask = 0;    ///< 6-bit mask: Tier 0 !restricted
    int freeRestrictedMask = 0;      ///< 6-bit mask: Tier 0 restricted only
    int anyTierUnrestrictedMask = 0; ///< 5-bit WUBRG mask: Tier 0 or 1 !restricted
    int maxTierProduced = 0;         ///< max totalProduced among active tier options
    QList<AutoTapOption> options;    ///< active tier options with totalProduced > 0
    QList<PermEntry> entries;        ///< sorted by cardId ascending
};

QList<Bucket> buildBuckets(const QList<AutoTapPermanent> &permanents, bool allowTier1)
{
    QList<BucketKey> keys;
    QList<QList<PermEntry>> grouped;

    for (int idx = 0; idx < permanents.size(); ++idx) {
        const AutoTapPermanent &p = permanents[idx];
        BucketKey key;
        key.isLand = p.isLand;
        key.isCreature = p.isCreature;
        key.isBasic = p.isBasic;
        key.isSnow = p.isSnow;
        key.hasNonManaTapAbility = p.hasNonManaTapAbility;
        key.sortedOptions = p.options;
        std::sort(key.sortedOptions.begin(), key.sortedOptions.end(), optionLess);

        int match = -1;
        for (int k = 0; k < keys.size(); ++k) {
            if (keys[k] == key) {
                match = k;
                break;
            }
        }
        if (match < 0) {
            match = keys.size();
            keys.append(std::move(key));
            grouped.emplaceBack();
        }
        grouped[match].append(PermEntry{p.cardId, p.cardName, idx});
    }

    QList<Bucket> buckets;
    buckets.reserve(keys.size());
    for (int k = 0; k < keys.size(); ++k) {
        Bucket b;
        b.isLand = keys[k].isLand;
        b.isCreature = keys[k].isCreature;
        b.isBasic = keys[k].isBasic;
        b.isSnow = keys[k].isSnow;
        b.hasNonManaTapAbility = keys[k].hasNonManaTapAbility;

        b.entries = std::move(grouped[k]);
        std::sort(b.entries.begin(), b.entries.end(), [](const PermEntry &a, const PermEntry &c) {
            if (a.cardId != c.cardId) {
                return a.cardId < c.cardId;
            }
            return a.origIndex < c.origIndex;
        });

        for (const AutoTapOption &opt : keys[k].sortedOptions) {
            if (optionEffectiveProduced(opt) <= 0) {
                continue;
            }
            const int mask = optionProduceMask(opt);
            b.allColorsMask |= (mask & kWubrgMask);
            if (opt.isCostless()) {
                if (opt.restricted) {
                    b.freeRestrictedMask |= mask;
                } else {
                    b.freeUnrestrictedMask |= mask;
                }
            }
            if (!opt.restricted) {
                b.anyTierUnrestrictedMask |= (mask & kWubrgMask);
            }
            if (allowTier1 || opt.isCostless()) {
                b.options.append(opt);
                b.maxTierProduced = qMax(b.maxTierProduced, optionEffectiveProduced(opt));
            }
        }
        // freeRestrictedMask counts only colors NOT already in freeUnrestrictedMask
        b.freeRestrictedMask &= ~b.freeUnrestrictedMask;

        buckets.append(std::move(b));
    }

    std::sort(buckets.begin(), buckets.end(), [](const Bucket &a, const Bucket &b) {
        if (a.entries.first().cardId != b.entries.first().cardId) {
            return a.entries.first().cardId < b.entries.first().cardId;
        }
        return a.entries.first().origIndex < b.entries.first().origIndex;
    });

    return buckets;
}

int supplyFor(const ManaPool &pool, int types, const ManaConversion &conversion)
{
    int supply = 0;
    for (int i = 0; i < kTypeCount; ++i) {
        if ((conversion.payableTypes(i) & types) != 0) {
            supply += pool.at(i);
        }
    }
    return supply;
}

int needOf(const ManaPool &fixed, int types)
{
    int need = 0;
    for (int i = 0; i < kTypeCount; ++i) {
        if ((types & (1 << i)) != 0) {
            need += fixed.at(i);
        }
    }
    return need;
}

/// Exact max {S} pips satisfiable by snowPool while remaining fixed pips are covered by snowPool + nonSnowPool.
int maxSnowSatisfied(const ConcreteDemand &demand,
                     const ManaPool &snowPool,
                     const ManaPool &nonSnowPool,
                     const ManaConversion &conversion)
{
    if (demand.snow <= 0 || snowPool.isEmpty()) {
        return 0;
    }
    int best = qMin(demand.snow, snowPool.total());
    const int snowTotal = snowPool.total();
    for (int types = 0; types < (1 << kTypeCount); ++types) {
        const int bound = supplyFor(nonSnowPool, types, conversion) + snowTotal - needOf(demand.fixed, types);
        if (bound < best) {
            best = bound;
        }
        if (best <= 0) {
            return 0;
        }
    }
    return qMax(0, best);
}

int utilityPenaltyFor(const Bucket &b, const AutoTapOption &opt, bool costHasSnow)
{
    int penalty = 0;
    if (opt.restricted) {
        penalty -= 200;
    }
    if (opt.sorcerySpeedOnly) {
        penalty -= 80;
    }
    if (opt.grantsUsefulKeyword) {
        penalty -= 120;
    }
    if (opt.grantsUnusedKeyword) {
        penalty += 120;
    }
    if (!costHasSnow && b.isSnow) {
        penalty += 30;
    }
    if (b.isCreature) {
        penalty += 80;
    } else if (!b.isLand) {
        penalty += 25;
    }
    if (b.hasNonManaTapAbility) {
        penalty += 150;
    }
    return penalty;
}

int flexPenaltyFor(const Bucket &b, const AutoTapOption &opt)
{
    int penalty = 20 * popcount5(b.allColorsMask);
    penalty -= 5 * opt.totalProduced();
    if (!b.isBasic) {
        penalty += 5;
    }
    return penalty;
}

struct TapRecord
{
    int bucketIdx = -1;
    int optIdx = -1;
    QList<int> chooseColors;
    QList<int> bonusColors;
};

struct DeferredPick
{
    int tapIdx = -1;
    int mask = 0;
    int mult = 1;
    bool isBonus = false;
};

struct PlanScore
{
    int totalLifeLoss = INT_MAX;
    int drawbackScore = INT_MAX;
    int snowShortfall = INT_MAX;
    int excessMana = INT_MAX;
    qint64 colorSpace = -1;
    int spentRestricted = 0;
    int spentTemporary = 0;
    int spentPersistent = 0;
    int tappedCount = INT_MAX;
    qint64 floatingColorSpace = -1;
    int utilityPenalty = INT_MAX;
    int flexAndGranularity = INT_MAX;
    QList<int> sortedCardIds;
};

bool isBetterScore(const PlanScore &a, const PlanScore &b)
{
    if (a.totalLifeLoss != b.totalLifeLoss) {
        return a.totalLifeLoss < b.totalLifeLoss;
    }
    if (a.drawbackScore != b.drawbackScore) {
        return a.drawbackScore < b.drawbackScore;
    }
    if (a.snowShortfall != b.snowShortfall) {
        return a.snowShortfall < b.snowShortfall;
    }
    if (a.excessMana != b.excessMana) {
        return a.excessMana < b.excessMana;
    }
    if (a.colorSpace != b.colorSpace) {
        return a.colorSpace > b.colorSpace;
    }
    if (a.spentRestricted != b.spentRestricted) {
        return a.spentRestricted > b.spentRestricted;
    }
    if (a.spentTemporary != b.spentTemporary) {
        return a.spentTemporary > b.spentTemporary;
    }
    if (a.spentPersistent != b.spentPersistent) {
        return a.spentPersistent > b.spentPersistent;
    }
    if (a.tappedCount != b.tappedCount) {
        return a.tappedCount < b.tappedCount;
    }
    if (a.floatingColorSpace != b.floatingColorSpace) {
        return a.floatingColorSpace > b.floatingColorSpace;
    }
    if (a.utilityPenalty != b.utilityPenalty) {
        return a.utilityPenalty < b.utilityPenalty;
    }
    if (a.flexAndGranularity != b.flexAndGranularity) {
        return a.flexAndGranularity < b.flexAndGranularity;
    }
    return a.sortedCardIds < b.sortedCardIds;
}

struct SearchState
{
    QList<int> availInBucket;
    QList<int> usedInBucket;
    ColorSpaceCounts cs;
    AutoTapFloating remFloating;
    AutoTapFloating spentFloating;
    ManaPool spend;
    ManaPool tappedPool;
    ManaPool availTapped;
    ManaPool snowPool;
    ManaPool remFixed;
    QList<TapRecord> taps;
    QList<DeferredPick> deferredPicks;
    int curLife = 0; // phyrexianLife + tapLifeLoss
    int curTapLifeLoss = 0;
    int curDrawback = 0;
    int curUtility = 0;
    int curFlex = 0;
    int remSnowManaPossible = 0;

    [[nodiscard]] int deferredTotal() const
    {
        int total = 0;
        for (const DeferredPick &dp : deferredPicks) {
            total += dp.mult;
        }
        return total;
    }

    [[nodiscard]] int floatingSpentTotal() const
    {
        return spentFloating.restricted.total() + spentFloating.temporary.total() + spentFloating.persistent.total();
    }
};

void addBucketToColorSpace(ColorSpaceCounts &cs, const Bucket &b, int delta)
{
    for (int c = 0; c < kTypeCount; ++c) {
        if ((b.freeUnrestrictedMask & (1 << c)) != 0) {
            cs.freeUnrestricted[c] += delta;
        }
        if ((b.freeRestrictedMask & (1 << c)) != 0) {
            cs.freeRestricted[c] += delta;
        }
    }
    for (int c = 0; c < kColorCount; ++c) {
        if ((b.anyTierUnrestrictedMask & (1 << c)) != 0) {
            cs.anyTierUnrestricted[c] += delta;
        }
    }
}

struct MultiManaEntry
{
    int bucketIdx = 0;
    int optIdx = 0;
    int prod = 0;
};

class DemandSolver
{
public:
    DemandSolver(const Cost &effectiveCost,
                 const AutoTapFloating &floating,
                 const QList<Bucket> &buckets,
                 const ManaConversion &conversion,
                 int baseLife,
                 int availableLife,
                 int maxPayableLife,
                 bool canLoseLife,
                 bool &hasBest,
                 PlanScore &bestScore,
                 AutoTapPlan &bestPlan,
                 int &totalNodesLeft)
        : effectiveCost_(effectiveCost), floating_(floating), floatingTotal_(floating.total()), buckets_(buckets),
          conversion_(conversion), baseLife_(baseLife), availableLife_(availableLife), maxPayableLife_(maxPayableLife),
          canLoseLife_(canLoseLife), hasBest_(hasBest), bestScore_(bestScore), bestPlan_(bestPlan),
          totalNodesLeft_(totalNodesLeft)
    {
        for (int b = 0; b < buckets_.size(); ++b) {
            for (int o = 0; o < buckets_[b].options.size(); ++o) {
                const int prod = optionEffectiveProduced(buckets_[b].options[o]);
                if (prod >= 2) {
                    multiMana_.append(MultiManaEntry{b, o, prod});
                } else if (prod == 1) {
                    unitMana_.append(MultiManaEntry{b, o, 1});
                }
            }
        }
    }

    void solve(const ConcreteDemand &demand, int demandNodeCap)
    {
        demand_ = &demand;
        demandNodesLeft_ = demandNodeCap;

        // Sort multiMana_ and unitMana_ once for deterministic & strong ordering
        const bool hasSnow = demand.snow > 0;
        auto cmpEntry = [this, hasSnow](const MultiManaEntry &x, const MultiManaEntry &y) {
            const Bucket &bx = buckets_[x.bucketIdx];
            const Bucket &by = buckets_[y.bucketIdx];
            const AutoTapOption &ox = bx.options[x.optIdx];
            const AutoTapOption &oy = by.options[y.optIdx];
            if (ox.lifeLoss != oy.lifeLoss) {
                return ox.lifeLoss < oy.lifeLoss;
            }
            if (ox.drawbackScore != oy.drawbackScore) {
                return ox.drawbackScore < oy.drawbackScore;
            }
            const int ux = utilityPenaltyFor(bx, ox, hasSnow);
            const int uy = utilityPenaltyFor(by, oy, hasSnow);
            if (ux != uy) {
                return ux < uy;
            }
            const int fx = flexPenaltyFor(bx, ox);
            const int fy = flexPenaltyFor(by, oy);
            if (fx != fy) {
                return fx < fy;
            }
            if (x.bucketIdx != y.bucketIdx) {
                return x.bucketIdx < y.bucketIdx;
            }
            return x.optIdx < y.optIdx;
        };
        std::sort(multiMana_.begin(), multiMana_.end(), cmpEntry);
        std::sort(unitMana_.begin(), unitMana_.end(), cmpEntry);

        SearchState initial = makeInitialState(demand);

        // Quick upper-bound feasibility check
        int maxBoardMana = 0;
        for (int b = 0; b < buckets_.size(); ++b) {
            maxBoardMana += buckets_[b].entries.size() * buckets_[b].maxTierProduced;
        }
        if (floatingTotal_.total() + maxBoardMana < demand.manaTotal()) {
            return;
        }

        // Seed incumbent with one fast greedy pass (unlimited by B&B cap)
        SearchState greedyState = initial;
        greedyPhaseA(greedyState);

        // Bounded Branch-and-Bound
        solvePhaseA(initial, -1, -1);
    }

private:
    SearchState makeInitialState(const ConcreteDemand &demand) const
    {
        SearchState st;
        st.availInBucket.resize(buckets_.size());
        st.usedInBucket.resize(buckets_.size());
        for (int b = 0; b < buckets_.size(); ++b) {
            const int cnt = static_cast<int>(buckets_[b].entries.size());
            st.availInBucket[b] = cnt;
            st.usedInBucket[b] = 0;
            addBucketToColorSpace(st.cs, buckets_[b], cnt);
            if (buckets_[b].isSnow) {
                st.remSnowManaPossible += cnt * buckets_[b].maxTierProduced;
            }
        }
        st.remFloating = floating_;
        for (int i = 0; i < kTypeCount; ++i) {
            st.remFloating.restricted.at(i) = qMax(0, st.remFloating.restricted.at(i));
            st.remFloating.temporary.at(i) = qMax(0, st.remFloating.temporary.at(i));
            st.remFloating.persistent.at(i) = qMax(0, st.remFloating.persistent.at(i));
        }
        st.remFixed = demand.fixed;
        st.curLife = demand.phyrexianLife;
        return st;
    }

    [[nodiscard]] bool passesLifeGuardrail(int tapLifeLoss) const
    {
        const int totalLife = baseLife_ + demand_->phyrexianLife;
        if (totalLife > 0 && (!canLoseLife_ || totalLife > maxPayableLife_)) {
            return false;
        }
        if (tapLifeLoss > 0 && (tapLifeLoss + totalLife) >= availableLife_) {
            return false;
        }
        return true;
    }

    [[nodiscard]] bool canPrune(const SearchState &st, int minExcess) const
    {
        if (!hasBest_) {
            return false;
        }
        if (st.curLife > bestScore_.totalLifeLoss) {
            return true;
        }
        if (st.curLife < bestScore_.totalLifeLoss) {
            return false;
        }
        if (st.curDrawback > bestScore_.drawbackScore) {
            return true;
        }
        if (st.curDrawback < bestScore_.drawbackScore) {
            return false;
        }
        const int minSnowShort =
            demand_->snow > 0 ? qMax(0, demand_->snow - (st.snowPool.total() + st.remSnowManaPossible)) : 0;
        if (minSnowShort > bestScore_.snowShortfall) {
            return true;
        }
        if (minSnowShort < bestScore_.snowShortfall) {
            return false;
        }
        if (minExcess > bestScore_.excessMana) {
            return true;
        }
        if (minExcess < bestScore_.excessMana) {
            return false;
        }
        return colorSpaceScore(st.cs) < bestScore_.colorSpace;
    }

    int pushTap(SearchState &st, int bucketIdx, int optIdx) const
    {
        const Bucket &b = buckets_[bucketIdx];
        const AutoTapOption &opt = b.options[optIdx];
        const int tapIdx = static_cast<int>(st.taps.size());
        TapRecord rec;
        rec.bucketIdx = bucketIdx;
        rec.optIdx = optIdx;
        st.taps.append(std::move(rec));

        --st.availInBucket[bucketIdx];
        ++st.usedInBucket[bucketIdx];
        addBucketToColorSpace(st.cs, b, -1);
        if (b.isSnow) {
            st.remSnowManaPossible -= b.maxTierProduced;
        }

        for (int i = 0; i < kTypeCount; ++i) {
            const int amt = opt.fixed.at(i);
            if (amt > 0) {
                st.tappedPool.at(i) += amt;
                st.availTapped.at(i) += amt;
                if (b.isSnow) {
                    st.snowPool.at(i) += amt;
                }
            }
        }
        if (opt.chooseCount > 0 && (opt.chooseMask & kAllTypesMask) != 0) {
            for (int i = 0; i < opt.chooseCount; ++i) {
                st.deferredPicks.append(
                    DeferredPick{tapIdx, opt.chooseMask & kAllTypesMask, 1 + opt.reflectBonusCopies, false});
            }
        }
        for (int i = 0; i < opt.anyColorBonusPicks; ++i) {
            st.deferredPicks.append(DeferredPick{tapIdx, kWubrgMask, 1, true});
        }

        st.curLife += opt.lifeLoss;
        st.curTapLifeLoss += opt.lifeLoss;
        st.curDrawback += opt.drawbackScore;
        st.curUtility += utilityPenaltyFor(b, opt, demand_->snow > 0);
        st.curFlex += flexPenaltyFor(b, opt);
        return tapIdx;
    }

    void resolveDeferredPick(SearchState &st, int dpIdx, int color) const
    {
        const DeferredPick dp = st.deferredPicks[dpIdx];
        st.deferredPicks.removeAt(dpIdx);
        TapRecord &rec = st.taps[dp.tapIdx];
        if (dp.isBonus) {
            rec.bonusColors.append(color);
        } else {
            rec.chooseColors.append(color);
        }
        st.tappedPool.at(color) += dp.mult;
        st.availTapped.at(color) += dp.mult;
        if (buckets_[rec.bucketIdx].isSnow) {
            st.snowPool.at(color) += dp.mult;
        }
    }

    void resolveAllDeferredDefault(SearchState &st) const
    {
        while (!st.deferredPicks.isEmpty()) {
            const int color = lowestBit(st.deferredPicks.first().mask);
            resolveDeferredPick(st, 0, color >= 0 ? color : 0);
        }
    }

    int consumeFloating(SearchState &st, int manaType) const
    {
        if (st.remFloating.restricted.at(manaType) > 0) {
            --st.remFloating.restricted.at(manaType);
            ++st.spentFloating.restricted.at(manaType);
            return 0;
        }
        if (st.remFloating.temporary.at(manaType) > 0) {
            --st.remFloating.temporary.at(manaType);
            ++st.spentFloating.temporary.at(manaType);
            return 1;
        }
        if (st.remFloating.persistent.at(manaType) > 0) {
            --st.remFloating.persistent.at(manaType);
            ++st.spentFloating.persistent.at(manaType);
            return 2;
        }
        return -1;
    }

    int bestFloatingColorForGeneric(const ManaPool &tierPool, const ManaPool &totalRem) const
    {
        int bestColor = -1;
        qint64 bestRemScore = -1;
        for (int c = 0; c < kTypeCount; ++c) {
            if (tierPool.at(c) <= 0) {
                continue;
            }
            ManaPool after = totalRem;
            --after.at(c);
            const qint64 sc = floatingColorSpaceScore(after);
            if (sc > bestRemScore) {
                bestRemScore = sc;
                bestColor = c;
            }
        }
        return bestColor;
    }

    void spendRemainingFloatingForGeneric(SearchState &st, int &remGeneric) const
    {
        ManaPool totalRem = st.remFloating.total();
        auto drainTier = [&](ManaPool &tierRem, ManaPool &tierSpent) {
            while (remGeneric > 0) {
                const int c = bestFloatingColorForGeneric(tierRem, totalRem);
                if (c < 0) {
                    break;
                }
                --tierRem.at(c);
                ++tierSpent.at(c);
                --totalRem.at(c);
                ++st.spend.at(c);
                --remGeneric;
            }
        };
        drainTier(st.remFloating.restricted, st.spentFloating.restricted);
        drainTier(st.remFloating.temporary, st.spentFloating.temporary);
        drainTier(st.remFloating.persistent, st.spentFloating.persistent);
    }

    void finalizeLeaf(SearchState st) const
    {
        resolveAllDeferredDefault(st);

        if (!passesLifeGuardrail(st.curTapLifeLoss)) {
            return;
        }

        int remGeneric = demand_->manaTotal() - st.spend.total();
        if (remGeneric < 0 || st.availTapped.total() < remGeneric) {
            return;
        }

        const ManaPool floatSpent = st.spentFloating.total();
        ManaPool availNonSnow;
        ManaPool availSnow;
        for (int c = 0; c < kTypeCount; ++c) {
            const int alreadySpentTapped = st.spend.at(c) - floatSpent.at(c);
            const int totalNonSnow = st.tappedPool.at(c) - st.snowPool.at(c);
            const int spentNonSnowFirst = qMin(alreadySpentTapped, totalNonSnow);
            availNonSnow.at(c) = totalNonSnow - spentNonSnowFirst;
            availSnow.at(c) = st.availTapped.at(c) - availNonSnow.at(c);
        }

        // Satisfy {S} pips from tapped snow mana first (C first, then G, R, B, U, W)
        int snowToTake = qMin(remGeneric, demand_->snow);
        for (int c = kTypeCount - 1; c >= 0 && snowToTake > 0; --c) {
            const int take = qMin(snowToTake, availSnow.at(c));
            if (take > 0) {
                st.spend.at(c) += take;
                st.availTapped.at(c) -= take;
                availSnow.at(c) -= take;
                remGeneric -= take;
                snowToTake -= take;
            }
        }
        // Spend tapped non-snow mana before remaining snow mana so colorless/non-snow pays generic first
        for (int c = kTypeCount - 1; c >= 0 && remGeneric > 0; --c) {
            const int take = qMin(remGeneric, availNonSnow.at(c));
            if (take > 0) {
                st.spend.at(c) += take;
                st.availTapped.at(c) -= take;
                availNonSnow.at(c) -= take;
                remGeneric -= take;
            }
        }
        for (int c = kTypeCount - 1; c >= 0 && remGeneric > 0; --c) {
            const int take = qMin(remGeneric, availSnow.at(c));
            if (take > 0) {
                st.spend.at(c) += take;
                st.availTapped.at(c) -= take;
                availSnow.at(c) -= take;
                remGeneric -= take;
            }
        }
        if (remGeneric != 0) {
            return;
        }

        const ManaPool excess = st.availTapped;
        const int totalLife = baseLife_ + demand_->phyrexianLife;

        // Defensive verification against rules::checkPayment
        ManaPool availablePool = floatingTotal_;
        for (int i = 0; i < kTypeCount; ++i) {
            availablePool.at(i) += st.tappedPool.at(i);
        }
        const QString checkErr = checkPayment(effectiveCost_, availablePool, {st.spend, totalLife}, conversion_);
        if (!checkErr.isEmpty()) {
            return;
        }

        ManaPool spentSnowPool;
        ManaPool spentNonSnowPool = floatSpent;
        for (int i = 0; i < kTypeCount; ++i) {
            const int tappedSpent = st.spend.at(i) - floatSpent.at(i);
            spentSnowPool.at(i) = qMin(tappedSpent, st.snowPool.at(i));
            spentNonSnowPool.at(i) += tappedSpent - spentSnowPool.at(i);
        }
        const int snowSat = maxSnowSatisfied(*demand_, spentSnowPool, spentNonSnowPool, conversion_);
        const int snowShort = qMax(0, demand_->snow - snowSat);

        PlanScore score;
        score.totalLifeLoss = st.curLife;
        score.drawbackScore = st.curDrawback;
        score.snowShortfall = snowShort;
        score.excessMana = excess.total();
        score.colorSpace = colorSpaceScore(st.cs);
        score.spentRestricted = st.spentFloating.restricted.total();
        score.spentTemporary = st.spentFloating.temporary.total();
        score.spentPersistent = st.spentFloating.persistent.total();
        score.tappedCount = static_cast<int>(st.taps.size());
        score.floatingColorSpace = floatingColorSpaceScore(st.remFloating.total());
        score.utilityPenalty = st.curUtility;
        score.flexAndGranularity = st.curFlex;

        QList<int> bucketTakeCursor(buckets_.size(), 0);
        QList<AutoTapStep> steps;
        steps.reserve(st.taps.size());
        for (const TapRecord &rec : std::as_const(st.taps)) {
            const Bucket &b = buckets_[rec.bucketIdx];
            const AutoTapOption &opt = b.options[rec.optIdx];
            const int entryIdx = bucketTakeCursor[rec.bucketIdx]++;
            const PermEntry &pe = b.entries[entryIdx];

            AutoTapStep step;
            step.cardId = pe.cardId;
            step.cardName = pe.cardName;
            step.abilityIndex = opt.abilityIndex;
            step.abilityKey = opt.abilityKey;
            step.lifeLoss = opt.lifeLoss;
            step.restricted = opt.restricted;
            step.warning = opt.warning;

            ManaPool stepPool = opt.fixed;
            for (const int c : rec.chooseColors) {
                step.choice.append(QString(ManaPool::letter(c)));
                stepPool.at(c) += 1 + opt.reflectBonusCopies;
            }
            if (opt.reflectBonusChoiceCount > 0 && !rec.chooseColors.isEmpty()) {
                for (int i = 0; i < opt.reflectBonusChoiceCount; ++i) {
                    const int c = rec.chooseColors[i % rec.chooseColors.size()];
                    step.choice.append(QStringLiteral("bonus:") + ManaPool::letter(c));
                }
            }
            for (const int c : rec.bonusColors) {
                step.choice.append(QStringLiteral("bonus:") + ManaPool::letter(c));
                ++stepPool.at(c);
            }

            for (int i = 0; i < kTypeCount; ++i) {
                if (stepPool.at(i) > 0) {
                    step.produced.append(QString(stepPool.at(i), ManaPool::letter(i)));
                }
            }
            steps.append(std::move(step));
            score.sortedCardIds.append(pe.cardId);
        }
        std::sort(score.sortedCardIds.begin(), score.sortedCardIds.end());
        std::sort(steps.begin(), steps.end(), [](const AutoTapStep &a, const AutoTapStep &b) {
            if (a.cardId != b.cardId) {
                return a.cardId < b.cardId;
            }
            if (a.abilityIndex != b.abilityIndex) {
                return a.abilityIndex < b.abilityIndex;
            }
            return a.abilityKey < b.abilityKey;
        });

        if (!hasBest_ || isBetterScore(score, bestScore_)) {
            hasBest_ = true;
            bestScore_ = std::move(score);

            AutoTapPlan plan;
            plan.feasible = true;
            plan.steps = std::move(steps);
            plan.spend = st.spend;
            plan.life = totalLife;
            plan.tapLifeLoss = st.curTapLifeLoss;
            plan.excess = excess;
            for (const AutoTapStep &s : std::as_const(plan.steps)) {
                if (!s.warning.isEmpty()) {
                    plan.warnings.append(s.warning);
                }
            }
            if (snowShort > 0) {
                plan.warnings.append(
                    QStringLiteral("{S} requires mana from a snow source; not enough snow sources available"));
            }
            if (!plan.excess.isEmpty()) {
                plan.warnings.append(QStringLiteral("Leaves %1 floating").arg(plan.excess.toString()));
            }
            bestPlan_ = std::move(plan);
        }
    }

    int pickBestUnitEntryGreedy(const SearchState &st) const
    {
        int bestIdx = -1;
        int bestLife = INT_MAX;
        int bestDrawback = INT_MAX;
        qint64 bestCs = -1;
        int bestUtil = INT_MAX;
        int bestFlex = INT_MAX;
        int bestCardId = INT_MAX;

        for (int i = 0; i < unitMana_.size(); ++i) {
            const MultiManaEntry &e = unitMana_[i];
            if (st.availInBucket[e.bucketIdx] <= 0) {
                continue;
            }
            const Bucket &b = buckets_[e.bucketIdx];
            const AutoTapOption &opt = b.options[e.optIdx];
            if (!passesLifeGuardrail(st.curTapLifeLoss + opt.lifeLoss)) {
                continue;
            }
            ColorSpaceCounts nextCs = st.cs;
            addBucketToColorSpace(nextCs, b, -1);
            const qint64 csScore = colorSpaceScore(nextCs);
            const int util = utilityPenaltyFor(b, opt, demand_->snow > 0);
            const int flex = flexPenaltyFor(b, opt);
            const int cid = b.entries[st.usedInBucket[e.bucketIdx]].cardId;

            bool better = false;
            if (opt.lifeLoss != bestLife) {
                better = opt.lifeLoss < bestLife;
            } else if (opt.drawbackScore != bestDrawback) {
                better = opt.drawbackScore < bestDrawback;
            } else if (csScore != bestCs) {
                better = csScore > bestCs;
            } else if (util != bestUtil) {
                better = util < bestUtil;
            } else if (flex != bestFlex) {
                better = flex < bestFlex;
            } else {
                better = cid < bestCardId;
            }
            if (better) {
                bestIdx = i;
                bestLife = opt.lifeLoss;
                bestDrawback = opt.drawbackScore;
                bestCs = csScore;
                bestUtil = util;
                bestFlex = flex;
                bestCardId = cid;
            }
        }
        return bestIdx;
    }

    int safeSlopeChunk(const SearchState &st, const Bucket &b, int remGeneric) const
    {
        int chunk = qMin(st.availInBucket[&b - buckets_.constData()], remGeneric);
        if (chunk <= 1) {
            return chunk;
        }
        for (int c = 0; c < kColorCount; ++c) {
            if ((b.freeUnrestrictedMask & (1 << c)) != 0) {
                const int cnt = st.cs.freeUnrestricted[c];
                if (cnt <= 4) {
                    return 1;
                }
                chunk = qMin(chunk, cnt - 4);
            }
            if ((b.freeRestrictedMask & (1 << c)) != 0) {
                const int cnt = st.cs.freeUnrestricted[c] + st.cs.freeRestricted[c];
                if (cnt <= 4) {
                    return 1;
                }
                chunk = qMin(chunk, cnt - 4);
            }
            if ((b.anyTierUnrestrictedMask & (1 << c)) != 0) {
                const int cnt = st.cs.anyTierUnrestricted[c];
                if (cnt <= 4) {
                    return 1;
                }
                chunk = qMin(chunk, cnt - 4);
            }
        }
        if ((b.freeUnrestrictedMask & (1 << 5)) != 0) {
            const int cnt = st.cs.freeUnrestricted[5];
            if (cnt <= 4) {
                return 1;
            }
            chunk = qMin(chunk, cnt - 4);
        }
        return qMax(1, chunk);
    }

    void completeUnitManaGreedy(SearchState st, int remGeneric) const
    {
        while (remGeneric > 0) {
            const int idx = pickBestUnitEntryGreedy(st);
            if (idx < 0) {
                return;
            }
            const MultiManaEntry &e = unitMana_[idx];
            const int chunk = safeSlopeChunk(st, buckets_[e.bucketIdx], remGeneric);
            for (int k = 0; k < chunk; ++k) {
                pushTap(st, e.bucketIdx, e.optIdx);
                resolveAllDeferredDefault(st);
            }
            remGeneric -= chunk;
            if (canPrune(st, 0)) {
                return;
            }
        }
        finalizeLeaf(std::move(st));
    }

    void completePhaseBGreedy(SearchState st) const
    {
        resolveAllDeferredDefault(st);
        int remGeneric = demand_->manaTotal() - st.spend.total() - st.availTapped.total();
        if (remGeneric <= 0) {
            finalizeLeaf(std::move(st));
            return;
        }
        // Try floating + unit mana first if possible, else include multi-mana
        SearchState floatFirst = st;
        int remAfterFloat = remGeneric;
        spendRemainingFloatingForGeneric(floatFirst, remAfterFloat);
        if (remAfterFloat == 0) {
            finalizeLeaf(std::move(floatFirst));
            return;
        }

        // Compare multi-mana step vs unit-mana step greedily
        while (remGeneric > 0) {
            const int remFloatAvail = st.remFloating.total().total();
            if (remFloatAvail > 0) {
                // Check if any multi-mana option matches remGeneric cleanly without floating
                bool exactMultiFound = false;
                for (const MultiManaEntry &e : multiMana_) {
                    if (st.availInBucket[e.bucketIdx] > 0 && e.prod == remGeneric &&
                        passesLifeGuardrail(st.curTapLifeLoss + buckets_[e.bucketIdx].options[e.optIdx].lifeLoss)) {
                        exactMultiFound = true;
                        break;
                    }
                }
                if (!exactMultiFound || remFloatAvail >= remGeneric) {
                    spendRemainingFloatingForGeneric(st, remGeneric);
                    continue;
                }
            }

            int bestIsMulti = -1;
            int bestIdx = -1;
            int bestLife = INT_MAX;
            int bestDrawback = INT_MAX;
            int bestExcess = INT_MAX;
            qint64 bestCs = -1;
            int bestUtil = INT_MAX;
            int bestFlex = INT_MAX;

            auto evalCandidate = [&](int isMulti, int idx, int bucketIdx, int optIdx, int prod) {
                if (st.availInBucket[bucketIdx] <= 0) {
                    return;
                }
                const Bucket &b = buckets_[bucketIdx];
                const AutoTapOption &opt = b.options[optIdx];
                if (!passesLifeGuardrail(st.curTapLifeLoss + opt.lifeLoss)) {
                    return;
                }
                const int exc = qMax(0, prod - remGeneric);
                ColorSpaceCounts nextCs = st.cs;
                addBucketToColorSpace(nextCs, b, -1);
                const qint64 csScore = colorSpaceScore(nextCs);
                const int util = utilityPenaltyFor(b, opt, demand_->snow > 0);
                const int flex = flexPenaltyFor(b, opt);

                bool better = false;
                if (opt.lifeLoss != bestLife) {
                    better = opt.lifeLoss < bestLife;
                } else if (opt.drawbackScore != bestDrawback) {
                    better = opt.drawbackScore < bestDrawback;
                } else if (exc != bestExcess) {
                    better = exc < bestExcess;
                } else if (csScore != bestCs) {
                    better = csScore > bestCs;
                } else if (util != bestUtil) {
                    better = util < bestUtil;
                } else if (flex != bestFlex) {
                    better = flex < bestFlex;
                }
                if (better) {
                    bestIsMulti = isMulti;
                    bestIdx = idx;
                    bestLife = opt.lifeLoss;
                    bestDrawback = opt.drawbackScore;
                    bestExcess = exc;
                    bestCs = csScore;
                    bestUtil = util;
                    bestFlex = flex;
                }
            };

            for (int i = 0; i < multiMana_.size(); ++i) {
                evalCandidate(1, i, multiMana_[i].bucketIdx, multiMana_[i].optIdx, multiMana_[i].prod);
            }
            const int unitIdx = pickBestUnitEntryGreedy(st);
            if (unitIdx >= 0) {
                evalCandidate(0, unitIdx, unitMana_[unitIdx].bucketIdx, unitMana_[unitIdx].optIdx, 1);
            }
            if (bestIdx < 0) {
                return;
            }
            if (bestIsMulti == 1) {
                const MultiManaEntry &e = multiMana_[bestIdx];
                pushTap(st, e.bucketIdx, e.optIdx);
                resolveAllDeferredDefault(st);
                remGeneric -= e.prod;
            } else {
                const MultiManaEntry &e = unitMana_[bestIdx];
                const int chunk = safeSlopeChunk(st, buckets_[e.bucketIdx], remGeneric);
                for (int k = 0; k < chunk; ++k) {
                    pushTap(st, e.bucketIdx, e.optIdx);
                    resolveAllDeferredDefault(st);
                }
                remGeneric -= chunk;
            }
        }
        finalizeLeaf(std::move(st));
    }

    void solveUnitManaExactBnb(SearchState &st, int remGeneric, int unitIdx) const
    {
        if (remGeneric <= 0) {
            finalizeLeaf(st);
            return;
        }
        if (demandNodesLeft_ <= 0 || totalNodesLeft_ <= 0) {
            completeUnitManaGreedy(st, remGeneric);
            return;
        }
        --demandNodesLeft_;
        --totalNodesLeft_;

        if (canPrune(st, 0)) {
            return;
        }
        if (unitIdx >= unitMana_.size()) {
            return;
        }
        const MultiManaEntry &e = unitMana_[unitIdx];
        const int avail = st.availInBucket[e.bucketIdx];
        const int maxK = qMin(avail, remGeneric);

        // Try taking k copies (0..maxK), preferring smaller/greedy-friendly branching
        for (int k = maxK; k >= 0; --k) {
            SearchState next = st;
            bool ok = true;
            for (int c = 0; c < k; ++c) {
                if (!passesLifeGuardrail(next.curTapLifeLoss + buckets_[e.bucketIdx].options[e.optIdx].lifeLoss)) {
                    ok = false;
                    break;
                }
                pushTap(next, e.bucketIdx, e.optIdx);
                resolveAllDeferredDefault(next);
            }
            if (ok && !canPrune(next, 0)) {
                solveUnitManaExactBnb(next, remGeneric - k, unitIdx + 1);
            }
        }
    }

    void solvePhaseBRec(SearchState &st, int remGeneric, int multiIdx) const
    {
        if (remGeneric <= 0) {
            finalizeLeaf(st);
            return;
        }
        if (demandNodesLeft_ <= 0 || totalNodesLeft_ <= 0) {
            completePhaseBGreedy(st);
            return;
        }
        --demandNodesLeft_;
        --totalNodesLeft_;

        const int minExc = qMax(0, -remGeneric);
        if (canPrune(st, minExc)) {
            return;
        }

        if (multiIdx < multiMana_.size()) {
            const MultiManaEntry &e = multiMana_[multiIdx];
            const int avail = st.availInBucket[e.bucketIdx];
            if (avail > 0) {
                const AutoTapOption &opt = buckets_[e.bucketIdx].options[e.optIdx];
                const int maxNeed = (remGeneric + e.prod - 1) / e.prod;
                const int maxTake = qMin(avail, maxNeed);

                // Build candidate k counts: try exact-fit / low-excess first, plus k = 0
                QList<int> ks;
                for (int k = 1; k <= maxTake; ++k) {
                    ks.append(k);
                }
                ks.append(0);
                std::sort(ks.begin(), ks.end(), [remGeneric, &e](int a, int b) {
                    const int excA = qMax(0, a * e.prod - remGeneric);
                    const int excB = qMax(0, b * e.prod - remGeneric);
                    if (excA != excB) {
                        return excA < excB;
                    }
                    return a > b;
                });

                for (const int k : ks) {
                    if (k == 0) {
                        solvePhaseBRec(st, remGeneric, multiIdx + 1);
                        continue;
                    }
                    SearchState next = st;
                    bool ok = true;
                    for (int c = 0; c < k; ++c) {
                        if (!passesLifeGuardrail(next.curTapLifeLoss + opt.lifeLoss)) {
                            ok = false;
                            break;
                        }
                        pushTap(next, e.bucketIdx, e.optIdx);
                        resolveAllDeferredDefault(next);
                    }
                    if (!ok) {
                        continue;
                    }
                    const int nextRem = remGeneric - k * e.prod;
                    const int nextMinExc = qMax(0, -nextRem);
                    if (!canPrune(next, nextMinExc)) {
                        solvePhaseBRec(next, nextRem, multiIdx + 1);
                    }
                }
                return;
            }
            solvePhaseBRec(st, remGeneric, multiIdx + 1);
            return;
        }

        // All multi-mana options decided: greedily spend remaining floating mana first
        spendRemainingFloatingForGeneric(st, remGeneric);
        if (remGeneric <= 0) {
            finalizeLeaf(st);
            return;
        }

        // Remaining generic needs unit-mana taps
        completeUnitManaGreedy(st, remGeneric);
        if (remGeneric <= 4 && unitMana_.size() <= 10 && demandNodesLeft_ > 32) {
            solveUnitManaExactBnb(st, remGeneric, 0);
        }
    }

    void solvePhaseB(SearchState st) const
    {
        resolveAllDeferredDefault(st);
        const int remGeneric = demand_->manaTotal() - st.spend.total() - st.availTapped.total();
        if (remGeneric <= 0) {
            finalizeLeaf(std::move(st));
            return;
        }
        completePhaseBGreedy(st);
        solvePhaseBRec(st, remGeneric, 0);
    }

    int findMostConstrainedPip(const SearchState &st, int &outSupplyCount) const
    {
        int bestPip = -1;
        outSupplyCount = INT_MAX;
        const ManaPool remFloatTotal = st.remFloating.total();

        for (int p = 0; p < kTypeCount; ++p) {
            if (st.remFixed.at(p) <= 0) {
                continue;
            }
            int supply = 0;
            for (int m = 0; m < kTypeCount; ++m) {
                if (!conversion_.pays(m, p)) {
                    continue;
                }
                supply += st.availTapped.at(m);
                supply += remFloatTotal.at(m);
            }
            for (const DeferredPick &dp : st.deferredPicks) {
                for (int m = 0; m < kTypeCount; ++m) {
                    if ((dp.mask & (1 << m)) != 0 && conversion_.pays(m, p)) {
                        supply += dp.mult;
                        break;
                    }
                }
            }
            for (int b = 0; b < buckets_.size(); ++b) {
                if (st.availInBucket[b] <= 0) {
                    continue;
                }
                for (const AutoTapOption &opt : buckets_[b].options) {
                    const int mask = optionProduceMask(opt);
                    bool canPay = false;
                    for (int m = 0; m < kTypeCount; ++m) {
                        if ((mask & (1 << m)) != 0 && conversion_.pays(m, p)) {
                            canPay = true;
                            break;
                        }
                    }
                    if (canPay) {
                        supply += st.availInBucket[b] * optionEffectiveProduced(opt);
                        break;
                    }
                }
            }
            if (supply < outSupplyCount) {
                outSupplyCount = supply;
                bestPip = p;
            }
        }
        return bestPip;
    }

    struct PhaseACandidate
    {
        enum Kind
        {
            UseAvailTapped = 0,
            UseDeferred = 1,
            UseFloating = 2,
            TapPermanent = 3,
        };
        Kind kind = TapPermanent;
        int manaType = 0;
        int idxA = 0; // deferredIdx or bucketIdx
        int idxB = 0; // optIdx
        int floatTier = 0;
        int lifeLoss = 0;
        int drawback = 0;
        int excessImpact = 0;
        qint64 csAfter = 0;
        int utility = 0;
        int flex = 0;
        int cardId = 0;
        int actionKey = 0;
    };

    QList<PhaseACandidate> buildPhaseACandidates(const SearchState &st, int pip) const
    {
        QList<PhaseACandidate> cands;
        const ManaPool remFloatTotal = st.remFloating.total();
        const int curUsedTotal = st.spend.total() + st.availTapped.total() + st.deferredTotal();
        const qint64 baseCs = colorSpaceScore(st.cs);

        // 1. Existing availTapped
        for (int m = 0; m < kTypeCount; ++m) {
            if (st.availTapped.at(m) > 0 && conversion_.pays(m, pip)) {
                PhaseACandidate c;
                c.kind = PhaseACandidate::UseAvailTapped;
                c.manaType = m;
                c.csAfter = baseCs;
                c.actionKey = m;
                cands.append(c);
            }
        }

        // 2. Existing deferredPicks (deduplicated per tapIdx + isBonus + manaType)
        for (int dpIdx = 0; dpIdx < st.deferredPicks.size(); ++dpIdx) {
            const DeferredPick &dp = st.deferredPicks[dpIdx];
            bool dup = false;
            for (int prev = 0; prev < dpIdx; ++prev) {
                if (st.deferredPicks[prev].tapIdx == dp.tapIdx && st.deferredPicks[prev].isBonus == dp.isBonus &&
                    st.deferredPicks[prev].mask == dp.mask) {
                    dup = true;
                    break;
                }
            }
            if (dup) {
                continue;
            }
            for (int m = 0; m < kTypeCount; ++m) {
                if ((dp.mask & (1 << m)) != 0 && conversion_.pays(m, pip)) {
                    PhaseACandidate c;
                    c.kind = PhaseACandidate::UseDeferred;
                    c.manaType = m;
                    c.idxA = dpIdx;
                    c.excessImpact = qMax(0, curUsedTotal - demand_->manaTotal());
                    c.csAfter = baseCs;
                    c.actionKey = 100 + dpIdx * 8 + m;
                    cands.append(c);
                }
            }
        }

        // 3. Floating mana
        for (int m = 0; m < kTypeCount; ++m) {
            if (remFloatTotal.at(m) <= 0 || !conversion_.pays(m, pip)) {
                continue;
            }
            int tier = 2;
            if (st.remFloating.restricted.at(m) > 0) {
                tier = 0;
            } else if (st.remFloating.temporary.at(m) > 0) {
                tier = 1;
            }
            PhaseACandidate c;
            c.kind = PhaseACandidate::UseFloating;
            c.manaType = m;
            c.floatTier = tier;
            c.excessImpact = qMax(0, (curUsedTotal + 1) - demand_->manaTotal());
            c.csAfter = baseCs;
            c.actionKey = 1000 + m;
            cands.append(c);
        }

        // 4. Tap a permanent from a bucket
        for (int b = 0; b < buckets_.size(); ++b) {
            if (st.availInBucket[b] <= 0) {
                continue;
            }
            const Bucket &bucket = buckets_[b];
            ColorSpaceCounts nextCs = st.cs;
            addBucketToColorSpace(nextCs, bucket, -1);
            const qint64 nextCsScore = colorSpaceScore(nextCs);
            const int cid = bucket.entries[st.usedInBucket[b]].cardId;

            for (int o = 0; o < bucket.options.size(); ++o) {
                const AutoTapOption &opt = bucket.options[o];
                if (!passesLifeGuardrail(st.curTapLifeLoss + opt.lifeLoss)) {
                    continue;
                }
                const int prod = optionEffectiveProduced(opt);
                const int optMask = optionProduceMask(opt);
                const int util = utilityPenaltyFor(bucket, opt, demand_->snow > 0);
                const int flex = flexPenaltyFor(bucket, opt);

                for (int m = 0; m < kTypeCount; ++m) {
                    if ((optMask & (1 << m)) == 0 || !conversion_.pays(m, pip)) {
                        continue;
                    }
                    PhaseACandidate c;
                    c.kind = PhaseACandidate::TapPermanent;
                    c.manaType = m;
                    c.idxA = b;
                    c.idxB = o;
                    c.lifeLoss = opt.lifeLoss;
                    c.drawback = opt.drawbackScore;
                    c.excessImpact = qMax(0, (curUsedTotal + prod) - demand_->manaTotal());
                    c.csAfter = nextCsScore;
                    c.utility = util;
                    c.flex = flex;
                    c.cardId = cid;
                    c.actionKey = 10000 + ((b * 64 + o) * 8 + m);
                    cands.append(c);
                }
            }
        }

        std::sort(cands.begin(), cands.end(), [](const PhaseACandidate &a, const PhaseACandidate &b) {
            if (a.kind != b.kind) {
                return a.kind < b.kind;
            }
            if (a.kind == PhaseACandidate::UseFloating && a.floatTier != b.floatTier) {
                return a.floatTier < b.floatTier;
            }
            if (a.lifeLoss != b.lifeLoss) {
                return a.lifeLoss < b.lifeLoss;
            }
            if (a.drawback != b.drawback) {
                return a.drawback < b.drawback;
            }
            if (a.excessImpact != b.excessImpact) {
                return a.excessImpact < b.excessImpact;
            }
            if (a.csAfter != b.csAfter) {
                return a.csAfter > b.csAfter;
            }
            if (a.utility != b.utility) {
                return a.utility < b.utility;
            }
            if (a.flex != b.flex) {
                return a.flex < b.flex;
            }
            if (a.cardId != b.cardId) {
                return a.cardId < b.cardId;
            }
            return a.actionKey < b.actionKey;
        });

        return cands;
    }

    bool applyPhaseACandidate(SearchState &next, const PhaseACandidate &c, int pip) const
    {
        switch (c.kind) {
            case PhaseACandidate::UseAvailTapped:
                --next.availTapped.at(c.manaType);
                ++next.spend.at(c.manaType);
                --next.remFixed.at(pip);
                return true;
            case PhaseACandidate::UseDeferred:
                resolveDeferredPick(next, c.idxA, c.manaType);
                --next.availTapped.at(c.manaType);
                ++next.spend.at(c.manaType);
                --next.remFixed.at(pip);
                return true;
            case PhaseACandidate::UseFloating:
                if (consumeFloating(next, c.manaType) < 0) {
                    return false;
                }
                ++next.spend.at(c.manaType);
                --next.remFixed.at(pip);
                return true;
            case PhaseACandidate::TapPermanent: {
                const int prevDpCount = static_cast<int>(next.deferredPicks.size());
                pushTap(next, c.idxA, c.idxB);
                const AutoTapOption &opt = buckets_[c.idxA].options[c.idxB];
                if (opt.fixed.at(c.manaType) > 0) {
                    --next.availTapped.at(c.manaType);
                    ++next.spend.at(c.manaType);
                    --next.remFixed.at(pip);
                    return true;
                }
                for (int dpIdx = prevDpCount; dpIdx < next.deferredPicks.size(); ++dpIdx) {
                    if ((next.deferredPicks[dpIdx].mask & (1 << c.manaType)) != 0) {
                        resolveDeferredPick(next, dpIdx, c.manaType);
                        --next.availTapped.at(c.manaType);
                        ++next.spend.at(c.manaType);
                        --next.remFixed.at(pip);
                        return true;
                    }
                }
                return false;
            }
        }
        return false;
    }

    QList<PhaseACandidate> buildSnowTapCandidates(const SearchState &st) const
    {
        QList<PhaseACandidate> cands;
        const int curUsedTotal = st.spend.total() + st.availTapped.total() + st.deferredTotal();
        for (int b = 0; b < buckets_.size(); ++b) {
            const Bucket &bucket = buckets_[b];
            if (!bucket.isSnow || st.availInBucket[b] <= 0) {
                continue;
            }
            ColorSpaceCounts nextCs = st.cs;
            addBucketToColorSpace(nextCs, bucket, -1);
            const qint64 nextCsScore = colorSpaceScore(nextCs);
            const int cid = bucket.entries[st.usedInBucket[b]].cardId;
            for (int o = 0; o < bucket.options.size(); ++o) {
                const AutoTapOption &opt = bucket.options[o];
                if (!passesLifeGuardrail(st.curTapLifeLoss + opt.lifeLoss)) {
                    continue;
                }
                PhaseACandidate c;
                c.kind = PhaseACandidate::TapPermanent;
                c.idxA = b;
                c.idxB = o;
                c.lifeLoss = opt.lifeLoss;
                c.drawback = opt.drawbackScore;
                c.excessImpact = qMax(0, (curUsedTotal + optionEffectiveProduced(opt)) - demand_->manaTotal());
                c.csAfter = nextCsScore;
                c.utility = utilityPenaltyFor(bucket, opt, true);
                c.flex = flexPenaltyFor(bucket, opt);
                c.cardId = cid;
                c.actionKey = b * 64 + o;
                cands.append(c);
            }
        }
        std::sort(cands.begin(), cands.end(), [](const PhaseACandidate &a, const PhaseACandidate &b) {
            if (a.lifeLoss != b.lifeLoss) {
                return a.lifeLoss < b.lifeLoss;
            }
            if (a.drawback != b.drawback) {
                return a.drawback < b.drawback;
            }
            if (a.excessImpact != b.excessImpact) {
                return a.excessImpact < b.excessImpact;
            }
            if (a.csAfter != b.csAfter) {
                return a.csAfter > b.csAfter;
            }
            if (a.utility != b.utility) {
                return a.utility < b.utility;
            }
            if (a.flex != b.flex) {
                return a.flex < b.flex;
            }
            return a.cardId < b.cardId;
        });
        return cands;
    }

    void greedyPhaseA(SearchState st) const
    {
        while (true) {
            int supply = 0;
            const int pip = findMostConstrainedPip(st, supply);
            if (pip < 0) {
                break;
            }
            if (supply <= 0) {
                return;
            }
            const QList<PhaseACandidate> cands = buildPhaseACandidates(st, pip);
            if (cands.isEmpty()) {
                return;
            }
            if (!applyPhaseACandidate(st, cands.first(), pip)) {
                return;
            }
        }
        while (demand_->snow > 0 && st.remSnowManaPossible > 0) {
            SearchState probe = st;
            resolveAllDeferredDefault(probe);
            ManaPool nonSnow = probe.spentFloating.total();
            for (int i = 0; i < kTypeCount; ++i) {
                nonSnow.at(i) += probe.tappedPool.at(i) - probe.snowPool.at(i);
            }
            if (maxSnowSatisfied(*demand_, probe.snowPool, nonSnow, conversion_) >= demand_->snow) {
                break;
            }
            const QList<PhaseACandidate> snowCands = buildSnowTapCandidates(st);
            if (snowCands.isEmpty()) {
                break;
            }
            pushTap(st, snowCands.first().idxA, snowCands.first().idxB);
        }
        completePhaseBGreedy(std::move(st));
    }

    void solvePhaseA(SearchState &st, int prevPip, int prevTapActionKey) const
    {
        if (demandNodesLeft_ <= 0 || totalNodesLeft_ <= 0) {
            return;
        }
        --demandNodesLeft_;
        --totalNodesLeft_;

        const int minExc =
            qMax(0, (st.spend.total() + st.availTapped.total() + st.deferredTotal()) - demand_->manaTotal());
        if (canPrune(st, minExc)) {
            return;
        }

        int supply = 0;
        const int pip = findMostConstrainedPip(st, supply);
        if (pip >= 0) {
            if (supply <= 0) {
                return;
            }
            const QList<PhaseACandidate> cands = buildPhaseACandidates(st, pip);
            for (const PhaseACandidate &c : cands) {
                if (demandNodesLeft_ <= 0 || totalNodesLeft_ <= 0) {
                    break;
                }
                if (c.kind == PhaseACandidate::TapPermanent && pip == prevPip && c.actionKey < prevTapActionKey) {
                    continue;
                }
                SearchState next = st;
                if (!applyPhaseACandidate(next, c, pip)) {
                    continue;
                }
                const int nextPrevKey = (c.kind == PhaseACandidate::TapPermanent) ? c.actionKey : -1;
                solvePhaseA(next, pip, nextPrevKey);
            }
            return;
        }

        // All fixed pips satisfied; handle {S} snow sources if needed
        if (demand_->snow > 0 && st.remSnowManaPossible > 0) {
            SearchState probe = st;
            resolveAllDeferredDefault(probe);
            ManaPool nonSnow = probe.spentFloating.total();
            for (int i = 0; i < kTypeCount; ++i) {
                nonSnow.at(i) += probe.tappedPool.at(i) - probe.snowPool.at(i);
            }
            const int snowSat = maxSnowSatisfied(*demand_, probe.snowPool, nonSnow, conversion_);
            if (snowSat < demand_->snow) {
                const QList<PhaseACandidate> snowCands = buildSnowTapCandidates(st);
                bool anyCostlessSnow = false;
                for (const PhaseACandidate &sc : snowCands) {
                    if (demandNodesLeft_ <= 0 || totalNodesLeft_ <= 0) {
                        break;
                    }
                    if (sc.actionKey < prevTapActionKey && prevPip == 99) {
                        continue;
                    }
                    if (sc.lifeLoss == 0 && sc.drawback == 0) {
                        anyCostlessSnow = true;
                    }
                    SearchState next = st;
                    pushTap(next, sc.idxA, sc.idxB);
                    solvePhaseA(next, 99, sc.actionKey);
                }
                // Allow fallback without extra snow tap only if no costless snow tap existed
                if (!anyCostlessSnow) {
                    solvePhaseB(st);
                }
                return;
            }
        }

        solvePhaseB(std::move(st));
    }

    const Cost &effectiveCost_;
    const AutoTapFloating &floating_;
    const ManaPool floatingTotal_;
    const QList<Bucket> &buckets_;
    const ManaConversion &conversion_;
    int baseLife_ = 0;
    int availableLife_ = 40;
    int maxPayableLife_ = 40;
    bool canLoseLife_ = true;
    bool &hasBest_;
    PlanScore &bestScore_;
    AutoTapPlan &bestPlan_;
    int &totalNodesLeft_;
    mutable int demandNodesLeft_ = 0;
    const ConcreteDemand *demand_ = nullptr;
    QList<MultiManaEntry> multiMana_;
    QList<MultiManaEntry> unitMana_;
};

AutoTapPlan solveForTier(const Cost &effectiveCost,
                         const AutoTapFloating &floating,
                         const QList<AutoTapPermanent> &permanents,
                         const QList<ConcreteDemand> &demands,
                         const ManaConversion &conversion,
                         int baseLife,
                         int availableLife,
                         int maxPayableLife,
                         bool canLoseLife,
                         bool allowTier1)
{
    const QList<Bucket> buckets = buildBuckets(permanents, allowTier1);
    bool hasBest = false;
    PlanScore bestScore;
    AutoTapPlan bestPlan;
    int totalNodesLeft = kMaxBnbNodes;

    DemandSolver solver(effectiveCost, floating, buckets, conversion, baseLife, availableLife, maxPayableLife,
                        canLoseLife, hasBest, bestScore, bestPlan, totalNodesLeft);

    const int numDemands = static_cast<int>(demands.size());
    const int basePerDemandCap = qMax(64, kMaxBnbNodes / qMax(1, numDemands));
    for (int i = 0; i < numDemands; ++i) {
        const ConcreteDemand &d = demands[i];
        if (hasBest && d.phyrexianLife > bestScore.totalLifeLoss) {
            break;
        }
        const int cap = (i == numDemands - 1) ? totalNodesLeft : qMin(totalNodesLeft, basePerDemandCap);
        solver.solve(d, cap);
    }
    return bestPlan;
}

} // namespace

ManaPool AutoTapFloating::total() const
{
    ManaPool sum;
    for (int i = 0; i < kTypeCount; ++i) {
        sum.at(i) = qMax(0, restricted.at(i)) + qMax(0, temporary.at(i)) + qMax(0, persistent.at(i));
    }
    return sum;
}

AutoTapPlan planAutoTap(const Cost &effectiveCost,
                        const AutoTapFloating &floating,
                        const QList<AutoTapPermanent> &permanents,
                        const ManaConversion &conversion,
                        int availableLife,
                        bool canLoseLife,
                        bool allowCostedTaps,
                        int maxPayableLife)
{
    if (!effectiveCost.isSupported() || effectiveCost.mana.noCost || !effectiveCost.mana.valid) {
        return {};
    }

    int baseLife = 0;
    for (const CostPart &part : effectiveCost.parts) {
        if (part.kind == QLatin1String("PayLife") && !part.amountIsX) {
            baseLife += part.amount;
        }
    }
    const int effectiveMaxPayLife =
        maxPayableLife >= 0 ? qMin(maxPayableLife, availableLife) : (canLoseLife ? availableLife : 0);
    if (baseLife > 0 && (!canLoseLife || baseLife > effectiveMaxPayLife)) {
        return {};
    }

    const QList<ConcreteDemand> demands = expandDemands(effectiveCost, baseLife, effectiveMaxPayLife, canLoseLife);
    if (demands.isEmpty()) {
        return {};
    }

    // Tier 0 first: costless options only
    AutoTapPlan tier0Plan = solveForTier(effectiveCost, floating, permanents, demands, conversion, baseLife,
                                         availableLife, effectiveMaxPayLife, canLoseLife, false);
    if (tier0Plan.feasible || !allowCostedTaps) {
        return tier0Plan;
    }

    // Tier 0 + Tier 1 fallback
    return solveForTier(effectiveCost, floating, permanents, demands, conversion, baseLife, availableLife,
                        effectiveMaxPayLife, canLoseLife, true);
}

} // namespace rules
