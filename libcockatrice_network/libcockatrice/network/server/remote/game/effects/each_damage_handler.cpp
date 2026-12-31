// EachDamage: the resolve side. The support side is libcockatrice/rules/effects/each_damage.cpp.
//
// "Each of these creatures deals damage to that creature" (a one-sided fight, many damagers). The damagers are
// DefinedDamagers$ or ValidCards$; the recipients are the link's target, Defined$ cards, or with EachToItself$ each
// damager itself. A planeswalker or battle recipient loses loyalty or defense counters instead of taking marked
// damage. Damage is marked at once (like Fight) and undone through the ordinary Damage step. Damage replacement
// and prevention send the link back to the player; Lifelink and Deathtouch (CR 702.15, 702.2), and Infect and
// Wither (T8-543: -1/-1 counters on a creature and, for Infect, poison counters on a player), are applied.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_counter_mill.h"
#include "../effect_support_damage.h"
#include "../effect_support_replacement_gates.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "damage_counter_removal.h"

#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;
using serverrules::hasType;
using serverrules::loyaltyCounterOf;

namespace
{

class EachDamageHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return QStringLiteral("EachDamage");
    }

    QStringList apis() const override
    {
        return {QStringLiteral("EachDamage")};
    }

    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const bool toItself = link.has(QStringLiteral("EachToItself"));
        const bool toEachOther = link.has(QStringLiteral("ToEachOther"));
        const auto refuse = [&](const QString &reason) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        };

        // The damagers.
        QList<EffectTarget> damagers;
        const QString damagerSpec = link.has(QStringLiteral("DefinedDamagers"))
                                        ? link.param(QStringLiteral("DefinedDamagers")).trimmed()
                                        : QStringLiteral("Valid ") + link.param(QStringLiteral("ValidCards")).trimmed();
        if (toEachOther) {
            // Two targeted creatures (an earlier link's target and this link's, or both of this link's) each damage
            // the other.
            for (const EffectTarget &each : ctx.parentTargets) {
                if (each.card) {
                    damagers.append(each);
                }
            }
            if (ctx.targeted) {
                for (const EffectTarget &each : ctx.targets) {
                    if (each.card) {
                        damagers.append(each);
                    }
                }
            }
            if (damagers.size() != 2 || damagers.at(0).card == damagers.at(1).card) {
                return refuse(QStringLiteral("this effect needs exactly two different targeted creatures; do it by "
                                             "hand"));
            }
        } else if (damagerSpec == QLatin1String("ParentTarget")) {
            for (const EffectTarget &each : ctx.parentTargets) {
                if (each.card) {
                    damagers.append(each);
                }
            }
            if (damagers.isEmpty()) {
                return QStringLiteral("the damaging creatures are not permanents an earlier link targeted; do it by "
                                      "hand");
            }
        } else if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(damagerSpec), ctx,
                                                                        ZoneNames::TABLE, damagers);
                   !reason.isEmpty()) {
            return reason;
        }

        // The recipients.
        QList<EffectTarget> recipients;
        QList<Server_Player *> playerRecipients;
        const bool playerTargets =
            !toItself && !toEachOther && link.has(QStringLiteral("ValidTgts")) &&
            rules::TargetSpec::parse(link.param(QStringLiteral("ValidTgts"))).players != rules::TargetSpec::None;
        // #2454: beside ValidTgts$, Defined$ (only `Targeted`, checkEachDamage) restates the link's own target: the
        // recipients are ctx.targets (Forge's getTargetEntities reads the targets first), not a player Defined$ names.
        const bool definedRecipients =
            !toItself && !toEachOther && !link.has(QStringLiteral("ValidTgts")) && link.has(QStringLiteral("Defined"));
        const rules::PlayerSpec definedPlayer =
            definedRecipients ? rules::PlayerSpec::parse(link.param(QStringLiteral("Defined"))) : rules::PlayerSpec();
        const bool definedPlayers = definedPlayer.kind == rules::PlayerSpec::Kind::You ||
                                    definedPlayer.kind == rules::PlayerSpec::Kind::Opponents ||
                                    definedPlayer.kind == rules::PlayerSpec::Kind::TargetedPlayer;
        if (playerTargets) {
            if (!ctx.targeted) {
                if (link.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("0")) {
                    return {};
                }
                return refuse(QStringLiteral("this effect needs a player as its target"));
            }
            // t8-844: "target player or planeswalker": a card target (the spec admits only planeswalkers and
            // battles) is a permanent recipient, a player target a life recipient.
            const bool cardsAllowed = rules::TargetSpec::parse(link.param(QStringLiteral("ValidTgts"))).hasCards;
            for (const EffectTarget &each : ctx.targets) {
                if (each.card && cardsAllowed) {
                    recipients.append(each);
                    continue;
                }
                if (!each.player || each.card) {
                    return refuse(QStringLiteral("this effect needs a player as its target; do it by hand"));
                }
                playerRecipients.append(each.player);
            }
            if (playerRecipients.isEmpty() && recipients.isEmpty()) {
                return refuse(QStringLiteral("this effect needs a player as its target; do it by hand"));
            }
        } else if (definedPlayers) {
            if (const QString reason = definedresolver::resolvePlayers(definedPlayer, ctx, playerRecipients);
                !reason.isEmpty()) {
                return refuse(reason);
            }
            if (playerRecipients.isEmpty()) {
                return {};
            }
        } else if (!toItself && !toEachOther) {
            if (link.has(QStringLiteral("ValidTgts"))) {
                if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != ZoneNames::TABLE) {
                    if (link.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("0")) {
                        return {};
                    }
                    return QStringLiteral("this effect needs a creature on the battlefield as its target");
                }
                recipients.append(ctx.targets);
            } else if (const QString reason = definedresolver::resolveCards(
                           rules::DefinedSpec::parse(link.param(QStringLiteral("Defined")).trimmed()), ctx,
                           ZoneNames::TABLE, recipients);
                       !reason.isEmpty()) {
                return reason;
            }
            if (recipients.isEmpty()) {
                return {};
            }
        }

        const QString amountText = link.param(QStringLiteral("NumDmg")).trimmed();
        if (!ctx.dealDamage) {
            return QStringLiteral("this damage can't be planned here; do it by hand");
        }
        QList<EffectPlanContext::DamageBatchHit> hits;
        for (qsizetype damagerIndex = 0; damagerIndex < damagers.size(); ++damagerIndex) {
            const EffectTarget &damager = damagers.at(damagerIndex);
            if (!serverrules::onBattlefield(damager.card) || !damager.controller || ctx.leaving(damager.card)) {
                return QStringLiteral("a damaging creature is not on the battlefield; do it by hand");
            }
            rules::CardFacts facts = serverrules::factsOf(*ctx.library, damager.card, damager.controller == ctx.caster);
            int basePower = 0;
            int baseToughness = 0;
            if (!facts.powerKnown && damager.card->getPT().isEmpty() &&
                serverrules::basePtOf(*ctx.library, damager.card, basePower, baseToughness)) {
                facts.powerKnown = true;
                facts.power = basePower;
                facts.toughness = baseToughness;
            }
            int amount = 0;
            bool isInteger = false;
            amount = amountText.toInt(&isInteger);
            if (!isInteger) {
                if (amountText == QLatin1String("Count$CardPower") ||
                    amountText == QLatin1String("Count$CardToughness")) {
                    if (!facts.powerKnown) {
                        return QStringLiteral("the power of %1 is not known; do it by hand").arg(nameOf(damager.card));
                    }
                    amount = amountText == QLatin1String("Count$CardPower") ? facts.power : facts.toughness;
                } else if (!effectsupport::evalAmount(amountText, ctx, &amount)) {
                    return QStringLiteral("the amount of damage can't be worked out; do it by hand");
                }
            }
            amount = qMax(0, amount);
            if (amount == 0) {
                continue;
            }
            QList<EffectTarget> toHit = recipients;
            if (toItself) {
                toHit = {damager};
            } else if (toEachOther) {
                toHit = {damagers.at(1 - damagerIndex)};
            }
            const bool sourceMine = damager.controller == ctx.caster;
            for (const EffectTarget &recipient : toHit) {
                if (!serverrules::onBattlefield(recipient.card) || !recipient.controller ||
                    ctx.leaving(recipient.card)) {
                    return QStringLiteral("a creature to be damaged is not on the battlefield; do it by hand");
                }
                hits.append({damager.card, sourceMine, recipient.card, nullptr, amount});
            }
            for (Server_Player *victim : playerRecipients) {
                hits.append({damager.card, sourceMine, nullptr, victim, amount});
            }
        }
        // The planner plans each hit as its own damage event, but a shield counter (CR 122.1c) or a "prevent that
        // damage and remove a counter" line applies once to all the damage several damagers deal to one permanent at
        // once.
        for (qsizetype i = 0; i < hits.size(); ++i) {
            if (!hits.at(i).card) {
                continue;
            }
            for (qsizetype j = i + 1; j < hits.size(); ++j) {
                if (hits.at(j).card == hits.at(i).card &&
                    (damagecounters::lineActive(*ctx.library, hits.at(i).card) ||
                     hits.at(i).card->getCounter(hits.at(i).card->counterIdForType(QStringLiteral("shield"))) > 0)) {
                    return refuse(QStringLiteral("%1 is damaged by several creatures at once and a line on it applies "
                                                 "once to all of that damage; do it by hand")
                                      .arg(nameOf(hits.at(i).card)));
                }
            }
        }
        // CR 120.3: the shared damage planner decides what happens to each hit (CR 615 prevention, 614 replacement,
        // shields, counters for Infect, Wither, planeswalkers and battles, lifelink, deathtouch).
        bool asking = false;
        if (const QString reason = ctx.dealDamage(hits, link, out.steps, asking); !reason.isEmpty()) {
            return refuse(reason);
        }
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // only ordinary Damage steps are recorded
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeEachDamageHandler()
{
    return std::make_shared<EachDamageHandler>();
}
