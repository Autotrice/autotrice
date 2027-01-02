// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_BID_LIFE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_BID_LIFE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>
#include <optional>

namespace rules
{

/// Parsed form of a `BidLife` link used by `bid_life_expand.h`.
struct BidLifeSpec
{
    QString bidSubAbility;
    bool hasOtherBidder = false;
    QString startBiddingRaw;
    bool startIsAny = false;
    std::optional<int> fixedStartBid;

    static BidLifeSpec parse(const ScriptAbility &ability)
    {
        BidLifeSpec spec;
        spec.bidSubAbility = ability.param(QStringLiteral("BidSubAbility")).trimmed();
        spec.hasOtherBidder = ability.has(QStringLiteral("OtherBidder"));
        spec.startBiddingRaw = ability.param(QStringLiteral("StartBidding")).trimmed();
        spec.startIsAny = spec.startBiddingRaw.compare(QLatin1String("Any"), Qt::CaseInsensitive) == 0;
        if (!spec.startIsAny && !spec.startBiddingRaw.isEmpty()) {
            bool ok = false;
            const int value = spec.startBiddingRaw.toInt(&ok);
            if (ok && value >= 0) {
                spec.fixedStartBid = value;
            }
        }
        return spec;
    }

    static std::shared_ptr<const BidLifeSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<BidLifeSpec>(ability, &BidLifeSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_BID_LIFE_SPEC_H
