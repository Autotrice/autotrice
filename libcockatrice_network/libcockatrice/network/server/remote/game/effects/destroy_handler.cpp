// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors

// Destroy and DestroyAll: the plan arms of the resolver, moved out as is. The helpers they share with the lethal-damage
// pass (the destruction save, indestructible, the shield step) stay in server_card_effects.cpp and come in as hooks.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_repeat.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "leave_planner.h"
#include "resolve_arms.h"

#include <algorithm>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/link_specs/destroy_link_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

using effecthandlers::nameOf;
using serverrules::cantRegenerate;
using serverrules::factsOf;

namespace resolvearms
{

namespace
{

/// What an earlier link of this resolve surely sends away, so a destroy skips it (CR 608.2c). Empty after a step whose
/// condition is only read when it is reached: that step may not run, so a card it moves is refused, never skipped.
QSet<const Server_Card *> surelyLeaving(const QSet<const Server_Card *> &leaving, const QList<Step> &steps)
{
    const bool guarded = std::any_of(steps.cbegin(), steps.cend(), [](const Step &step) { return bool(step.guard); });
    return guarded ? QSet<const Server_Card *>() : leaving;
}

} // namespace

QString planDestroyAllArm(PlanArmContext &arm, const rules::ScriptAbility &link, bool targeted, const DestroyDeps &deps)
{
    const rules::DestroyLinkSpec linkSpec{link};
    Server_Game *game = arm.handlerContext.game;
    const rules::CardScriptLibrary &library = arm.library;
    Server_Card *card = arm.card;
    Server_Player *caster = arm.caster;
    Server_Card *sourcePermanent = arm.sourcePermanent;
    const QList<Server_Player *> &players = arm.players;
    const EffectPlanContext &handlerContext = arm.handlerContext;
    const QList<Target> &allTargets = arm.allTargets;
    PromptCursor &prompts = arm.prompts;
    RememberedCards &remembered = arm.remembered;
    QList<Step> &steps = arm.steps;
    int &supportedEffects = arm.supportedEffects;
    const QSet<const Server_Card *> &leaving = deps.leaving;
    // L6a: "all <cards> target player controls": the one targeted player's permanents only.
    // t8-471: a card target is what `AttachedTo Targeted` and `Targeted$CardPower` read.
    Server_Player *onlyPlayer = nullptr;
    Server_Card *targetCard = nullptr;
    if (targeted) {
        if (allTargets.size() != 1 || (!allTargets.first().player && !allTargets.first().card)) {
            return QStringLiteral("DestroyAll needs one targeted player or card; resolve it by hand");
        }
        onlyPlayer = allTargets.first().player;
        targetCard = allTargets.first().card;
    }
    const QString valid = linkSpec.validCards();
    // "Destroy target nonland permanent and all other permanents with the same name" (Maelstrom Pulse, Echoing Ruin):
    // a TargetOnly link ahead of this one holds the target. With several targets there is no single name to compare
    // with, so the sweep still refuses.
    if (!targeted && handlerContext.targets.size() == 1 && valid.contains(QLatin1String("sharesNameWith Targeted"))) {
        targetCard = handlerContext.targetCard;
    }
    const rules::CardFacts::NameRef targetedNames =
        targetCard ? effectsupport::nameRefOf(library, {targetCard}, true) : rules::CardFacts::NameRef();
    // `TargetedCard.Self` is the target itself, not the source: the selector spells that `Targeted`.
    QString selectorText = valid;
    selectorText.replace(QLatin1String("TargetedCard.Self"), QLatin1String("Targeted"));
    selectorText.replace(QLatin1String("Targeted.Self"), QLatin1String("Targeted"));
    rules::ValidSelector selector = rules::ValidSelector::parse(
        selectorText,
        {.allowX = true, .allowY = true, .allowCombatRefs = true, .allowNamedVar = true, .allowTargetRefs = true});
    if (const QString why = effectsupport::bindSelectorX(selector, valid, handlerContext); !why.isEmpty()) {
        return why;
    }
    const QString noRegenValid = linkSpec.noRegenValid().trimmed();
    const rules::ValidSelector noRegenSelector = rules::ValidSelector::parse(noRegenValid);
    Step step{stepkind::LeaveBattlefield, {}, 0};
    step.destroyed = true; // #2269: DestroyAll destroys
    step.causerId = caster ? caster->getPlayerId() : -1;
    // RememberDestroyed$ / RememberAllObjects$: the permanents this sweep destroys stay remembered.
    const bool rememberDestroyed = linkSpec.rememberDestroyed().trimmed() == QLatin1String("True") ||
                                   linkSpec.rememberAllObjects().trimmed() == QLatin1String("True");
    remembered.produced = remembered.produced || rememberDestroyed;
    const QSet<const Server_Card *> leavingBefore = leaving;
    const QSet<const Server_Card *> alreadyGone = surelyLeaving(leaving, steps);
    QSet<const Server_Card *> umbrasUsed; // Auras already in the step because they saved their permanent
    QList<Step> umbraSteps;
    // F2-5: players who must choose a replacement are asked in turn order from the active player (CR 616.1).
    Server_Player *activeSeat = nullptr;
    for (Server_Player *p : players) {
        activeSeat = p->getPlayerId() == game->turn().getActivePlayer() ? p : activeSeat;
    }
    for (Server_Player *p : activeSeat ? effectsupport::inTurnOrderFrom(game, players, activeSeat, false) : players) {
        if (onlyPlayer && p != onlyPlayer) {
            continue;
        }
        Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
        for (Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
            if (!serverrules::exists(permanent)) {
                continue; // PHASING
            }
            if (alreadyGone.contains(permanent)) {
                continue; // an earlier link already sends it away (CR 608.2c); one this sweep moves is handled below
            }
            rules::CardFacts facts =
                factsOf(library, permanent, p == caster, sourcePermanent && permanent == sourcePermanent, false,
                        sourcePermanent, true, card->isOfferedTrigger() ? card->getOfferedSourceZoneChanges() : -1);
            effectsupport::applyCurrentName(facts, library, permanent);
            effectsupport::applyEffectTargetFacts(facts, handlerContext, permanent);
            if (onlyPlayer) {
                facts.targetPlayerKnown = true;
                facts.controlledByTarget = true;
            }
            if (targetCard) {
                // t8-471: the target card, and the host of every attachment judged with its facts, so
                // `AttachedTo Targeted` answers Yes for the target's attachments and No for the rest.
                facts.targetedCardKnown = true;
                facts.isTargetedCard = permanent == targetCard;
                facts.targetedNames = targetedNames;
                if (facts.attachedToFacts) {
                    auto host = std::make_shared<rules::CardFacts>(*facts.attachedToFacts);
                    host->targetedCardKnown = true;
                    host->isTargetedCard = permanent->getParentCard() == targetCard;
                    facts.attachedToFacts = std::move(host);
                }
            }
            effectsupport::applySpellChosenType(facts, &remembered); // E7: a name chosen earlier in this chain
            effectsupport::applyRememberedPlayers(facts, &remembered, p);
            // `Creature.ChosenCard` / `nonChosenCard`: the picks an earlier ChooseCard of this resolve planned.
            if (remembered.chosenProduced) {
                facts.chosenCardKnown = true;
                facts.isChosenCard = remembered.chosen.contains(permanent);
            }
            serverrules::fillCombatRelations(facts, permanent, sourcePermanent, nullptr, game->getCombat(), caster,
                                             &remembered.cards);
            // W16-REMEMBER-TOKENS: a token the plan will make is not on the battlefield yet, so it can't be
            // @p permanent; the local set answers for every card that is here now. IsRemembered is the
            // resolve's own memory when it planned one; a fresh resolve (a trigger reading what an earlier one
            // stored) falls back to the source permanent's memory. Neither: left unknown, so the sweep
            // refuses instead of destroying nothing.
            if (remembered.produced || !remembered.pendingTokenGroups.isEmpty()) {
                facts.rememberedKnown = true;
                facts.isRemembered = remembered.cards.contains(permanent);
            } else if (sourcePermanent && sourcePermanent->isRememberedKnown()) {
                // A fresh resolve: what an earlier one stored on the source is the memory. An unknown one
                // (a chain resolved by hand, a missed write) is left unknown so the sweep refuses.
                facts.rememberedKnown = true;
                facts.isRemembered = sourcePermanent->getRememberedCards().contains(permanent);
            }
            // An attachment selector (`Aura.AttachedTo Card.IsRemembered`, Gauntlets of Chaos) judges the host:
            // carry the same memory answer onto the host's facts.
            if (facts.attachedToFacts) {
                auto host = std::make_shared<rules::CardFacts>(*facts.attachedToFacts);
                const Server_Card *hostCard = permanent->getParentCard();
                if (remembered.produced || !remembered.pendingTokenGroups.isEmpty()) {
                    host->rememberedKnown = true;
                    host->isRemembered = remembered.cards.contains(const_cast<Server_Card *>(hostCard));
                } else if (sourcePermanent && sourcePermanent->isRememberedKnown()) {
                    host->rememberedKnown = true;
                    host->isRemembered =
                        sourcePermanent->getRememberedCards().contains(const_cast<Server_Card *>(hostCard));
                }
                facts.attachedToFacts = std::move(host);
            }
            // T8-820 / IMPRINT-TOKENS: `Card.IsImprinted` is this resolve's imprinted set while it has one (the cards
            // earlier links imprinted or the tokens their ImprintTokens$ links made), else the cards the source
            // permanent kept.
            const QList<Server_Card *> imprinted =
                remembered.imprintedProduced || !remembered.imprinted.isEmpty()
                    ? remembered.imprinted
                    : (sourcePermanent ? sourcePermanent->getImprintedCards() : QList<Server_Card *>());
            facts.imprintedKnown = true;
            facts.isImprinted = imprinted.contains(permanent);
            const rules::Match m = selector.matches(facts);
            if (m == rules::Match::Unknown) {
                return effectsupport::sweepUnknownReason(permanent, valid);
            }
            if (m == rules::Match::Yes && !deps.indestructible(permanent)) {
                if (umbrasUsed.contains(permanent)) {
                    if (rememberDestroyed) {
                        remembered.cards.append(permanent);
                    }
                    continue; // it already leaves with this sweep
                }
                // NoRegenValid$: the permanents it names can't be regenerated by this sweep.
                bool noRegen = cantRegenerate(link);
                if (!noRegen && !noRegenValid.isEmpty()) {
                    const rules::Match nr = noRegenSelector.matches(facts);
                    if (nr == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                            .arg(nameOf(permanent), noRegenValid);
                    }
                    noRegen = nr == rules::Match::Yes;
                }
                const DestroySave save = deps.save(p, permanent, !noRegen);
                if (save.kind == DestroySave::Ambiguous || save.kind == DestroySave::Unknown) {
                    return save.reason;
                }
                if (save.kind == DestroySave::Survives) {
                    continue;
                }
                if (save.kind == DestroySave::Regenerate || save.kind == DestroySave::Umbra ||
                    save.kind == DestroySave::Shield) {
                    if (const QString twice = deps.leavePlanner.claimSave(permanent, true); !twice.isEmpty()) {
                        return twice;
                    }
                    if (save.kind == DestroySave::Umbra) {
                        const QString reason = deps.leavePlanner.saveByUmbra(permanent, p, save.umbra, step, umbraSteps,
                                                                             leavingBefore, save.sacrifice);
                        if (deps.halted()) {
                            return prompts.refusal;
                        }
                        if (!reason.isEmpty()) {
                            return reason;
                        }
                        if (!save.sacrifice) {
                            if (!save.sacrifice) {
                                umbrasUsed.insert(save.umbra); // a sacrificed Aura is not destroyed
                            } // a sacrificed Aura is not destroyed
                        }
                    } else if (save.kind == DestroySave::Shield) {
                        steps.append(deps.shield(permanent, p));
                    } else {
                        Step regen{stepkind::Regenerate, {}, 0};
                        regen.card = permanent;
                        regen.controller = p;
                        steps.append(regen);
                    }
                    continue;
                }
                const QString reason = deps.leaveAsking(permanent, p, step);
                if (deps.halted()) {
                    return prompts.refusal; // F2-5: a replacement choice is asked; empty while it waits
                }
                if (!reason.isEmpty()) {
                    return reason;
                }
                if (rememberDestroyed) {
                    remembered.cards.append(permanent); // REMEMBER-DESTROYED
                }
            }
        }
    }
    steps.append(umbraSteps);
    steps.append(step);
    ++supportedEffects;
    return {};
}

QString planDestroyArm(PlanArmContext &arm,
                       const rules::ScriptAbility &link,
                       const QString &api,
                       const QString &defined,
                       bool targeted,
                       const DestroyDeps &deps)
{
    const rules::DestroyLinkSpec linkSpec{link};
    Server_Game *game = arm.handlerContext.game;
    Server_Player *caster = arm.caster;
    const rules::CardScriptLibrary &library = arm.library;
    const EffectPlanContext &handlerContext = arm.handlerContext;
    const QList<Target> &allTargets = arm.allTargets;
    PromptCursor &prompts = arm.prompts;
    RememberedCards &remembered = arm.remembered;
    QList<Step> &steps = arm.steps;
    int &supportedEffects = arm.supportedEffects;
    const QSet<const Server_Card *> &leaving = deps.leaving;
    QList<Target> subjects = allTargets;
    if (!targeted) {
        // DEFINED-S1: the permanent(s) come from Defined$ instead of an arrow.
        QList<EffectTarget> named;
        if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(defined), handlerContext,
                                                                 ZoneNames::TABLE, named);
            !reason.isEmpty()) {
            return reason;
        }
        subjects.clear();
        for (const EffectTarget &each : named) {
            Target t;
            t.card = each.card;
            t.controller = each.controller;
            t.zone = ZoneNames::TABLE;
            subjects.append(t);
        }
    }
    if (api == QLatin1String("Destroy") && linkSpec.hasMaxTotalTargetCMC()) {
        // MaxTotalTargetCMC: the targets' total mana value may not pass the limit (Rampaging Yao Guai).
        // Nothing has moved yet, so a refusal changes nothing.
        int limit = 0;
        if (!effectsupport::evalAmount(linkSpec.maxTotalTargetCMC(), handlerContext, &limit)) {
            return QStringLiteral("can't work out the mana value limit of the targets; resolve it by hand");
        }
        int total = 0;
        for (const Target &each : subjects) {
            if (!each.card) {
                return QStringLiteral("this spell targets a card, not a player");
            }
            const rules::CardFacts facts = factsOf(library, each.card, true, false, false, nullptr, false);
            if (!facts.cmcKnown) {
                return QStringLiteral("can't tell the mana value of %1; resolve it by hand").arg(nameOf(each.card));
            }
            total += facts.cmc;
        }
        if (total > std::max(limit, 0)) {
            return QStringLiteral("the targets' total mana value is %1, over the limit of %2; change an arrow")
                .arg(total)
                .arg(std::max(limit, 0));
        }
    }
    Step step{stepkind::LeaveBattlefield, {}, 0};
    step.destroyed = api == QLatin1String("Destroy"); // #2269
    step.causerId = caster ? caster->getPlayerId() : -1;
    bool anyLeaves = false;
    const bool rememberDestroyedTargets =
        api == QLatin1String("Destroy") && linkSpec.rememberDestroyed().trimmed() == QLatin1String("True");
    // RememberLKI$ keeps the destroyed cards like RememberDestroyed$; RememberTargets$ keeps every target.
    const bool rememberLki =
        api == QLatin1String("Destroy") && linkSpec.rememberLKI().trimmed() == QLatin1String("True");
    const bool rememberTargets =
        api == QLatin1String("Destroy") && linkSpec.rememberTargets().trimmed() == QLatin1String("True");
    if (api == QLatin1String("Destroy") && linkSpec.forgetOtherTargets().trimmed() == QLatin1String("True")) {
        // ForgetOtherTargets$: only what this link remembers afterwards stays (as ChangeZone's forgetOthers).
        remembered.cards.clear();
        remembered.lkiFacts.clear();
        remembered.amount.reset();
        remembered.pendingTokenGroups.clear();
        remembered.predictedTokenSources.clear();
        remembered.produced = true;
    }
    remembered.produced = remembered.produced || rememberDestroyedTargets || rememberLki || rememberTargets;
    const QSet<const Server_Card *> leavingBefore = leaving;
    const QSet<const Server_Card *> alreadyGone = surelyLeaving(leaving, steps);
    QSet<const Server_Card *> umbrasUsed; // Auras already in the step because they saved their permanent
    QList<Step> umbraSteps;
    for (const Target &each : subjects) {
        if (!each.card) {
            return QStringLiteral("this spell targets a card, not a player");
        }
        if (api == QLatin1String("Destroy") && deps.indestructible(each.card)) {
            continue; // the spell still resolves; the target survives
        }
        if (api == QLatin1String("Destroy") && alreadyGone.contains(each.card)) {
            continue; // an earlier link already sends it away (CR 608.2c)
        }
        if (umbrasUsed.contains(each.card)) {
            if ((rememberDestroyedTargets || rememberLki) && !remembered.cards.contains(each.card)) {
                remembered.cards.append(each.card);
            }
            continue; // it already leaves with this link
        }
        if (api == QLatin1String("Destroy")) {
            const DestroySave save = deps.save(each.controller, each.card, !cantRegenerate(link));
            if (save.kind == DestroySave::Ambiguous || save.kind == DestroySave::Unknown) {
                return save.reason;
            }
            if (save.kind == DestroySave::Survives) {
                continue;
            }
            if (save.kind != DestroySave::None) {
                if (const QString twice = deps.leavePlanner.claimSave(each.card, true); !twice.isEmpty()) {
                    return twice;
                }
                if (save.kind == DestroySave::Umbra) {
                    const QString reason = deps.leavePlanner.saveByUmbra(each.card, each.controller, save.umbra, step,
                                                                         umbraSteps, leavingBefore, save.sacrifice);
                    if (deps.halted()) {
                        return prompts.refusal;
                    }
                    if (!reason.isEmpty()) {
                        return reason;
                    }
                    if (!save.sacrifice) {
                        umbrasUsed.insert(save.umbra); // a sacrificed Aura is not destroyed
                    }
                    anyLeaves = true;
                } else if (save.kind == DestroySave::Shield) {
                    steps.append(deps.shield(each.card, each.controller));
                } else {
                    Step regen{stepkind::Regenerate, {}, 0};
                    regen.card = each.card;
                    regen.controller = each.controller;
                    steps.append(regen);
                }
                continue; // saved instead of destroyed
            }
        }
        const QString reason = deps.leaveAsking(each.card, each.controller, step);
        if (deps.halted()) {
            return prompts.refusal; // F2-5: a replacement choice is asked; empty while it waits
        }
        if (!reason.isEmpty()) {
            return reason;
        }
        anyLeaves = true;
        if (rememberLki) {
            remembered.lkiFacts.insert(each.card,
                                       serverrules::factsOf(library, each.card, each.controller == caster, false));
        }
        if ((rememberDestroyedTargets || rememberLki) && !remembered.cards.contains(each.card)) {
            remembered.cards.append(each.card); // W23-6: only cards that really leave (not regenerated/indestructible)
        }
    }
    if (rememberTargets) {
        for (const Target &each : subjects) {
            if (each.card && !remembered.cards.contains(each.card)) {
                remembered.cards.append(each.card);
            }
        }
    }
    steps.append(umbraSteps);
    if (anyLeaves) {
        steps.append(step);
    }
    ++supportedEffects;
    return {};
}

} // namespace resolvearms

namespace resolvearms
{
namespace
{

class DestroyArmHandler : public ArmHandler
{
public:
    [[nodiscard]] QString family() const override
    {
        return QStringLiteral("DestroyArm");
    }
    [[nodiscard]] QStringList apis() const override
    {
        return {QStringLiteral("DestroyAll"), QStringLiteral("Destroy")};
    }
    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &) const override
    {
        ArmLink &at = *ctx.arm;
        const QString reason = at.api == QLatin1String("DestroyAll")
                                   ? planDestroyAllArm(at.context, link, at.targeted, at.destroy)
                                   : planDestroyArm(at.context, link, at.api, at.defined, at.targeted, at.destroy);
        at.returns = !reason.isEmpty() || at.halted;
        return reason;
    }
};

} // namespace

std::shared_ptr<const ArmHandler> makeDestroyArmHandler()
{
    return std::make_shared<DestroyArmHandler>();
}

} // namespace resolvearms
