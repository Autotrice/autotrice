// ImmediateTrigger: the resolve side. The support side is libcockatrice/rules/effects/immediate_trigger.cpp.
// Evaluates an optional condition against this resolve's remembered cards and, when it holds, puts a reflexive
// trigger token (rules::kImmediateTriggerOffer) on the controller's stack that runs Execute$ on its own.

#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <QPointer>
#include <QRegularExpression>
#include <algorithm>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>
#include <utility>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("ImmediateTrigger");
constexpr int kMaxAnnotationLength = 500;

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
                           QString _executeSvar,
                           TriggerEventRecord _eventPlayers,
                           int _eventCmc,
                           QString _annotation,
                           QList<QPointer<Server_ArrowTarget>> _carried)
        : caster(_caster), name(std::move(_name)), providerId(std::move(_providerId)),
          activeFace(std::move(_activeFace)), sourcePermanent(_sourcePermanent), executeSvar(std::move(_executeSvar)),
          eventPlayers(std::move(_eventPlayers)), eventCmc(_eventCmc), annotation(std::move(_annotation)),
          carried(std::move(_carried))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *stack = caster ? caster->getZones().value(ZoneNames::STACK) : nullptr;
        if (!stack) {
            return;
        }
        Server_Card *offer = caster->createTokenCard(
            stack, {name, providerId}, stack->getCards().size(), 0, annotation, true, ges, false, QString(), QString(),
            AbilityTokenMark{static_cast<Server_Card *>(sourcePermanent.data()), -1, rules::kImmediateTriggerOffer});
        if (!activeFace.isEmpty()) {
            offer->setActiveFace(activeFace);
        }
        offer->setOfferedTriggerSvar(executeSvar);
        // The reflexive trigger sees the same players as the trigger that made it (S2: one field per Triggered* name).
        TriggerEventRecord record = eventPlayers;
        record.cmc = eventCmc;
        offer->setOfferedEvent(record);
        // RememberObjects$ Remembered|RememberedCard: the offer keeps the cards, as they are now, so its chain reads
        // them as `Remembered` after the setting-up chain has cleared its own memory.
        if (carriedKnown) {
            QList<Server_Card *> cards;
            for (const QPointer<Server_ArrowTarget> &target : carried) {
                if (auto *card = qobject_cast<Server_Card *>(target.data())) {
                    cards.append(card);
                }
            }
            offer->setRemembered(cards, {}, true);
        }

        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::TRIGGER_OFFERED);
        notice.set_card_id(offer->getId());
        notice.set_card_name(name.toStdString());
        ges.enqueueGameEvent(notice, caster->getPlayerId());

        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = caster->getPlayerId();
        undoStep.cardId = offer->getId();
        undoSteps.append(undoStep);
    }

private:
    Server_Player *caster;
    QString name;
    QString providerId;
    QString activeFace;
    QPointer<Server_ArrowTarget> sourcePermanent;
    QString executeSvar;
    TriggerEventRecord eventPlayers; ///< only the player fields are kept (see playersOf)
    int eventCmc;
    QString annotation;
    QList<QPointer<Server_ArrowTarget>> carried; ///< the remembered cards the offer carries
