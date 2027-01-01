// RemoveCounter (CounterType$ Any, or CounterNum$ All/Any) and MoveCounter: the resolve side. The support side is
// libcockatrice/rules/effects/counter_pick.cpp. The caster picks which kind of counter goes, one counter at a time,
// through a PickMode prompt listing the kinds actually on the card; a kind with only one choice, or a count that
// takes every counter, asks nothing. Only named counters are offered (an old client's plain counter has no kind).
// A source that lacks the counters refuses the whole resolve. Generic over every card: it never reads a card name.
// Undo is the resolver's own CardCounter step, so one undo reverses both ends of a move.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_counter_mill.h"
#include "../effect_support_identity.h"
#include "../effect_support_replacement_gates.h"
#include "../effect_support_utils.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_counter.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "server_response_containers.h"

#include <QMap>
#include <algorithm>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effect_limits.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/link_specs/counter_pick_link_spec.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

namespace effecthandlers
{
QStringList counterTargetZones(const rules::ScriptAbility &link,
                               const QStringList &fallback); // counter_defined_handler.cpp
} // namespace effecthandlers

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("CounterPick");

/// The "put them on or remove them" question both the Move and the Remove arms ask when the card holds enough.
PromptSpec putOrRemovePrompt(int responderId, int count, const QString &kind, const QString &cardName)
{
    return twoOptionPrompt(PromptSpec::PickMode, responderId,
                           QStringLiteral("Put %1 %2 counter(s) on %3 or remove them?").arg(count).arg(kind, cardName),
                           QStringLiteral("add"), QStringLiteral("remove"), QStringLiteral("Put on"),
                           QStringLiteral("Remove"));
}

/// The most permanents a Choices$ pick offers (the same cap as the PutCounter pick).
using rules::kMaxChoices;

/// The named counters on @p card, kind to count (only counts above zero).
QMap<QString, int> namedCounters(const Server_Card *card)
{
    QMap<QString, int> result;
    const QMap<int, QString> types = card->getCounterTypes();
    for (auto it = types.cbegin(); it != types.cend(); ++it) {
        if (const int count = card->getCounter(it.key()); count > 0) {
            result.insert(it.value(), count);
        }
    }
    return result;
}

/// Changes one kind of counter on a permanent by @p delta and records the change for undo.
bool changeCounter(Server_AbstractPlayer *controller,
                   Server_Card *card,
                   const QString &type,
                   int delta,
                   GameEventStorage &ges,
                   QList<ResolveUndoStep> &undoSteps,
                   const QString &zoneName = QString(ZoneNames::TABLE))
{
    Server_CardZone *table = controller->getZones().value(zoneName);
    if (!table || table->getCard(card->getId()) != card) {
        return false;
    }
    if (delta < 0) {
        // A removal has one chokepoint (it also records the undo step, with the zone for a card outside the
        // battlefield).
        effecthandlers::removeCounters(ges, controller, table, card, type, -delta, &undoSteps);
        return true;
    }
    if (zoneName == QLatin1String(ZoneNames::TABLE)) {
        if (auto *putter = qobject_cast<Server_Player *>(controller)) {
            // The plan already ran the counter replacements on @p delta (the amount it shows, remembers and takes off
            // the other permanent), so addCounters must not apply them again.
            effecthandlers::addCounters(ges, putter, table, card, type, delta, &undoSteps, nullptr, false, false, true);
            return true;
        }
    }
    const int counterId = card->counterIdForType(type);
    const int before = card->getCounter(counterId);
    if (zoneName != QLatin1String(ZoneNames::TABLE)) {
        // A card in exile has no coordinates, so no client command: set the counter directly.
        (void)mutators::setCardCounterByType(ges, controller->getPlayerId(), table, card, type,
                                             qMax(0, before + delta));
    } else {
        Command_SetCardCounter cmd;
        cmd.set_zone(zoneName.toStdString());
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type.toStdString());
        cmd.set_counter_value(qMax(0, before + delta));
        ResponseContainer rc(0);
        controller->cmdSetCardCounter(cmd, rc, ges);
    }
    const int change = card->getCounter(counterId) - before;
    if (change != 0) {
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::CardCounter;
        undoStep.playerId = controller->getPlayerId();
        undoStep.cardId = card->getId();
        undoStep.counterId = counterId;
        undoStep.counterType = Server_Card::normalizeCounterType(type);
        undoStep.delta = change;
        if (zoneName != QLatin1String(ZoneNames::TABLE)) {
            undoStep.counterZone = zoneName; // a card outside the battlefield (exile): undo finds it there
        }
        undoSteps.append(undoStep);
    }
    return true;
}

/// Takes counters of the planned kinds off @p from and, for a move, puts them on @p to.
class CounterPickEffect : public PlannedEffect
{
public:
    CounterPickEffect(Server_AbstractPlayer *_fromController,
                      Server_Card *_from,
                      Server_AbstractPlayer *_toController,
                      Server_Card *_to,
                      QMap<QString, int> _kinds,
                      QMap<QString, int> _landing = {},
                      bool _takeAll = false,
                      bool _takeEveryKind = false,
                      QString _fromZone = QString(ZoneNames::TABLE))
        : fromController(_fromController), from(_from), toController(_toController), to(_to), kinds(std::move(_kinds)),
          landing(std::move(_landing)), takeAll(_takeAll), takeEveryKind(_takeEveryKind), fromZone(std::move(_fromZone))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (takeEveryKind) {
            // Every kind there is when the step runs, not only those read while planning (an earlier link may
            // have added a kind).
            // By id, so a counter with no name (a manual colour counter) comes off too.
            Server_CardZone *fromTable = fromController->getZones().value(fromZone);
            if (!fromTable || fromTable->getCard(from->getId()) != from) {
                return;
            }
            const QList<int> ids = from->getCounters().keys();
            for (const int id : ids) {
                effecthandlers::removeCounters(ges, fromController, fromTable, from, id, from->getCounter(id),
                                               &undoSteps);
            }
            return;
        }
        for (auto it = kinds.cbegin(); it != kinds.cend(); ++it) {
            if (takeAll) {
                // P1c: "remove all" counts what is there when the step runs (an earlier link may have added some)
                const int now = from->getCounter(from->counterIdForType(it.key()));
                if (now > 0) {
                    changeCounter(fromController, from, it.key(), -now, ges, undoSteps, fromZone);
                }
                continue;
            }
            if (!changeCounter(fromController, from, it.key(), -it.value(), ges, undoSteps, fromZone)) {
                return;
            }
            if (to) {
                // What lands is what the replacement layer left of the amount taken off (a move can double it).
                changeCounter(toController, to, it.key(), landing.value(it.key(), it.value()), ges, undoSteps);
            }
        }
    }

private:
    Server_AbstractPlayer *fromController;
    Server_Card *from;
    Server_AbstractPlayer *toController;
    Server_Card *to;
    QMap<QString, int> kinds;
    QMap<QString, int> landing; ///< kind to the number put on the receiver (default: the number taken off)
    bool takeAll;               ///< take every counter of each kind that is there when the step runs
    bool takeEveryKind;         ///< take every kind there is when the step runs (CounterType$ All)
    QString fromZone;           ///< the zone `from` is in (the battlefield, or exile for `ChoiceZone$ Exile`)
};

struct Permanent
{
    Server_Card *card = nullptr;
    Server_AbstractPlayer *controller = nullptr;
};

/// E1: RemoveCounter from players (a player counter kind, or every counter with `CounterType$ All`). Each change is
/// the resolver's own Counter undo step.
class PlayerCounterRemoveEffect : public PlannedEffect
{
public:
    PlayerCounterRemoveEffect(QList<Server_Player *> _players, QString _name, QList<int> _amounts)
        : players(std::move(_players)), name(std::move(_name)), amounts(std::move(_amounts))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (int i = 0; i < players.size(); ++i) {
            Server_Player *p = players.at(i);
            if (name.isEmpty()) {
                // CounterType$ All: every counter, each kind as its own undo step. Life, the mana pool, speed,
                // commander tax/damage and the storm tally share the same map but are not counters (CR 119.1, 122.1).
                for (const int id : p->getCounters().keys()) {
                    if (!p->isGameCounter(id)) {
                        continue;
                    }
                    const Server_Counter *counter = p->getCounters().value(id, nullptr);
                    if (counter && counter->getCount() > 0) {
                        take(p, id, -counter->getCount(), ges, undoSteps);
                    }
                }
                continue;
            }
            const int id =
                name == QLatin1String("poison") ? p->getPoisonCounterId() : serverrules::playerCounterIdByName(p, name);
            if (id >= 0) {
                take(p, id, amounts.value(i), ges, undoSteps);
            }
        }
    }

