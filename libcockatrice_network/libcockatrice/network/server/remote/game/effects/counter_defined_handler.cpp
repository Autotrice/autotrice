// PutCounter with Adapt$, Monstrosity$, Bolster$, a list or set of counter kinds, another card's counters
// (EachFromSource$) or a Choices$ permanent (COUNTERS-DEFINED):
// the resolve side. The support side is libcockatrice/rules/effects/counter_defined.cpp. The subject comes from the
// link's arrows or from Defined$ (through the Defined resolver; Self when absent). A kind list and a Choices$ permanent
// are asked of the caster before anything changes. The counters are recorded as the resolver's own CardCounter undo
// steps; only the monstrous mark needs a Handler step of its own. Generic over every card: it never reads a card name.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_card_effects.h"
#include "../server_cardzone.h"
#include "../server_counter.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"
#include "../server_sba.h"
#include "defined_choosers.h"
#include "server_response_containers.h"

#include <algorithm>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

namespace effecthandlers
{
/// L6c: the zones (ZoneNames) a counter link's target is chosen in, from its `TgtZone$` (rules::TargetZones). A link
/// that doesn't write one keeps @p fallback (the battlefield). Declared where the counter families use it, not in a
/// shared header.
QStringList counterTargetZones(const rules::ScriptAbility &link, const QStringList &fallback)
{
    const rules::TargetZones read = rules::TargetZones::parse(link);
    if (!read.written || !read.unsupported.isEmpty() || read.zones.isEmpty()) {
        return fallback;
    }
    QStringList zones;
    for (const QString &zone : read.zones) {
        zones.append(QString::fromLatin1(zone == QLatin1String("Graveyard") ? ZoneNames::GRAVE
                                         : zone == QLatin1String("Exile")   ? ZoneNames::EXILE
                                         : zone == QLatin1String("Stack")   ? ZoneNames::STACK
                                                                            : ZoneNames::TABLE));
    }
    return zones;
}
} // namespace effecthandlers

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("CounterDefined");
const QString kPlusCounter = QStringLiteral("P1P1");
constexpr int kMaxChoices = 40;

struct Subject
{
    Server_Card *card = nullptr;
    Server_Player *controller = nullptr;
    int count = 0; ///< counters that land here, after counter replacements (COUNTER-REPLACE)
};

/// PLACER: while it lives, counter placements are noted as @p placerId's (`Placer$`; -1 keeps the resolving player).
class PlacerScope
{
public:
    PlacerScope(Server_Game *_game, int placerId)
        : game(placerId >= 0 ? _game : nullptr), before(game ? game->setCounterActor(placerId) : -1)
    {
    }
    ~PlacerScope()
    {
        if (game) {
            game->setCounterActor(before);
        }
    }
    PlacerScope(const PlacerScope &) = delete;
    PlacerScope &operator=(const PlacerScope &) = delete;

private:
    Server_Game *game;
    int before;
};

/// Puts @p count counters of @p type on each subject that is still on its battlefield and, for Monstrosity, marks it.
class CounterDefinedEffect : public PlannedEffect
{
public:
    CounterDefinedEffect(QList<Subject> _subjects,
                         QString _type,
                         bool _adapt,
                         bool _monstrosity,
                         int _number,
                         int _placerId)
        : subjects(std::move(_subjects)), type(std::move(_type)), adapt(_adapt), monstrosity(_monstrosity),
          number(_number), placerId(_placerId)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (const Subject &subject : subjects) {
            Server_CardZone *table = subject.controller->getZones().value(ZoneNames::TABLE);
            if (!table || table->getCard(subject.card->getId()) != subject.card) {
                continue;
            }
            // Adapt and Monstrosity look at the permanent as it is now, so two links on one permanent agree.
            if (adapt && hasPlusCounters(subject.card)) {
                continue;
            }
            if (monstrosity && subject.card->isMonstrous()) {
                continue;
            }
            const int counterId = subject.card->counterIdForType(type);
            const int before = subject.card->getCounter(counterId);
            Command_SetCardCounter cmd;
            cmd.set_zone(ZoneNames::TABLE);
            cmd.set_card_id(subject.card->getId());
            cmd.set_counter_type(type.toStdString());
            cmd.set_counter_value(before + subject.count);
            ResponseContainer rc(0);
            {
                const PlacerScope scope(subject.controller->getGame(), placerId);
                subject.controller->cmdSetCardCounter(cmd, rc, ges);
            }
            const int delta = subject.card->getCounter(counterId) - before;
            if (delta != 0) {
                ResolveUndoStep undoStep;
                undoStep.kind = ResolveUndoStep::CardCounter;
                undoStep.playerId = subject.controller->getPlayerId();
                undoStep.cardId = subject.card->getId();
                undoStep.counterId = counterId;
                undoStep.counterType = Server_Card::normalizeCounterType(type);
                undoStep.delta = delta;
                undoSteps.append(undoStep);
            }
            if (adapt) {
                // P5d: Mode$ Adapt triggers see the permanent that adapted (the check above says it had no +1/+1
                // counter). TriggerCount$Amount is the N of Adapt$ N.
                if (!subject.card->getFaceDown() && !subject.card->isOfferedTrigger()) {
                    subject.controller->getGame()->noteCardEvent(rules::TriggerSpec::Event::Adapt, subject.card, -1,
                                                                 nullptr, QString(), QString(), number);
                }
            }
            if (monstrosity) {
                subject.card->setMonstrous(true);
                if (!subject.card->getFaceDown() && !subject.card->isOfferedTrigger()) {
                    subject.controller->getGame()->noteCardEvent(rules::TriggerSpec::Event::BecomeMonstrous,
                                                                 subject.card, -1, nullptr, QString(), QString(),
                                                                 number); // TriggerCount$Amount: the N
                }
                ResolveUndoStep undoStep;
                undoStep.kind = ResolveUndoStep::Handler;
                undoStep.handler = kFamily;
                undoStep.playerId = subject.controller->getPlayerId();
                undoStep.cardId = subject.card->getId();
                undoSteps.append(undoStep);
            }
        }
    }

    static bool hasPlusCounters(const Server_Card *card)
    {
        const int id = card->counterIdForType(kPlusCounter);
        return id >= 0 && card->getCounter(id) > 0;
    }

private:
    QList<Subject> subjects;
    QString type;
    bool adapt;
    bool monstrosity;
    int number;   ///< the link's amount before counter replacements
    int placerId; ///< PLACER: who puts the counters; -1 is the resolving player
};

/// `RememberCostMana$ True`: the mana the resolving ability's cost spent is noted on the source permanent (overwriting
/// an earlier note), if that is still the same object on the battlefield. Hand-paid (nothing recorded) changes nothing.
class NoteCostManaEffect : public PlannedEffect
{
public:
    NoteCostManaEffect(QList<Subject> _subjects, QList<int> _spent)
        : subjects(std::move(_subjects)), spent(std::move(_spent))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &) override
    {
        for (const Subject &subject : subjects) {
            Server_CardZone *table = subject.controller->getZones().value(ZoneNames::TABLE);
            if (table && table->getCard(subject.card->getId()) == subject.card) {
                subject.card->setNotedMana(spent);
            }
        }
    }

private:
    QList<Subject> subjects;
    QList<int> spent;
};

