// BecomesBlocked, Block and SwitchBlock: the resolve side. The support side is
// libcockatrice/rules/effects/combat_block.cpp.
//
// BecomesBlocked (rule 509.1h): the named attacking creatures are marked blocked, even with no blocker (the card
// "works on creatures that can't be blocked"). The attackers are the link's targets or a card-valued Defined$.
// RememberTargets$ True keeps the targets in the resolve's Remembered set for the later links (Choking Vines).
//
// Block (rule 509.1): the blocker is put in front of the attacker. Every blocker is paired with every attacker,
// since a creature like Noble Ox blocks any number of creatures; an attacker no longer in combat is skipped.
//
// SwitchBlock (Sorrow's Path): the two targeted blockers are taken out of combat, then each blocks every creature
// the other was blocking. The exchange only happens when each could block all of the other's attackers (the
// card's own condition, judged by blockVerdict): a known-illegal one does nothing, an unreadable one stays manual.
//
// Each edit is one undo unit: the combat state is snapshotted and put back on undo.

#include "../../server.h"
#include "../../server_room.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_utils.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_combat_restrictions.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/link_specs/combat_block_link_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("CombatBlock");

using AttackerKey = QPair<int, int>; // (player id, card id)

/// One edit of the combat state. Undo puts the snapshot taken in execute() back, so a block, a "becomes blocked"
/// or an exchange is one unit.
class CombatEditEffect : public PlannedEffect
{
public:
    enum class Kind
    {
        MarkBlocked,    ///< the attackers in `first` are blocked
        AddBlocker,     ///< `second` blocks every attacker in `first`
        SwitchBlockers, ///< the two blockers in `first`/`second` exchange their blocked attackers
    };

    explicit CombatEditEffect(Server_Game *_game, Kind _kind) : game(_game), kind(_kind)
    {
    }

