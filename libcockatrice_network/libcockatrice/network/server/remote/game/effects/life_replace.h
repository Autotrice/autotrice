// LIFE-GAIN-REPLACE: "you gain that much life plus N" / "you gain twice that much life" lines
// (rules::ReplacementSpec::LifeGainAmountLine) applied to one life gain. Header only; kept out of every CMake HEADERS
// list. The gaining player picks the order (CR 616.1) and wants the most life, so every order is tried with
// replacement_order.h and the largest total wins; each line applies once (CR 614.5).

#ifndef LIFE_REPLACE_H
#define LIFE_REPLACE_H

#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "replacement_order.h"

#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/zone_names.h>

namespace effectsupport
{

/// The life @p gainer really gains when @p amount is gained: every face-up, phased-in battlefield permanent's
/// LifeGainAmountLine about its holder gaining life applies (CR 616.1). When a line the server can't apply (an
/// unreadable GainLife replacement, or any such line held by an Effect) could apply, or the order can't be settled,
/// @p amount is returned unchanged and @p unknownReplacer names the card, so the caller can say so.
inline int replacedLifeGain(const rules::CardScriptLibrary &library,
                            const QList<Server_Player *> &players,
                            int amount,
                            const Server_Player *gainer,
                            const Server_Card **unknownReplacer)
{
    struct Line
    {
        int add = 0;
        int multiplier = 1;
        int rankClass = 0;
        QString kind;
        const Server_Card *holder = nullptr;
    };
    const auto couldNameGainer = [&](const rules::ScriptAbility &line, const Server_Player *holder) {
        const QString valid = line.param(QStringLiteral("ValidPlayer")).trimmed();
        if (valid == QLatin1String("You")) {
            return holder == gainer;
        }
        if (valid == QLatin1String("Opponent")) {
            return holder != gainer;
        }
        return true;
    };
    QList<Line> lines;
    for (Server_Player *holder : players) {
        const Server_CardZone *table = holder->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
            if (permanent->getFaceDown() || permanent->getPhasedOut()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, permanent);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (!(spec.events & rules::ReplacementSpec::LifeGainEvent)) {
                    continue;
                }
                if (spec.kind == rules::ReplacementSpec::LifeGainAmountLine) {
                    if (holder == gainer) {
                        lines.append({spec.lifeGain.add, spec.lifeGain.multiplier, 0,
                                      QStringLiteral("%1x%2+%3").arg(spec.lifeGain.multiplier).arg(spec.lifeGain.add),
                                      permanent});
                    }
                } else if (spec.kind == rules::ReplacementSpec::Unsupported && couldNameGainer(r, holder)) {
                    if (unknownReplacer) {
                        *unknownReplacer = permanent;
                    }
                    return amount;
                }
            }
        }
    }
    if (!players.isEmpty() && players.first()->getGame()) {
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(players.first()->getGame(), library)) {
            for (const rules::ScriptAbility &r : source.lines) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
                if ((spec.events & rules::ReplacementSpec::LifeGainEvent) &&
                    spec.kind != rules::ReplacementSpec::Inert && couldNameGainer(r, source.controller)) {
                    if (unknownReplacer) {
                        *unknownReplacer = source.card;
                    }
                    return amount; // an Effect's line is never applied
                }
            }
        }
    }
    if (lines.isEmpty()) {
        return amount;
    }
    static constexpr qint64 kCap = 1000000000;
    const auto applies = [](const int &, const Line &) { return Applicability::Yes; };
    const auto apply = [](const int &life, const Line &line) {
        return int(std::min<qint64>(qint64(life) * line.multiplier + line.add, kCap));
    };
    const auto better = [](const int &a, const int &b) { return a >= b; };
    const auto stateKey = [](const int &life) { return QString::number(life); };
    const auto lineKind = [](const Line &line) { return line.kind; };
    const OrderResult<int> result = orderReplacements(amount, lines, applies, apply, better, stateKey, lineKind);
    if (result.kind != OrderResult<int>::Kind::Unique) {
        if (unknownReplacer) {
            *unknownReplacer = lines.first().holder;
        }
        return amount;
    }
    return result.state;
}

/// S5c: the life @p loser really loses when @p amount is lost (damage when @p isDamage): each face-up battlefield
/// permanent's or resolved Effect's `LifeReducedLine` about that player applies once (CR 614.5), limiting the loss so
/// the total does not drop below the highest floor (`Worship`, `Ali from Cairo`, `Elderscale Wurm`, `Angel of Grace`).
/// When a line the server can't apply could apply, @p amount is returned unchanged and @p unknownReplacer names the
/// card, so the caller can say so.
inline int replacedLifeLoss(const rules::CardScriptLibrary &library,
                            const QList<Server_Player *> &players,
                            int amount,
                            const Server_Player *loser,
                            bool isDamage,
                            const Server_Card **unknownReplacer)
{
    if (amount <= 0 || !loser) {
        return amount;
    }
    int floor = 0;
    bool any = false;
    const Server_Card *unknown = nullptr;
    // Each line applies once and all of them limit the same loss, so the highest floor is the result (the order the
    // player picks cannot change it).
    const auto consider = [&](const rules::CardFace &face, const rules::ScriptAbility &r, const Server_Player *holder,
                              const Server_Card *card) {
        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(face, r);
        if (!(spec.events & rules::ReplacementSpec::LifeLossEvent) || spec.isInert()) {
            return;
        }
        if (spec.kind == rules::ReplacementSpec::LifeReducedLine) {
            if (holder != loser || (spec.lifeReduced.damageOnly && !isDamage) ||
                loser->getLifeTotal() < spec.lifeReduced.minLife) {
                return;
            }
            any = true;
            floor = qMax(floor, spec.lifeReduced.floor);
            return;
        }
        unknown = unknown ? unknown : card;
    };
    for (Server_Player *holder : players) {
        const Server_CardZone *table = holder->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
            if (permanent->getFaceDown() || permanent->getPhasedOut()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, permanent);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                consider(*face, r, holder, permanent);
            }
        }
    }
    if (!players.isEmpty() && players.first()->getGame()) {
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(players.first()->getGame(), library)) {
            for (const rules::ScriptAbility &r : source.lines) {
                consider(*source.face, r, source.controller, source.card);
            }
        }
    }
    if (unknown) {
        if (unknownReplacer) {
            *unknownReplacer = unknown;
        }
        return amount;
    }
    if (!any) {
        return amount;
    }
    return qMin(amount, qMax(0, loser->getLifeTotal() - floor));
}

} // namespace effectsupport

#endif