public:
    bool carriedKnown = false; ///< RememberObjects$ named remembered cards: the offer carries @ref carried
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
        const QString execute = link.param(QStringLiteral("Execute")).trimmed();
        if (execute.isEmpty() || !ctx.svars || !ctx.svars->contains(execute)) {
            return QStringLiteral("this reflexive trigger's effect (%1) is missing from the card").arg(execute);
        }
        if (link.has(QStringLiteral("ConditionDefined")) || link.has(QStringLiteral("ConditionPresent")) ||
            link.has(QStringLiteral("ConditionCompare"))) {
            // F3-5: an earlier link of this resolve wins; with none, the source permanent's stored cards stand in.
            QList<Server_Card *> remembered;
            if (ctx.remembered && ctx.remembered->produced) {
                remembered = ctx.remembered->cards;
            } else if (const Server_Card *holder = ctx.sourcePermanent;
                       holder && holder->isRememberedKnown() && holder->getZone() &&
                       holder->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                remembered = holder->getRememberedCards();
            } else {
                return QStringLiteral("this reflexive trigger reads a remembered card from another resolve; "
                                      "resolve it by hand");
            }
            const QString present = link.param(QStringLiteral("ConditionPresent")).trimmed();
            const rules::ValidSelector sel = rules::ValidSelector::parse(present);
            if (!sel.isSupported()) {
                return QStringLiteral("this reflexive trigger's condition (%1) is not automated; resolve it by hand")
                    .arg(present);
            }
            int matched = 0;
            for (const Server_Card *card : remembered) {
                if (!card) {
                    continue;
                }
                Server_CardZone *zone = card->getZone();
                auto *zoneOwner = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                const bool mine = zoneOwner == ctx.caster;
                rules::CardFacts facts =
                    serverrules::factsOf(*ctx.library, card, mine, ctx.sourcePermanent && card == ctx.sourcePermanent);
                if (!zone || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
                    facts.ownerKnown = true;
                    facts.youOwn = mine;
                }
                facts.rememberedKnown = true;
                facts.isRemembered = true;
                const rules::Match m = sel.matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 meets this trigger's condition; resolve it by hand")
                        .arg(nameOf(card));
                }
                if (m == rules::Match::Yes) {
                    ++matched;
                }
            }
            const QString cmp = link.param(QStringLiteral("ConditionCompare"), QStringLiteral("GE1")).trimmed();
            bool holds = false;
            if (!compareCount(cmp, matched, holds)) {
                return QStringLiteral("this reflexive trigger's comparison (%1) is not automated; resolve it by hand")
                    .arg(cmp);
            }
            if (!holds) {
                return {}; // condition not met: no reflexive trigger is put on the stack
            }
        }

        int eventCmc = -1;
        if (link.param(QStringLiteral("RememberObjects")).trimmed() == QLatin1String("TriggeredCardLKICopy")) {
            eventCmc = ctx.spell ? ctx.spell->getOfferedEventCmc() : -1;
            if (eventCmc < 0) {
                return QStringLiteral("the triggering spell's mana value isn't known; resolve it by hand");
            }
        }

        const QString rememberObjects = link.param(QStringLiteral("RememberObjects")).trimmed();
        QList<QPointer<Server_ArrowTarget>> carried;
        // DR2j: the remembered cards (Remembered, RememberedCard, RememberedLKI), the parent link's target card
        // (Targeted, ParentTarget) and the attacker that set the trigger off (TriggeredAttacker[LKICopy]) are copied
        // into the offer; it re-checks each by zone-change count when it is read (CR 400.7).
        const bool carriesRemembered = rememberObjects == QLatin1String("Remembered") ||
                                       rememberObjects == QLatin1String("RememberedCard") ||
                                       rememberObjects == QLatin1String("RememberedLKI");
        const bool carriesTargeted =
            rememberObjects == QLatin1String("Targeted") || rememberObjects == QLatin1String("ParentTarget");
        const bool carriesAttacker = rememberObjects == QLatin1String("TriggeredAttacker") ||
                                     rememberObjects == QLatin1String("TriggeredAttackerLKICopy");
        bool carriesCards = carriesRemembered || carriesTargeted || carriesAttacker;
        if (carriesCards) {
            QList<Server_Card *> cards;
            const QString whyNot = carriesTargeted ? QStringLiteral("this reflexive trigger reads the target of an "
                                                                    "earlier link, which isn't a card here; "
                                                                    "resolve it by hand")
                                   : carriesAttacker
                                       ? QStringLiteral("the attacker that set this trigger off has moved since (or no "
                                                        "longer exists); resolve it by hand")
                                       : QStringLiteral("this reflexive trigger reads a remembered card from another "
                                                        "resolve; resolve it by hand");
            if (carriesTargeted) {
                for (const EffectTarget &target : ctx.parentTargets) {
                    if (target.card) {
                        cards.append(target.card);
                    }
                }
            } else if (carriesAttacker) {
                if (ctx.spell && ctx.spell->isOfferedTrigger()) {
                    if (Server_Card *attacker = ctx.spell->getOfferedEvent().attackerPtr()) {
                        cards.append(attacker);
                    }
                }
            } else if (ctx.remembered && ctx.remembered->produced) {
                // The cards this resolve remembered, else the source permanent's stored memory (F3-5).
                cards = ctx.remembered->cards;
            } else if (const Server_Card *holder = ctx.sourcePermanent;
                       holder && holder->isRememberedKnown() && holder->getZone() &&
                       holder->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                cards = holder->getRememberedCards();
            } else {
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                  QStringLiteral("param:ImmediateTrigger.RememberObjects"), QStringLiteral("resolve"));
                return whyNot;
            }
            if (cards.isEmpty() && (carriesTargeted || carriesAttacker)) {
                // Nothing to carry: fine while the chain never reads it (a player target, a trigger the chain ignores).
                const bool reads = std::any_of(ctx.svars->cbegin(), ctx.svars->cend(), [](const QString &text) {
                    return text.contains(QLatin1String("Remembered"));
                });
                if (reads) {
                    gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                      QStringLiteral("param:ImmediateTrigger.RememberObjects"),
                                      QStringLiteral("resolve"));
                    return whyNot;
                }
                carriesCards = false;
            }
            // TriggerRemembered$CardManaCost: the cards' total mana value, only when a chain SVar reads it.
            bool readsCmc = false;
            for (auto it = ctx.svars->cbegin(); it != ctx.svars->cend() && !readsCmc; ++it) {
                readsCmc = it.value().contains(QLatin1String("TriggerRemembered$CardManaCost"));
            }
            int total = 0;
            for (Server_Card *card : cards) {
                if (!card) {
                    continue;
                }
                carried.append(card);
                if (!readsCmc) {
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
            if (readsCmc) {
                eventCmc = total;
            }
        }

        Server_CardZone *stack = ctx.caster ? ctx.caster->getZones().value(ZoneNames::STACK) : nullptr;
        if (!stack || !ctx.spell) {
            return QStringLiteral("the caster's stack is unavailable");
        }

        const rules::ScriptAbility execLink = rules::ScriptAbility::parse(ctx.svars->value(execute));
        const QString desc = execLink.param(QStringLiteral("SpellDescription")).trimmed();
        const QString sourceName = ctx.spell->getName();
        const QString annotation =
            (desc.isEmpty() ? QStringLiteral("Trigger: %1. Resolve it, or move it away to decline.").arg(sourceName)
                            : QStringLiteral("Trigger: %1 — %2").arg(sourceName, desc))
                .left(kMaxAnnotationLength);

        auto effect = std::make_shared<ImmediateTriggerEffect>(
            ctx.caster, sourceName, ctx.spell->getProviderId(), ctx.spell->getActiveFace(), ctx.sourcePermanent,
            execute, playersOf(ctx.spell->getOfferedEvent()), eventCmc, annotation, carried);
        effect->carriedKnown = carriesCards;
        out.effects.append(effect);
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

std::shared_ptr<const EffectHandler> makeImmediateTriggerHandler()
{
    return std::make_shared<ImmediateTriggerHandler>();
}

} // namespace effecthandlers
