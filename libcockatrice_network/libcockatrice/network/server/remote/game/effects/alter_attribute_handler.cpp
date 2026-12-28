// AlterAttribute (Suspected): the resolve side. The support side is libcockatrice/rules/effects/alter_attribute.cpp.
//
// A suspected permanent has menace and can't block (CR 701.60). The state is Server_Card's `suspected` flag: cleared
// when the permanent leaves the battlefield, sent to clients as ServerInfo_Card.suspected (so a reconnect keeps it),
// captured by undo snapshots, and read by combat (menace in combatKeywordsOf, can't-block in the block command).
// Generic over every card: it reads the link's `Defined$` / `ValidTgts$` and never a card name.
//
// PREPARED-1 (CR 723): `Attributes$ Prepared` gives a permanent that has a prepare spell (a script with
// `AlternateMode:Prepare`) the prepared designation, `Activate$ False` removes it. Server_Card's `prepared` flag:
// cleared when the permanent leaves the battlefield, kept through a change of control, captured by undo snapshots. A
// permanent without a prepare spell, or one that already has the designation, is left alone and nothing is undone for
// it. PREPARED-3: the cast of the copy of the prepare spell (Server_Player::castPreparedFromTable) is undone here too.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_prepared.h"

#include <algorithm>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("AlterAttribute");

const QString kAttrKey = QStringLiteral("attribute");
const QString kBeforeKey = QStringLiteral("before");
const QString kPrepared = QStringLiteral("Prepared");
/// t5b-attribute-flags: the per-card attributes this family sets besides Suspected and Prepared.
const QString kCommander = QStringLiteral("Commander");
const QString kSolved = QStringLiteral("Solved");
const QString kPlotted = QStringLiteral("Plotted");
const QString kSaddled = QStringLiteral("Saddled");
const QString kHarnessed = QStringLiteral("Harnessed");
const QString kSaddledBeforeKey = QStringLiteral("saddledBefore");
const QString kSaddledNowKey = QStringLiteral("saddledNow");
const QString kZoneKey = QStringLiteral("zone");
const QString kCastKey = QStringLiteral("castPrepared"); ///< PREPARED-3: the step undoes a cast of the prepare spell
const QString kCopyKey = QStringLiteral("copyId");
const QString kPaidKey = QStringLiteral("paid");

/// Gives one permanent the prepared designation or takes it away (CR 723.3a, 723.3b). Nothing changes (and nothing is
/// undone) for one that already is, is not, or has no prepare spell.
class PrepareEffect : public PlannedEffect
{
public:
    PrepareEffect(Server_AbstractPlayer *_controller,
                  Server_Card *_card,
                  bool _prepare,
                  const rules::CardScriptLibrary *_library)
        : controller(_controller), card(_card), prepare(_prepare), library(_library)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!table || table->getCard(card->getId()) != card || card->isPrepared() == prepare ||
            (prepare && !hasPrepareSpell(library, card))) {
            return;
        }
        card->setPrepared(prepare);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = controller->getPlayerId();
        undoStep.cardId = card->getId();
        undoStep.data.insert(kAttrKey, kPrepared);
        undoStep.data.insert(kBeforeKey, !prepare);
        undoSteps.append(undoStep);
    }

private:
    Server_AbstractPlayer *controller;
    Server_Card *card;
    bool prepare;
    const rules::CardScriptLibrary *library;
};

/// Sets or clears one permanent's suspected flag (CR 701.60). Nothing changes (and nothing is undone) for one that
/// already has the asked state. Undo restores the state it had before.
class SuspectEffect : public PlannedEffect
{
public:
    SuspectEffect(Server_AbstractPlayer *_controller, Server_Card *_card, bool _suspect)
        : controller(_controller), card(_card), suspect(_suspect)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!table || table->getCard(card->getId()) != card || card->isSuspected() == suspect) {
            return;
        }
        const bool before = card->isSuspected();
        card->setSuspected(suspect);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = controller->getPlayerId();
        undoStep.cardId = card->getId();
        undoStep.data.insert(kAttrKey, QStringLiteral("Suspected"));
        undoStep.data.insert(kBeforeKey, before);
        undoSteps.append(undoStep);
    }

