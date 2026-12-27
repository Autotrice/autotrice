// RollDice and FlipCoin: the resolve side. The support side is libcockatrice/rules/effects/dice.cpp.
//
// The roll itself happens while the resolver expands the chain (server_card_effects.cpp): the result picks the
// sub-ability that is spliced in, so it is needed before anything runs. The resolver hands the link on with the
// result in RolledValue. This handler only announces it to every player, with the ordinary Event_RollDie the manual
// roll and coin-flip actions use (a coin is a two-sided die: 1 heads, 2 tails). Undo reverts the effects of the
// result's sub-ability through their own steps; the roll stays in the log and is never rolled again by an undo.
//
// ResultSVar$: the handler also stores the result under that SVar name in the plan context, so the amounts of the
// links planned after it (`LifeAmount$ Result`, `NumAtt$ +X`, `SVar$Result/Minus.1`) read the number rolled.

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_card_effects.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "../server_trigger_offers.h"
#include "server_response_containers.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QVariantList>
#include <libcockatrice/protocol/pb/event_game_say.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/roll_adjust_static.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

class RollEffect : public PlannedEffect
{
public:
    RollEffect(Server_Player *_roller,
               int _sides,
               int _value,
               bool _isDie,
               QList<int> _dice,
               QList<int> _kept,
               bool _called,
               int _highest,
               QList<EndOfTurnBuff> _basePt,
               int _hostPlayerId = -1,
               int _hostCardId = -1,
               bool _storeAll = false,
               QList<QPair<int, int>> _rerolls = {},
               QStringList _adjusts = {})
        : roller(_roller), sides(_sides), value(_value), highest(_highest), isDie(_isDie), dice(std::move(_dice)),
          kept(std::move(_kept)), called(_called), basePt(std::move(_basePt)), hostPlayerId(_hostPlayerId),
          hostCardId(_hostCardId), storeAll(_storeAll), rerolls(std::move(_rerolls)), adjusts(std::move(_adjusts))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undo) override
    {
        payAdjustments(ges, undo);
        Event_RollDie event;
        event.set_sides(static_cast<uint32_t>(sides));
        event.set_value(static_cast<uint32_t>(value));
        if (dice.isEmpty()) {
            event.add_values(static_cast<uint32_t>(value));
        }
        for (const int one : std::as_const(dice)) {
            event.add_values(static_cast<uint32_t>(one));
        }
        ges.enqueueGameEvent(event, roller->getPlayerId());
        // Mode$ RolledDie: a die was rolled (a coin flip is not one). The result rides as the event amount.
        // Each kept die of a multi-die roll is a roll of its own for the trigger: an ignored die (advantage,
        // IgnoreLower$) was announced but is considered never to have happened (CR 706.6), so it neither triggers
        // nor advances the Number$ ordinal.
        Server_Game *game = roller->getGame();
        // StoreResults$ / RerollResults$: the dice stay on the host permanent (Count$MaxSameStoredRolls reads them).
        if (game && hostCardId >= 0 && (storeAll || !rerolls.isEmpty())) {
            Server_AbstractPlayer *owner = game->getPlayer(hostPlayerId);
            Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            Server_Card *host = table ? table->getCard(hostCardId, nullptr) : nullptr;
            if (host) {
                const QList<int> before = host->getStoredDice();
                QList<int> after = storeAll ? (kept.isEmpty() ? dice : kept) : before;
                for (const auto &[index, one] : std::as_const(rerolls)) {
                    if (index >= 0 && index < after.size()) {
                        after[index] = one;
                    }
                }
                host->setStoredDice(after);
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::Handler;
                step.handler = QStringLiteral("Dice");
                step.playerId = hostPlayerId;
                step.cardId = hostCardId;
                QVariantList old;
                for (const int one : before) {
                    old.append(one);
                }
                step.data.insert(QStringLiteral("storedBefore"), old);
                undo.append(step);
            }
        }
        // The base P/T an exchanged die result set (one buff per card, so each can carry its own player).
        for (const EndOfTurnBuff &buff : std::as_const(basePt)) {
            if (!game) {
                break;
            }
            game->addEotBuffs({buff});
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::Handler;
            step.handler = QStringLiteral("Dice");
            step.playerId = buff.targetPlayerId;
            step.cardId = buff.targetCardId;
            step.addedBuffs = {buff};
            undo.append(step);
        }
        if (isDie && game && game->getAutomateCardEffects()) {
            if (dice.isEmpty()) {
                noteRoll(game, rules::TriggerSpec::Event::RolledDie, value);
            }
            const QList<int> &counted = kept.isEmpty() ? dice : kept;
            for (const int one : std::as_const(counted)) {
                noteRoll(game, rules::TriggerSpec::Event::RolledDie, one);
            }
            // Mode$ RolledDieOnce: the whole roll is one event, however many dice it had.
            noteRoll(game, rules::TriggerSpec::Event::RolledDieOnce, value);
        } else if (!isDie && game && game->getAutomateCardEffects()) {
            // Mode$ FlippedCoin: 1 heads is a won call, 2 tails a lost one; a flip nobody called has no winner (0).
            noteRoll(game, rules::TriggerSpec::Event::FlippedCoin, called ? value : 0);
        }
    }