private:
    static void take(Server_Player *p, int id, int amount, GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps)
    {
        const Server_Counter *counter = p->getCounters().value(id, nullptr);
        if (!counter || amount == 0) {
            return;
        }
        const int before = counter->getCount();
        p->changeCounter(id, amount, ges);
        const int change = counter->getCount() - before;
        if (change != 0) {
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::Counter;
            step.playerId = p->getPlayerId();
            step.counterId = id;
            step.delta = change;
            undoSteps.append(step);
            if (Server_Game *game = p->getGame(); game && change < 0) {
                game->notePlayerCountersRemoved(p->getPlayerId(), rules::playerCounterKey(counter->getName()), -change);
            }
        }
    }

    QList<Server_Player *> players;
    QString name; ///< empty: every counter kind
    QList<int> amounts;
};

/// RemoveCounter | UpTo$ True (zero to a fixed number of counters, any kind or one fixed kind).
bool isUpTo(const rules::ScriptAbility &link)
{
    const rules::CounterPickLinkSpec linkSpec{link};
    return link.api == QLatin1String("RemoveCounter") && linkSpec.upTo().trimmed() == QLatin1String("True");
}

/// The forms this family plans itself (the rest of RemoveCounter is the plain counter plan).
bool pickForm(const rules::ScriptAbility &link)
{
    const QString num = rules::CounterPickLinkSpec(link).counterNum().trimmed();
    return rules::removesPlayerCounters(link) || link.api == QLatin1String("MoveCounter") || isUpTo(link) ||
           (link.api == QLatin1String("RemoveCounter") && rules::CounterPickLinkSpec(link).hasChoices()) ||
           link.api == QLatin1String("AddOrRemoveCounter") ||
           rules::CounterPickLinkSpec(link).counterType().trimmed() == QLatin1String("Any") ||
           num == QLatin1String("All") || num == QLatin1String("Any") ||
           (link.api == QLatin1String("RemoveCounter") &&
            (rules::CounterPickLinkSpec(link).rememberRemoved().trimmed() == QLatin1String("True") ||
             rules::CounterPickLinkSpec(link).rememberAmount().trimmed() == QLatin1String("True")));
}

class CounterPickHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("RemoveCounter"), QStringLiteral("MoveCounter"), QStringLiteral("AddOrRemoveCounter")};
    }

    bool multipleTargets() const override
    {
        return true;
    }

    /// L6c: `TgtZone$ Graveyard|Exile` picks the card in that zone.
    QStringList targetZonesFor(const rules::ScriptAbility &link) const override
    {
        return effecthandlers::counterTargetZones(link, targetZones());
    }

    bool handles(const rules::ScriptAbility &) const override
    {
        // The plain removal is planned as NamedCounter steps by the counter plan (planPlainCounter).
        return true;
    }

    /// E1: RemoveCounter from the players its `ValidTgts$` targets; `CounterType$ All` takes every counter.
    QString planPlayerRemoval(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        const rules::CounterPickLinkSpec linkSpec{link};
        const bool named = !linkSpec.hasValidTgts() && linkSpec.hasDefined();
        if (!named && !ctx.targeted) {
            return QStringLiteral("this effect needs a targeted player; remove the counters by hand");
        }
        const rules::TargetSpec spec = rules::TargetSpec::parse(linkSpec.validTgts());
        QList<Server_Player *> who;
        if (named) {
            // `Defined$ Opponent`: every opponent of the caster, resolved when the step runs.
            if (const QString why =
                    definedresolver::resolvePlayers(rules::PlayerSpec::parse(linkSpec.defined().trimmed()), ctx, who);
                !why.isEmpty()) {
                return why;
            }
        }
        for (const EffectTarget &target : named ? QList<EffectTarget>() : ctx.targets) {
            if (!target.player || target.card) {
                return QStringLiteral("this effect needs a targeted player; remove the counters by hand");
            }
            if (spec.players == rules::TargetSpec::OpponentsOnly && target.player == ctx.caster) {
                return QStringLiteral("this effect targets an opponent, not you");
            }
            who.append(target.player);
        }
        if (who.isEmpty()) {
            return {};
        }
        const QString kind = rules::playerCounterName(linkSpec.counterType());
        const bool allKinds = kind.isEmpty();
        const QString number = linkSpec.counterNum().trimmed();
        bool ok = false;
        const int wanted = number.toInt(&ok);
        const bool allOfKind = number.isEmpty() || number == QLatin1String("All");
        QList<int> amounts;
        for (Server_Player *p : who) {
            if (allKinds) {
                amounts.append(-1); // every kind, read when the step runs
                continue;
            }
            const int id =
                kind == QLatin1String("poison") ? p->getPoisonCounterId() : serverrules::playerCounterIdByName(p, kind);
            const Server_Counter *have = id >= 0 ? p->getCounters().value(id, nullptr) : nullptr;
            const int held = have ? have->getCount() : 0;
            amounts.append(-(allOfKind ? held : ok ? qMin(held, wanted) : 0));
        }
        if (std::any_of(amounts.cbegin(), amounts.cend(), [](int amount) { return amount != 0; })) {
            out.effects.append(std::make_shared<PlayerCounterRemoveEffect>(who, allKinds ? QString() : kind, amounts));
        }
        return {};
    }

    /// PLAYER-OR-PERMANENT-REMOVE: `RemoveCounter | CounterType$ Any | CounterNum$ N` aimed at a player (the target
    /// slot also took permanents, which the card path resolves). The caster says how many counters of each player
    /// counter kind the player holds to take, up to N in all (exactly min(N, held) without `UpTo$ True`).
    QString planAnyKindOnPlayer(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        const rules::CounterPickLinkSpec linkSpec{link};
        const rules::TargetSpec spec = rules::TargetSpec::parse(linkSpec.validTgts());
        Server_Player *target = ctx.targets.first().player;
        if (spec.players == rules::TargetSpec::OpponentsOnly && target == ctx.caster) {
            return QStringLiteral("this effect targets an opponent, not you");
        }
        bool ok = false;
        const int count = linkSpec.counterNum().trimmed().toInt(&ok);
        if (!ok || count < 1) {
            return QStringLiteral("this effect has no counter amount the server can read");
        }
        const bool upTo = isUpTo(link);
        QMap<QString, int> held;
        QMap<QString, int> ids;
        for (const char *kind : {"poison", "energy", "experience", "ticket", "radiation"}) {
            const QString name = QString::fromLatin1(kind);
            const int id = name == QLatin1String("poison") ? target->getPoisonCounterId()
                                                           : serverrules::playerCounterIdByName(target, name);
            const Server_Counter *have = id >= 0 ? target->getCounters().value(id, nullptr) : nullptr;
            if (have && have->getCount() > 0) {
                held.insert(name, have->getCount());
            }
        }
        int total = 0;
        for (const int n : held) {
            total += n;
        }
        if (total == 0) {
            return {}; // no counters to take
        }
        const int most = qMin(total, count);
        QMap<QString, int> taking;
        if (!upTo && most == total) {
            taking = held; // every counter goes: nothing to choose
        } else if (!upTo && held.size() == 1) {
            taking.insert(held.firstKey(), most);
        } else {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickAmounts;
            prompt.responderId = ctx.caster->getPlayerId();
            prompt.min = upTo ? 0 : most;
            prompt.max = most;
            prompt.text = QStringLiteral("Choose how many counters to remove from the player");
            for (auto it = held.cbegin(); it != held.cend(); ++it) {
                PromptOption option;
                option.key = it.key();
                option.label = it.key();
                option.max = qMin(it.value(), count);
                option.suggested = 0;
                prompt.options.append(option);
            }
            QStringList amounts;
            if (!ctx.ask || !ctx.ask(prompt, amounts)) {
                return {}; // asked: the resolver reports the question
            }
            int left = most; // never more than the cap, whatever the answers add up to
            for (int i = 0; i < prompt.options.size() && i < amounts.size(); ++i) {
                const int n = qMin(qMin(amounts[i].toInt(), prompt.options[i].max), left);
                if (n > 0) {
                    taking.insert(prompt.options[i].key, n);
                    left -= n;
                }
            }
        }
        for (auto it = taking.cbegin(); it != taking.cend(); ++it) {
            out.effects.append(std::make_shared<PlayerCounterRemoveEffect>(QList<Server_Player *>{target}, it.key(),
                                                                           QList<int>{-it.value()}));
        }
        return {};
    }

    /// CHOICES-PICK: `RemoveCounter | Choices$ <valid>` picks battlefield permanents and takes `CounterNum$`
    /// counters off each. With `CounterType$ Any` the kinds come from what each picked permanent holds: the kind is
    /// picked when there is more than one, and with `CounterNum$ Any` the amount is picked per permanent and kind.
    /// `ChoiceAmount$` caps the pick, `MinChoiceAmount$ 0` / `ChoiceOptional$ True` allow an empty one, and
    /// `RememberAmount$` / `RememberRemoved$` remember the total taken.
    QString planChoicesRemoval(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        const rules::CounterPickLinkSpec linkSpec{link};
        const QString valid = linkSpec.choices();
        const rules::ValidSelector selector = rules::ValidSelector::parse(valid);
        if (!ctx.library || !selector.unsupported.isEmpty()) {
            return QStringLiteral("Choices$ %1 is not resolved by the server yet").arg(valid);
        }
        // CHOICE-ZONE-EXILE: `ChoiceZone$ Exile` picks among the exiled cards (a fixed kind and a fixed number).
        const QString choiceZone = linkSpec.choiceZone(QStringLiteral("Battlefield")).trimmed();
        const bool inExile = choiceZone == QLatin1String("Exile");
        if (choiceZone != QLatin1String("Battlefield") && !inExile) {
            return QStringLiteral("counters are only picked on the battlefield or in exile; do it by hand");
        }
        const QString poolZone = inExile ? QString(ZoneNames::EXILE) : QString(ZoneNames::TABLE);
        const QString type = linkSpec.counterType().trimmed();
        const QString kind = Server_Card::normalizeCounterType(type);
        if (kind.isEmpty() || type == QLatin1String("All") || type == QLatin1String("EachNotOn")) {
            return QStringLiteral("this removal needs one kind of counter; do it by hand");
        }
        const bool anyKind = type == QLatin1String("Any");
        if (inExile && (anyKind || linkSpec.counterNum().trimmed() == QLatin1String("Any"))) {
            return QStringLiteral("counters in exile are only taken in a fixed kind and number; do it by hand");
        }
        const bool rememberAmount = linkSpec.rememberAmount().trimmed() == QLatin1String("True") ||
                                    linkSpec.rememberRemoved().trimmed() == QLatin1String("True");
        const auto markProduced = [&](int taken = 0) {
            if (!rememberAmount || !ctx.remembered) {
                return;
            }
            ctx.remembered->produced = true;
            if (taken > 0) {
                ctx.remembered->amount = ctx.remembered->amount.value_or(0) + taken;
            } else if (!ctx.remembered->amount) {
                ctx.remembered->amount = 0;
            }
        };
        const QString num = linkSpec.counterNum().trimmed();
        const std::optional<int> fixedCount =
            num == QLatin1String("Any")
                ? std::nullopt
                : effectsupport::readCount(link, QStringLiteral("CounterNum"), ctx, QStringLiteral("1"));
        if (fixedCount == 0) {
            markProduced(); // nobody is asked which permanents give no counters
            return {};
        }
        PromptSpec pick;
        pick.kind = PromptSpec::PickCards;
        pick.responderId = ctx.caster->getPlayerId();
        pick.text = anyKind ? QStringLiteral("Choose permanents to remove counters from")
                            : QStringLiteral("Choose permanents to remove %1 counters from").arg(kind);
        QMap<QString, Permanent> byKey;
        for (Server_Player *p : ctx.players) {
            Server_CardZone *table = p->getZones().value(poolZone);
            for (Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
                if (!serverrules::exists(permanent)) {
                    continue;
                }
                if (!inExile && ctx.leaving(permanent)) {
                    continue;
                }
                if (anyKind ? namedCounters(permanent).isEmpty()
                            : permanent->getCounter(permanent->counterIdForType(kind)) <= 0) {
                    continue; // nothing to take
                }
                rules::CardFacts facts = serverrules::factsOf(
                    *ctx.library, permanent, p == ctx.caster, ctx.sourcePermanent && permanent == ctx.sourcePermanent,
                    ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == permanent);
                if (inExile) {
                    facts.offBattlefield = true; // `Permanent` must not match an exiled card
                    facts.ownerKnown = true;     // an exile zone holds its owner's cards
                }
                // `OwnedBy TriggeredTarget`: the player a DamageDone trigger's damage went to.
                if (ctx.spell && ctx.spell->isOfferedTrigger()) {
                    const auto &event = ctx.spell->getOfferedEvent();
                    if (event.damagedPlayer >= 0) {
                        facts.triggeredTargetKnown = true;
                        facts.controlledByTriggeredTarget = p->getPlayerId() == event.damagedPlayer;
                        facts.ownedBy.triggeredTarget = event.damagedPlayer;
                    }
                }
                const rules::Match m = selector.matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                        .arg(nameOf(permanent), valid);
                }
                if (m != rules::Match::Yes) {
                    continue;
                }
                PromptOption o;
                o.key = QStringLiteral("c%1:%2").arg(p->getPlayerId()).arg(permanent->getId());
                o.label = nameOf(permanent);
                o.playerId = p->getPlayerId();
                o.zoneName = poolZone;
                o.cardId = permanent->getId();
                pick.options.append(o);
                byKey.insert(o.key, {permanent, p});
            }
        }
        if (pick.options.size() > kMaxChoices) {
            return QStringLiteral("too many permanents to choose from; do it by hand");
        }
        // ChoiceOptional$ with no ChoiceAmount$ is "any number" (Forge sets max to every card in the pool).
        int most = linkSpec.choiceOptional().trimmed() == QLatin1String("True") ? int(pick.options.size()) : 1;
        if (linkSpec.hasChoiceAmount() &&
            !effectsupport::amountOf(link, QStringLiteral("ChoiceAmount"), ctx, &most, QStringLiteral("1"))) {
            return QStringLiteral("this effect has no pick amount the server can read");
        }
        most = qMin(most, int(pick.options.size()));
        int least = 1;
        if (linkSpec.choiceOptional().trimmed() == QLatin1String("True") ||
            linkSpec.minChoiceAmount().trimmed() == QLatin1String("0")) {
            least = 0;
        }
        least = qMin(least, most);
        pick.min = least;
        pick.max = most;
        QList<Permanent> picked;
        if (most > 0) {
            if (pick.options.size() == 1 && least == 1 && most == 1) {
                picked.append(byKey.value(pick.options.first().key));
            } else {
                QStringList keys;
                if (!ctx.ask || !ctx.ask(pick, keys)) {
                    return {}; // asked: the resolver reports the question
                }
                for (const QString &key : keys) {
                    const Permanent subject = byKey.value(key);
                    const bool seen = std::any_of(picked.cbegin(), picked.cend(),
                                                  [&](const Permanent &s) { return s.card == subject.card; });
                    if (subject.card && !seen) {
                        picked.append(subject);
                    }
                }
            }
        }
        if (picked.isEmpty()) {
            markProduced();
            return {};
        }
        if (!fixedCount && num != QLatin1String("Any")) {
            return QStringLiteral("this effect has no counter amount the server can read");
        }
        if (anyKind && num != QLatin1String("Any")) {
            // Any kind, a fixed or computed number: pick the kind on each picked permanent (nothing to ask when it
            // holds only one) and take up to that number of it.
            const int count = *fixedCount;
            int total = 0;
            for (const Permanent &subject : picked) {
                const QMap<QString, int> has = namedCounters(subject.card);
                if (has.isEmpty()) {
                    continue; // nothing left to take
                }
                QString takeKind;
                if (has.size() == 1) {
                    takeKind = has.firstKey();
                } else {
                    PromptSpec which;
                    which.kind = PromptSpec::PickMode;
                    which.min = 1;
                    which.max = 1;
                    which.text = QStringLiteral("Choose a kind of counter to remove from %1").arg(nameOf(subject.card));
                    for (auto it = has.cbegin(); it != has.cend(); ++it) {
                        PromptOption option;
                        option.key = it.key();
                        option.label = QStringLiteral("%1 (%2)").arg(it.key()).arg(it.value());
                        which.options.append(option);
                    }
                    QStringList keys;
                    if (!ctx.ask || !ctx.ask(which, keys)) {
                        return {}; // asked: the resolver reports the question
                    }
                    takeKind = keys.value(0);
                    if (!has.contains(takeKind)) {
                        return QStringLiteral("the answer no longer fits the counters on %1; do it by hand")
                            .arg(nameOf(subject.card));
                    }
                }
                const int take = qMin(count, has.value(takeKind));
                if (take <= 0) {
                    continue;
                }
                out.effects.append(std::make_shared<CounterPickEffect>(subject.controller, subject.card, nullptr,
                                                                       nullptr, QMap<QString, int>{{takeKind, take}}));
                total += take;
            }
            markProduced(total);
            return {};
        }
        if (anyKind) {
            // CounterNum$ Any: one amount row per picked permanent and kind it holds.
            PromptSpec howMany;
            howMany.kind = PromptSpec::PickAmounts;
            howMany.min = 0;
            howMany.text = QStringLiteral("Choose how many counters to remove from each permanent");
            struct Row
            {
                int picked = 0;
                QString kind;
                int have = 0;
            };
            QList<Row> rows;
            int totalMax = 0;
            for (int i = 0; i < picked.size(); ++i) {
                const QMap<QString, int> has = namedCounters(picked.at(i).card);
                for (auto it = has.cbegin(); it != has.cend(); ++it) {
                    PromptOption option;
                    option.key = QStringLiteral("c%1:%2:%3")
                                     .arg(picked.at(i).controller->getPlayerId())
                                     .arg(picked.at(i).card->getId())
                                     .arg(it.key());
                    option.label = QStringLiteral("%1 - %2").arg(nameOf(picked.at(i).card), it.key());
                    option.playerId = picked.at(i).controller->getPlayerId();
                    option.zoneName = ZoneNames::TABLE;
                    option.cardId = picked.at(i).card->getId();
                    option.max = it.value();
                    totalMax += option.max;
                    howMany.options.append(option);
                    rows.append({i, it.key(), it.value()});
                }
            }
            howMany.max = totalMax;
            QStringList answers;
            if (!ctx.ask || !ctx.ask(howMany, answers)) {
                return {}; // asked: the resolver reports the question
            }
            if (answers.size() != rows.size()) {
                return QStringLiteral("the answer no longer fits the permanents to take counters from; do it by hand");
            }
            QList<QMap<QString, int>> perPicked(picked.size());
            int total = 0;
            for (int i = 0; i < rows.size(); ++i) {
                const int take = qBound(0, answers.at(i).toInt(), rows.at(i).have);
                if (take <= 0) {
                    continue;
                }
                perPicked[rows.at(i).picked][rows.at(i).kind] += take;
                total += take;
            }
            for (int i = 0; i < picked.size(); ++i) {
                if (perPicked.at(i).isEmpty()) {
                    continue;
                }
                out.effects.append(std::make_shared<CounterPickEffect>(picked.at(i).controller, picked.at(i).card,
                                                                       nullptr, nullptr, perPicked.at(i)));
            }
            markProduced(total);
            return {};
        }
        QList<int> amounts;
        if (num == QLatin1String("Any")) {
            // How many counters of the kind come off each picked permanent: one amount per permanent.
            PromptSpec howMany;
            howMany.kind = PromptSpec::PickAmounts;
            howMany.min = 0;
            howMany.text = QStringLiteral("Choose how many %1 counters to remove from each permanent").arg(kind);
            int totalMax = 0;
            for (const Permanent &subject : picked) {
                PromptOption o;
                o.key = QStringLiteral("c%1:%2").arg(subject.controller->getPlayerId()).arg(subject.card->getId());
                o.label = nameOf(subject.card);
                o.playerId = subject.controller->getPlayerId();
                o.zoneName = ZoneNames::TABLE;
                o.cardId = subject.card->getId();
                o.max = subject.card->getCounter(subject.card->counterIdForType(kind));
                totalMax += o.max;
                howMany.options.append(o);
            }
            howMany.max = totalMax;
            QStringList answers;
            if (!ctx.ask || !ctx.ask(howMany, answers)) {
                return {}; // asked: the resolver reports the question
            }
            if (answers.size() != picked.size()) {
                return QStringLiteral("the answer no longer fits the permanents to take counters from; do it by hand");
            }
            for (const QString &answer : answers) {
                amounts.append(answer.toInt());
            }
        } else {
            for (int i = 0; i < picked.size(); ++i) {
                amounts.append(*fixedCount);
            }
        }
        int total = 0;
        for (int i = 0; i < picked.size(); ++i) {
            const Permanent &subject = picked.at(i);
            const int have = subject.card->getCounter(subject.card->counterIdForType(kind));
            const int take = qBound(0, amounts.value(i), have);
            if (take <= 0) {
                continue;
            }
            out.effects.append(std::make_shared<CounterPickEffect>(subject.controller, subject.card, nullptr, nullptr,
                                                                   QMap<QString, int>{{kind, take}},
                                                                   QMap<QString, int>{}, false, false, poolZone));
            total += take;
        }
        markProduced(total);
        return {};
    }

    /// CULTIST-REMOVE-ALL: every counter off the one chosen opponent (the card target takes the permanent path); the
    /// total is remembered. With no target chosen nothing happens and 0 is remembered.
    QString planAllFromOpponent(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        const rules::CounterPickLinkSpec linkSpec{link};
        if (ctx.remembered) {
            ctx.remembered->produced = true;
            ctx.remembered->amount = 0;
        }
        Server_Player *target = ctx.targets.first().player;
        const rules::TargetSpec spec = rules::TargetSpec::parse(linkSpec.validTgts());
        if (spec.players == rules::TargetSpec::OpponentsOnly && target == ctx.caster) {
            return QStringLiteral("this effect targets an opponent, not you");
        }
        int total = 0;
        for (const int id : target->getCounters().keys()) {
            const Server_Counter *counter = target->getCounters().value(id, nullptr);
            if (target->isGameCounter(id) && counter && counter->getCount() > 0) {
                total += counter->getCount();
            }
        }
        if (total > 0) {
            out.effects.append(
                std::make_shared<PlayerCounterRemoveEffect>(QList<Server_Player *>{target}, QString(), QList<int>{-1}));
            if (ctx.remembered) {
                ctx.remembered->amount = total;
            }
        }
        return {};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (effecthandlers::plainCounterForm(link)) {
            return effecthandlers::planPlainCounter(link, ctx, out);
        }
        if (rules::removesAllFromPermanentOrOpponent(link)) {
            if (!ctx.targeted || ctx.targets.isEmpty()) {
                if (ctx.remembered) {
                    ctx.remembered->produced = true;
                    ctx.remembered->amount = 0; // up to one target, none chosen: nothing removed
                }
                return {};
            }
            if (ctx.targets.size() == 1 && ctx.targets.first().player && !ctx.targets.first().card) {
                return planAllFromOpponent(link, ctx, out);
            }
        }
        if (rules::removesPlayerCounters(link)) {
            return planPlayerRemoval(link, ctx, out);
        }
        if (ctx.library) {
            if (const QString reason = effectsupport::stunRemovalRefusal(ctx.game, *ctx.library, ctx.players, link);
                !reason.isEmpty()) {
                return reason;
            }
        }
        if (link.api == QLatin1String("RemoveCounter") && rules::CounterPickLinkSpec(link).hasChoices()) {
            return planChoicesRemoval(link, ctx, out);
        }
        if (link.api == QLatin1String("RemoveCounter") && ctx.targeted && ctx.targets.size() == 1 &&
            ctx.targets.first().player && !ctx.targets.first().card &&
            rules::CounterPickLinkSpec(link).counterType().trimmed() == QLatin1String("Any")) {
            return planAnyKindOnPlayer(link, ctx, out);
        }
        const bool move = link.api == QLatin1String("MoveCounter");
        const QString num = rules::CounterPickLinkSpec(link).counterNum().trimmed();
        const bool upTo = isUpTo(link);
        const bool anyNum = num == QLatin1String("Any");
        const bool allNum = num == QLatin1String("All");
        const bool nonZero = move && rules::CounterPickLinkSpec(link).nonZero().trimmed() == QLatin1String("True");
        // RememberPut$ / RememberAmount$ on a move, RememberRemoved$ on a removal: the count taken off is remembered
        // (Remembered$Amount).
        const bool rememberPut =
            move ? (rules::CounterPickLinkSpec(link).rememberPut().trimmed() == QLatin1String("True") ||
                    rules::CounterPickLinkSpec(link).rememberAmount().trimmed() == QLatin1String("True"))
                 : (rules::CounterPickLinkSpec(link).rememberRemoved().trimmed() == QLatin1String("True") ||
                    rules::CounterPickLinkSpec(link).rememberAmount().trimmed() == QLatin1String("True"));
        if (upTo && (anyNum || allNum || rememberPut ||
                     rules::CounterPickLinkSpec(link).targetMax(QStringLiteral("1")).trimmed() != QLatin1String("1"))) {
            return QStringLiteral("this \"up to\" removal takes a fixed number from one permanent; do it by hand");
        }
        int count = 0;
        if (!anyNum && !allNum) {
            const auto read = effectsupport::readCount(link, QStringLiteral("CounterNum"), ctx, QStringLiteral("1"));
            if (!read) {
                return QStringLiteral("this effect has no counter amount the server can read");
            }
            if (*read == 0) {
                const bool rememberCards =
                    rules::CounterPickLinkSpec(link).rememberRemovedCards().trimmed() == QLatin1String("True");
                if (ctx.remembered && (rememberPut || rememberCards)) {
                    ctx.remembered->produced = true;
                    if (rememberPut) {
                        ctx.remembered->amount = 0;
                    }
                }
                return {};
            }
            count = *read;
        }
        // The effect's own permanent, and the target.
        Permanent self;
        if (ctx.sourcePermanent && ctx.sourcePermanent->getZone() &&
            ctx.sourcePermanent->getZone()->getName() == ZoneNames::TABLE) {
            self.card = ctx.sourcePermanent;
            self.controller = ctx.sourcePermanent->getZone()->getPlayer();
        }
        // CR 400.7 / 608.2b: an offered ability whose source has left or is a new object is not that permanent any
        // more. The part that moves counters from or to it does nothing; the ability still resolves.
        const bool sourceGoneForSelf =
            ctx.spell && ctx.spell->isOfferedTrigger() &&
            effectsupport::offeredSourceState(ctx.spell) != effectsupport::ObjectState::Unknown && !self.card;
        Permanent target;
        Permanent secondTarget;
        // CR 608.2b: a move that needs two targets (Combine Guildmage) whose first target has vanished from the
        // arrow list does nothing; it must not fall back to moving a counter from the one remaining target.
        if (move && ctx.targeted && ctx.targets.size() < 2 &&
            rules::CounterPickLinkSpec(link).targetMin(QStringLiteral("1")).trimmed().toInt() >= 2) {
            return {};
        }
        if (ctx.targeted && ctx.targets.size() > 1) {
            // Two targets (TargetMin$ 2): the first permanent gives, the second gets.
            if (!move || ctx.targets.size() != 2 || rules::CounterPickLinkSpec(link).hasSource() ||
                rules::CounterPickLinkSpec(link).hasDefined() || ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("this effect has more targets than the server can use; do it by hand");
            }
            for (const EffectTarget &t : ctx.targets) {
                if (!t.card || !t.controller) {
                    return QStringLiteral("this move needs two permanents on the battlefield as its targets");
                }
            }
            target = {ctx.targets[0].card, ctx.targets[0].controller};
            secondTarget = {ctx.targets[1].card, ctx.targets[1].controller};
        } else if (ctx.targeted) {
            if (!ctx.targetCard || !ctx.targetController || ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("this effect needs a permanent as its target");
            }
            target = {ctx.targetCard, ctx.targetController};
        }
        if (move && rules::CounterPickLinkSpec(link).hasValidDefined()) {
            // Source$ Self, one fixed kind, CounterNum$ Any: the player splits the counters over the named permanents.
            if (!self.card || ctx.targeted) {
                if (sourceGoneForSelf && !ctx.targeted) {
                    return {};
                }
                return QStringLiteral("this move needs its own permanent on the battlefield; do it by hand");
            }
            if (ctx.leaving(self.card)) {
                return QStringLiteral("%1 is leaving the battlefield; move its counters by hand")
                    .arg(nameOf(self.card));
            }
            const QString kind =
                Server_Card::normalizeCounterType(rules::CounterPickLinkSpec(link).counterType().trimmed());
            const int have = self.card->getCounter(self.card->counterIdForType(kind));
            if (have <= 0) {
                return {}; // nothing to move
            }
            QList<EffectTarget> subjects;
            if (const QString why = definedresolver::resolveCards(
                    rules::DefinedSpec::parse(QStringLiteral("Valid ") +
                                              rules::CounterPickLinkSpec(link).validDefined().trimmed()),
                    ctx, ZoneNames::TABLE, subjects);
                !why.isEmpty()) {
                return why;
            }
            QList<EffectTarget> receivers;
            QList<EffectTarget> live;
            effectsupport::liveSubjects(ctx, subjects, effectsupport::LeavingPolicy::Skip, QString(), live);
            for (const EffectTarget &t : live) {
                if (t.card && t.controller && t.card != self.card && t.card->counterIdForType(kind) >= 0) {
                    receivers.append(t);
                }
            }
            if (receivers.isEmpty()) {
                return {};
            }
            PromptSpec spec;
            spec.kind = PromptSpec::PickAmounts;
            spec.min = 0;
            spec.max = have;
            spec.text = QStringLiteral("Choose how many %1 counters to move from %2 onto each permanent")
                            .arg(kind, nameOf(self.card));
            for (const EffectTarget &t : receivers) {
                PromptOption option;
                option.key = QStringLiteral("c%1:%2").arg(t.controller->getPlayerId()).arg(t.card->getId());
                option.label = nameOf(t.card);
                option.playerId = t.controller->getPlayerId();
                option.zoneName = ZoneNames::TABLE;
                option.cardId = t.card->getId();
                option.max = have;
                option.suggested = 0;
                spec.options.append(option);
            }
            QStringList amounts;
            if (!ctx.ask || !ctx.ask(spec, amounts)) {
                return {}; // asked: the resolver reports the question
            }
            // PickAmounts answers one amount per option, in option order (receivers[i] is options[i]); the prompt
            // already holds each to [0, have] and their sum to [0, have]. A reply of another shape is not trusted.
            if (amounts.size() != receivers.size()) {
                return QStringLiteral("the answer no longer fits the permanents to move counters onto; do it by hand");
            }
            QList<std::shared_ptr<CounterPickEffect>> splitEffects; // appended only once every receiver passed
            int remaining = have; // never take more than the permanent holds, whatever the answers add up to
            for (int i = 0; i < receivers.size(); ++i) {
                const int n = qMin(amounts[i].toInt(), remaining);
                if (n <= 0) {
                    continue;
                }
                const EffectTarget &t = receivers[i];
                if (ctx.library) {
                    if (const Server_Card *replacer =
                            effectsupport::counterBlocker(*ctx.library, ctx.players,
                                                          effectsupport::CounterPlacement::onCard(
                                                              t.card, qobject_cast<const Server_Player *>(t.controller),
                                                              kind, ctx.caster, ctx.spell))) {
                        return QStringLiteral("%1 changes how counters are put on %2; move them by hand")
                            .arg(nameOf(replacer), nameOf(t.card));
                    }
                }
                const int lands =
                    ctx.library ? effectsupport::replacedCounterCount(*ctx.library, ctx.players, t.card,
                                                                      qobject_cast<const Server_Player *>(t.controller),
                                                                      kind, n, ctx.caster)
                                : n;
                if (lands <= 0) {
                    continue;
                }
                remaining -= n;
                out.effects.append(std::make_shared<CounterPickEffect>(self.controller, self.card, t.controller, t.card,
                                                                       QMap<QString, int>{{kind, n}},
                                                                       QMap<QString, int>{{kind, lands}}));
            }
            return {};
        }
        if (move && !ctx.targeted && rules::CounterPickLinkSpec(link).hasValidSource()) {
            // ValidSource$ <selector> + Defined$ Self, one fixed kind, CounterNum$ All: every matching permanent
            // gives all its counters of the kind to the effect's own permanent, with no prompt (the support check
            // reads the same form).
            const QString kind =
                Server_Card::normalizeCounterType(rules::CounterPickLinkSpec(link).counterType().trimmed());
            if (rules::CounterPickLinkSpec(link).defined().trimmed() != QLatin1String("Self") ||
                rules::CounterPickLinkSpec(link).counterNum().trimmed() != QLatin1String("All") || kind.isEmpty() ||
                kind == QLatin1String("Any") || kind == QLatin1String("All") || kind == QLatin1String("EachNotOn")) {
                return QStringLiteral("this counter move is not resolved by the server yet");
            }
            if (!self.card) {
                if (sourceGoneForSelf) {
                    return {};
                }
                return QStringLiteral("this move needs its own permanent on the battlefield; do it by hand");
            }
            if (ctx.leaving(self.card)) {
                return QStringLiteral("%1 is leaving the battlefield; move its counters by hand")
                    .arg(nameOf(self.card));
            }
            if (self.card->counterIdForType(kind) < 0) {
                return QStringLiteral("%1 can't hold another kind of counter (%2); do it by hand")
                    .arg(nameOf(self.card), kind);
            }
            QList<EffectTarget> subjects;
            if (const QString why = definedresolver::resolveCards(
                    rules::DefinedSpec::parse(QStringLiteral("Valid ") +
                                              rules::CounterPickLinkSpec(link).validSource().trimmed()),
                    ctx, ZoneNames::TABLE, subjects);
                !why.isEmpty()) {
                return why;
            }
            // Every giver's counters are put on at once, so "plus one" effects and counter triggers see one total.
            QList<QPair<EffectTarget, int>> givers;
            int total = 0;
            QList<EffectTarget> live;
            effectsupport::liveSubjects(ctx, subjects, effectsupport::LeavingPolicy::Skip, QString(), live);
            for (const EffectTarget &t : live) {
                if (!t.card || !t.controller || t.card == self.card) {
                    continue;
                }
                const int have = t.card->getCounter(t.card->counterIdForType(kind));
                if (have > 0) {
                    givers.append({t, have});
                    total += have;
                }
            }
            if (total > 0) {
                int lands = total;
                if (ctx.library) {
                    if (const Server_Card *replacer = effectsupport::counterBlocker(
                            *ctx.library, ctx.players,
                            effectsupport::CounterPlacement::onCard(
                                self.card, qobject_cast<const Server_Player *>(self.controller), kind, ctx.caster,
                                ctx.spell))) {
                        return QStringLiteral("%1 changes how counters are put on %2; move them by hand")
                            .arg(nameOf(replacer), nameOf(self.card));
                    }
                    lands = effectsupport::replacedCounterCount(*ctx.library, ctx.players, self.card,
                                                                qobject_cast<const Server_Player *>(self.controller),
                                                                kind, total, ctx.caster);
                    if (lands <= 0) {
                        return {};
                    }
                }
                for (int i = 0; i < givers.size(); ++i) {
                    const EffectTarget &giver = givers.at(i).first;
                    const bool last = i + 1 == givers.size();
                    out.effects.append(std::make_shared<CounterPickEffect>(
                        giver.controller, giver.card, last ? self.controller : nullptr, last ? self.card : nullptr,
                        QMap<QString, int>{{kind, givers.at(i).second}}, QMap<QString, int>{{kind, lands}}));
                }
            }
            return {};
        }
        Permanent from;
        Permanent to;
        if (move) {
            const QString sourceForm = rules::CounterPickLinkSpec(link).source().trimmed();
            const bool sourceSelf = sourceForm == QLatin1String("Self");
            const QString defined = rules::CounterPickLinkSpec(link).defined().trimmed();
            if (secondTarget.card) {
                from = target;
                to = secondTarget;
                if (rules::CounterPickLinkSpec(link).targetsWithSameController().trimmed() == QLatin1String("True") &&
                    from.controller != to.controller) {
                    return {}; // the targets no longer share a controller: the second is illegal, nothing moves
                }
            } else if (sourceForm == QLatin1String("ParentTarget")) {
                // The earlier link's target gives, this link's target gets.
                if (!target.card || !ctx.parentTargetCard || !ctx.parentTargetController) {
                    return QStringLiteral("this move needs the permanent an earlier link targeted and a target of its "
                                          "own; do it by hand");
                }
                if (ctx.parentTargetCard->getZone() != ctx.parentTargetController->getZones().value(ZoneNames::TABLE)) {
                    return {}; // it left the battlefield: nothing moves
                }
                from = {ctx.parentTargetCard, ctx.parentTargetController};
                to = target;
            } else if (!target.card && sourceSelf && !defined.isEmpty() && defined != QLatin1String("Self")) {
                if (!self.card) {
                    if (sourceGoneForSelf) {
                        return {};
                    }
                    return QStringLiteral("this move needs its own permanent on the battlefield; do it by hand");
                }
                QList<EffectTarget> subjects;
                if (const QString why = definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx,
                                                                      ZoneNames::TABLE, subjects);
                    !why.isEmpty()) {
                    return why;
                }
                if (subjects.size() != 1) {
                    return QStringLiteral("this move puts counters onto one permanent; do it by hand");
                }
                from = self;
                to = {subjects.first().card, subjects.first().controller};
            } else if (!target.card && sourceSelf && !self.card) {
                return {}; // the source has left the battlefield: nothing to move from it (CR 608.2b)
            } else if (!target.card || !self.card) {
                return QStringLiteral(
                    "this move needs its own permanent on the battlefield and one target; do it by hand");
            } else {
                from = sourceSelf ? self : target;
                to = sourceSelf ? target : self;
            }
            if (from.card == to.card) {
                return {}; // the same object at both ends: nothing is removed or added
            }
        } else {
            const QString defined = rules::CounterPickLinkSpec(link).defined().trimmed();
            if (!target.card && !defined.isEmpty() && defined != QLatin1String("Self")) {
                // A card the script names (Targeted, Enchanted, Remembered, ...): one permanent only.
                QList<EffectTarget> subjects;
                if (const QString why = definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx,
                                                                      ZoneNames::TABLE, subjects);
                    !why.isEmpty()) {
                    return why;
                }
                if (subjects.size() != 1) {
                    return QStringLiteral("this effect takes counters from one permanent; do it by hand");
                }
                target = {subjects.first().card, subjects.first().controller};
                self = {};
            }
            if (link.api == QLatin1String("AddOrRemoveCounter") && !target.card &&
                rules::CounterPickLinkSpec(link).hasValidTgts()) {
                return {}; // TargetMin$ 0 chosen with no targets: nothing happens (do not fall back to self)
            }
            from = target.card ? target : self;
            if (!from.card) {
                if (sourceGoneForSelf && (defined.isEmpty() || defined == QLatin1String("Self"))) {
                    return {};
                }
                return QStringLiteral("the permanent to take counters from is not on the battlefield; do it by hand");
            }
        }
        for (const Permanent &p : {from, to}) {
            if (p.card && ctx.leaving(p.card)) {
                return QStringLiteral("%1 is leaving the battlefield; move its counters by hand").arg(nameOf(p.card));
            }
        }
        // CR 400.7 / 608.2b: a permanent that has left the battlefield is no longer the object to move counters from
        // or onto. That part does nothing (never a refusal over its cleared counters).
        for (const Permanent &p : {from, to}) {
            if (p.card && (!p.card->getZone() || p.card->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) &&
                ctx.spell && ctx.spell->isOfferedTrigger()) {
                return {};
            }
        }

        QMap<QString, int> available = namedCounters(from.card);
        // Counters earlier links of this resolve plan to put on the source are there when this step runs.
        if (from.card && from.card == ctx.sourcePermanent && ctx.plannedSourceCounters) {
            const QMap<QString, int> planned = ctx.plannedSourceCounters();
            for (auto it = planned.cbegin(); it != planned.cend(); ++it) {
                const QString kind = Server_Card::normalizeCounterType(it.key());
                if (kind.isEmpty()) {
                    continue;
                }
                const int total = available.value(kind) + it.value();
                if (total > 0) {
                    available.insert(kind, total);
                } else {
                    available.remove(kind);
                }
            }
        }
        const QString wanted = rules::CounterPickLinkSpec(link).counterType().trimmed();
        QMap<QString, int> kinds; // what to take, kind to count
        if (!move && allNum && !upTo && !rememberPut && link.api == QLatin1String("RemoveCounter") &&
            wanted == QLatin1String("All")) {
            // P1c: every kind, all of each: counted when the step runs, so an earlier link's counters are in it.
            out.effects.append(std::make_shared<CounterPickEffect>(
                from.controller, from.card, nullptr, nullptr, QMap<QString, int>{}, QMap<QString, int>{}, false, true));
            return {};
        }
        if (!move && allNum && !upTo && link.api == QLatin1String("RemoveCounter") && !rememberPut &&
            !wanted.isEmpty() && wanted != QLatin1String("Any") && wanted != QLatin1String("All")) {
            // P1c: all counters of one named kind: counted when the step runs, so an earlier link's counters are in it.
            const QString kind = Server_Card::normalizeCounterType(wanted);
            if (from.card->counterIdForType(kind) >= 0) {
                out.effects.append(std::make_shared<CounterPickEffect>(from.controller, from.card, nullptr, nullptr,
                                                                       QMap<QString, int>{{kind, 0}},
                                                                       QMap<QString, int>{}, true));
                return {};
            }
        }
        if (link.api == QLatin1String("AddOrRemoveCounter")) {
            // RememberRemovedCards$: the memory this link produces is the cards counters were removed from. It is
            // answered on every path of the branch (an add, a prevented add, no counter at all): with nothing
            // removed it is a known empty list, never the source's stored cards from an earlier resolve.
            const bool rememberRemovedCards =
                rules::CounterPickLinkSpec(link).rememberRemovedCards().trimmed() == QLatin1String("True");
            if (rememberRemovedCards && ctx.remembered) {
                ctx.remembered->produced = true;
            }
            // The player picks the kind (when none is fixed) and then whether to put counters on or take them off.
            // DefinedPlayer$: the player who decides (the trigger's player), else the caster.
            int deciderId = ctx.caster ? ctx.caster->getPlayerId() : -1;
            if (rules::CounterPickLinkSpec(link).hasDefinedPlayer()) {
                QList<Server_Player *> deciders;
                if (const QString why = definedresolver::resolvePlayers(
                        rules::PlayerSpec::parse(rules::CounterPickLinkSpec(link).definedPlayer().trimmed()), ctx,
                        deciders);
                    !why.isEmpty()) {
                    return why;
                }
                if (deciders.size() != 1) {
                    return QStringLiteral("can't tell who chooses the counters; do it by hand");
                }
                deciderId = deciders.first()->getPlayerId();
            }
            if (rules::CounterPickLinkSpec(link).eachExistingCounter().trimmed() == QLatin1String("True")) {
                // EACH-EXISTING-ADDREMOVE: one add-or-remove choice for every kind the permanent holds now; all the
                // changes are one effect, so they undo together. A kind with fewer counters than the amount can only
                // gain.
                QMap<QString, int> deltas;
                for (auto it = available.cbegin(); it != available.cend(); ++it) {
                    const QString &eachKind = it.key();
                    if (it.value() <= 0 || from.card->counterIdForType(eachKind) < 0) {
                        continue;
                    }
                    bool takeOff = false;
                    if (it.value() >= count) {
                        const PromptSpec spec = putOrRemovePrompt(deciderId, count, eachKind, nameOf(from.card));
                        QStringList keys;
                        if (!ctx.ask || !ctx.ask(spec, keys)) {
                            return {}; // asked: the resolver reports the question
                        }
                        takeOff = keys.value(0) == QLatin1String("remove");
                    }
                    if (takeOff) {
                        deltas[eachKind] = count;
                        continue;
                    }
                    if (ctx.library) {
                        if (const Server_Card *replacer = effectsupport::counterBlocker(
                                *ctx.library, ctx.players,
                                effectsupport::CounterPlacement::onCard(
                                    from.card, qobject_cast<const Server_Player *>(from.controller), eachKind,
                                    ctx.caster, ctx.spell))) {
                            return QStringLiteral("%1 changes how this happens; resolve it by hand")
                                .arg(nameOf(replacer));
                        }
                        const int landing = effectsupport::replacedCounterCount(
                            *ctx.library, ctx.players, from.card, qobject_cast<const Server_Player *>(from.controller),
                            eachKind, count, ctx.caster);
                        if (landing > 0) {
                            deltas[eachKind] = -landing;
                        }
                    } else {
                        deltas[eachKind] = -count;
                    }
                }
                if (!deltas.isEmpty()) {
                    out.effects.append(
                        std::make_shared<CounterPickEffect>(from.controller, from.card, nullptr, nullptr, deltas));
                    bool removedAny = false;
                    for (int d : deltas) {
                        removedAny = removedAny || d > 0;
                    }
                    if (removedAny && rememberRemovedCards && ctx.remembered &&
                        !ctx.remembered->cards.contains(from.card)) {
                        ctx.remembered->cards.append(from.card);
                    }
                }
                return {};
            }
            QString kind;
            if (!wanted.isEmpty() && wanted != QLatin1String("Any")) {
                kind = Server_Card::normalizeCounterType(wanted);
            } else if (available.isEmpty()) {
                return {}; // no counter to choose: nothing happens
            } else if (available.size() == 1) {
                kind = available.firstKey();
            } else {
                PromptSpec spec;
                spec.responderId = deciderId;
                spec.kind = PromptSpec::PickMode;
                spec.min = 1;
                spec.max = 1;
                spec.text = QStringLiteral("Choose a kind of counter on %1").arg(nameOf(from.card));
                for (auto it = available.cbegin(); it != available.cend(); ++it) {
                    PromptOption option;
                    option.key = it.key();
                    option.label = QStringLiteral("%1 (%2)").arg(it.key()).arg(it.value());
                    spec.options.append(option);
                }
                QStringList keys;
                if (!ctx.ask || !ctx.ask(spec, keys)) {
                    return {}; // asked: the resolver reports the question
                }
                kind = keys.value(0);
            }
            if (from.card->counterIdForType(kind) < 0) {
                return QStringLiteral("%1 can't hold another kind of counter (%2); do it by hand")
                    .arg(nameOf(from.card), kind);
            }
            bool remove = false;
            if (available.value(kind) >= count) {
                const PromptSpec spec = putOrRemovePrompt(deciderId, count, kind, nameOf(from.card));
                QStringList keys;
                if (!ctx.ask || !ctx.ask(spec, keys)) {
                    return {}; // asked: the resolver reports the question
                }
                remove = keys.value(0) == QLatin1String("remove");
            }
            int delta = remove ? count : -count;
            if (!remove && ctx.library) {
                if (const Server_Card *replacer = effectsupport::counterBlocker(
                        *ctx.library, ctx.players,
                        effectsupport::CounterPlacement::onCard(from.card,
                                                                qobject_cast<const Server_Player *>(from.controller),
                                                                kind, ctx.caster, ctx.spell))) {
                    return QStringLiteral("%1 changes how this happens; resolve it by hand").arg(nameOf(replacer));
                }
                const int landing = effectsupport::replacedCounterCount(
                    *ctx.library, ctx.players, from.card, qobject_cast<const Server_Player *>(from.controller), kind,
                    count, ctx.caster);
                if (landing <= 0) {
                    return {};
                }
                delta = -landing;
            }
            out.effects.append(std::make_shared<CounterPickEffect>(from.controller, from.card, nullptr, nullptr,
                                                                   QMap<QString, int>{{kind, delta}}));
            if (remove && rememberRemovedCards && ctx.remembered && !ctx.remembered->cards.contains(from.card)) {
                ctx.remembered->cards.append(from.card); // the permanent the counters were taken from
            }
            return {};
        }
        if (!move && rememberPut && !anyNum && !allNum) {
            // A remembered fixed removal takes up to the amount (Forge removes what is there) and remembers the real
            // count; with nothing there it resolves cleanly with 0 remembered.
            int have = 0;
            if (wanted == QLatin1String("Any") || wanted == QLatin1String("All")) {
                for (int n : available) {
                    have += n;
                }
            } else {
                have = available.value(Server_Card::normalizeCounterType(wanted));
            }
            count = qMin(count, have);
            if (count == 0) {
                if (ctx.remembered) {
                    ctx.remembered->amount = 0;
                    ctx.remembered->produced = true;
                }
                return {};
            }
        }
        const bool eachNotOnAll = move && wanted == QLatin1String("EachNotOn") && allNum;
        if ((anyNum || allNum || upTo) && !eachNotOnAll) {
            QMap<QString, int> candidates;
            if (wanted == QLatin1String("Any") || wanted == QLatin1String("All")) {
                candidates = available;
            } else {
                const QString type = Server_Card::normalizeCounterType(wanted);
                if (const int avail = available.value(type); avail > 0) {
                    candidates.insert(type, avail);
                }
            }
            int totalAvailable = 0;
            for (int n : candidates) {
                totalAvailable += n;
            }
            const int minTotal = nonZero ? 1 : 0;
            if (totalAvailable == 0 || totalAvailable < minTotal) {
                // No counters can be moved: resolve cleanly with 0 moved (follow-up "If you do" skips).
                if (rememberPut && ctx.remembered) {
                    ctx.remembered->amount = 0;
                    ctx.remembered->produced = true;
                }
                return {};
            }
            if (upTo) {
                totalAvailable = qMin(totalAvailable, count); // zero to N, never more than are there
            }
            if (allNum) {
                kinds = candidates;
            } else if (candidates.size() == 1 && minTotal == totalAvailable) {
                // Only one legal choice (e.g. NonZero with a single counter total): move it without prompting.
                kinds[candidates.firstKey()] = totalAvailable;
            } else {
                PromptSpec spec;
                spec.kind = PromptSpec::PickAmounts;
                spec.min = minTotal;
                spec.max = totalAvailable;
                if (!move) {
                    spec.text = QStringLiteral("Choose how many counters to remove from %1").arg(nameOf(from.card));
                } else {
                    spec.text = (nonZero ? QStringLiteral("Choose one or more counters to move from %1 onto %2")
                                         : QStringLiteral("Choose how many counters to move from %1 onto %2"))
                                    .arg(nameOf(from.card), nameOf(to.card));
                }
                bool first = true;
                for (auto it = candidates.cbegin(); it != candidates.cend(); ++it) {
                    PromptOption option;
                    option.key = it.key();
                    option.label = it.key();
                    option.max = upTo ? qMin(it.value(), count) : it.value();
                    option.suggested = (nonZero && first) ? 1 : 0;
                    first = false;
                    spec.options.append(option);
                }
                QStringList amounts;
                if (!ctx.ask || !ctx.ask(spec, amounts)) {
                    return {}; // asked: the resolver reports the question
                }
                for (int i = 0; i < spec.options.size() && i < amounts.size(); ++i) {
                    const int picked = amounts[i].toInt();
                    if (picked > 0) {
                        kinds[spec.options[i].key] = picked;
                    }
                }
            }
        } else if (move && wanted == QLatin1String("EachNotOn")) {
            const QMap<QString, int> destExisting = namedCounters(to.card);
            for (auto it = available.cbegin(); it != available.cend(); ++it) {
                if (!destExisting.contains(it.key())) {
                    kinds[it.key()] = allNum ? it.value() : qMin(it.value(), count);
                }
            }
        } else if (wanted == QLatin1String("Any")) {
            // An unnamed counter cannot be told apart by kind, so only the named ones are counted; leave it by hand
            // only when even all the named counters together cannot pay the amount.
            bool unnamed = false;
            for (auto it = from.card->getCounters().cbegin(); it != from.card->getCounters().cend(); ++it) {
                if (it.value() > 0 && from.card->getCounterType(it.key()).isEmpty()) {
                    unnamed = true;
                }
            }
            int total = 0;
            for (int n : available) {
                total += n;
            }
            if (unnamed && total < count) {
                return QStringLiteral("%1 has an unnamed kind of counter and only %2 named counter(s), not %3; do it "
                                      "by hand")
                    .arg(nameOf(from.card))
                    .arg(total)
                    .arg(count);
            }
            // CR 122.1 / 608.2c: remove as many as are there when fewer than the amount.
            count = qMin(count, total);
            for (int taken = 0; taken < count; ++taken) {
                QString kind;
                int left = 0;
                for (int n : available) {
                    left += n;
                }
                if (left == count - taken) {
                    // Every counter left goes: nothing to choose.
                    for (auto it = available.cbegin(); it != available.cend(); ++it) {
                        kinds[it.key()] += it.value();
                    }
                    break;
                }
                if (available.size() == 1) {
                    kind = available.firstKey();
                } else {
                    PromptSpec spec;
                    spec.kind = PromptSpec::PickMode;
                    spec.min = 1;
                    spec.max = 1;
                    spec.text =
                        QStringLiteral("Choose a kind of counter to %1 %2 (%3 of %4)")
                            .arg(move ? QStringLiteral("move from") : QStringLiteral("remove from"), nameOf(from.card))
                            .arg(taken + 1)
                            .arg(count);
                    for (auto it = available.cbegin(); it != available.cend(); ++it) {
                        PromptOption option;
                        option.key = it.key();
                        option.label = QStringLiteral("%1 (%2)").arg(it.key()).arg(it.value());
                        spec.options.append(option);
                    }
                    QStringList keys;
                    if (!ctx.ask || !ctx.ask(spec, keys)) {
                        return {}; // asked: the resolver reports the question
                    }
                    kind = keys.value(0);
                }
                kinds[kind] += 1;
                if (--available[kind] <= 0) {
                    available.remove(kind);
                }
            }
        } else {
            const QString type = Server_Card::normalizeCounterType(wanted);
            // CR 122.1 / 608.2c: move only what is there when fewer than the amount; zero is a no-op.
            const int taken = qMin(count, available.value(type));
            if (taken > 0) {
                kinds[type] = taken;
            }
        }
        QMap<QString, int> landing; // the number that lands on the receiver, per kind
        if (to.card && !kinds.isEmpty()) {
            for (auto it = kinds.cbegin(); it != kinds.cend(); ++it) {
                if (to.card->counterIdForType(it.key()) < 0) {
                    return QStringLiteral("%1 can't hold another kind of counter (%2); do it by hand")
                        .arg(nameOf(to.card), it.key());
                }
            }
            // Putting a counter on the receiver is putting counters on (CR 122.5): a replacement the server can't
            // read refuses; one it can read changes the number, and a kind that can't land isn't taken off either.
            if (ctx.library) {
                for (auto it = kinds.cbegin(); it != kinds.cend(); ++it) {
                    if (const Server_Card *replacer = effectsupport::counterBlocker(
                            *ctx.library, ctx.players,
                            effectsupport::CounterPlacement::onCard(to.card,
                                                                    qobject_cast<const Server_Player *>(to.controller),
                                                                    it.key(), ctx.caster, ctx.spell))) {
                        return QStringLiteral("%1 changes how counters are put on %2; move them by hand")
                            .arg(nameOf(replacer), nameOf(to.card));
                    }
                }
                QMap<QString, int> taken;
                for (auto it = kinds.cbegin(); it != kinds.cend(); ++it) {
                    const int lands = effectsupport::replacedCounterCount(
                        *ctx.library, ctx.players, to.card, qobject_cast<const Server_Player *>(to.controller),
                        it.key(), it.value(), ctx.caster);
                    if (lands > 0) {
                        taken.insert(it.key(), it.value());
                        landing.insert(it.key(), lands);
                    }
                }
                kinds = taken;
            }
        }
        int totalMoved = 0;
        for (int n : kinds) {
            totalMoved += n;
        }
        if (rememberPut && ctx.remembered) {
            ctx.remembered->amount = totalMoved;
            ctx.remembered->produced = true;
        }
        if (!kinds.isEmpty()) {
            out.effects.append(std::make_shared<CounterPickEffect>(from.controller, from.card, to.controller, to.card,
                                                                   kinds, landing));
        }
        return {};
    }

    // The counter changes are recorded as the resolver's own CardCounter steps, so no Handler step ever reaches us.
    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

bool effecthandlers::counterPickForm(const rules::ScriptAbility &link)
{
    return pickForm(link);
}

std::shared_ptr<const EffectHandler> effecthandlers::makeCounterPickHandler()
{
    return std::make_shared<CounterPickHandler>();
}