private:
    Server_AbstractPlayer *controller;
    Server_Card *card;
    bool suspect;
};

/// t8-781: makes one card its owner's commander (registerCommander: list, tax counter, opponents' damage counters).
/// A card that already is one changes nothing and is not undone. Undo is unregisterCommander.
class CommanderEffect : public PlannedEffect
{
public:
    CommanderEffect(Server_AbstractPlayer *_controller, Server_Card *_card) : controller(_controller), card(_card)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *zone = card->getZone();
        auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        // The commander belongs to the card's owner (a stolen permanent sits on the controller's battlefield); a
        // token ceases to exist when it leaves, so it can never be one.
        Server_Player *owner = holder ? effectsupport::cardOwner(holder->getGame(), card, holder) : nullptr;
        if (!owner || card->isCommander() || card->getDestroyOnZoneChange()) {
            return;
        }
        owner->registerCommander(card, &ges, owner->getGame() && owner->getGame()->getGameStarted());
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = owner->getPlayerId();
        undoStep.cardId = card->getId();
        undoStep.data.insert(kAttrKey, kCommander);
        undoSteps.append(undoStep);
    }

private:
    Server_AbstractPlayer *controller;
    Server_Card *card;
};

/// t5b-attribute-flags: the boolean designations this family sets on a card. Commander designation is not one of
/// them yet: it also changes the player's commander list, its tax counter and its damage counters.
bool isFlagAttribute(const QString &attribute)
{
    return attribute == kSolved || attribute == kPlotted || attribute == kHarnessed;
}

bool flagOf(const Server_Card *card, const QString &attribute)
{
    if (attribute == kSolved) {
        return card->isSolved();
    }
    if (attribute == kPlotted) {
        return card->isPlotted();
    }
    if (attribute == kHarnessed) {
        return card->isHarnessed();
    }
    return false;
}

void setFlag(Server_Card *card, const QString &attribute, bool value)
{
    if (attribute == kSolved) {
        card->setSolved(value);
    } else if (attribute == kPlotted) {
        card->setPlotted(value);
    } else if (attribute == kHarnessed) {
        card->setHarnessed(value);
    }
}

/// The card @p cardId in @p player's zones: the battlefield, or (for a card waiting in exile) anywhere they are.
Server_Card *cardOf(Server_Player *player, int cardId, bool anywhere)
{
    if (!player) {
        return nullptr;
    }
    if (!anywhere) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        return table ? table->getCard(cardId) : nullptr;
    }
    for (Server_CardZone *zone : player->getZones()) {
        if (Server_Card *card = zone->getCard(cardId)) {
            return card;
        }
    }
    return nullptr;
}

/// The commander of @p player with id @p cardId (searched in the commander list: a zone lookup by id can hit a
/// library position instead).
Server_Card *commanderOf(Server_Player *player, int cardId)
{
    if (!player) {
        return nullptr;
    }
    for (const Server_Card *commander : player->getCommanders()) {
        if (commander->getId() == cardId) {
            return const_cast<Server_Card *>(commander);
        }
    }
    return nullptr;
}

/// t5b-attribute-flags: gives one card a boolean designation (Solved, Plotted, Harnessed). Nothing changes (and
/// nothing is undone) for one that already has it.
class AttributeFlagEffect : public PlannedEffect
{
public:
    AttributeFlagEffect(Server_AbstractPlayer *_controller, Server_Card *_card, const QString &_attribute, int _epoch)
        : controller(_controller), card(_card), attribute(_attribute), epoch(_epoch)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        if (flagOf(card, attribute)) {
            return;
        }
        setFlag(card, attribute, true);
        if (attribute == kPlotted) {
            card->setPlottedEpoch(epoch); // KW-PLOT: castable without paying its mana cost on a later turn
            if (!card->getFaceDown() && !card->isOfferedTrigger() && controller->getGame()) {
                controller->getGame()->noteCardEvent(rules::TriggerSpec::Event::BecomesPlotted, card);
            }
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = controller->getPlayerId();
        undoStep.cardId = card->getId();
        undoStep.data.insert(kAttrKey, attribute);
        undoStep.data.insert(kBeforeKey, false);
        undoStep.data.insert(kZoneKey, card->getZone() ? card->getZone()->getName() : QString());
        undoSteps.append(undoStep);
    }

private:
    Server_AbstractPlayer *controller;
    Server_Card *card;
    QString attribute;
    int epoch;
};