private:
    void noteRoll(Server_Game *game, rules::TriggerSpec::Event kind, int amount) const
    {
        TriggerEvent event;
        event.kind = kind;
        event.controllerId = roller->getPlayerId();
        event.eventAmount = amount;
        event.rollSides = sides;
        event.rollHighest = kind == rules::TriggerSpec::Event::RolledDieOnce ? highest : -1;
        event.turnPlayerId = game->getActivePlayer();
        game->noteTriggerEvent(event);
    }

    /// Mode$ RollDiceIncrement: the costs paid to move the result (a +1/+1 counter off the holder, 1 life), each with
    /// its own undo step; a once-each-turn line also counts its use on the holder, which undo takes back.
    void payAdjustments(GameEventStorage &ges, QList<ResolveUndoStep> &undo)
    {
        Server_Game *game = roller->getGame();
        // Several counters off one holder are one undo step (a second step would find the first one's result stale).
        QHash<QString, int> removals;
        for (const QString &entry : std::as_const(adjusts)) {
            if (entry.contains(QStringLiteral(":C:"))) {
                removals[entry.section(':', 0, 1)] += 1;
            }
        }
        QSet<QString> removed;
        for (const QString &entry : std::as_const(adjusts)) {
            const QStringList parts = entry.split(':');
            if (parts.size() != 4) {
                continue;
            }
            Server_AbstractPlayer *owner = game ? game->getPlayer(parts.at(0).toInt()) : nullptr;
            Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            Server_Card *holder = table ? table->getCard(parts.at(1).toInt(), nullptr) : nullptr;
            if (!holder && parts.at(2) == QLatin1String("C")) {
                continue;
            }
            if (parts.at(2) == QLatin1String("C")) {
                const QString key = entry.section(':', 0, 1);
                const bool first = !removed.contains(key);
                removed.insert(key);
                const QString type = QStringLiteral("P1P1");
                const int counterId = holder->counterIdForType(type);
                const int before = holder->getCounter(counterId);
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::CardCounter;
                if (first && before > 0 &&
                    mutators::setCardCounter(ges, owner->getPlayerId(), table, holder, counterId,
                                             Server_Card::normalizeCounterType(type),
                                             qMax(0, before - removals.value(key)), &step)) {
                    step.playerId = owner->getPlayerId();
                    undo.append(step);
                }
            } else {
                ResolveUndoStep step;
                mutators::changeLife(roller, ges, -1, &step);
                undo.append(step);
            }
            if (holder && parts.at(3) == QLatin1String("1")) {
                const int epoch = game->getTurnEpoch();
                holder->addActivation(rules::rollAdjustActivationKey(), epoch, 1);
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::Handler;
                step.handler = QStringLiteral("Dice");
                step.playerId = owner->getPlayerId();
                step.cardId = holder->getId();
                step.data.insert(QStringLiteral("adjustEpoch"), epoch);
                undo.append(step);
            }
        }
    }

    Server_Player *roller;
    int sides;
    int value;
    int highest; ///< the highest die result, modifier included (TriggerCountMax$Result); -1 unknown
    bool isDie;
    QList<int> dice;
    QList<int> kept; ///< the dice that count after ignored ones are dropped; empty for a single-die roll
    bool called;
    QList<EndOfTurnBuff> basePt;
    int hostPlayerId;
    int hostCardId;
    bool storeAll;
    QList<QPair<int, int>> rerolls; ///< (stored index, new value) a reroll replaces
    QStringList adjusts;            ///< `playerId:cardId:C|L:once` entries of RollDiceIncrement costs
};

/// Planar dice are not used in Commander: a plain table line, no roll and no RolledDie trigger.
class PlanarDiceNotice : public PlannedEffect
{
public:
    PlanarDiceNotice(int _playerId, QString _message) : playerId(_playerId), message(std::move(_message))
    {
    }
    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override
    {
        Event_GameSay event;
        event.set_message(message.toStdString());
        ges.enqueueGameEvent(event, playerId);
    }

private:
    int playerId;
    QString message;
};

