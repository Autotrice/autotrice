// MustBlock: the resolve side. The support side is libcockatrice/rules/effects/must_block.cpp.
//
// "Target creature blocks this creature this turn if able" (COMBAT-REQS). Each blocker/attacker pair is an
// EndOfTurnBuff on the blocker (mustBlockAttackerPlayerId/CardId), ended with the other buffs when the turn ends and
// dropped when the blocker leaves the battlefield. The buff is server state held by the game, so a reconnecting
// client sees the same combat issues. Blocks stay advisory: combatRestrictionIssues (server_combat_restrictions.cpp)
// reports an untapped creature that could block the attacker and doesn't. Undo removes the buffs.
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"
#include "defined_choosers.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("MustBlock");

/// Grants one must-block buff. Undo drops it again; it is refused once the buff has lapsed.
class GrantEffect : public PlannedEffect
{
public:
    GrantEffect(Server_Game *_game, const EndOfTurnBuff &_buff) : game(_game), buff(_buff)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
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
    EndOfTurnBuff buff;
};

bool onBattlefield(const Server_Card *card)
{
    return card && card->getZone() && card->getZone()->getName() == ZoneNames::TABLE;
}

class Handler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("MustBlock")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        // The creatures to be blocked: the ability's own permanent unless DefinedAttacker$ names others.
        QList<EffectTarget> attackers;
        const QString definedAttacker = link.param(QStringLiteral("DefinedAttacker")).trimmed();
        if (definedAttacker.isEmpty() || definedAttacker == QLatin1String("Self")) {
            if (!onBattlefield(ctx.sourcePermanent)) {
                return QStringLiteral("the creature to be blocked is not on the battlefield; do it by hand");
            }
            attackers.append({nullptr, ctx.sourcePermanent,
                              qobject_cast<Server_Player *>(ctx.sourcePermanent->getZone()->getPlayer())});
        } else if (definedAttacker == QLatin1String("ParentTarget")) {
            if (!onBattlefield(ctx.parentTargetCard)) {
                return QStringLiteral("the creature to be blocked is not a permanent the earlier link targeted; do "
                                      "it by hand");
            }
            attackers.append({nullptr, ctx.parentTargetCard,
                              qobject_cast<Server_Player *>(ctx.parentTargetCard->getZone()->getPlayer())});
        } else if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(definedAttacker), ctx,
                                                                        ZoneNames::TABLE, attackers);
                   !reason.isEmpty()) {
            return reason;
        }
        if (attackers.size() > 1 && link.param(QStringLiteral("BlockAllDefined"))
                                            .trimmed()
                                            .compare(QLatin1String("True"), Qt::CaseInsensitive) != 0) {
            return QStringLiteral("the creature must block one of several attackers; choose it by hand");
        }

        // The creatures that must block: the target, or the cards Defined$ names.
        QList<EffectTarget> blockers;
        if (link.has(QStringLiteral("Choices"))) {
            if (const QString reason = planChoice(link, ctx, attackers, blockers); !reason.isEmpty()) {
                return reason;
            }
            if (blockers.isEmpty()) {
                return {}; // nothing to choose from, or the answer is still to come
            }
        } else if (link.has(QStringLiteral("ValidTgts"))) {
            if (!ctx.targeted || !ctx.targetCard) {
                if (link.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("0")) {
                    return {}; // "up to one target creature" with none chosen
                }
                return QStringLiteral("this effect needs a creature as its target");
            }
            if (ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("this effect needs a creature on the battlefield as its target");
            }
            blockers.append({nullptr, ctx.targetCard, ctx.targetController});
        } else if (const QString reason = definedresolver::resolveCards(
                       rules::DefinedSpec::parse(link.param(QStringLiteral("Defined")).trimmed()), ctx,
                       ZoneNames::TABLE, blockers);
                   !reason.isEmpty()) {
            return reason;
        }

        const QString source = ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString();
        for (const EffectTarget &blocker : blockers) {
            if (!blocker.card || !blocker.controller) {
                return QStringLiteral("the creature that must block is not on the battlefield; do it by hand");
            }
            if (ctx.isLeaving && ctx.isLeaving(blocker.card)) {
                return QStringLiteral("%1 is leaving the battlefield; do it by hand").arg(nameOf(blocker.card));
            }
            for (const EffectTarget &attacker : attackers) {
                if (!attacker.card || !attacker.controller || attacker.card == blocker.card) {
                    continue;
                }
                EndOfTurnBuff buff;
                buff.targetPlayerId = blocker.controller->getPlayerId();
                buff.targetCardId = blocker.card->getId();
                buff.sourceName = source;
                buff.mustBlockAttackerPlayerId = attacker.controller->getPlayerId();
                buff.mustBlockAttackerCardId = attacker.card->getId();
                if (link.param(QStringLiteral("Duration")).trimmed() == QLatin1String("UntilEndOfCombat")) {
                    buff.duration = serverrules::Duration::endOfCombat(); // lapses with this combat (CR 511.2)
                }
                out.effects.append(std::make_shared<GrantEffect>(ctx.game, buff));
            }
        }
        return {};
    }

    /// W24-10 MUSTBLOCK-CHOICES: `Choices$ <selector> | Chooser$ TriggeredDefendingPlayer`: the defending player picks
    /// one of the permanents the selector lists (`DefenderCtrl` means that player's own), who must block. One
    /// candidate is taken without asking, none does nothing. With a question open @p blockers stays empty.
    QString planChoice(const rules::ScriptAbility &link,
                       const EffectPlanContext &ctx,
                       const QList<EffectTarget> &attackers,
                       QList<EffectTarget> &blockers) const
    {
        const QString valid = link.param(QStringLiteral("Choices")).trimmed();
        const rules::ValidSelector selector = rules::ValidSelector::parse(valid);
        Server_Player *chooser = nullptr;
        const QString chooserText = link.param(QStringLiteral("Chooser")).trimmed();
        if (!ctx.library || !selector.isSupported() ||
            (chooserText != QLatin1String("TriggeredDefendingPlayer") &&
             chooserText != QLatin1String("DefendingPlayer"))) {
            return QStringLiteral("Choices$ %1 is not resolved by the server yet").arg(valid);
        }
        if (const QString reason = effecthandlers::chooserFor(link, ctx, ctx.caster, chooser); !reason.isEmpty()) {
            return reason;
        }
        if (chooser->getConceded()) {
            return {};
        }
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickCards;
        prompt.responderId = chooser->getPlayerId();
        prompt.min = 1;
        prompt.max = 1;
        prompt.text = QStringLiteral("Choose a creature that must block %1")
                          .arg(attackers.size() == 1 && attackers.first().card ? nameOf(attackers.first().card)
                                                                               : QStringLiteral("the attacker"));
        QMap<QString, EffectTarget> byKey;
        for (Server_Player *p : ctx.players) {
            Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
            for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
                if (card->isOfferedTrigger() || (ctx.isLeaving && ctx.isLeaving(card))) {
                    continue;
                }
                rules::CardFacts facts = serverrules::factsOf(
                    *ctx.library, card, p == ctx.caster, ctx.sourcePermanent && card == ctx.sourcePermanent,
                    ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == card);
                facts.defenderKnown = true; // the chooser is the defending player of this attack
                facts.defenderCtrl = p == chooser;
                const rules::Match m = selector.matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; choose it by hand").arg(nameOf(card), valid);
                }
                if (m != rules::Match::Yes) {
                    continue;
                }
                bool isAttacker = false;
                for (const EffectTarget &attacker : attackers) {
                    isAttacker = isAttacker || attacker.card == card;
                }
                if (isAttacker) {
                    continue;
                }
                PromptOption o;
                o.key = QStringLiteral("c%1:%2").arg(p->getPlayerId()).arg(card->getId());
                o.label = nameOf(card);
                o.playerId = p->getPlayerId();
                o.zoneName = ZoneNames::TABLE;
                o.cardId = card->getId();
                prompt.options.append(o);
                byKey.insert(o.key, {nullptr, card, p});
            }
        }
        if (prompt.options.isEmpty()) {
            return {};
        }
        QString chosenKey = prompt.options.first().key;
        if (prompt.options.size() > 1) {
            QStringList keys;
            if (!ctx.ask || !ctx.ask(prompt, keys)) {
                return {}; // asked: the resolver reports the question
            }
            chosenKey = keys.first();
        }
        if (!byKey.contains(chosenKey)) {
            return QStringLiteral("the chosen creature is no longer there; choose it by hand");
        }
        blockers.append(byKey.value(chosenKey));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff == step.addedBuffs.value(0)) {
                return {};
            }
        }
        return QStringLiteral("the block requirement has already lapsed or been undone");
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeEotBuffs(step.addedBuffs);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeMustBlockHandler()
{
    return std::make_shared<Handler>();
}
