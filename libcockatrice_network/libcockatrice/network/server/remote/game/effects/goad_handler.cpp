// Goad: the resolve side. The support side is libcockatrice/rules/effects/goad.cpp.
//
// A goaded creature attacks each combat if able and attacks a player other than the goader if able (CR 701.15). The
// goad is an EndOfTurnBuff (goadedBy) on the permanent, kept until the goader's next turn begins
// (Duration::untilTurnOf, ended by Server_Game::sweepDurations) and dropped when the permanent leaves the battlefield.
// Combat declarations are advisory: combatRestrictionIssues (server_combat_restrictions.cpp) reports a goaded creature
// that doesn't attack, or that attacks the goader while another opponent could be attacked. Undo removes the buff.
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Goad");

/// Grants the buff to one permanent. Undo drops it again; it is refused once the buff has lapsed.
class GrantEffect : public PlannedEffect
{
public:
    GrantEffect(Server_Game *_game,
                Server_Card *_card,
                Server_AbstractPlayer *_controller,
                int _casterId,
                const QString &_sourceName,
                bool _permanent = false)
        : game(_game), card(_card), controller(_controller), casterId(_casterId), sourceName(_sourceName),
          permanent(_permanent)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = controller->getPlayerId();
        buff.targetCardId = card->getId();
        buff.sourceName = sourceName;
        buff.goadedBy = casterId;
        // Duration$ Permanent: kept past the goader's next turn
        buff.duration = permanent ? serverrules::Duration::permanent() : serverrules::Duration::untilTurnOf(casterId);
        game->addEotBuffs({buff});
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = buff.targetPlayerId;
        undoStep.cardId = buff.targetCardId;
        undoStep.addedBuffs = {buff};
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    Server_Card *card;
    Server_AbstractPlayer *controller;
    int casterId;
    QString sourceName;
    bool permanent;
};

/// NoLonger$ True: drops every goad buff on one permanent. A live `Goad$ True` static is left alone: it applies at all
/// times (CR 611.3a), so the creature stays goaded (in Forge too, the static re-adds its goad). Undo puts the very
/// buffs back (in endedBuffs).
class UngoadEffect : public PlannedEffect
{
public:
    UngoadEffect(Server_Game *_game, Server_Card *_card, Server_AbstractPlayer *_controller)
        : game(_game), card(_card), controller(_controller)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        QList<EndOfTurnBuff> ended;
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff.goadedBy >= 0 && buff.targetCardId == card->getId() &&
                buff.targetPlayerId == controller->getPlayerId()) {
                ended.append(buff);
            }
        }
        if (ended.isEmpty()) {
            return;
        }
        game->removeEotBuffs(ended);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = controller->getPlayerId();
        undoStep.cardId = card->getId();
        undoStep.endedBuffs = ended;
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    Server_Card *card;
    Server_AbstractPlayer *controller;
};

/// Goads a card an earlier link of the same resolve puts onto the battlefield: its controller is only known once it
/// is there. A card that did not arrive is left alone.
class GrantArrivingEffect : public PlannedEffect
{
public:
    GrantArrivingEffect(Server_Game *_game,
                        QList<Server_Player *> _players,
                        Server_Card *_card,
                        int _casterId,
                        const QString &_sourceName,
                        bool _permanent)
        : game(_game), players(std::move(_players)), card(_card), casterId(_casterId), sourceName(_sourceName),
          permanent(_permanent)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (Server_Player *player : players) {
            const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
            if (table && table->getCards().contains(card)) {
                GrantEffect(game, card, player, casterId, sourceName, permanent).execute(ges, undoSteps);
                return;
            }
        }
    }

private:
    Server_Game *game;
    QList<Server_Player *> players;
    Server_Card *card;
    int casterId;
    QString sourceName;
    bool permanent;
};

