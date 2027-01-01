// ImmediateTrigger: the resolve side. The support side is libcockatrice/rules/effects/immediate_trigger.cpp.
// Evaluates an optional condition against this resolve's remembered cards and, when it holds, puts a reflexive
// trigger token (rules::kImmediateTriggerOffer) on the controller's stack that runs Execute$ on its own.

#include "../defined_resolver.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_offer_lifecycle.h"
#include "../effect_support_utils.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <QPointer>
#include <QRegularExpression>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/link_specs/immediate_trigger_link_spec.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>
#include <utility>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace effecthandlers
{
/// The stack annotation of an offered trigger; a face-down source reads as "a face-down card" (CR 708.2).
QString triggerAnnotation(const EffectPlanContext &ctx, const QString &desc);
} // namespace effecthandlers

namespace
{

const QString kFamily = QStringLiteral("ImmediateTrigger");
constexpr int kMaxAnnotationLength = 500;

/// The zone-change count of the object whose ability is making a reflexive trigger: the chain may already have moved
/// that card, and then it is another object. -1: unknown.
int sourceCountOf(const EffectPlanContext &ctx)
{
    const Server_Card *source = ctx.sourcePermanent;
    if (!source) {
        return -1;
    }
    if (ctx.spell && ctx.spell->isOfferedTrigger() && ctx.spell->getOfferedTriggerSource() == source) {
        const int count = ctx.spell->getOfferedSourceZoneChanges();
        if (count >= 0 || source->getFaceDown()) {
            return count;
        }
    }
    return source->getZoneChanges();
}

bool compareCount(const QString &cmp, int count, bool &out)
{
    static const QRegularExpression shape(QStringLiteral("^(EQ|NE|GE|GT|LE|LT)([0-9]+)$"));
    const QRegularExpressionMatch match = shape.match(cmp.trimmed());
    if (!match.hasMatch()) {
        return false;
    }
    const QString op = match.captured(1);
    const int n = match.captured(2).toInt();
    if (op == QLatin1String("EQ")) {
        out = count == n;
    } else if (op == QLatin1String("NE")) {
        out = count != n;
    } else if (op == QLatin1String("GE")) {
        out = count >= n;
    } else if (op == QLatin1String("GT")) {
        out = count > n;
    } else if (op == QLatin1String("LE")) {
        out = count <= n;
    } else {
        out = count < n;
    }
    return true;
}

/// The player fields of @p event; the card pointers and amounts of the original trigger are not the reflexive one's.
TriggerEventRecord playersOf(const TriggerEventRecord &event)
{
    TriggerEventRecord players;
    players.player = event.player;
    players.owner = event.owner;
    players.activator = event.activator;
    players.cardController = event.cardController;
    players.defendingPlayer = event.defendingPlayer;
    players.attackerController = event.attackerController;
    players.damagedPlayer = event.damagedPlayer;
    return players;
}

class ImmediateTriggerEffect : public PlannedEffect
{
public:
    ImmediateTriggerEffect(Server_Player *_caster,
                           QString _name,
                           QString _providerId,
                           QString _activeFace,
                           Server_Card *_sourcePermanent,
                           int _sourceZoneChanges,
                           QString _executeSvar,
                           TriggerEventRecord _eventPlayers,
                           int _eventCmc,
                           int _eventAmount,
                           int _rememberedAmount,
                           QString _annotation,
                           QList<QPointer<Server_ArrowTarget>> _carried,
                           QList<int> _carriedPlayers,
                           QList<QPointer<Server_ArrowTarget>> _carriedChosen,
                           TriggerEventRecord _spawnerEvent,
                           std::optional<rules::CardFacts> _sourceFacts)
        : caster(_caster), name(std::move(_name)), providerId(std::move(_providerId)),
          activeFace(std::move(_activeFace)), sourcePermanent(_sourcePermanent), sourceZoneChanges(_sourceZoneChanges),
          executeSvar(std::move(_executeSvar)), eventPlayers(std::move(_eventPlayers)), eventCmc(_eventCmc),
          eventAmount(_eventAmount), rememberedAmount(_rememberedAmount), annotation(std::move(_annotation)),
          carried(std::move(_carried)), carriedPlayers(std::move(_carriedPlayers)),
          carriedChosen(std::move(_carriedChosen)), spawnerEvent(std::move(_spawnerEvent)),
          sourceFacts(std::move(_sourceFacts))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *stack = caster ? caster->getZones().value(ZoneNames::STACK) : nullptr;
        if (!stack) {
            return;
        }
        if (requireController) {
            // `ConditionPresent$ Card.ControlledBy ParentTarget` over Self: read now, after the GainControl link
            // before this one ran (CR 603.12). The source must sit on the targeted player's battlefield.
            const auto *source = qobject_cast<Server_Card *>(sourcePermanent.data());
            Server_CardZone *where = source ? source->getZone() : nullptr;
            if (!where || where->getName() != QLatin1String(ZoneNames::TABLE) ||
                where->getPlayer() != requireController.data()) {
                return; // the control change did not happen: no reflexive trigger
            }
        }
        Server_Card *offer = caster->createTokenCard(
            stack, {name, providerId}, stack->getCards().size(), 0, annotation, true, ges, false, QString(), QString(),
            AbilityTokenMark{static_cast<Server_Card *>(sourcePermanent.data()), -1, rules::kImmediateTriggerOffer,
                             nullptr, sourceZoneChanges});
        if (!activeFace.isEmpty()) {
            offer->setActiveFace(activeFace);
        }
        offer->setOfferedTriggerSvar(executeSvar);
        // The reflexive trigger sees the same players as the trigger that made it (S2: one field per Triggered* name).
        TriggerEventRecord record = eventPlayers;
        record.cmc = eventCmc;
        // TriggerAmount$: the number the setting-up chain remembered, read by Execute$ as `TriggerCount$Amount`.
        record.amount = eventAmount;
        // RememberSVarAmount$: the carried number, read as a remembered number (`Count$TriggerRememberAmount`). A
        // separate field, so it never answers TriggerCount$Amount.
        record.rememberedAmount = rememberedAmount;
        offer->setOfferedEvent(record);
        if (sourceFacts) {
            // CR 608.2h: a reflexive trigger whose source was sacrificed in the same resolve reads the source's
            // last-known facts as it was when the trigger was made.
            offer->setOfferedSourceFacts(*sourceFacts);
        }
        // SPAWNER-REF: the reflexive trigger also keeps the record of the trigger that spawned it, for the
        // `Spawner>` subjects of its Execute chain (the card that set it off, the spell it was about...).
        offer->setSpawnerEvent(spawnerEvent);
        // RememberObjects$: the offer keeps the cards and players, as they are now, so its chain reads them as
        // `Remembered` after the setting-up chain has cleared its own memory.
        if (carriedKnown) {
            QList<Server_Card *> cards = made;
            for (const QPointer<Server_ArrowTarget> &target : carried) {
                if (auto *card = qobject_cast<Server_Card *>(target.data())) {
                    cards.append(card);
                }
            }
            offer->setRemembered(cards, carriedPlayers, true);
            // RememberObjects$ ChosenCard: kept apart so the reflexive chain's `ChosenCard` reads name them.
            QList<Server_Card *> chosen;
            for (const QPointer<Server_ArrowTarget> &target : carriedChosen) {
                if (auto *card = qobject_cast<Server_Card *>(target.data())) {
                    chosen.append(card);
                }
            }
            offer->setChosenCards(chosen);
        }

        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::TRIGGER_OFFERED);
        notice.set_card_id(offer->getId());
        notice.set_card_name(name.toStdString());
        ges.enqueueGameEvent(notice, caster->getPlayerId());