/// PLAYER-COUNTERS: counters of a player kind (energy, experience, poison, ticket; rules::playerCounterName) on each
/// player Defined$ names. A player's counter is found by name; the first time one is needed it is created at 0 (so a
/// reconnect sends it with the rest of the player's counters). Each change is the resolver's own Counter undo step,
/// which lowers the counter by what was added; the counter itself stays.
class PlayerCounterEffect : public PlannedEffect
{
public:
    /// REPLACE-QW-2: @p _amounts holds each player's own count, after their replacement lines. @p _placerId as for
    /// CounterDefinedEffect.
    PlayerCounterEffect(QList<Server_Player *> _players, QString _name, QList<int> _amounts, int _placerId = -1)
        : players(std::move(_players)), name(std::move(_name)), amounts(std::move(_amounts)), placerId(_placerId)
    {
    }

    int plannedPlayerCounter(const Server_Player *player, const QString &kind) const override
    {
        int total = 0;
        if (rules::playerCounterKey(kind) == rules::playerCounterKey(name)) {
            for (int i = 0; i < players.size(); ++i) {
                if (players.at(i) == player) {
                    total += amounts.value(i);
                }
            }
        }
        return total;
    }

    static int idByName(const Server_Player *p, const QString &name)
    {
        for (const Server_Counter *counter : p->getCounters()) {
            if (rules::playerCounterKey(counter->getName()) == rules::playerCounterKey(name)) {
                return counter->getId();
            }
        }
        return -1;
    }

    /// The poison counter's id: the tracked id, else a counter named "poison" (non-Commander games leave the id unset,
    /// and a counter made by cmdCreateCounter never updates it).
    static int poisonId(const Server_Player *p)
    {
        const int id = p->getPoisonCounterId();
        return id >= 0 ? id : idByName(p, QStringLiteral("poison"));
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (int i = 0; i < players.size(); ++i) {
            Server_Player *p = players.at(i);
            const int amount = amounts.value(i);
            int id = name == QLatin1String("poison") ? poisonId(p) : idByName(p, name);
            if (id < 0 && name != QLatin1String("poison")) {
                Command_CreateCounter create;
                QString shown = name;
                shown[0] = shown.at(0).toUpper();
                create.set_counter_name(shown.toStdString());
                create.mutable_counter_color()->set_r(190);
                create.mutable_counter_color()->set_g(190);
                create.mutable_counter_color()->set_b(190);
                create.set_radius(20);
                ResponseContainer rc(0);
                p->cmdCreateCounter(create, rc, ges);
                id = idByName(p, name);
            }
            const Server_Counter *counter = p->getCounters().value(id, nullptr);
            if (!counter) {
                continue;
            }
            const int before = counter->getCount();
            p->changeCounter(id, amount, ges);
            const int change = counter->getCount() - before;
            if (change != 0) {
                // A player counter placement is a CounterAddedOnce event (one per placement, with the total);
                // paying or losing counters is what `Count$CountersRemovedThisTurn` tallies.
                if (Server_Game *game = p->getGame()) {
                    if (change > 0) {
                        const PlacerScope scope(game, placerId);
                        game->notePlayerCounterEvent(p->getPlayerId(), name, change);
                    } else {
                        game->notePlayerCountersRemoved(p->getPlayerId(), name, -change);
                    }
                }
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::Counter;
                step.playerId = p->getPlayerId();
                step.counterId = id;
                step.delta = change;
                undoSteps.append(step);
            }
        }
    }

private:
    QList<Server_Player *> players;
    QString name;
    QList<int> amounts;
    int placerId;
};

/// RemoveCounterAll: removes counters from every permanent found at plan time. @p _kind empty means every kind;
/// @p _number < 0 means all counters of the kind. Each change is the resolver's own CardCounter undo step.
class RemoveCounterAllEffect : public PlannedEffect
{
public:
    struct Entry
    {
        Server_Card *card;
        Server_Player *controller;
    };

    RemoveCounterAllEffect(QList<Entry> _entries, QString _kind, int _number, QString _zone = ZoneNames::TABLE)
        : entries(std::move(_entries)), kind(std::move(_kind)), number(_number), zone(std::move(_zone))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (const Entry &entry : entries) {
            Server_CardZone *table = entry.controller->getZones().value(zone);
            if (!table || table->getCard(entry.card->getId()) != entry.card) {
                continue;
            }
            QList<int> ids;
            if (kind.isEmpty()) {
                ids = entry.card->getCounters().keys();
            } else if (const int id = entry.card->counterIdForType(kind); id >= 0) {
                ids.append(id);
            }
            for (const int counterId : ids) {
                const int before = entry.card->getCounter(counterId);
                if (before <= 0) {
                    continue;
                }
                const QString type = entry.card->getCounterType(counterId);
                if (zone != QLatin1String(ZoneNames::TABLE)) {
                    // ZONE-FILTER: a card in exile has no coordinates, so no client command: set the counter directly.
                    (void)mutators::setCardCounterByType(ges, entry.controller->getPlayerId(), table, entry.card, type,
                                                         number < 0 ? 0 : qMax(0, before - number));
                } else {
                    Command_SetCardCounter cmd;
                    cmd.set_zone(ZoneNames::TABLE);
                    cmd.set_card_id(entry.card->getId());
                    if (!type.isEmpty()) {
                        cmd.set_counter_type(type.toStdString());
                    }
                    cmd.set_counter_id(counterId);
                    cmd.set_counter_value(number < 0 ? 0 : qMax(0, before - number));
                    ResponseContainer rc(0);
                    entry.controller->cmdSetCardCounter(cmd, rc, ges);
                }
                const int delta = entry.card->getCounter(counterId) - before;
                if (delta != 0) {
                    ResolveUndoStep undoStep;
                    undoStep.kind = ResolveUndoStep::CardCounter;
                    undoStep.playerId = entry.controller->getPlayerId();
                    undoStep.cardId = entry.card->getId();
                    undoStep.counterId = counterId;
                    undoStep.counterType = Server_Card::normalizeCounterType(type);
                    if (zone != QLatin1String(ZoneNames::TABLE)) {
                        undoStep.counterZone = zone;
                    }
                    undoStep.delta = delta;
                    undoSteps.append(undoStep);
                }
            }
        }
    }

private:
    QList<Entry> entries;
    QString kind;
    int number;
    QString zone;
};

/// A PutCounter of a player counter kind whose Defined$ is a player form rather than a card form.
bool putsOnPlayers(const rules::ScriptAbility &link)
{
    if (rules::playerCounterName(link.param(QStringLiteral("CounterType"))).isEmpty()) {
        return false;
    }
    if (link.has(QStringLiteral("ValidTgts"))) {
        // E4: `ValidTgts$ Player` puts them on the targeted player (the support check accepts only player-only specs).
        return rules::TargetSpec::parse(link.param(QStringLiteral("ValidTgts"))).players != rules::TargetSpec::None;
    }
    const QString defined = link.param(QStringLiteral("Defined")).trimmed();
    // G9b: `Subtract$ True` is the payment of PayEnergy<N>; its Defined$ is a player form (You, ...).
    if (link.param(QStringLiteral("Subtract")).trimmed() == QLatin1String("True")) {
        return !defined.isEmpty();
    }
    if (defined.isEmpty()) {
        return false;
    }
    if (!rules::DefinedSpec::parse(defined).isSupported()) {
        return true; // a player form the card reader doesn't know (You, TriggeredPlayer, ...)
    }
    // A Triggered* form can name a player as well as a card: `TriggeredTarget` is the damaged player of a damage
    // trigger (the card reading is the damaged permanent). A player's counter goes on the player.
    const rules::PlayerSpec who = rules::PlayerSpec::parse(defined);
    return who.kind == rules::PlayerSpec::Kind::TriggeredTarget ||
           who.kind == rules::PlayerSpec::Kind::TriggeredTargets;
}

class CounterDefinedHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("PutCounter"), QStringLiteral("RemoveCounterAll")};
    }

    bool handles(const rules::ScriptAbility &link) const override
    {
        // CounterTypePerDefined$ picks a kind for each token an earlier link makes: the token-group arm reads it.
        if (link.has(QStringLiteral("CounterTypePerDefined")) || link.has(QStringLiteral("SpecifyCounter"))) {
            return false;
        }
        return link.api == QLatin1String("RemoveCounterAll") || putsOnPlayers(link) ||
               link.has(QStringLiteral("Adapt")) || link.has(QStringLiteral("Monstrosity")) ||
               link.has(QStringLiteral("Bolster")) || link.has(QStringLiteral("Choices")) ||
               link.has(QStringLiteral("CounterTypes")) || link.has(QStringLiteral("EachFromSource")) ||
               link.has(QStringLiteral("TriggeredCounterMap")) || link.has(QStringLiteral("RememberCards")) ||
               link.has(QStringLiteral("RememberPut")) || link.has(QStringLiteral("RememberAmount")) ||
               link.has(QStringLiteral("RememberCostMana")) || link.has(QStringLiteral("UpTo")) || link.has(QStringLiteral("MaxFromEffect")) ||
               link.has(QStringLiteral("EachExistingCounter")) ||
               link.param(QStringLiteral("CounterType")).trimmed() == QLatin1String("ExistingCounter") ||
               link.has(QStringLiteral("RandomType")) || link.has(QStringLiteral("CounterNumPerDefined")) ||
               link.param(QStringLiteral("CounterType")).contains(QLatin1Char(','));
    }

    bool multipleTargets() const override
    {
        return true;
    }

    /// L6c: `TgtZone$ Graveyard|Exile` puts the counters on a card chosen in that zone.
    QStringList targetZonesFor(const rules::ScriptAbility &link) const override
    {
        return effecthandlers::counterTargetZones(link, targetZones());
    }

    QString planPlayers(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        int count = 0;
        if (!effectsupport::amountOf(link, QStringLiteral("CounterNum"), ctx, &count, QStringLiteral("1")) ||
            count <= 0) {
            return QStringLiteral("this effect has no counter amount the server can read");
        }
        QList<Server_Player *> who;
        if (link.has(QStringLiteral("ValidTgts"))) {
            const rules::TargetSpec spec = rules::TargetSpec::parse(link.param(QStringLiteral("ValidTgts")));
            if (!ctx.targeted) {
                return {}; // TargetMin$ 0 with nothing chosen: it resolves doing nothing
            }
            if (spec.hasCards || !spec.isSupported()) {
                return QStringLiteral(
                    "this effect needs a targeted player; target one, or put the counters on by hand");
            }
            for (const EffectTarget &target : ctx.targets) {
                if (!target.player || target.card) {
                    return QStringLiteral("this effect needs a targeted player; put the counters on by hand");
                }
                if (spec.players == rules::TargetSpec::OpponentsOnly && target.player == ctx.caster) {
                    return QStringLiteral("this effect targets an opponent, not you");
                }
                who.append(target.player);
            }
        } else {
            if (!ctx.definedPlayers) {
                return QStringLiteral("this effect can't name its players here; put the counters on by hand");
            }
            who = ctx.definedPlayers(link.param(QStringLiteral("Defined")).trimmed());
        }
        if (who.isEmpty()) {
            return {}; // nobody to put them on
        }
        if (ctx.library) {
            if (const Server_Card *replacer = effectsupport::blockingReplacer(
                    *ctx.library, ctx.players, rules::ReplacementSpec::AddCounterEvent)) {
                return QStringLiteral("%1 changes how this happens; resolve it by hand").arg(nameOf(replacer));
            }
        }
        const QString kind = rules::playerCounterName(link.param(QStringLiteral("CounterType")));
        for (const Server_Player *p : who) {
            if (kind == QLatin1String("poison") && PlayerCounterEffect::poisonId(p) < 0) {
                return QStringLiteral("%1 has no poison counter").arg(p->getPlayerName());
            }
        }
        QList<int> amounts;
        const auto rememberTotal = [&](const QList<int> &counts) {
            if (link.param(QStringLiteral("RememberAmount")).trimmed() != QLatin1String("True") || !ctx.remembered) {
                return;
            }
            ctx.remembered->produced = true;
            int total = 0;
            for (int n : counts) {
                total += n;
            }
            if (total > 0) {
                ctx.remembered->amount = ctx.remembered->amount.value_or(0) + total;
            } else if (!ctx.remembered->amount) {
                ctx.remembered->amount = 0;
            }
        };
        if (link.param(QStringLiteral("Subtract")).trimmed() == QLatin1String("True")) {
            // G9b: paying `PayEnergy<N>`: the counters come off (never below zero), no replacement line applies.
            for (const Server_Player *p : who) {
                const int id = PlayerCounterEffect::idByName(p, kind);
                const Server_Counter *have = id >= 0 ? p->getCounters().value(id, nullptr) : nullptr;
                const int held = (have ? have->getCount() : 0) +
                                 (ctx.plannedPlayerCounters ? ctx.plannedPlayerCounters(p, kind) : 0);
                if (held < count) {
                    return QStringLiteral("%1 has %2 %3 and %4 are needed")
                        .arg(p->getPlayerName())
                        .arg(held)
                        .arg(kind)
                        .arg(count);
                }
                amounts.append(-count);
            }
            rememberTotal(amounts);
            out.effects.append(std::make_shared<PlayerCounterEffect>(who, kind, amounts));
            return {};
        }
        Server_Player *placer = nullptr;
        if (const QString why = definedresolver::resolvePlacer(link, ctx, placer); !why.isEmpty()) {
            return why;
        }
        // REPLACE-QW-2: "one more" lines about a player (`ValidPlayer$ You`), per player that gets the counters.
        for (const Server_Player *p : who) {
            amounts.append(ctx.library ? effectsupport::replacedPlayerCounterCount(*ctx.library, ctx.players, p, kind,
                                                                                   count, placer ? placer : ctx.caster)
                                       : count);
        }
        rememberTotal(amounts);
        if (link.param(QStringLiteral("RememberPut")).trimmed() == QLatin1String("True") && ctx.remembered) {
            // RememberPut$ on a player counter remembers the players the counters landed on: a later link reads
            // them as `Remembered` players, and the source keeps them after the resolve.
            ctx.remembered->playersProduced = true;
            for (int i = 0; i < who.size() && i < amounts.size(); ++i) {
                if (amounts.at(i) > 0 && !ctx.remembered->players.contains(who.at(i))) {
                    ctx.remembered->players.append(who.at(i));
                }
            }
        }
        out.effects.append(
            std::make_shared<PlayerCounterEffect>(who, kind, amounts, placer ? placer->getPlayerId() : -1));
        return {};
    }

    /// The caster's pick of one kind among @p kinds (no question when there is only one). False while it is asked.
    static bool pickExistingKind(const EffectPlanContext &ctx, const QStringList &kinds, QString &picked)
    {
        if (kinds.size() <= 1) {
            picked = kinds.value(0);
            return true;
        }
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickMode;
        prompt.responderId = ctx.caster->getPlayerId();
        prompt.min = 1;
        prompt.max = 1;
        prompt.text = QStringLiteral("Choose a kind of counter to put on");
        for (const QString &kind : kinds) {
            PromptOption o;
            o.key = kind;
            o.label = kind;
            prompt.options.append(o);
        }
        QStringList keys;
        if (!ctx.ask || !ctx.ask(prompt, keys)) {
            return false;
        }
        picked = keys.value(0);
        return true;
    }

    /// EACH-EXISTING-PLAYER: `EachExistingCounter$ True` aimed at a player: @p count more of every player counter kind
    /// (poison, energy, experience, ticket, radiation) the player already holds. Other named counters (life) are not
    /// counters in the rules sense and stay untouched. With @p pickOne (`CounterType$ ExistingCounter` alone) only the
    /// kind the caster picks gets them.
    QString planExistingOnPlayer(const rules::ScriptAbility &link,
                                 const EffectPlanContext &ctx,
                                 Server_Player *target,
                                 int count,
                                 bool rememberAmount,
                                 bool pickOne,
                                 EffectPlan &out) const
    {
        QStringList kinds;
        for (const char *kind : {"poison", "energy", "experience", "ticket", "radiation"}) {
            const QString name = QString::fromLatin1(kind);
            const int id = name == QLatin1String("poison") ? PlayerCounterEffect::poisonId(target)
                                                           : PlayerCounterEffect::idByName(target, name);
            const Server_Counter *have = id >= 0 ? target->getCounters().value(id, nullptr) : nullptr;
            if (have && have->getCount() > 0) {
                kinds.append(name);
            }
        }
        if (kinds.isEmpty()) {
            if (rememberAmount && ctx.remembered) {
                ctx.remembered->produced = true;
                if (!ctx.remembered->amount) {
                    ctx.remembered->amount = 0;
                }
            }
            return {}; // no kind of counter to copy: nothing happens
        }
        if (ctx.library) {
            if (const Server_Card *replacer = effectsupport::blockingReplacer(
                    *ctx.library, ctx.players, rules::ReplacementSpec::AddCounterEvent)) {
                return QStringLiteral("%1 changes how this happens; resolve it by hand").arg(nameOf(replacer));
            }
        }
        Server_Player *placer = nullptr;
        if (const QString why = definedresolver::resolvePlacer(link, ctx, placer); !why.isEmpty()) {
            return why;
        }
        if (pickOne) {
            QString picked;
            if (!pickExistingKind(ctx, kinds, picked)) {
                return {}; // asked: the resolver reports the question
            }
            kinds = QStringList{picked};
        }
        int total = 0;
        for (const QString &kind : kinds) {
            const int amount = ctx.library
                                   ? effectsupport::replacedPlayerCounterCount(*ctx.library, ctx.players, target, kind,
                                                                               count, placer ? placer : ctx.caster)
                                   : count;
            total += amount;
            out.effects.append(std::make_shared<PlayerCounterEffect>(
                QList<Server_Player *>{target}, kind, QList<int>{amount}, placer ? placer->getPlayerId() : -1));
        }
        if (rememberAmount && ctx.remembered) {
            ctx.remembered->produced = true;
            ctx.remembered->amount = ctx.remembered->amount.value_or(0) + total;
        }
        return {};
    }

    /// The toughness the server's own checks (zero toughness, lethal damage) use: the P/T recomputeStatics keeps on the
    /// card (base, statics, counters, until-end-of-turn changes). Before the first recompute it is the base toughness
    /// plus the net +1/+1 and -1/-1 counters. A permanent whose P/T a static changes in a way the server can't work out
    /// refuses, since its real toughness might be the least.
    static QString effectiveToughness(const EffectPlanContext &ctx, const Server_Card *permanent, int &toughness)
    {
        if (ctx.game && ctx.game->getSbaState().ptUncertain.contains(permanent)) {
            return QStringLiteral("an effect on the toughness of %1 is not worked out by the server; bolster by hand")
                .arg(nameOf(permanent));
        }
        if (!permanent->getPT().isEmpty()) {
            int power = 0;
            if (!rules::parsePT(permanent->getPT(), power, toughness)) {
                return QStringLiteral("can't read the toughness of %1; bolster by hand").arg(nameOf(permanent));
            }
            return {};
        }
        if (!creaturedamage::toughnessOf(*ctx.library, permanent, toughness)) {
            return QStringLiteral("can't read the toughness of %1; bolster by hand").arg(nameOf(permanent));
        }
        for (auto it = permanent->getCounters().cbegin(); it != permanent->getCounters().cend(); ++it) {
            const QString type = permanent->getCounterType(it.key());
            if (type == QLatin1String("+1/+1")) {
                toughness += it.value();
            } else if (type == QLatin1String("-1/-1")) {
                toughness -= it.value();
            }
        }
        return {};
    }

    /// BOLSTER (CR 701.39): the creature the caster controls with the least toughness, chosen at resolution. Ties are
    /// asked of the caster. A creature whose toughness can't be read refuses, since it might be the least.
    static QString planBolster(const EffectPlanContext &ctx, QList<Subject> &subjects, bool &asked)
    {
        const rules::ValidSelector creature = rules::ValidSelector::parse(QStringLiteral("Creature.YouCtrl"));
        Server_CardZone *table = ctx.library ? ctx.caster->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!table) {
            return QStringLiteral("bolster is not resolved by the server here; put the counters on by hand");
        }
        QList<Server_Card *> least;
        int lowest = 0;
        for (Server_Card *permanent : serverrules::permanentsOf(ctx.caster)) {
            const rules::Match m = creature.matches(serverrules::factsOf(
                *ctx.library, permanent, true, ctx.sourcePermanent && permanent == ctx.sourcePermanent,
                ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == permanent));
            if (m == rules::Match::Unknown) {
                return QStringLiteral("can't tell whether %1 is a creature; bolster by hand").arg(nameOf(permanent));
            }
            if (m != rules::Match::Yes || (ctx.isLeaving && ctx.isLeaving(permanent))) {
                continue;
            }
            int toughness = 0;
            if (const QString reason = effectiveToughness(ctx, permanent, toughness); !reason.isEmpty()) {
                return reason;
            }
            if (least.isEmpty() || toughness < lowest) {
                least = {permanent};
                lowest = toughness;
            } else if (toughness == lowest) {
                least.append(permanent);
            }
        }
        if (least.size() > kMaxChoices) {
            return QStringLiteral("too many creatures tie for the least toughness; bolster by hand");
        }
        if (least.size() <= 1) {
            if (!least.isEmpty()) {
                subjects.append({least.first(), ctx.caster});
            }
            return {};
        }
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickCards;
        prompt.responderId = ctx.caster->getPlayerId();
        prompt.text = QStringLiteral("Bolster: choose a creature with the least toughness (%1)").arg(lowest);
        for (Server_Card *permanent : least) {
            PromptOption o;
            o.key = QStringLiteral("c%1:%2").arg(ctx.caster->getPlayerId()).arg(permanent->getId());
            o.label = nameOf(permanent);
            o.playerId = ctx.caster->getPlayerId();
            o.zoneName = ZoneNames::TABLE;
            o.cardId = permanent->getId();
            prompt.options.append(o);
        }
        QStringList keys;
        if (!ctx.ask || !ctx.ask(prompt, keys)) {
            asked = true;
            return {}; // asked: the resolver reports the question
        }
        for (int i = 0; i < least.size(); ++i) {
            if (prompt.options.at(i).key == keys.value(0)) {
                subjects.append({least.at(i), ctx.caster});
            }
        }
        return {};
    }

    /// PUTCOUNTER-EACH: the kinds and numbers of counters on the EachFromSource$ card. A card that has left is read
    /// from what the trigger's event saw (CR 608.2h).
    static QString
    sourceCounters(const rules::ScriptAbility &link, const EffectPlanContext &ctx, QMap<QString, int> &kinds)
    {
        const bool self = link.param(QStringLiteral("EachFromSource")).trimmed() == QLatin1String("Self");
        const Server_Card *source = self ? ctx.sourcePermanent : ctx.triggeredCard;
        if (source && source->getZone() && source->getZone()->getName() == ZoneNames::TABLE) {
            for (auto it = source->getCounters().cbegin(); it != source->getCounters().cend(); ++it) {
                if (it.value() <= 0) {
                    continue;
                }
                const QString type = source->getCounterType(it.key());
                if (type.isEmpty()) {
                    return QStringLiteral("%1 has a counter of an unknown kind; put the counters on by hand")
                        .arg(nameOf(source));
                }
                kinds[type] += it.value();
            }
            return {};
        }
        if (!self && ctx.spell) {
            if (const auto &seen = ctx.spell->getOfferedEvent().cardLki; seen && seen->countersKnown) {
                for (auto it = seen->counters.cbegin(); it != seen->counters.cend(); ++it) {
                    if (it.value() > 0) {
                        kinds[it.key()] += it.value();
                    }
                }
                return {};
            }
        }
        return QStringLiteral("the server doesn't know what counters that card had; put them on by hand");
    }

    QString planRemoveAll(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        if (ctx.targeted || !ctx.library) {
            return QStringLiteral("RemoveCounterAll is not resolved by the server here; remove the counters by hand");
        }
        if (const QString reason = effectsupport::stunRemovalRefusal(ctx.game, *ctx.library, ctx.players, link);
            !reason.isEmpty()) {
            return reason;
        }
        const bool allKinds = link.param(QStringLiteral("AllCounterTypes")).trimmed() == QLatin1String("True");
        const bool allOfKind = link.param(QStringLiteral("AllCounters")).trimmed() == QLatin1String("True");
        const QString kind = allKinds ? QString() : link.param(QStringLiteral("CounterType")).trimmed();
        int number = -1;
        if (!allKinds && !allOfKind) {
            bool ok = true;
            // CounterNum$ defaults to one, like Forge's RemoveCounterAll.
            if (link.has(QStringLiteral("CounterNum"))) {
                number = link.param(QStringLiteral("CounterNum")).trimmed().toInt(&ok);
            } else {
                number = 1;
            }
            if (!ok || number < 1) {
                return QStringLiteral("this effect has no counter amount the server can read");
            }
        }
        const QString valid = link.param(QStringLiteral("ValidCards"));
        const rules::ValidSelector selector = rules::ValidSelector::parse(valid);
        if (!selector.unsupported.isEmpty()) {
            return QStringLiteral("ValidCards$ %1 is not resolved by the server yet").arg(valid);
        }
        QList<RemoveCounterAllEffect::Entry> entries;
        // ZONE-FILTER: `ValidZone$ Exile` scans exile (suspended cards) instead of the battlefield.
        const QString scanZone = link.param(QStringLiteral("ValidZone")).trimmed() == QLatin1String("Exile")
                                     ? QString::fromLatin1(ZoneNames::EXILE)
                                     : QString::fromLatin1(ZoneNames::TABLE);
        for (Server_Player *p : ctx.players) {
            Server_CardZone *table = p->getZones().value(scanZone);
            for (Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
                if (!serverrules::exists(permanent)) {
                    continue; // phased out
                }
                rules::CardFacts facts = serverrules::factsOf(
                    *ctx.library, permanent, p == ctx.caster, ctx.sourcePermanent && permanent == ctx.sourcePermanent,
                    ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == permanent);
                // `Card.IsRemembered`: what this resolve remembered (e.g. cards chosen by an earlier link).
                facts.rememberedKnown = ctx.remembered && ctx.remembered->produced;
                facts.isRemembered = facts.rememberedKnown && ctx.remembered->cards.contains(permanent);
                if (scanZone != QLatin1String(ZoneNames::TABLE)) {
                    // Outside the battlefield the zone's player owns the card (`Card.YouOwn`).
                    facts.ownerKnown = true;
                    facts.youOwn = p == ctx.caster;
                }
                const rules::Match m = selector.matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                        .arg(nameOf(permanent), valid);
                }
                if (m != rules::Match::Yes) {
                    continue;
                }
                bool holds = false;
                if (kind.isEmpty()) {
                    for (auto it = permanent->getCounters().cbegin(); it != permanent->getCounters().cend(); ++it) {
                        if (it.value() > 0) {
                            holds = true;
                            break;
                        }
                    }
                } else {
                    const int id = permanent->counterIdForType(kind);
                    holds = id >= 0 && permanent->getCounter(id) > 0;
                }
                if (!holds) {
                    continue;
                }
                if (ctx.isLeaving && ctx.isLeaving(permanent)) {
                    return QStringLiteral("%1 is leaving the battlefield; remove its counters by hand")
                        .arg(nameOf(permanent));
                }
                if (entries.size() >= kMaxChoices * 5) {
                    return QStringLiteral("too many permanents hold counters; remove them by hand");
                }
                entries.append({permanent, p});
            }
        }
        if (!entries.isEmpty()) {
            out.effects.append(std::make_shared<RemoveCounterAllEffect>(entries, kind, number, scanZone));
        }
        return {};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("RemoveCounterAll")) {
            return planRemoveAll(link, ctx, out);
        }
        if (putsOnPlayers(link)) {
            return planPlayers(link, ctx, out);
        }
        const bool adapt = link.has(QStringLiteral("Adapt"));
        const bool monstrosity = link.has(QStringLiteral("Monstrosity"));
        const bool bolster = link.has(QStringLiteral("Bolster"));
        const QString amountKey = adapt         ? QStringLiteral("Adapt")
                                  : monstrosity ? QStringLiteral("Monstrosity")
                                  : bolster     ? QStringLiteral("Bolster")
                                                : QStringLiteral("CounterNum");
        const bool fromSource = link.has(QStringLiteral("EachFromSource"));
        const bool eachExisting = link.param(QStringLiteral("EachExistingCounter")).trimmed() == QLatin1String("True");
        // CounterNumPerDefined$: every subject has its own amount, worked out with that subject as the source.
        const bool perDefined = link.has(QStringLiteral("CounterNumPerDefined"));
        int count = 0;
        if (perDefined) {
            count = 1; // the real amounts are read per subject below
        } else if (!effectsupport::amountOf(link, amountKey, ctx, &count, QStringLiteral("1"))) {
            return QStringLiteral("this effect has no counter amount the server can read");
        }
        // A producer that puts nothing still produces an (empty) remembered list for a later Defined$ Remembered.
        // RememberAmount remembers the number of counters that really landed (Forge's counter table total); a link
        // that resolved with none leaves the earlier number, or a known 0 when there is none.
        const bool rememberAmount = link.param(QStringLiteral("RememberAmount")).trimmed() == QLatin1String("True");
        const auto markProduced = [&](int amountPut = 0) {
            const bool wantsRemember = link.param(QStringLiteral("RememberCards")).trimmed() == QLatin1String("True") ||
                                       link.param(QStringLiteral("RememberPut")).trimmed() == QLatin1String("True");
            if (wantsRemember && ctx.remembered) {
                ctx.remembered->produced = true;
            }
            if (rememberAmount && ctx.remembered) {
                ctx.remembered->produced = true;
                if (amountPut > 0) {
                    ctx.remembered->amount = ctx.remembered->amount.value_or(0) + amountPut;
                } else if (!ctx.remembered->amount) {
                    ctx.remembered->amount = 0;
                }
            }
        };
        const bool upToLink = link.has(QStringLiteral("UpTo")) && !bolster;
        if (count <= 0) {
            if (bolster || upToLink) {
                markProduced();
                return {}; // bolster 0 or "up to 0" (an X that is 0): nothing to put on
            }
            return QStringLiteral("this effect has no counter amount the server can read");
        }

        // The subject: a picked permanent, the arrows' permanents, or Defined$ (Self when absent).
        QList<Subject> subjects;
        // CHOICES-PICK: the per-subject counter split of a divided pick (splitChosen says shares holds it).
        QList<int> shares;
        bool splitChosen = false;
        if (bolster) {
            bool asked = false;
            if (const QString reason = planBolster(ctx, subjects, asked); !reason.isEmpty() || subjects.isEmpty()) {
                if (reason.isEmpty() && !asked) {
                    markProduced();
                }
                return reason; // a refusal, a question asked, or no creature to bolster
            }
        } else if (link.has(QStringLiteral("Choices"))) {
            // FOR-COLOR: `ForColor$ True` makes one pass per colour, with ChosenColor read as that colour (Forge
            // resolves the link once per colour); a plain pick is the one pass with no colour.
            const bool forColor = link.param(QStringLiteral("ForColor")).trimmed() == QLatin1String("True");
            const QStringList passes =
                forColor ? QStringList{QStringLiteral("White"), QStringLiteral("Blue"), QStringLiteral("Black"),
                                       QStringLiteral("Red"), QStringLiteral("Green")}
                         : QStringList{QString()};
            for (const QString &colorWord : passes) {
                QString valid = link.param(QStringLiteral("Choices"));
                if (!colorWord.isEmpty()) {
                    valid.replace(QStringLiteral("ChosenColor"), colorWord);
                }
                const rules::ValidSelector selector = rules::ValidSelector::parse(valid);
                if (!ctx.library || !selector.unsupported.isEmpty()) {
                    return QStringLiteral("Choices$ %1 is not resolved by the server yet").arg(valid);
                }
                // The support check lets a target stand beside Choices$ only as the player whose permanents are picked.
                if (link.has(QStringLiteral("ValidTgts"))) {
                    if (!ctx.targeted) {
                        return {}; // TargetMin$ 0 with nothing chosen: it resolves doing nothing
                    }
                    const rules::TargetSpec spec = rules::TargetSpec::parse(link.param(QStringLiteral("ValidTgts")));
                    if (ctx.targets.size() != 1 || !ctx.targets.first().player || ctx.targets.first().card ||
                        !ctx.targetPlayer) {
                        return QStringLiteral("this effect needs a targeted player; put the counters on by hand");
                    }
                    if (spec.players == rules::TargetSpec::OpponentsOnly && ctx.targetPlayer == ctx.caster) {
                        return QStringLiteral("this effect targets an opponent, not you");
                    }
                }
                // ACTING-PLAYER: `Chooser$` names the player who answers the pick (the caster when it is left out).
                Server_Player *pickChooser = nullptr;
                bool chooserPending = false;
                // `Defined$ ChosenPlayer` (Gluntch) names the player an earlier link chose as the one who picks and
                // places.
                const bool chosenPlayerPicks =
                    !link.has(QStringLiteral("Chooser")) &&
                    link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("ChosenPlayer");
                if (chosenPlayerPicks) {
                    if (!ctx.chosenPlayer || ctx.chosenPlayer->getConceded()) {
                        return QStringLiteral("can't tell who chooses (ChosenPlayer); resolve it by hand");
                    }
                    pickChooser = ctx.chosenPlayer;
                } else if (const QString why =
                               effecthandlers::chooserOrAsk(link, ctx, ctx.caster, pickChooser, chooserPending);
                           !why.isEmpty()) {
                    return why;
                }
                if (chooserPending) {
                    return {}; // asked: the resolver reports the question
                }
                PromptSpec prompt;
                prompt.kind = PromptSpec::PickCards;
                prompt.responderId = pickChooser ? pickChooser->getPlayerId() : ctx.caster->getPlayerId();
                prompt.text = link.has(QStringLiteral("ChoiceTitle"))
                                  ? link.param(QStringLiteral("ChoiceTitle")).trimmed()
                                  : QStringLiteral("Choose a permanent to put the counters on");
                if (!colorWord.isEmpty()) {
                    prompt.text.replace(QStringLiteral("chosenColor"), colorWord.toLower());
                }
                QMap<QString, Subject> byKey;
                for (Server_Player *p : ctx.players) {
                    for (Server_Card *permanent : serverrules::permanentsOf(p)) {
                        rules::CardFacts facts = serverrules::factsOf(
                            *ctx.library, permanent, p == ctx.caster,
                            ctx.sourcePermanent && permanent == ctx.sourcePermanent,
                            ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == permanent);
                        facts.chosenPlayerKnown = ctx.chosenPlayer != nullptr;
                        facts.controlledByChosenPlayer = ctx.chosenPlayer == p;
                        facts.targetPlayerKnown = ctx.targetPlayer != nullptr;
                        facts.controlledByTarget = ctx.targetPlayer == p;
                        const rules::Match m = selector.matches(facts);
                        if (m == rules::Match::Unknown) {
                            return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                                .arg(nameOf(permanent), valid);
                        }
                        if (m != rules::Match::Yes || (ctx.isLeaving && ctx.isLeaving(permanent))) {
                            continue;
                        }
                        PromptOption o;
                        o.key = QStringLiteral("c%1:%2").arg(p->getPlayerId()).arg(permanent->getId());
                        o.label = nameOf(permanent);
                        o.playerId = p->getPlayerId();
                        o.zoneName = ZoneNames::TABLE;
                        o.cardId = permanent->getId();
                        prompt.options.append(o);
                        byKey.insert(o.key, {permanent, p});
                    }
                }
                if (prompt.options.size() > kMaxChoices) {
                    return QStringLiteral("too many permanents to choose from; put the counters on by hand");
                }
                // CHOICES-PICK: ChoiceAmount$ caps the pick (each picked permanent gets counters), MinChoiceAmount$
                // is the least each gets when DividedAsYouChoose$ splits a total, and ChoiceOptional$ lets the player
                // decline.
                const bool divided = link.has(QStringLiteral("DividedAsYouChoose"));
                splitChosen = divided;
                int total = 0;
                if (divided && !effectsupport::amountOf(link, QStringLiteral("DividedAsYouChoose"), ctx, &total,
                                                        QStringLiteral("0"))) {
                    return QStringLiteral("this effect has no divided amount the server can read");
                }
                int splitMin = 1;
                if (link.has(QStringLiteral("MinChoiceAmount")) &&
                    !effectsupport::amountOf(link, QStringLiteral("MinChoiceAmount"), ctx, &splitMin,
                                             QStringLiteral("0"))) {
                    return QStringLiteral("this effect has no minimum the server can read");
                }
                int most = divided ? int(prompt.options.size()) : 1;
                if (link.has(QStringLiteral("ChoiceAmount")) &&
                    !effectsupport::amountOf(link, QStringLiteral("ChoiceAmount"), ctx, &most, QStringLiteral("1"))) {
                    return QStringLiteral("this effect has no pick amount the server can read");
                }
                most = qMin(most, int(prompt.options.size()));
                if (divided && splitMin > 0) {
                    most = qMin(most, total / splitMin);
                }
                const bool optional = link.param(QStringLiteral("ChoiceOptional")).trimmed() == QLatin1String("True");
                int least = 1;
                if (divided) {
                    least = splitMin > 0 ? 1 : 0;
                } else if (optional || link.param(QStringLiteral("MinChoiceAmount")).trimmed() == QLatin1String("0")) {
                    least = 0;
                }
                least = qMin(least, most);
                prompt.min = least;
                prompt.max = most;
                QList<Subject> picked;
                if (most > 0) {
                    if (prompt.options.size() == 1 && least == 1 && most == 1) {
                        picked.append(byKey.value(prompt.options.first().key));
                    } else {
                        QStringList keys;
                        if (!ctx.ask || !ctx.ask(prompt, keys)) {
                            return {}; // asked: the resolver reports the question
                        }
                        for (const QString &key : keys) {
                            const Subject subject = byKey.value(key);
                            const bool seen = std::any_of(picked.cbegin(), picked.cend(),
                                                          [&](const Subject &s) { return s.card == subject.card; });
                            if (subject.card && !seen) {
                                picked.append(subject);
                            }
                        }
                    }
                }
                if (divided && !picked.isEmpty() && total > 0) {
                    // The split: one amount per picked permanent, each at least splitMin, together the total.
                    PromptSpec divide;
                    divide.kind = PromptSpec::Divide;
                    divide.responderId = pickChooser ? pickChooser->getPlayerId() : ctx.caster->getPlayerId();
                    divide.total = total;
                    divide.min = splitMin;
                    divide.text = QStringLiteral("Divide %1 counters among the chosen permanents").arg(total);
                    for (const Subject &subject : picked) {
                        PromptOption o;
                        o.key =
                            QStringLiteral("c%1:%2").arg(subject.controller->getPlayerId()).arg(subject.card->getId());
                        o.label = nameOf(subject.card);
                        o.playerId = subject.controller->getPlayerId();
                        o.zoneName = ZoneNames::TABLE;
                        o.cardId = subject.card->getId();
                        divide.options.append(o);
                    }
                    QStringList amounts;
                    if (!ctx.ask || !ctx.ask(divide, amounts)) {
                        return {}; // asked: the resolver reports the question
                    }
                    for (int i = 0; i < picked.size(); ++i) {
                        shares.append(amounts.value(i).toInt());
                    }
                } else if (divided) {
                    for (int i = 0; i < picked.size(); ++i) {
                        shares.append(0);
                    }
                }
                subjects.append(picked);
            }
        } else if (ctx.targeted) {
            QList<EffectTarget> named = ctx.targets;
            if (named.isEmpty() && ctx.targetCard) {
                named.append({ctx.targetPlayer, ctx.targetCard, ctx.targetController});
            }
            const bool existing =
                link.param(QStringLiteral("CounterType")).trimmed() == QLatin1String("ExistingCounter");
            if (existing && named.size() == 1 && named.first().player && !named.first().card) {
                return planExistingOnPlayer(link, ctx, named.first().player, count, rememberAmount, !eachExisting, out);
            }
            for (const EffectTarget &each : named) {
                if (!each.card || !each.controller) {
                    return QStringLiteral("this spell targets a player, not a card");
                }
                if (ctx.isLeaving && ctx.isLeaving(each.card)) {
                    return QStringLiteral("%1 is leaving the battlefield; put the counters on by hand")
                        .arg(nameOf(each.card));
                }
                subjects.append({each.card, each.controller});
            }
        } else {
            const QString defined =
                link.has(QStringLiteral("Defined")) ? link.param(QStringLiteral("Defined")) : QStringLiteral("Self");
            QList<EffectTarget> named;
            if (const QString reason =
                    definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx, ZoneNames::TABLE, named);
                !reason.isEmpty()) {
                return reason;
            }
            for (const EffectTarget &each : named) {
                subjects.append({each.card, each.controller});
            }
        }

        QList<int> perAmounts;
        if (perDefined) {
            const QString expr = link.param(QStringLiteral("CounterNumPerDefined"));
            for (const Subject &subject : subjects) {
                EffectPlanContext each = ctx;
                each.sourcePermanent = subject.card;
                int amount = 0;
                if (!effectsupport::evalAmount(expr, each, &amount)) {
                    return QStringLiteral("this effect has no counter amount the server can read");
                }
                perAmounts.append(qMax(0, amount));
            }
        }

        // CHOICES-PICK: UpTo$ True asks how many counters to put, from zero to CounterNum$, never past MaxFromEffect$
        // counters of the kind in total on the permanent.
        if (upToLink) {
            const QStringList kinds = link.param(QStringLiteral("CounterType")).split(QLatin1Char(','));
            const QString kind = kinds.size() == 1 ? kinds.first().trimmed() : QString();
            if (subjects.size() != 1 || kind.isEmpty() || kind == QLatin1String("Any") ||
                kind == QLatin1String("All")) {
                return QStringLiteral(
                    "this \"up to\" counter effect is not resolved by the server here; put the counters on by hand");
            }
            Subject &only = subjects.first();
            const int counterId = only.card->counterIdForType(kind);
            if (counterId < 0) {
                return QStringLiteral("%1 can't hold another kind of counter (%2); put the counters on by hand")
                    .arg(nameOf(only.card), kind);
            }
            int cap = count;
            if (link.has(QStringLiteral("MaxFromEffect"))) {
                int most = 0;
                if (!effectsupport::amountOf(link, QStringLiteral("MaxFromEffect"), ctx, &most, QStringLiteral("0")) ||
                    most < 0) {
                    return QStringLiteral("this effect's maximum is not a number the server can read");
                }
                cap = qMin(cap, most - only.card->getCounter(counterId));
            }
            if (cap <= 0) {
                markProduced();
                return {}; // already at the maximum
            }
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickAmounts;
            prompt.responderId = ctx.caster->getPlayerId();
            prompt.min = 0;
            prompt.max = cap;
            prompt.text = QStringLiteral("Choose how many %1 counters to put on %2 (up to %3)")
                              .arg(kind, nameOf(only.card))
                              .arg(cap);
            PromptOption o;
            o.key = QStringLiteral("c%1:%2").arg(only.controller->getPlayerId()).arg(only.card->getId());
            o.label = nameOf(only.card);
            o.playerId = only.controller->getPlayerId();
            o.zoneName = ZoneNames::TABLE;
            o.cardId = only.card->getId();
            o.max = cap;
            prompt.options.append(o);
            QStringList amounts;
            if (!ctx.ask || !ctx.ask(prompt, amounts)) {
                return {}; // asked: the resolver reports the question
            }
            count = amounts.value(0).toInt();
            if (count <= 0) {
                markProduced();
                return {}; // the player chose none
            }
        }

        // The kind: fixed for Adapt and Monstrosity, else the one CounterType$ names or the caster picks from the list.
        // CounterTypes$ and EachFromSource$ put several kinds, each with its own number.
        QMap<QString, int> placed;
        if (link.has(QStringLiteral("TriggeredCounterMap"))) {
            // TRIGGERED-COUNTER-MAP: the kind and number the trigger's event saw (one event per kind of counter put).
            const TriggerEventRecord *seen =
                ctx.spell && ctx.spell->isOfferedTrigger() ? &ctx.spell->getOfferedEvent() : nullptr;
            if (!seen || seen->addedCounterType.isEmpty() || seen->amount <= 0) {
                return QStringLiteral("the server doesn't know which counters were put on; put them on by hand");
            }
            placed[seen->addedCounterType] += seen->amount;
        } else if (fromSource) {
            if (!subjects.isEmpty()) {
                if (const QString reason = sourceCounters(link, ctx, placed); !reason.isEmpty()) {
                    return reason;
                }
            }
        } else if (link.has(QStringLiteral("CounterTypes"))) {
            for (const QString &kind : link.param(QStringLiteral("CounterTypes")).split(QLatin1Char(','))) {
                if (kind.trimmed() != QLatin1String("ChosenFromList")) {
                    placed[kind.trimmed()] += count;
                    continue;
                }
                // The caster picks one kind from TypeList$ (once, whatever the number of permanents).
                if (subjects.isEmpty()) {
                    markProduced();
                    return {}; // nothing to put them on, so nothing to ask
                }
                PromptSpec prompt;
                prompt.kind = PromptSpec::PickMode;
                prompt.responderId = ctx.caster->getPlayerId();
                prompt.min = 1;
                prompt.max = 1;
                prompt.text = QStringLiteral("Choose a kind of counter to put on");
                for (const QString &listed : link.param(QStringLiteral("TypeList")).split(QLatin1Char(','))) {
                    PromptOption o;
                    o.key = listed.trimmed();
                    o.label = listed.trimmed();
                    prompt.options.append(o);
                }
                QStringList keys;
                if (!ctx.ask || !ctx.ask(prompt, keys)) {
                    return {}; // asked: the resolver reports the question
                }
                placed[keys.value(0)] += count;
            }
        } else if (eachExisting) {
            // COUNTERS-EXISTING: one counter of each kind already on the subject. Several subjects would need a
            // different kind set each, which the shared placed map does not carry.
            if (subjects.size() != 1) {
                return QStringLiteral(
                    "one permanent at a time is needed for each existing counter kind; do it by hand");
            }
            const Server_Card *subject = subjects.first().card;
            for (auto it = subject->getCounters().cbegin(); it != subject->getCounters().cend(); ++it) {
                if (it.value() > 0) {
                    placed[subject->getCounterType(it.key())] += count;
                }
            }
        } else if (link.param(QStringLiteral("CounterType")).trimmed() == QLatin1String("ExistingCounter")) {
            // One kind the permanent already has, picked by the caster; a permanent with none gets nothing.
            QStringList kinds;
            for (const Subject &subject : subjects) {
                for (auto it = subject.card->getCounters().cbegin(); it != subject.card->getCounters().cend(); ++it) {
                    const QString kind = subject.card->getCounterType(it.key());
                    if (it.value() > 0 && kind.isEmpty()) {
                        return QStringLiteral("%1 has a counter of an unnamed kind; put the counter on by hand")
                            .arg(nameOf(subject.card));
                    }
                    if (it.value() > 0 && !kinds.contains(kind)) {
                        kinds.append(kind);
                    }
                }
            }
            if (!kinds.isEmpty()) {
                QString picked;
                if (!pickExistingKind(ctx, kinds, picked)) {
                    return {}; // asked: the resolver reports the question
                }
                placed.insert(picked, count);
            }
        } else {
            QString type = kPlusCounter;
            if (!adapt && !monstrosity && !bolster) {
                QStringList kinds;
                for (const QString &kind : link.param(QStringLiteral("CounterType")).split(QLatin1Char(','))) {
                    kinds.append(kind.trimmed());
                }
                if (kinds.size() == 1) {
                    type = kinds.first();
                } else if (link.has(QStringLiteral("RandomType"))) {
                    // RANDOM-UNIQUE-TYPE: a random kind from the list that the permanent does not hold yet.
                    if (subjects.size() != 1 || !rng) {
                        return QStringLiteral("one permanent is needed for a random kind of counter; do it by hand");
                    }
                    const Server_Card *subject = subjects.first().card;
                    QStringList left;
                    for (const QString &kind : kinds) {
                        const int id = subject->counterIdForType(kind);
                        if (id < 0) {
                            return QStringLiteral("%1 can't hold another kind of counter (%2); put the counters on "
                                                  "by hand")
                                .arg(nameOf(subject), kind);
                        }
                        if (subject->getCounter(id) <= 0) {
                            left.append(kind);
                        }
                    }
                    if (left.isEmpty()) {
                        markProduced();
                        return {}; // it holds every kind already
                    }
                    type = left.at(static_cast<int>(rng->rand(0, static_cast<int>(left.size()) - 1)));
                } else if (subjects.isEmpty()) {
                    markProduced();
                    return {}; // nothing to put them on, so nothing to ask
                } else {
                    PromptSpec prompt;
                    prompt.kind = PromptSpec::PickMode;
                    prompt.responderId = ctx.caster->getPlayerId();
                    prompt.min = 1;
                    prompt.max = 1;
                    prompt.text = QStringLiteral("Choose a kind of counter to put on");
                    for (const QString &kind : kinds) {
                        PromptOption o;
                        o.key = kind;
                        o.label = kind;
                        prompt.options.append(o);
                    }
                    QStringList keys;
                    if (!ctx.ask || !ctx.ask(prompt, keys)) {
                        return {}; // asked: the resolver reports the question
                    }
                    type = keys.value(0);
                }
            }
            placed.insert(type, count);
        }
        const bool rememberAll = link.param(QStringLiteral("RememberCards")).trimmed() == QLatin1String("True");
        const bool rememberPut = link.param(QStringLiteral("RememberPut")).trimmed() == QLatin1String("True");
        if (subjects.isEmpty() || placed.isEmpty()) {
            markProduced(); // it remembers nothing, but it is the producer
            return {};
        }
        for (const Subject &subject : subjects) {
            for (auto it = placed.cbegin(); it != placed.cend(); ++it) {
                if (subject.card->counterIdForType(it.key()) < 0) {
                    return QStringLiteral("%1 can't hold another kind of counter (%2); put the counters on by hand")
                        .arg(nameOf(subject.card), it.key());
                }
            }
        }
        if (ctx.library) {
            if (const Server_Card *replacer = effectsupport::blockingReplacer(
                    *ctx.library, ctx.players, rules::ReplacementSpec::AddCounterEvent)) {
                return QStringLiteral("%1 changes how this happens; resolve it by hand").arg(nameOf(replacer));
            }
        }
        Server_Player *placer = nullptr;
        if (const QString why = definedresolver::resolvePlacer(link, ctx, placer); !why.isEmpty()) {
            return why;
        }
        int totalAdded = 0; // counters that really land, for RememberAmount
        for (auto it = placed.cbegin(); it != placed.cend(); ++it) {
            for (int i = 0; i < subjects.size(); ++i) {
                Subject &subject = subjects[i];
                // CHOICES-PICK: a divided pick gives each chosen permanent its own share of the total.
                const int base = perDefined ? perAmounts.value(i, 0) : splitChosen ? shares.value(i, 0) : it.value();
                // COUNTER-REPLACE: "that many plus one", doubling and the like, per permanent that gets the counters.
                subject.count = ctx.library
                                    ? effectsupport::replacedCounterCount(*ctx.library, ctx.players, subject.card,
                                                                          subject.controller, it.key(), base,
                                                                          placer ? placer : ctx.caster)
                                    : base;
                totalAdded += subject.count;
            }
            out.effects.append(std::make_shared<CounterDefinedEffect>(subjects, it.key(), adapt, monstrosity, count,
                                                                      placer ? placer->getPlayerId() : -1));
            // RememberCards$ remembers every subject; RememberPut$ those this kind of counter lands on (a counter
            // prevention can cut it to none). Planning-time bookkeeping, undone with the resolve's plan.
            if (ctx.remembered && (rememberAll || rememberPut)) {
                for (const Subject &subject : subjects) {
                    if ((rememberAll || subject.count > 0) && !ctx.remembered->cards.contains(subject.card)) {
                        ctx.remembered->cards.append(subject.card);
                    }
                }
            }
        }
        if (link.param(QStringLiteral("RememberCostMana")).trimmed() == QLatin1String("True") && ctx.spell &&
            !ctx.spell->getManaSpent().isEmpty()) {
            out.effects.append(std::make_shared<NoteCostManaEffect>(subjects, ctx.spell->getManaSpent()));
        }
        markProduced(totalAdded);
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        const Server_Card *permanent = table ? table->getCard(step.cardId) : nullptr;
        if (!permanent) {
            return QStringLiteral("a monstrous permanent is no longer on the battlefield");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        if (Server_Card *permanent = table ? table->getCard(step.cardId) : nullptr) {
            permanent->setMonstrous(false);
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeCounterDefinedHandler()
{
    return std::make_shared<CounterDefinedHandler>();
}