class DiceHandler : public EffectHandler
{
public:
    [[nodiscard]] QString family() const override
    {
        return QStringLiteral("Dice");
    }
    [[nodiscard]] QStringList apis() const override
    {
        return {QStringLiteral("RollDice"),   QStringLiteral("FlipCoin"),    QStringLiteral("RollPlanarDice"),
                QStringLiteral("Planeswalk"), QStringLiteral("ChaosEnsues"), QStringLiteral("BlankLine")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("BlankLine")) {
            return {}; // a spacer: nothing to do, the SubAbility chain still runs
        }
        if (link.api == QLatin1String("RollPlanarDice")) {
            if (!ctx.caster) {
                return QStringLiteral("this planar die roll has no player; resolve it by hand");
            }
            out.effects.append(std::make_shared<PlanarDiceNotice>(
                ctx.caster->getPlayerId(),
                QStringLiteral("%1: the planar die is not used in Commander; nothing happens")
                    .arg(ctx.spell ? ctx.spell->getName() : QStringLiteral("The planar die"))));
            return {};
        }
        if (link.api == QLatin1String("Planeswalk") || link.api == QLatin1String("ChaosEnsues")) {
            if (!ctx.caster) {
                return QStringLiteral("this effect has no player; resolve it by hand");
            }
            const QString what = link.api == QLatin1String("Planeswalk")
                                     ? QStringLiteral("would planeswalk, but there is no planar deck")
                                     : QStringLiteral("chaos ensues, but no plane is face up");
            out.effects.append(std::make_shared<PlanarDiceNotice>(
                ctx.caster->getPlayerId(),
                QStringLiteral("%1: %2").arg(ctx.spell ? ctx.spell->getName() : QStringLiteral("The effect"), what)));
            return {};
        }
        bool ok = false;
        const int value = link.param(rules::rolledParam()).toInt(&ok);
        if (!ok || !ctx.caster) {
            return QStringLiteral("this roll has no result to announce; resolve it by hand");
        }
        const rules::DiceSpec dice = rules::DiceSpec::parse(link);
        const QString stored = link.param(rules::rolledStoreParam());
        if (!dice.resultSVar.isEmpty() || !stored.isEmpty()) {
            auto svars = std::make_shared<QMap<QString, QString>>(ctx.svars ? *ctx.svars : QMap<QString, QString>());
            if (!dice.resultSVar.isEmpty()) {
                svars->insert(dice.resultSVar, QStringLiteral("Number$%1").arg(value));
                if (ctx.setSVar) {
                    ctx.setSVar(dice.resultSVar, QStringLiteral("Number$%1").arg(value));
                }
            }
            for (const QString &pair : stored.split(',', Qt::SkipEmptyParts)) {
                const int eq = pair.indexOf('=');
                if (eq > 0) {
                    svars->insert(pair.left(eq), QStringLiteral("Number$%1").arg(pair.mid(eq + 1).toInt()));
                    if (ctx.setSVar) {
                        ctx.setSVar(pair.left(eq), QStringLiteral("Number$%1").arg(pair.mid(eq + 1).toInt()));
                    }
                }
            }
            ctx.svars = svars.get();
            ctx.rolledSvars = svars;
        }
        QList<int> each;
        if (!dice.isCoin) {
            for (const QString &part : link.param(rules::rolledDiceParam()).split(',', Qt::SkipEmptyParts)) {
                each.append(part.toInt());
            }
        }
        QList<int> kept;
        if (!dice.isCoin) {
            for (const QString &part : link.param(rules::rolledKeptParam()).split(',', Qt::SkipEmptyParts)) {
                kept.append(part.toInt());
            }
        }
        // The roll announces every die as rolled (an ignored die was still rolled): Modifier$ only shifts the total
        // that picks the branch (and can take it below zero, which an unsigned die value can't carry).
        int announced = value;
        if (!each.isEmpty()) {
            announced = 0;
            for (const int one : std::as_const(each)) {
                announced += one;
            }
        }
        if (!dice.isCoin && each.isEmpty() && link.has(rules::rolledDiceParam())) {
            return {}; // no dice were rolled
        }
        bool hasHighest = false;
        const int highest = link.param(rules::rolledHighestParam()).toInt(&hasHighest);
        QList<EndOfTurnBuff> basePt;
        QStringList adjusts;
        for (const QString &entry : link.param(rules::rolledBasePtParam()).split(',', Qt::SkipEmptyParts)) {
            const QStringList parts = entry.split(':');
            if (parts.size() != 4) {
                return QStringLiteral("this roll's exchange can't be read; resolve it by hand");
            }
            if (parts.at(2) == QLatin1String("C") || parts.at(2) == QLatin1String("L")) {
                adjusts.append(entry); // Mode$ RollDiceIncrement: a cost paid to move the result
                continue;
            }
            const bool power = parts.at(2) == QLatin1String("P");
            EndOfTurnBuff buff;
            buff.targetPlayerId = parts.at(0).toInt();
            buff.targetCardId = parts.at(1).toInt();
            buff.setsPT = true;
            buff.setsPower = power;
            buff.setsToughness = !power;
            buff.setPower = power ? parts.at(3).toInt() : 0;
            buff.setToughness = power ? 0 : parts.at(3).toInt();
            buff.duration = serverrules::Duration::permanent();
            basePt.append(buff);
        }
        int hostPlayerId = -1;
        int hostCardId = -1;
        const QStringList host = link.param(rules::rolledHostParam()).split(':');
        if (host.size() == 2) {
            hostPlayerId = host.at(0).toInt();
            hostCardId = host.at(1).toInt();
        }
        QList<QPair<int, int>> rerolls;
        for (const QString &entry : link.param(rules::rolledRerollParam()).split(',', Qt::SkipEmptyParts)) {
            const QStringList parts = entry.split('=');
            if (parts.size() != 2) {
                return QStringLiteral("this reroll can't be read; resolve it by hand");
            }
            rerolls.append({parts.at(0).toInt(), parts.at(1).toInt()});
        }
        out.effects.append(std::make_shared<RollEffect>(
            ctx.caster, dice.sides, announced, link.api == QLatin1String("RollDice"), each, kept,
            link.param(QStringLiteral("NoCall")).trimmed() != QLatin1String("True"), hasHighest ? highest : -1, basePt,
            hostPlayerId, hostCardId, dice.storeResults, rerolls, adjusts));
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }
    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeEotBuffs(step.addedBuffs);
        if (step.data.contains(QStringLiteral("adjustEpoch"))) {
            Server_AbstractPlayer *owner = game->getPlayer(step.playerId);
            Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            if (Server_Card *holder = table ? table->getCard(step.cardId, nullptr) : nullptr) {
                holder->addActivation(rules::rollAdjustActivationKey(),
                                      step.data.value(QStringLiteral("adjustEpoch")).toInt(), -1);
            }
        }
        if (step.data.contains(QStringLiteral("storedBefore"))) {
            Server_AbstractPlayer *owner = game->getPlayer(step.playerId);
            Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            if (Server_Card *host = table ? table->getCard(step.cardId, nullptr) : nullptr) {
                QList<int> before;
                for (const QVariant &one : step.data.value(QStringLiteral("storedBefore")).toList()) {
                    before.append(one.toInt());
                }
                host->setStoredDice(before);
            }
        }
    }
};

} // namespace