    void markBlocked(const AttackerKey &attacker)
    {
        first.append(attacker);
    }
    void addBlocker(const AttackerKey &attacker, const AttackerKey &blocker)
    {
        first.append(attacker);
        second.append(blocker);
    }
    void switchBlockers(const AttackerKey &blockerA, const AttackerKey &blockerB)
    {
        first.append(blockerA);
        second.append(blockerB);
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        const auto snapshot = std::make_shared<CombatState>(game->getCombat());
        CombatState &state = game->getCombat();
        bool changed = false;
        QList<combat::BlockChange> blockChanges; // what the offer helper raises triggers for
        switch (kind) {
            case Kind::MarkBlocked: {
                QList<CombatAttack> attacks = state.getAttacks();
                // CR 702.22i: if one member of a band becomes blocked due to an effect, the whole band becomes blocked.
                QSet<int> touchedBands;
                for (const CombatAttack &attack : attacks) {
                    if (first.contains({attack.attackerPlayerId, attack.attackerCardId}) && attack.bandId != 0) {
                        touchedBands.insert(attack.bandId);
                    }
                }
                for (CombatAttack &attack : attacks) {
                    const bool named = first.contains({attack.attackerPlayerId, attack.attackerCardId});
                    const bool bandmate = attack.bandId != 0 && touchedBands.contains(attack.bandId);
                    if ((named || bandmate) && !attack.blocked) {
                        attack.blocked = true;
                        changed = true;
                        blockChanges.append({attack.attackerPlayerId, attack.attackerCardId, -1, -1, true});
                    }
                }
                state.setAttacks(attacks);
                break;
            }
            case Kind::AddBlocker: {
                const AttackerKey blocker = second.value(0);
                for (const AttackerKey &attacker : first) {
                    const CombatAttack *attack = state.findAttack(attacker.first, attacker.second);
                    if (attack && !attack->blockers.contains(blocker)) {
                        // "Becomes blocked" fires only for an attacker that wasn't blocked yet; a second blocker
                        // is still a block. The whole band is reported: setBlocker adds the blocker to every member.
                        QList<combat::BlockChange> added;
                        if (state.setBlocker(attacker.first, attacker.second, blocker.first, blocker.second, true,
                                             &added)) {
                            if (!added.isEmpty()) {
                                changed = true;
                                blockChanges.append(added);
                            }
                        }
                    }
                }
                break;
            }
            case Kind::SwitchBlockers: {
                const AttackerKey blockerA = first.value(0);
                const AttackerKey blockerB = second.value(0);
                QList<AttackerKey> blockedByA;
                QList<AttackerKey> blockedByB;
                for (const CombatAttack &attack : state.getAttacks()) {
                    if (attack.blockers.contains(blockerA)) {
                        blockedByA.append({attack.attackerPlayerId, attack.attackerCardId});
                    }
                    if (attack.blockers.contains(blockerB)) {
                        blockedByB.append({attack.attackerPlayerId, attack.attackerCardId});
                    }
                }
                // The attackers stay blocked through the exchange: keep the "becomes blocked" an early effect
                // already offered for them (#2069), which taking their blockers out would forget.
                QList<AttackerKey> notedBlocked;
                for (const AttackerKey &attacker : blockedByA + blockedByB) {
                    if (state.effectOfferedBlocked(attacker) && !notedBlocked.contains(attacker)) {
                        notedBlocked.append(attacker);
                    }
                }
                const bool removedA = state.removeBlocker(blockerA.first, blockerA.second);
                const bool removedB = state.removeBlocker(blockerB.first, blockerB.second);
                changed = removedA || removedB;
                for (const AttackerKey &attacker : blockedByB) {
                    changed =
                        state.setBlocker(attacker.first, attacker.second, blockerA.first, blockerA.second, true) ||
                        changed;
                }
                for (const AttackerKey &attacker : blockedByA) {
                    changed =
                        state.setBlocker(attacker.first, attacker.second, blockerB.first, blockerB.second, true) ||
                        changed;
                }
                for (const AttackerKey &attacker : notedBlocked) {
                    const CombatAttack *attack = state.findAttack(attacker.first, attacker.second);
                    if (attack && attack->blocked) {
                        state.noteEffectOfferedBlocked(attacker);
                    }
                }
                break;
            }
        }
        if (!changed) {
            return; // nothing happened: no event, nothing for undo
        }
        combat::sendChanged(game, ges);
        ResolveUndoStep undoStep = effecthandlers::handlerStep(kFamily, -1, -1);
        undoStep.combatBefore = snapshot;
        // BLOCK-PARTNERS: a block an effect makes counts for "blocked this turn" like a declared one. Before the
        // blocks are confirmed, confirming them records it.
        if (state.getBlockersConfirmed()) {
            undoStep.blocksAdded = game->noteEffectBlocks();
        }
        undoSteps.append(undoStep);
        // The triggers of the change are offered after the undo unit: they are not part of what undo puts back.
        if (!blockChanges.isEmpty()) {
            const rules::CardScriptLibrary *library =
                game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
            if (library) {
                combat::offerBlockTriggers(game, *library, ges, blockChanges);
            }
        }
    }

private:
    Server_Game *game;
    Kind kind;
    QList<AttackerKey> first;
    QList<AttackerKey> second;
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
        return {QStringLiteral("BecomesBlocked"), QStringLiteral("Block"), QStringLiteral("SwitchBlock")};
    }

    /// BecomesBlocked acts on every target (Choking Vines' X attackers) and SwitchBlock reads two.
    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("BecomesBlocked")) {
            return planBecomesBlocked(link, ctx, out);
        }
        if (link.api == QLatin1String("Block")) {
            return planBlock(link, ctx, out);
        }
        if (link.api == QLatin1String("SwitchBlock")) {
            return planSwitchBlock(link, ctx, out);
        }
        return QStringLiteral("%1 is not resolved by the server").arg(link.api);
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        if (!step.combatBefore) {
            return;
        }
        game->getCombat() = *step.combatBefore;
        if (step.blocksAdded) {
            game->forgetEffectBlocks(*step.blocksAdded);
        }
        combat::sendChanged(game, ges);
    }