        ResolveUndoStep undoStep = effecthandlers::handlerStep(kFamily, caster->getPlayerId(), offer->getId());
        undoSteps.append(undoStep);
    }

private:
    Server_Player *caster;
    QString name;
    QString providerId;
    QString activeFace;
    QPointer<Server_ArrowTarget> sourcePermanent;
    int sourceZoneChanges; ///< see sourceCountOf
    QString executeSvar;
    TriggerEventRecord eventPlayers; ///< only the player fields are kept (see playersOf)
    int eventCmc;
    int eventAmount;      ///< TriggerAmount$, or -1 when the link carries none
    int rememberedAmount; ///< RememberSVarAmount$, or -1 when the link carries none
    QString annotation;
    QList<QPointer<Server_ArrowTarget>> carried;       ///< the cards the offer carries
    QList<int> carriedPlayers;                         ///< the player ids the offer carries
    QList<QPointer<Server_ArrowTarget>> carriedChosen; ///< `RememberObjects$ ChosenCard` cards
    TriggerEventRecord spawnerEvent;                   ///< the spawning trigger's record (see Server_Card)
    std::optional<rules::CardFacts> sourceFacts;       ///< the source permanent as it was when the trigger was made
public:
    QPointer<Server_Player> requireController; ///< offer only if the source is then controlled by this player
    bool carriedKnown = false;                 ///< the offer carries @ref carried and @ref carriedPlayers
    QList<int> tokenGroups;                    ///< remembered tokens an earlier link makes as the plan runs

    void bindTokens(const QHash<int, QList<Server_Card *>> &groups) override
    {
        for (const int group : tokenGroups) {
            made.append(groups.value(group));
        }
    }

private:
    QList<Server_Card *> made; ///< the tokens of @ref tokenGroups
};

class ImmediateTriggerHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ImmediateTrigger")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const QString execute = rules::ImmediateTriggerLinkSpec(link).execute().trimmed();
        if (execute.isEmpty() || !ctx.svars || !ctx.svars->contains(execute)) {
            return QStringLiteral("this reflexive trigger's effect (%1) is missing from the card").arg(execute);
        }
        const auto zoneKey = [](const QString &zoneName) -> QString {
            return zoneName == QLatin1String("Graveyard") ? QString::fromLatin1(ZoneNames::GRAVE)
                   : zoneName == QLatin1String("Exile")   ? QString::fromLatin1(ZoneNames::EXILE)
                   : zoneName == QLatin1String("Stack")   ? QString::fromLatin1(ZoneNames::STACK)
                   : zoneName == QLatin1String("Hand")    ? QString::fromLatin1(ZoneNames::HAND)
                   : zoneName == QLatin1String("Library") ? QString::fromLatin1(ZoneNames::DECK)
                                                          : QString::fromLatin1(ZoneNames::TABLE);
        };
        // One presence gate: the shared Condition* spelling or Forge's IsPresent* one. 1 = holds, 0 = fails (no
        // reflexive trigger), -1 = can't be read (*reason set).
        auto evaluatePresence = [&](const QString &present, const QString &definedForm, const QStringList &zoneList,
                                    const QString &compareText, QString *reason) -> int {
            const rules::DefinedSpec defined = rules::DefinedSpec::parse(definedForm);
            // No ConditionDefined$: Forge counts the permanents on the battlefield. Self: the source permanent.
            // Remembered (and its LKI spellings): the cards an earlier link remembered, else the source's stored
            // memory (F3-5). ChosenCard, Imprinted and Sacrificed (the cards the cost sacrificed): the cards they
            // name. Any other form is left to the players: the resolver never runs it wrongly.
            const bool overBattlefield = definedForm.isEmpty();
            const bool overSelf = !overBattlefield && defined.kind == rules::DefinedSpec::Kind::Self;
            const bool overRemembered = !overBattlefield && defined.kind == rules::DefinedSpec::Kind::Remembered;
            const bool overNamed = !overBattlefield && (defined.kind == rules::DefinedSpec::Kind::ChosenCard ||
                                                        defined.kind == rules::DefinedSpec::Kind::Imprinted ||
                                                        defined.kind == rules::DefinedSpec::Kind::Sacrificed);
            QList<Server_Card *> namedCards;
            if (overNamed) {
                // The source forgets its cards as it leaves the battlefield, so an empty list there says nothing.
                bool known = ctx.sourcePermanent && ctx.sourcePermanent->getZone() &&
                             ctx.sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
                if (defined.kind == rules::DefinedSpec::Kind::ChosenCard) {
                    if (ctx.remembered && ctx.remembered->chosenProduced) {
                        namedCards = ctx.remembered->chosen;
                        known = true;
                    } else if (ctx.sourcePermanent) {
                        namedCards = ctx.sourcePermanent->getChosenCards();
                    }
                } else if (defined.kind == rules::DefinedSpec::Kind::Imprinted) {
                    if (const auto imprinted = definedresolver::imprintedSet(ctx)) {
                        namedCards = *imprinted;
                    }
                } else {
                    known = ctx.spell && !ctx.spell->getPaidSacrificedObjects().isEmpty();
                    if (known) {
                        for (const RememberedObject &object : ctx.spell->getPaidSacrificedObjects()) {
                            namedCards.append(serverrules::sameObject(ctx.game, object));
                        }
                    }
                }
                if (!known || namedCards.contains(nullptr)) {
                    *reason = QStringLiteral("this reflexive trigger reads a card (%1) that isn't known any more; "
                                             "resolve it by hand")
                                  .arg(definedForm);
                    return -1;
                }
            }
            if (!overBattlefield && !overSelf && !overRemembered && !overNamed) {
                *reason = QStringLiteral("this reflexive trigger's condition (%1) isn't automated; resolve it by hand")
                              .arg(definedForm);
                return -1;
            }
            // The tokens are certain to be made (an Army amass had to create), so "any card" is met; nothing else
            // can be read off them yet.
            if (overRemembered && ctx.remembered && ctx.remembered->hasCertainTokens() &&
                definedForm == QLatin1String("Remembered") && present == QLatin1String("Card") && zoneList.isEmpty() &&
                compareText.isEmpty()) {
                return 1;
            }
            QList<Server_Card *> remembered;
            if (overRemembered) {
                if (ctx.remembered && ctx.remembered->produced) {
                    remembered = ctx.remembered->cards;
                } else if (const Server_Card *holder = ctx.sourcePermanent;
                           holder && holder->isRememberedKnown() && holder->getZone() &&
                           holder->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                    remembered = holder->getRememberedCards();
                } else {
                    *reason = QStringLiteral("this reflexive trigger reads a remembered card from another resolve; "
                                             "resolve it by hand");
                    return -1;
                }
            }
            const rules::ValidSelector sel = rules::ValidSelector::parse(present);
            const rules::PlayerSpec who = rules::PlayerSpec::parse(present);
            const bool playerForm = who.kind == rules::PlayerSpec::Kind::Each ||
                                    who.kind == rules::PlayerSpec::Kind::Opponents ||
                                    who.kind == rules::PlayerSpec::Kind::You;
            int matched = 0;
            if (!sel.isSupported() && overRemembered && playerForm) {
                // `ConditionPresent$ Player|Opponent|You` over `ConditionDefined$ Remembered`: the players an
                // earlier link remembered (a damage link's damaged player). Unknown memory refuses, never zero.
                QList<int> ids;
                bool known = false;
                if (ctx.remembered && ctx.remembered->produced) {
                    if (ctx.remembered->playersProduced) {
                        known = true;
                        for (const Server_Player *p : ctx.remembered->players) {
                            if (p) {
                                ids.append(p->getPlayerId());
                            }
                        }
                    }
                } else if (const Server_Card *holder = ctx.sourcePermanent;
                           holder && holder->isRememberedKnown() && holder->getZone() &&
                           holder->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                    known = true;
                    ids = holder->getRememberedPlayers();
                }
                if (!known) {
                    *reason = QStringLiteral("this reflexive trigger reads a remembered player from another resolve; "
                                             "resolve it by hand");
                    return -1;
                }
                const int you = ctx.caster ? ctx.caster->getPlayerId() : -1;
                for (const int id : ids) {
                    if (who.kind == rules::PlayerSpec::Kind::Each ||
                        (who.kind == rules::PlayerSpec::Kind::You && id == you) ||
                        (who.kind == rules::PlayerSpec::Kind::Opponents && id != you)) {
                        ++matched;
                    }
                }
            } else if (!sel.isSupported()) {
                *reason = QStringLiteral("this reflexive trigger's condition (%1) is not automated; resolve it by hand")
                              .arg(present);
                return -1;
            } else {
                // `Self.<filter>` / `Remembered.<filter>` name only the cards the filter matches. The unfiltered set
                // is never judged in their place, so an unreadable filter is refused here.
                const bool applyDefinedFilter = definedForm.contains(QLatin1Char('.'));
                if (applyDefinedFilter && !defined.selector.isSupported()) {
                    *reason = QStringLiteral("this reflexive trigger's condition filter (%1) isn't automated; "
                                             "resolve it by hand")
                                  .arg(definedForm);
                    return -1;
                }
                auto tally = [&](const Server_Card *card, bool isRemembered) -> QString {
                    Server_CardZone *cardZone = card->getZone();
                    auto *zoneOwner = cardZone ? qobject_cast<Server_Player *>(cardZone->getPlayer()) : nullptr;
                    const bool mine = zoneOwner == ctx.caster;
                    rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, mine,
                                                                  ctx.sourcePermanent && card == ctx.sourcePermanent);
                    if (!cardZone || cardZone->getName() != QLatin1String(ZoneNames::TABLE)) {
                        facts.ownerKnown = true;
                        facts.youOwn = card->getOwnerPlayerId() >= 0
                                           ? (ctx.caster && card->getOwnerPlayerId() == ctx.caster->getPlayerId())
                                           : mine;
                    }
                    if (isRemembered) {
                        facts.rememberedKnown = true;
                        facts.isRemembered = true;
                    }
                    // The player a `ControlledBy <player>` property names, as the chain's context knows it.
                    facts.parentTargetKnown = ctx.parentTargetController != nullptr;
                    facts.controlledByParentTarget = ctx.parentTargetController == zoneOwner;
                    if (applyDefinedFilter) {
                        const rules::Match f = defined.selector.matches(facts);
                        if (f == rules::Match::Unknown) {
                            return QStringLiteral("can't tell whether %1 meets this trigger's condition filter; "
                                                  "resolve it by hand")
                                .arg(nameOf(card));
                        }
                        if (f == rules::Match::No) {
                            return {};
                        }
                    }
                    const rules::Match m = sel.matches(facts);
                    if (m == rules::Match::Unknown) {
                        return QStringLiteral(
                                   "can't tell whether %1 meets this trigger's condition; resolve it by hand")
                            .arg(nameOf(card));
                    }
                    if (m == rules::Match::Yes) {
                        ++matched;
                    }
                    return {};
                };
                const QStringList zones = zoneList.isEmpty() ? QStringList{QStringLiteral("Battlefield")} : zoneList;
                if (overRemembered || overNamed) {
                    // Forge ignores the zone when ConditionDefined$ names the objects.
                    for (const Server_Card *card : overNamed ? namedCards : remembered) {
                        if (!card) {
                            continue;
                        }
                        if (const QString why = tally(card, overRemembered); !why.isEmpty()) {
                            *reason = why;
                            return -1;
                        }
                    }
                } else if (overSelf) {
                    // The same object the shared Defined reader names: the source permanent, or the resolving spell.
                    const Server_Card *self = ctx.sourcePermanent
                                                  ? ctx.sourcePermanent
                                                  : (ctx.spell && !ctx.spell->isOfferedTrigger() ? ctx.spell : nullptr);
                    if (!self) {
                        *reason = QStringLiteral("this reflexive trigger reads the source card, which has left; "
                                                 "resolve it by hand");
                        return -1;
                    }
                    // Count the self card regardless of its zone - a resolving spell is on the stack, not the
                    // battlefield.
                    if (const QString why = tally(self, false); !why.isEmpty()) {
                        *reason = why;
                        return -1;
                    }
                } else {
                    for (const QString &zoneName : zones) {
                        for (Server_Player *player : ctx.players) {
                            Server_CardZone *zone = player->getZones().value(zoneKey(zoneName));
                            for (const Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
                                if (!serverrules::exists(card)) {
                                    continue;
                                }
                                if (const QString why = tally(card, false); !why.isEmpty()) {
                                    *reason = why;
                                    return -1;
                                }
                            }
                        }
                    }
                }
            }
            bool holds = false;
            if (!compareCount(compareText.isEmpty() ? QStringLiteral("GE1") : compareText, matched, holds)) {
                *reason =
                    QStringLiteral("this reflexive trigger's comparison (%1) is not automated; resolve it by hand")
                        .arg(compareText);
                return -1;
            }
            return holds ? 1 : 0;
        };
        QString reason;
        // `Self` + `Card.ControlledBy ParentTarget` (nothing else on the gate): judged when the offer is made, after
        // the GainControl link ran, against the player that link targeted.
        Server_Player *deferredController = nullptr;
        const bool deferControl =
            rules::ImmediateTriggerLinkSpec(link).conditionDefined().trimmed() == QLatin1String("Self") &&
            rules::ImmediateTriggerLinkSpec(link).conditionPresent().trimmed() ==
                QLatin1String("Card.ControlledBy ParentTarget") &&
            !rules::ImmediateTriggerLinkSpec(link).hasConditionCompare() &&
            !rules::ImmediateTriggerLinkSpec(link).hasConditionZone();
        if (deferControl) {
            // Only a single targeted player counts: a card target's `controller` is its pre-link zone owner.
            if (ctx.parentTargets.size() == 1 && !ctx.parentTargets.first().card) {
                deferredController = ctx.parentTargets.first().player;
            }
            if (!deferredController || !ctx.sourcePermanent) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       QStringLiteral("param:ImmediateTrigger.ConditionPresent"),
                                       QStringLiteral("resolve"));
                return QStringLiteral("this reflexive trigger reads who controls the source, and the player an earlier "
                                      "link targeted isn't known; resolve it by hand");
            }
        }
        if (!deferControl && (rules::ImmediateTriggerLinkSpec(link).hasConditionPresent() ||
                              rules::ImmediateTriggerLinkSpec(link).hasConditionDefined() ||
                              rules::ImmediateTriggerLinkSpec(link).hasConditionCompare() ||
                              rules::ImmediateTriggerLinkSpec(link).hasConditionZone())) {
            QStringList zones;
            for (const QString &zone : rules::splitTrimmed(rules::ImmediateTriggerLinkSpec(link).conditionZone(),
                                                           QLatin1Char(','), Qt::KeepEmptyParts)) {
                if (!zone.isEmpty() && !zones.contains(zone)) {
                    zones.append(zone);
                }
            }
            const int condition =
                evaluatePresence(rules::ImmediateTriggerLinkSpec(link).conditionPresent().trimmed(),
                                 rules::ImmediateTriggerLinkSpec(link).conditionDefined().trimmed(), zones,
                                 rules::ImmediateTriggerLinkSpec(link).conditionCompare().trimmed(), &reason);
            if (condition < 0) {
                return reason;
            }
            if (condition == 0) {
                return {}; // condition not met: no reflexive trigger is put on the stack
            }
        }
        if (rules::ImmediateTriggerLinkSpec(link).hasIsPresent()) {
            QStringList zones;
            for (const QString &zone : rules::splitTrimmed(rules::ImmediateTriggerLinkSpec(link).presentZone(),
                                                           QLatin1Char(','), Qt::KeepEmptyParts)) {
                if (!zone.isEmpty() && !zones.contains(zone)) {
                    zones.append(zone);
                }
            }
            const int forge =
                evaluatePresence(rules::ImmediateTriggerLinkSpec(link).isPresent().trimmed(),
                                 rules::ImmediateTriggerLinkSpec(link).presentDefined().trimmed(), zones,
                                 rules::ImmediateTriggerLinkSpec(link).presentCompare().trimmed(), &reason);
            if (forge < 0) {
                return reason;
            }
            if (forge == 0) {
                return {};
            }
        }

        int eventCmc = -1;
        if (rules::ImmediateTriggerLinkSpec(link).rememberObjects().trimmed() ==
            QLatin1String("TriggeredCardLKICopy")) {
            eventCmc = ctx.spell ? ctx.spell->getOfferedEventCmc() : -1;
            // A permanent that entered has no spell mana value: its card is carried below and the mana value comes
            // from its facts when the reflexive chain reads it.
            const bool eventCard =
                ctx.spell && ctx.spell->isOfferedTrigger() && ctx.spell->getOfferedEvent().cardPtr() != nullptr;
            if (eventCmc < 0 && !eventCard) {
                return QStringLiteral("the triggering spell's mana value isn't known; resolve it by hand");
            }
        }

        // TriggerAmount$: the reflexive trigger's own number, read now from this resolve's remembered values
        // (Remembered$Amount, Count$RememberedNumber, /DivideEvenlyDown.N). Its Execute$ chain reads it as
        // `TriggerCount$Amount`.
        int eventAmount = -1;
        const QString triggerAmount = rules::ImmediateTriggerLinkSpec(link).triggerAmount().trimmed();
        if (!triggerAmount.isEmpty() &&
            !effectsupport::amountOf(link, QStringLiteral("TriggerAmount"), ctx, &eventAmount)) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                   QStringLiteral("param:ImmediateTrigger.TriggerAmount"), QStringLiteral("resolve"));
            return QStringLiteral("this reflexive trigger's amount (%1) can't be read; resolve it by hand")
                .arg(triggerAmount);
        }
        // RememberSVarAmount$: the number an SVar holds rides into the reflexive trigger as its RememberedNumber
        // (`Count$TriggerRememberAmount`). It is kept apart from TriggerAmount$: it never fills the event amount the
        // `TriggerCount$Amount` reads. The rules check reads the same expression.
        int rememberedAmount = -1;
        const QString rememberSVar = rules::ImmediateTriggerLinkSpec(link).rememberSVarAmount().trimmed();
        if (!rememberSVar.isEmpty() &&
            !effectsupport::amountOf(link, QStringLiteral("RememberSVarAmount"), ctx, &rememberedAmount)) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                   QStringLiteral("param:ImmediateTrigger.RememberSVarAmount"),
                                   QStringLiteral("resolve"));
            return QStringLiteral("this reflexive trigger's remembered amount (%1) can't be read; resolve it by hand")
                .arg(rememberSVar);
        }

        const QString rememberObjects = rules::ImmediateTriggerLinkSpec(link).rememberObjects().trimmed();
        QList<QPointer<Server_ArrowTarget>> carried;
        QList<int> carriedPlayers;
        QList<QPointer<Server_ArrowTarget>> carriedChosen;
        bool carriesCards = false;
        bool carriesPlayers = false;
        // DR2j: the objects RememberObjects$ names are copied into the offer; it re-checks each card by zone-change
        // count when it is read (CR 400.7). The support check (rules/effects/immediate_trigger.cpp) vets the same
        // forms; keep the two in step.
        const auto refuse = [&](const QString &why) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                   QStringLiteral("param:ImmediateTrigger.RememberObjects"), QStringLiteral("resolve"));
            return why;
        };
        // The Execute$ chain's reads, through the same predicate the rules support check and enter gate use: an
        // unrelated SVar on the face that mentions Remembered does not make this resolve read the carried objects.
        const rules::ImmediateExecuteReads executeReads = rules::immediateExecuteReads(execute, *ctx.svars);
        const auto readsRemembered = [&executeReads]() { return executeReads.carried; };
        // A form with nothing to carry: fine while the chain never reads it, refused when it does.
        bool missing = false;
        QList<int> carriedGroups;
        QString missingWhy;
        for (const QString &raw : rules::splitTrimmed(rememberObjects, QLatin1Char('&'))) {
            // `Remembered.nonLand` and kin: the filter narrows the carried objects, the base form carries them.
            const QString form = raw.section(QLatin1Char('.'), 0, 0);
            QList<Server_Card *> cards;
            QList<int> playerIds;
            if (form == QLatin1String("Remembered") || form == QLatin1String("RememberedCard") ||
                form == QLatin1String("RememberedLKI")) {
                carriesCards = true;
                if (form == QLatin1String("Remembered")) {
                    carriesPlayers = true;
                }
                if (ctx.remembered && ctx.remembered->hasCertainTokens()) {
                    if (raw != QLatin1String("Remembered") || ctx.remembered->produced) {
                        return refuse(QStringLiteral("this reflexive trigger carries tokens made earlier in this "
                                                     "resolve; resolve it by hand"));
                    }
                    carriedGroups = ctx.remembered->pendingTokenGroups; // filled in when the plan runs
                } else if (ctx.remembered && ctx.remembered->produced) {
                    // The cards this resolve remembered, else the source permanent's stored memory (F3-5).
                    cards = ctx.remembered->cards;
                    if (ctx.remembered->playersProduced) {
                        for (const Server_Player *p : ctx.remembered->players) {
                            if (p) {
                                playerIds.append(p->getPlayerId());
                            }
                        }
                    }
                } else if (const Server_Card *holder = ctx.sourcePermanent;
                           holder && holder->isRememberedKnown() && holder->getZone() &&
                           holder->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                    cards = holder->getRememberedCards();
                    playerIds = holder->getRememberedPlayers();
                } else {
                    return refuse(QStringLiteral("this reflexive trigger reads a remembered card from another "
                                                 "resolve; resolve it by hand"));
                }
            } else if (form == QLatin1String("Targeted") || form == QLatin1String("ParentTarget")) {
                carriesCards = true;
                carriesPlayers = true;
                const QList<EffectTarget> named = effectsupport::parentLinkTargets(ctx);
                for (const EffectTarget &target : named) {
                    if (target.card) {
                        cards.append(target.card);
                    } else if (target.player) {
                        playerIds.append(target.player->getPlayerId());
                    }
                }
                if (named.isEmpty()) {
                    missing = true;
                    missingWhy = QStringLiteral("this reflexive trigger reads the target of an earlier link, and "
                                                "there is none; resolve it by hand");
                }
            } else if (form == QLatin1String("TriggeredAttacker") ||
                       form == QLatin1String("TriggeredAttackerLKICopy")) {
                carriesCards = true;
                if (ctx.spell && ctx.spell->isOfferedTrigger()) {
                    if (Server_Card *attacker = ctx.spell->getOfferedEvent().attackerPtr()) {
                        cards.append(attacker);
                    }
                }
                if (cards.isEmpty()) {
                    missing = true;
                    missingWhy = QStringLiteral("the attacker that set this trigger off has moved since (or no "
                                                "longer exists); resolve it by hand");
                }
            } else if (form == QLatin1String("TargetedPlayer") || form == QLatin1String("TriggeredPlayer") ||
                       form == QLatin1String("ChosenPlayer")) {
                carriesPlayers = true;
                if (form == QLatin1String("ChosenPlayer")) {
                    if (ctx.chosenPlayer) {
                        playerIds.append(ctx.chosenPlayer->getPlayerId());
                    }
                } else if (form == QLatin1String("TriggeredPlayer")) {
                    if (ctx.spell && ctx.spell->isOfferedTrigger() && ctx.spell->getOfferedEvent().player >= 0) {
                        playerIds.append(ctx.spell->getOfferedEvent().player);
                    }
                } else {
                    // The parent link's player targets, refused when it targeted only a card (the resolver's rule,
                    // defined_resolver.cpp Kind::TargetedPlayer).
                    const QList<EffectTarget> named = effectsupport::parentLinkTargets(ctx);
                    if (const QString why = effectsupport::targetedPlayerRefusal(named, form); !why.isEmpty()) {
                        return refuse(why + QStringLiteral("; resolve it by hand"));
                    }
                    for (const EffectTarget &target : named) {
                        if (target.player) {
                            playerIds.append(target.player->getPlayerId());
                        }
                    }
                }
                if (playerIds.isEmpty()) {
                    missing = true;
                    missingWhy = QStringLiteral("the player this reflexive trigger reads isn't known here; "
                                                "resolve it by hand");
                }
            } else if (form == QLatin1String("ChosenCard")) {
                carriesCards = true;
                if (ctx.remembered && ctx.remembered->chosenProduced) {
                    cards = ctx.remembered->chosen;
                } else if (ctx.sourcePermanent) {
                    cards = ctx.sourcePermanent->getChosenCards();
                }
                for (Server_Card *card : cards) {
                    if (card) {
                        carriedChosen.append(card);
                    }
                }
            } else if (form == QLatin1String("Sacrificed") || form == QLatin1String("Discarded")) {
                carriesCards = true;
                // The cards an earlier link remembered, else the objects the cost payment recorded (COST-PAID-LKI).
                if (ctx.remembered && ctx.remembered->produced) {
                    cards = ctx.remembered->cards;
                } else if (ctx.spell) {
                    const QList<RememberedObject> &objects = form == QLatin1String("Sacrificed")
                                                                 ? ctx.spell->getPaidSacrificedObjects()
                                                                 : ctx.spell->getPaidDiscardedObjects();
                    if (objects.isEmpty() && readsRemembered()) {
                        return refuse(QStringLiteral("this reflexive trigger reads a %1 card the server did not "
                                                     "record; resolve it by hand")
                                          .arg(form.toLower()));
                    }
                    for (const RememberedObject &object : objects) {
                        // Same object only (CR 400.7): a card that moved again since the cost is not it.
                        Server_Card *card = serverrules::sameObject(ctx.game, object);
                        if (!card) {
                            return refuse(QStringLiteral("the %1 card has moved since it was paid; resolve it by "
                                                         "hand")
                                              .arg(form.toLower()));
                        }
                        cards.append(card);
                    }
                }
            } else if (form == QLatin1String("TriggeredCardLKICopy") && eventCmc < 0) {
                // The event card of the trigger that offered this one (a permanent that entered). The offer
                // re-checks it by zone-change count when the reflexive chain reads it (CR 400.7). A spell-cast
                // trigger records no card: it carries the spell's mana value (eventCmc) instead.
                carriesCards = true;
                if (ctx.spell && ctx.spell->isOfferedTrigger()) {
                    if (Server_Card *card = ctx.spell->getOfferedEvent().cardPtr()) {
                        cards.append(card);
                    }
                }
                if (cards.isEmpty()) {
                    missing = true;
                    missingWhy = QStringLiteral("the card that set this trigger off has moved since; resolve it by "
                                                "hand");
                }
            }
            // `Remembered.nonLand` and kin: keep only the cards the suffix selector matches.
            const QString suffix = raw.section(QLatin1Char('.'), 1);
            if (!suffix.isEmpty() && ctx.library) {
                const rules::ValidSelector selector = rules::ValidSelector::parse(suffix);
                if (selector.isSupported()) {
                    QList<Server_Card *> kept;
                    for (Server_Card *card : cards) {
                        if (!card) {
                            continue;
                        }
                        const bool mine = card->getZone() && card->getZone()->getPlayer() == ctx.caster;
                        if (selector.matches(serverrules::factsOf(*ctx.library, card, mine)) == rules::Match::Yes) {
                            kept.append(card);
                        }
                    }
                    cards = kept;
                }
            }
            for (Server_Card *card : cards) {
                if (card) {
                    carried.append(card);
                }
            }
            for (const int id : playerIds) {
                if (!carriedPlayers.contains(id)) {
                    carriedPlayers.append(id);
                }
            }
        }
        // RememberDiscarded$ True: the cards an earlier Discard link of this resolve remembered ride into the
        // reflexive trigger like `RememberObjects$ Discarded` (the same branch above reads them).
        if (rules::ImmediateTriggerLinkSpec(link).rememberDiscarded().trimmed() == QLatin1String("True")) {
            carriesCards = true;
            if (ctx.remembered && ctx.remembered->produced) {
                for (Server_Card *card : ctx.remembered->cards) {
                    if (card && !carried.contains(card)) {
                        carried.append(card);
                    }
                }
            } else {
                missing = true;
                missingWhy = QStringLiteral("this reflexive trigger reads a discarded card the server did not "
                                            "record; resolve it by hand");
            }
        }
        if (missing) {
            if (readsRemembered()) {
                return refuse(missingWhy);
            }
            if (carried.isEmpty() && carriedPlayers.isEmpty()) {
                carriesCards = false; // nothing to carry, and the chain never reads it
                carriesPlayers = false;
            }
        }
        if (carriesCards || carriesPlayers) {
            // TriggerRemembered$CardManaCost: the cards' total mana value, only when the Execute$ chain reads it.
            const bool readsCmc = executeReads.cmc;
            int total = 0;
            for (const QPointer<Server_ArrowTarget> &target : carried) {
                auto *card = qobject_cast<Server_Card *>(target.data());
                if (!card || !readsCmc) {
                    continue;
                }
                if (!ctx.library) {
                    return QStringLiteral("the mana value of %1 isn't known; resolve it by hand").arg(nameOf(card));
                }
                const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, false, false);
                if (!facts.cmcKnown) {
                    return QStringLiteral("the mana value of %1 isn't known; resolve it by hand").arg(nameOf(card));
                }
                total += facts.cmc;
            }
            if (readsCmc && eventCmc < 0) {
                eventCmc = total; // a spell event already supplied its own (paid) mana value
            }
        }

        Server_CardZone *stack = ctx.caster ? ctx.caster->getZones().value(ZoneNames::STACK) : nullptr;
        if (!stack || !ctx.spell) {
            return QStringLiteral("the caster's stack is unavailable");
        }

        const rules::ScriptAbility execLink = rules::ScriptAbility::parse(ctx.svars->value(execute));
        const QString desc = rules::ImmediateTriggerLinkSpec(execLink).spellDescription().trimmed();
        const QString sourceName = ctx.spell->getName(); // the stack object's own name, not a label
        const QString annotation = effecthandlers::triggerAnnotation(ctx, desc);

        std::optional<rules::CardFacts> sourceFacts;
        if (ctx.sourcePermanent && ctx.library && ctx.sourcePermanent->getZone() &&
            ctx.sourcePermanent->getZone()->getName() == ZoneNames::TABLE) {
            sourceFacts = serverrules::factsOf(*ctx.library, ctx.sourcePermanent,
                                               ctx.sourcePermanent->getZone()->getPlayer() == ctx.caster, false);
        }
        const auto makeEffect = [&](const QList<QPointer<Server_ArrowTarget>> &cards, const QList<int> &playerIds,
                                    const QList<QPointer<Server_ArrowTarget>> &chosen, bool known) {
            auto effect = std::make_shared<ImmediateTriggerEffect>(
                ctx.caster, sourceName, ctx.spell->getProviderId(), ctx.spell->getActiveFace(), ctx.sourcePermanent,
                sourceCountOf(ctx), execute, playersOf(ctx.spell->getOfferedEvent()), eventCmc, eventAmount,
                rememberedAmount, annotation, cards, playerIds, chosen,
                ctx.spell->hasSpawnerEvent() ? ctx.spell->getSpawnerEvent() : ctx.spell->getOfferedEvent(),
                sourceFacts);
            effect->carriedKnown = known;
            effect->requireController = deferredController;
            effect->tokenGroups = carriedGroups;
            out.effects.append(effect);
        };

        if (rules::ImmediateTriggerLinkSpec(link).rememberEach().trimmed() == QLatin1String("True")) {
            // REMEMBER-EACH: one "when you do" trigger per remembered object, each carrying only that object. The
            // remembered amount is not used again to multiply them: TriggerAmount$ is a number the chain reads, not
            // a count of triggers here. Nothing remembered makes no trigger at all.
            for (const QPointer<Server_ArrowTarget> &target : carried) {
                if (target) {
                    makeEffect({target}, {}, {}, true);
                }
            }
            for (const int playerId : carriedPlayers) {
                makeEffect({}, {playerId}, {}, true);
            }
            for (const QPointer<Server_ArrowTarget> &target : carriedChosen) {
                if (target) {
                    makeEffect({}, {}, {target}, true);
                }
            }
            return {};
        }

        // CR 603.12a: the reflexive trigger triggers once for each time its event happened, which TriggerAmount$
        // counts. A chain that reads that number (`TriggerCount$Amount`) gets the one trigger carrying it.
        const int offers = triggerAmount.isEmpty() ? 1 : executeReads.triggerCount ? qMin(1, eventAmount) : eventAmount;
        for (int i = 0; i < offers; ++i) {
            makeEffect(carried, carriedPlayers, carriedChosen, carriesCards || carriesPlayers);
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        if (!p || !p->getZones().value(ZoneNames::STACK)) {
            return QStringLiteral("the player who received the trigger is no longer in the game");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        effectsupport::withdrawOffers(game, {{step.playerId, step.cardId}}, ges);
    }
};

} // namespace

namespace effecthandlers
{
QString triggerAnnotation(const EffectPlanContext &ctx, const QString &desc)
{
    const QString sourceName = ctx.sourceLabelOr(QStringLiteral("a face-down card"));
    return (desc.isEmpty() ? QStringLiteral("Trigger: %1. Resolve it, or move it away to decline.").arg(sourceName)
                           : QStringLiteral("Trigger: %1 — %2").arg(sourceName, desc))
        .left(kMaxAnnotationLength);
}

std::shared_ptr<const EffectHandler> makeImmediateTriggerHandler()
{
    return std::make_shared<ImmediateTriggerHandler>();
}

} // namespace effecthandlers