class Handler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Goad")};
    }

    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        QList<EffectTarget> subjects;
        const bool permanent = link.param(QStringLiteral("Duration")).trimmed() == QLatin1String("Permanent");
        const bool noLonger = link.param(QStringLiteral("NoLonger")).trimmed() == QLatin1String("True");
        if (!link.has(QStringLiteral("ValidTgts")) &&
            link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Targeted") && (ctx.caster || noLonger) &&
            ctx.targetCard && (ctx.targetZone == ZoneNames::GRAVE || ctx.targetZone == ZoneNames::EXILE)) {
            if (noLonger) {
                return {}; // a card only now arriving carries no goad effect to end, and must not be goaded
            }
            QList<Server_Card *> arriving;
            for (const EffectTarget &target : ctx.targets) {
                if (target.card) {
                    arriving.append(target.card);
                }
            }
            if (arriving.isEmpty()) {
                arriving.append(ctx.targetCard);
            }
            for (Server_Card *card : arriving) {
                out.effects.append(std::make_shared<GrantArrivingEffect>(
                    ctx.game, ctx.players, card, ctx.caster->getPlayerId(),
                    ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString(), permanent));
            }
            return {};
        }
        if (link.has(QStringLiteral("ValidTgts"))) {
            // A player-only target beside Defined$ names the cards through that player ("goad each creature target
            // player controls"): the player is the TargetedPlayer of the Defined$ selector.
            const rules::TargetSpec spec = rules::TargetSpec::parse(link.param(QStringLiteral("ValidTgts")));
            const rules::DefinedSpec defined = link.has(QStringLiteral("Defined"))
                                                   ? rules::DefinedSpec::parse(link.param(QStringLiteral("Defined")))
                                                   : rules::DefinedSpec();
            const bool playerNamesCards =
                spec.players != rules::TargetSpec::None && !spec.hasCards && ctx.targetPlayer && !ctx.targetCard;
            if (playerNamesCards && defined.kind == rules::DefinedSpec::ValidCards && defined.selector.isSupported()) {
                // The shared Defined$ reader does not fill the targeted player's facts, so each card of that
                // player's battlefield is matched here with the player known as the targeted one.
                Server_CardZone *table = ctx.targetPlayer->getZones().value(ZoneNames::TABLE);
                for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
                    rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, ctx.targetPlayer == ctx.caster);
                    facts.targetPlayerKnown = true;
                    facts.controlledByTarget = true;
                    const rules::Match m = defined.selector.matches(facts);
                    if (m == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                            .arg(nameOf(card), defined.form);
                    }
                    if (m == rules::Match::Yes && !(ctx.isLeaving && ctx.isLeaving(card))) {
                        subjects.append({nullptr, card, ctx.targetPlayer});
                    }
                }
            } else if (playerNamesCards) {
                if (const QString reason = definedresolver::resolveCards(defined, ctx, ZoneNames::TABLE, subjects);
                    !reason.isEmpty()) {
                    return reason;
                }
            } else {
                if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != ZoneNames::TABLE) {
                    return QStringLiteral("this effect needs a permanent as its target");
                }
                subjects = ctx.targets;
                if (subjects.isEmpty()) {
                    subjects.append({nullptr, ctx.targetCard, ctx.targetController});
                }
            }
        } else if (const QString reason =
                       definedresolver::resolveCards(rules::DefinedSpec::parse(link.param(QStringLiteral("Defined"))),
                                                     ctx, ZoneNames::TABLE, subjects);
                   !reason.isEmpty()) {
            return reason;
        }
        if (!noLonger && !ctx.caster) { // ending a goad needs no player
            return QStringLiteral("there is no player to goad for; do it by hand");
        }
        const QString source = ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString();
        const bool rememberGoaded = link.param(QStringLiteral("RememberGoaded")).trimmed() == QLatin1String("True");
        QList<Server_Card *> goaded; // collected first: a refusal partway leaves the shared memory untouched
        for (const EffectTarget &each : subjects) {
            if (!each.card || !each.controller) {
                return QStringLiteral("this effect goads permanents only; do it by hand");
            }
            if (ctx.isLeaving && ctx.isLeaving(each.card)) {
                return QStringLiteral("%1 is leaving the battlefield; do it by hand").arg(nameOf(each.card));
            }
            if (noLonger) {
                out.effects.append(std::make_shared<UngoadEffect>(ctx.game, each.card, each.controller));
                continue;
            }
            out.effects.append(std::make_shared<GrantEffect>(ctx.game, each.card, each.controller,
                                                             ctx.caster->getPlayerId(), source, permanent));
            // REMEMBER-GOADED: the permanents this link goads, for a later `Defined$ Remembered`.
            if (rememberGoaded && !goaded.contains(each.card)) {
                goaded.append(each.card);
            }
        }
        if (rememberGoaded && ctx.remembered) {
            for (Server_Card *card : std::as_const(goaded)) {
                if (!ctx.remembered->cards.contains(card)) {
                    ctx.remembered->cards.append(card);
                }
            }
            ctx.remembered->produced = true;
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (!step.endedBuffs.isEmpty()) {
            // The buffs name (controller, card): they only mean something while that card is still on that
            // player's battlefield. Otherwise the goad would come back under a stale key.
            Server_AbstractPlayer *owner = game->getPlayers().value(step.playerId, nullptr);
            Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE, nullptr) : nullptr;
            if (!table || !table->getCard(step.cardId)) {
                return QStringLiteral("the permanent is no longer on that player's battlefield");
            }
            for (const EndOfTurnBuff &ended : step.endedBuffs) {
                if (game->getEotBuffs().contains(ended)) {
                    return QStringLiteral("a goad ended by this resolve is already back");
                }
            }
            return {};
        }
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff == step.addedBuffs.value(0)) {
                return {};
            }
        }
        return QStringLiteral("the goad has already lapsed or been undone");
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        if (!step.endedBuffs.isEmpty()) {
            game->addEotBuffs(step.endedBuffs);
            return;
        }
        game->removeEotBuffs(step.addedBuffs);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeGoadHandler()
{
    return std::make_shared<Handler>();
}