namespace
{

// StoreSVar: writes `Type$ Number | Expression$ N` or `Type$ CountSVar | Expression$ Name/Plus.N` (Minus, Times) into
// the plan context's SVars, so the links planned after it read the stored number. Nothing happens on the board, and the
// Count/Targeted store a worked-out amount text; Calculate is `A/Plus|Minus|Times.B` with A and B amounts.
// The stored value is plan-time only, so there is nothing to undo. Support side: rules/effect_registry.cpp.
class StoreSvarHandler : public EffectHandler
{
public:
    [[nodiscard]] QString family() const override
    {
        return QStringLiteral("StoreSVar");
    }
    [[nodiscard]] QStringList apis() const override
    {
        return {QStringLiteral("StoreSVar")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &) const override
    {
        const QString name = link.param(QStringLiteral("SVar")).trimmed();
        static const QRegularExpression nameRe(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
        if (!nameRe.match(name).hasMatch()) {
            return QStringLiteral("this SVar store has no valid SVar name; resolve it by hand");
        }
        const QString type = link.param(QStringLiteral("Type")).trimmed();
        const QString expr = link.param(QStringLiteral("Expression")).trimmed();
        int value = 0;
        if (type == QLatin1String("Number")) {
            bool ok = false;
            value = expr.toInt(&ok);
            if (!ok) {
                return QStringLiteral("this stored number is not a plain integer; resolve it by hand");
            }
        } else if (type == QLatin1String("CountSVar")) {
            static const QRegularExpression opRe(
                QStringLiteral("^([A-Za-z_][A-Za-z0-9_]*)/(Plus|Minus|Times)\\.(.+)$"));
            const QRegularExpressionMatch m = opRe.match(expr);
            int base = 0;
            if (m.hasMatch()) {
                int operand = 0;
                if (!effectsupport::evalAmount(m.captured(1), ctx, &base) ||
                    !effectsupport::evalAmount(m.captured(3), ctx, &operand)) {
                    return QStringLiteral("this stored number can't be worked out; resolve it by hand");
                }
                value = m.captured(2) == QLatin1String("Plus")    ? base + operand
                        : m.captured(2) == QLatin1String("Minus") ? base - operand
                                                                  : base * operand;
            } else if (!effectsupport::evalAmount(expr, ctx, &base)) {
                return QStringLiteral("this stored number can't be worked out; resolve it by hand");
            } else {
                value = base;
            }
        } else if (type == QLatin1String("Count") || type == QLatin1String("Targeted") ||
                   type == QLatin1String("Triggered")) {
            // The expression is an amount text (an SVar name, `Count$...`, `Targeted$CardPower`), worked out now.
            // A Targeted store reads the link's target, so with none chosen yet it is refused, never stored as 0.
            if (type == QLatin1String("Targeted") && !ctx.targetCard) {
                return QStringLiteral("this stored number reads a target that is not chosen; resolve it by hand");
            }
            // Forge's Type$ Count writes `Count$` in front of the expression (`Delirium.1.0`).
            // A bare Targeted/Triggered property (`CardToughness`, `CardCounters.LOYALTY`) takes its list head.
            QString text = expr;
            if (type != QLatin1String("Count") && !text.isEmpty() && !text.contains(QLatin1Char('$')) &&
                (text.startsWith(QLatin1String("Card")) || text.startsWith(QLatin1String("Greatest")))) {
                text = (type == QLatin1String("Targeted") ? QStringLiteral("Targeted$")
                                                          : QStringLiteral("TriggeredCard$")) +
                       text;
            }
            if (expr.isEmpty() || (!effectsupport::evalAmount(text, ctx, &value) &&
                                   !(type == QLatin1String("Count") &&
                                     effectsupport::evalAmount(QStringLiteral("Count$") + expr, ctx, &value)))) {
                return QStringLiteral("this stored number can't be worked out; resolve it by hand");
            }
        } else if (type == QLatin1String("Calculate")) {
            static const QRegularExpression calcRe(QStringLiteral("^([^/]+)/(Plus|Minus|Times)\\.([^/]+)$"));
            const QRegularExpressionMatch m = calcRe.match(expr);
            int base = 0;
            int operand = 0;
            if (!m.hasMatch()) {
                // A plain amount (`Expression$ X`, `LifeAllButOne`): the number itself.
                if (!effectsupport::evalAmount(expr, ctx, &value)) {
                    return QStringLiteral("this stored number can't be worked out; resolve it by hand");
                }
            } else if (!effectsupport::evalAmount(m.captured(1), ctx, &base) ||
                       !effectsupport::evalAmount(m.captured(3), ctx, &operand)) {
                return QStringLiteral("this stored number can't be worked out; resolve it by hand");
            } else {
                value = m.captured(2) == QLatin1String("Plus")    ? base + operand
                        : m.captured(2) == QLatin1String("Minus") ? base - operand
                                                                  : base * operand;
            }
        } else {
            return QStringLiteral("this SVar store is not automated; resolve it by hand");
        }
        QMap<QString, QString> map;
        if (ctx.svars) {
            map = *ctx.svars;
        } else if (ctx.library && ctx.spell) {
            if (const rules::CardFace *face = serverrules::printedFaceOf(*ctx.library, ctx.spell)) {
                map = face->svars;
            }
        }
        auto svars = std::make_shared<QMap<QString, QString>>(std::move(map));
        svars->insert(name, QStringLiteral("Number$%1").arg(value));
        if (ctx.setSVar) {
            ctx.setSVar(name, QStringLiteral("Number$%1").arg(value));
        }
        ctx.svars = svars.get();
        ctx.rolledSvars = svars;
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }
    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

namespace effecthandlers
{
std::shared_ptr<const EffectHandler> makeStoreSvarHandler();
}

std::shared_ptr<const EffectHandler> effecthandlers::makeStoreSvarHandler()
{
    return std::make_shared<StoreSvarHandler>();
}

std::shared_ptr<PlannedEffect> effecthandlers::makeUncalledCoinFlipEffect(Server_Player *roller, int face)
{
    return std::make_shared<RollEffect>(roller, 2, face, false, QList<int>(), QList<int>(), false, -1,
                                        QList<EndOfTurnBuff>());
}

std::shared_ptr<const EffectHandler> effecthandlers::makeDiceHandler()
{
    return std::make_shared<DiceHandler>();
}