/// t5b-attribute-flags: saddles one Mount until end of turn (Server_Card::saddledEpoch). Undo puts back the epoch it
/// had before.
class SaddleAttributeEffect : public PlannedEffect
{
public:
    SaddleAttributeEffect(Server_AbstractPlayer *_controller, Server_Card *_card, int _epoch)
        : controller(_controller), card(_card), epoch(_epoch)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        if (card->isSaddled(epoch)) {
            return; // already saddled this turn: nothing to change or undo
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = controller->getPlayerId();
        undoStep.cardId = card->getId();
        undoStep.data.insert(kSaddledBeforeKey, card->getSaddledEpoch());
        undoStep.data.insert(kSaddledNowKey, epoch);
        card->setSaddledEpoch(epoch);
        undoSteps.append(undoStep);
    }

private:
    Server_AbstractPlayer *controller;
    Server_Card *card;
    int epoch;
};

class AlterAttributeHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("AlterAttribute")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const QString attribute = link.param(QStringLiteral("Attributes")).trimmed();
        const bool activate = link.has(QStringLiteral("Activate"));
        const QString activateValue = link.param(QStringLiteral("Activate")).trimmed();
        const bool suspect = attribute == QLatin1String("Suspected") &&
                             (!activate || activateValue.compare(QLatin1String("True"), Qt::CaseInsensitive) == 0);
        const bool unsuspect = attribute == QLatin1String("Suspected") &&
                               activateValue.compare(QLatin1String("False"), Qt::CaseInsensitive) == 0;
        const bool prepared = attribute == kPrepared;
        const bool unprepare = prepared && activateValue == QLatin1String("False");
        const bool flag = isFlagAttribute(attribute) && !activate;
        const bool saddle = attribute == kSaddled && !activate;
        const bool commander = attribute == kCommander && !activate;
        if (commander && !(ctx.game && ctx.game->getCommanderRules())) {
            return QStringLiteral("this change is only automated in a Commander game");
        }
        if (!commander && !suspect && !unsuspect && !(prepared && (!activate || unprepare)) && !flag && !saddle) {
            return QStringLiteral("this change is done by hand");
        }
        QList<EffectTarget> subjects;
        if (link.has(QStringLiteral("ValidTgts"))) {
            if (!ctx.targeted || !ctx.targetCard) {
                if (link.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("0")) {
                    return {}; // "up to one target" with none chosen
                }
                return QStringLiteral("this effect needs a permanent as its target");
            }
            if (ctx.targetZone != ZoneNames::TABLE && !commander) {
                return QStringLiteral("this effect needs a permanent as its target");
            }
            subjects.append({nullptr, ctx.targetCard, ctx.targetController});
        } else {
            const QString defined =
                link.has(QStringLiteral("Defined")) ? link.param(QStringLiteral("Defined")) : QStringLiteral("Self");
            const rules::DefinedSpec spec = rules::DefinedSpec::parse(defined);
            QString reason;
            if (attribute == kPlotted || commander) {
                // A plotted card waits in exile: the battlefield-leaving mark of an earlier link of this resolve
                // says nothing about it.
                EffectPlanContext plotCtx = ctx;
                plotCtx.isLeaving = {};
                reason = definedresolver::resolveCardsAnywhere(spec, plotCtx, subjects);
            } else {
                reason = definedresolver::resolveCards(spec, ctx, ZoneNames::TABLE, subjects);
                if (!reason.isEmpty() && ctx.remembered && !ctx.remembered->returningToBattlefield.isEmpty()) {
                    // #2555: an earlier link returns the named card to the battlefield ("return it ... and suspect
                    // it"): it is still in the graveyard while this link is planned. The effect looks for it on that
                    // battlefield when it runs, and does nothing if it never got there.
                    QList<EffectTarget> named;
                    if (definedresolver::resolveCardsAnywhere(spec, ctx, named).isEmpty() && !named.isEmpty() &&
                        std::all_of(named.cbegin(), named.cend(), [&ctx](const EffectTarget &each) {
                            return ctx.remembered->returningToBattlefield.contains(each.card);
                        })) {
                        subjects.clear();
                        for (const EffectTarget &each : named) {
                            subjects.append(
                                {nullptr, each.card, ctx.remembered->returningToBattlefield.value(each.card)});
                        }
                        reason.clear();
                    }
                }
            }
            if (!reason.isEmpty()) {
                return reason;
            }
        }
        const int epoch = ctx.game ? ctx.game->getTurnEpoch() : -1;
        QList<std::shared_ptr<PlannedEffect>> planned;
        QList<Server_Card *> altered; // the cards this link really changes, for RememberAltered$
        for (const EffectTarget &subject : subjects) {
            Server_Card *card = subject.card;
            Server_AbstractPlayer *controller = subject.controller;
            if (!card || !controller) {
                continue;
            }
            if (attribute != kPlotted && !commander && ctx.isLeaving && ctx.isLeaving(card)) {
                return QStringLiteral("%1 is leaving the battlefield; change it by hand").arg(nameOf(card));
            }
            if (commander) {
                planned.append(std::make_shared<CommanderEffect>(controller, card));
            } else if (saddle) {
                if (epoch < 0) {
                    return QStringLiteral("there is no turn for the saddle to last until");
                }
                planned.append(std::make_shared<SaddleAttributeEffect>(controller, card, epoch));
            } else if (flag) {
                planned.append(std::make_shared<AttributeFlagEffect>(controller, card, attribute, epoch));
            } else if (prepared) {
                planned.append(std::make_shared<PrepareEffect>(controller, card, !unprepare, ctx.library));
            } else {
                planned.append(std::make_shared<SuspectEffect>(controller, card, suspect));
            }
            if (!altered.contains(card)) {
                altered.append(card);
            }
        }
        for (const auto &effect : planned) {
            out.effects.append(effect);
        }
        // RememberAltered: the changed cards, for the later links of this resolve (`Defined$ Remembered`).
        if (link.param(QStringLiteral("RememberAltered")).trimmed() == QLatin1String("True") && ctx.remembered) {
            for (Server_Card *card : altered) {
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
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        const Server_Card *permanent = table ? table->getCard(step.cardId) : nullptr;
        if (step.data.value(kCastKey).toBool()) {
            // PREPARED-3: the copy must still be on its caster's stack, its permanent still there and unprepared.
            Server_CardZone *stack = p ? p->getZones().value(ZoneNames::STACK) : nullptr;
            const int copyId = step.data.value(kCopyKey).toInt();
            if (!permanent || permanent->isPrepared()) {
                return QStringLiteral("the permanent that was cast from is no longer unprepared on the battlefield");
            }
            if (!stack || !stack->getCard(copyId)) {
                return QStringLiteral("the copy of the prepare spell is no longer on the stack");
            }
            if (step.data.value(kPaidKey).toBool() && !p->lastPaymentIsFor(copyId)) {
                return QStringLiteral("the payment for the copy of the prepare spell can't be taken back");
            }
            return {};
        }
        const QString attribute = step.data.value(kAttrKey).toString();
        if (attribute == kCommander) {
            if (!commanderOf(p, step.cardId)) {
                return QStringLiteral("a card that became a commander is no longer one");
            }
            return {};
        }
        if (attribute == kPrepared) {
            if (!permanent) {
                return QStringLiteral(
                    "a permanent that changed whether it is prepared is no longer on the battlefield");
            }
            if (permanent->isPrepared() == step.data.value(kBeforeKey).toBool()) {
                return QStringLiteral("%1 is no longer as the resolve left it (prepared or not)")
                    .arg(nameOf(permanent));
            }
            return {};
        }
        if (isFlagAttribute(attribute)) {
            const Server_Card *card = cardOf(p, step.cardId, attribute == kPlotted);
            if (!card) {
                return QStringLiteral("a card that changed its %1 attribute is no longer there").arg(attribute);
            }
            if (card->getZone() && card->getZone()->getName() != step.data.value(kZoneKey).toString()) {
                return {}; // another step of the undo moved it, and the move cleared the attribute
            }
            if (!flagOf(card, attribute)) {
                return QStringLiteral("%1 is no longer %2").arg(nameOf(card), attribute);
            }
            return {};
        }
        if (step.data.contains(kSaddledNowKey)) {
            if (!permanent || permanent->getSaddledEpoch() != step.data.value(kSaddledNowKey).toInt()) {
                return QStringLiteral("a saddled Mount is no longer saddled");
            }
            return {};
        }
        if (!permanent) {
            return QStringLiteral("a suspected permanent is no longer on the battlefield");
        }
        if (permanent->isSuspected() == step.data.value(kBeforeKey).toBool()) {
            return QStringLiteral("%1 is no longer as the resolve left its suspected state").arg(nameOf(permanent));
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        if (step.data.value(kCastKey).toBool()) {
            // PREPARED-3: one unit. The payment goes first (it needs the spell on the stack), then the copy, then the
            // designation comes back.
            Server_CardZone *stack = p ? p->getZones().value(ZoneNames::STACK) : nullptr;
            Server_CardZone *grave = p ? p->getZones().value(ZoneNames::GRAVE) : nullptr;
            const int copyId = step.data.value(kCopyKey).toInt();
            if (p && step.data.value(kPaidKey).toBool()) {
                p->undoLastPaymentFor(copyId, ges);
            }
            if (Server_Card *copy = stack ? stack->getCard(copyId) : nullptr) {
                effectsupport::moveCards(ges, p, stack, {copy}, grave, 0);
            }
            if (Server_Card *permanent = table ? table->getCard(step.cardId) : nullptr) {
                permanent->setPrepared(true);
            }
            return;
        }
        const QString attribute = step.data.value(kAttrKey).toString();
        if (attribute == kCommander) {
            if (Server_Card *card = commanderOf(p, step.cardId)) {
                p->unregisterCommander(card, &ges);
            }
            return;
        }
        if (isFlagAttribute(attribute)) {
            Server_Card *card = cardOf(p, step.cardId, attribute == kPlotted);
            if (card && (!card->getZone() || card->getZone()->getName() == step.data.value(kZoneKey).toString())) {
                setFlag(card, attribute, step.data.value(kBeforeKey).toBool());
                if (attribute == kPlotted && !step.data.value(kBeforeKey).toBool()) {
                    card->setPlottedEpoch(-1);
                }
            }
            return;
        }
        if (step.data.contains(kSaddledNowKey)) {
            if (Server_Card *mount = table ? table->getCard(step.cardId) : nullptr) {
                mount->setSaddledEpoch(step.data.value(kSaddledBeforeKey).toInt());
            }
            return;
        }
        if (Server_Card *permanent = table ? table->getCard(step.cardId) : nullptr) {
            if (attribute == kPrepared) {
                permanent->setPrepared(step.data.value(kBeforeKey).toBool());
                return;
            }
            permanent->setSuspected(step.data.value(kBeforeKey).toBool());
        }
    }
};

} // namespace

bool hasPrepareSpell(const rules::CardScriptLibrary *library, const Server_Card *card)
{
    if (!library || card->getFaceDown()) {
        return false;
    }
    QString name = card->getName();
    if (!card->getCopyOf().isEmpty()) {
        name = card->getCopyOf();
    } else if (!card->getTokenScript().isEmpty()) {
        return false;
    }
    const auto lookup = library->find(name);
    return lookup && lookup.script->alternateMode == QLatin1String("Prepare") && lookup.script->faces.size() >= 2;
}

std::shared_ptr<const EffectHandler> effecthandlers::makeAlterAttributeHandler()
{
    return std::make_shared<AlterAttributeHandler>();
}