private:
    /// A refusal the resolver reports to the players: recorded as a gap first, as every manual fallback is.
    QString refuse(const EffectPlanContext &ctx, const QString &api, const QString &reason) const
    {
        const QString card =
            ctx.spell ? nameOf(ctx.spell) : (ctx.sourcePermanent ? nameOf(ctx.sourcePermanent) : QString());
        gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), card, {}, api, reason,
                               QStringLiteral("resolve"));
        return reason;
    }

    /// The attackers named by the link's targets or Defined$ (the source itself when neither is written).
    QString
    subjectsOf(const rules::ScriptAbility &link, const EffectPlanContext &ctx, QList<EffectTarget> &subjects) const
    {
        const rules::CombatBlockLinkSpec linkSpec{link};
        if (linkSpec.hasValidTgts()) {
            if (!ctx.targeted || ctx.targets.isEmpty()) {
                if (linkSpec.targetMin().trimmed() == QLatin1String("0")) {
                    return {};
                }
                return refuse(ctx, link.api, QStringLiteral("this effect needs an attacking creature as its target"));
            }
            for (const EffectTarget &each : ctx.targets) {
                if (each.card) {
                    subjects.append(each);
                }
            }
            return {};
        }
        if (linkSpec.hasDefined()) {
            return definedresolver::resolveCards(rules::DefinedSpec::parse(linkSpec.defined().trimmed()), ctx,
                                                 ZoneNames::TABLE, subjects);
        }
        if (!serverrules::onBattlefield(ctx.sourcePermanent)) {
            return refuse(ctx, link.api, QStringLiteral("the creature is not on the battlefield; do it by hand"));
        }
        subjects.append(
            {nullptr, ctx.sourcePermanent, qobject_cast<Server_Player *>(ctx.sourcePermanent->getZone()->getPlayer())});
        return {};
    }

    QString planBecomesBlocked(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        const rules::CombatBlockLinkSpec linkSpec{link};
        QList<EffectTarget> subjects;
        if (const QString reason = subjectsOf(link, ctx, subjects); !reason.isEmpty()) {
            return reason;
        }
        auto effect = std::make_shared<CombatEditEffect>(ctx.game, CombatEditEffect::Kind::MarkBlocked);
        QList<EffectTarget> live;
        effectsupport::liveSubjects(ctx, subjects, effectsupport::LeavingPolicy::Skip, QString(), live);
        for (const EffectTarget &each : live) {
            if (!each.card || !each.controller) {
                continue;
            }
            if (ctx.game->getCombat().findAttack(each.controller->getPlayerId(), each.card->getId())) {
                effect->markBlocked({each.controller->getPlayerId(), each.card->getId()});
            }
        }
        out.effects.append(effect);
        if (linkSpec.rememberTargets().trimmed() == QLatin1String("True") && ctx.remembered) {
            for (const EffectTarget &each : subjects) {
                if (each.card && !ctx.remembered->cards.contains(each.card)) {
                    ctx.remembered->cards.append(each.card);
                }
            }
            ctx.remembered->produced = true;
        }
        return {};
    }

    QString planBlock(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        const rules::CombatBlockLinkSpec linkSpec{link};
        QList<EffectTarget> attackers;
        if (!linkSpec.hasDefinedAttacker()) {
            return refuse(ctx, link.api, QStringLiteral("this effect does not say what blocks what; do it by hand"));
        }
        if (const QString reason = definedresolver::resolveCards(
                rules::DefinedSpec::parse(linkSpec.definedAttacker().trimmed()), ctx, ZoneNames::TABLE, attackers);
            !reason.isEmpty()) {
            return reason;
        }
        QList<EffectTarget> blockers;
        if (!linkSpec.hasDefinedBlocker()) {
            return refuse(ctx, link.api, QStringLiteral("this effect does not say what blocks what; do it by hand"));
        }
        if (const QString reason = definedresolver::resolveCards(
                rules::DefinedSpec::parse(linkSpec.definedBlocker().trimmed()), ctx, ZoneNames::TABLE, blockers);
            !reason.isEmpty()) {
            return reason;
        }
        for (const EffectTarget &blocker : blockers) {
            if (!blocker.card || !blocker.controller) {
                return refuse(ctx, link.api,
                              QStringLiteral("the creature that blocks is not on the battlefield; do it by hand"));
            }
            if (ctx.leaving(blocker.card)) {
                return refuse(ctx, link.api,
                              QStringLiteral("%1 is leaving the battlefield; do it by hand").arg(nameOf(blocker.card)));
            }
            for (const EffectTarget &attacker : attackers) {
                if (!attacker.card || !attacker.controller) {
                    continue;
                }
                const CombatAttack *attack =
                    ctx.game->getCombat().findAttack(attacker.controller->getPlayerId(), attacker.card->getId());
                if (!attack) {
                    continue; // no longer attacking: nothing to block
                }
                // CR 506.4 / 509.1a: a creature can block only an attacker attacking it or its controller, or a
                // planeswalker (or battle) that player protects - the attack's defender is that player either way.
                if (attack->defenderPlayerId != blocker.controller->getPlayerId()) {
                    continue;
                }
                auto effect = std::make_shared<CombatEditEffect>(ctx.game, CombatEditEffect::Kind::AddBlocker);
                effect->addBlocker({attacker.controller->getPlayerId(), attacker.card->getId()},
                                   {blocker.controller->getPlayerId(), blocker.card->getId()});
                out.effects.append(effect);
            }
        }
        return {};
    }

    QString planSwitchBlock(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        if (!ctx.targeted || ctx.targets.size() != 2 || !ctx.targets.at(0).card || !ctx.targets.at(1).card ||
            !ctx.targets.at(0).controller || !ctx.targets.at(1).controller) {
            return refuse(ctx, link.api,
                          QStringLiteral("this effect needs two blocking creatures as its targets; do it by hand"));
        }
        if (!ctx.library) {
            return refuse(ctx, link.api, QStringLiteral("no card scripts; switch the blockers by hand"));
        }
        const EffectTarget blockerA = ctx.targets.at(0);
        const EffectTarget blockerB = ctx.targets.at(1);
        if (blockerA.card == blockerB.card) {
            return {};
        }
        const AttackerKey keyA{blockerA.controller->getPlayerId(), blockerA.card->getId()};
        const AttackerKey keyB{blockerB.controller->getPlayerId(), blockerB.card->getId()};
        QList<AttackerKey> blockedByA;
        QList<AttackerKey> blockedByB;
        for (const CombatAttack &attack : ctx.game->getCombat().getAttacks()) {
            if (attack.blockers.contains(keyA)) {
                blockedByA.append({attack.attackerPlayerId, attack.attackerCardId});
            }
            if (attack.blockers.contains(keyB)) {
                blockedByB.append({attack.attackerPlayerId, attack.attackerCardId});
            }
        }
        if (blockedByA.isEmpty() || blockedByB.isEmpty()) {
            return {}; // one of them isn't blocking: the exchange does nothing
        }
        // "If each of those creatures could block all creatures that the other is blocking": judge every new pair.
        for (const auto &[attackerPlayer, attackerCard] : blockedByB) {
            const CombatAttack *attack = ctx.game->getCombat().findAttack(attackerPlayer, attackerCard);
            Server_Card *attacker = cardOf(ctx, attackerPlayer, attackerCard);
            if (!attack || !attacker) {
                return {}; // it left combat: nothing to exchange
            }
            const BlockVerdict verdict = blockVerdict(ctx.game, *ctx.library, *attack, attacker, blockerA.card);
            if (verdict.kind == BlockVerdict::Illegal) {
                return {}; // the card's condition fails: nothing happens
            }
            if (verdict.kind == BlockVerdict::Unknown) {
                return refuse(ctx, link.api,
                              QStringLiteral("can't tell whether %1 could block %2; switch the blockers by hand")
                                  .arg(nameOf(blockerA.card), nameOf(attacker)));
            }
        }
        for (const auto &[attackerPlayer, attackerCard] : blockedByA) {
            const CombatAttack *attack = ctx.game->getCombat().findAttack(attackerPlayer, attackerCard);
            Server_Card *attacker = cardOf(ctx, attackerPlayer, attackerCard);
            if (!attack || !attacker) {
                return {};
            }
            const BlockVerdict verdict = blockVerdict(ctx.game, *ctx.library, *attack, attacker, blockerB.card);
            if (verdict.kind == BlockVerdict::Illegal) {
                return {};
            }
            if (verdict.kind == BlockVerdict::Unknown) {
                return refuse(ctx, link.api,
                              QStringLiteral("can't tell whether %1 could block %2; switch the blockers by hand")
                                  .arg(nameOf(blockerB.card), nameOf(attacker)));
            }
        }
        // Each blocker ends up blocking all the other's attackers, so judge each pair with that real count: a
        // creature that can block only one creature must not end up blocking two (CR 509.1a).
        if (blockedByB.size() > combat::blockCapacity(ctx.game, *ctx.library, blockerA.card) ||
            blockedByA.size() > combat::blockCapacity(ctx.game, *ctx.library, blockerB.card)) {
            return {}; // it could not block them all: the card's condition fails and nothing happens
        }
        auto effect = std::make_shared<CombatEditEffect>(ctx.game, CombatEditEffect::Kind::SwitchBlockers);
        effect->switchBlockers(keyA, keyB);
        out.effects.append(effect);
        return {};
    }

    static Server_Card *cardOf(const EffectPlanContext &ctx, int playerId, int cardId)
    {
        Server_Player *player = findLivePlayer(ctx.game, playerId);
        Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
        return table ? table->getCard(cardId) : nullptr;
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeCombatBlockHandler()
{
    return std::make_shared<Handler>();
}
