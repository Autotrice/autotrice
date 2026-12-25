// Amass N (of a type): the resolve side. The support side is libcockatrice/rules/effects/amass.cpp.
//
// If the caster controls no Army, a 0/0 black Army token is created first (the dedicated `b_0_0_<type>_army` token
// script when the operator's checkout has one, else `b_0_0_army`), then N +1/+1 counters go on an Army the caster
// controls (the caster picks when there are several; PICK_CARDS with one answer). The Army is also of the amassed
// type: a token made from the typed script already is, any other Army gets the type as a permanent type buff that
// lasts while it stays on the battlefield (the same buff Animate uses). The Armies are read from the live board
// when the effect resolves. Undo: the token is removed by the CreateTokens step, counters on an existing Army by
// CardCounter steps, and the type buff by this family's own step.

#include "../../server_response_containers.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "token_replace.h"

#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Amass");

bool hasType(const QStringList &types, const QString &type)
{
    for (const QString &t : types) {
        if (t.compare(type, Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

class AmassEffect : public PlannedEffect
{
public:
    /// With cardId >= 0 the Army is already on the caster's battlefield; otherwise a token is made from @p script.
    AmassEffect(Server_Game *_game,
                Server_Player *_caster,
                int _cardId,
                QString _script,
                rules::TokenAppearance _look,
                int _amount,
                QString _addType,
                const rules::CardScriptLibrary *_library,
                QList<Server_Player *> _players)
        : game(_game), caster(_caster), cardId(_cardId), script(std::move(_script)), look(std::move(_look)),
          amount(_amount), addType(std::move(_addType)), library(_library), players(std::move(_players))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = caster->getZones().value(ZoneNames::TABLE);
        Server_Card *army = nullptr;
        bool created = false;
        if (cardId >= 0) {
            army = table ? table->getCard(cardId) : nullptr;
            if (!army) {
                return; // it left since the question was asked: skip, never refuse
            }
        } else {
            const int x = qMax(0, table->getFreeGridColumn(-1, look.row, look.name, false));
            army = caster->createTokenCard(table, {look.name, QString(), script, look.types}, x, look.row,
                                           look.annotation, true, ges, false, look.color, look.pt);
            created = true;
            made = army;
            ResolveUndoStep tokenStep;
            tokenStep.kind = ResolveUndoStep::CreateTokens;
            tokenStep.playerId = caster->getPlayerId();
            tokenStep.createdTokenIds.append(army->getId());
            undoSteps.append(tokenStep);
        }
        const QString type = QStringLiteral("+1/+1");
        const int counterId = army->counterIdForType(type);
        const int before = army->getCounter(counterId);
        // COUNTER-WRITERS: the counter lines of the battlefield change how many counters really land.
        const int counters =
            library ? effectsupport::replacedCounterCount(*library, players, army, caster, type, amount, caster)
                    : amount;
        if (counters > 0) { // "amass 0" still makes or types the Army, with no counters
            Command_SetCardCounter cmd;
            cmd.set_zone(ZoneNames::TABLE);
            cmd.set_card_id(army->getId());
            cmd.set_counter_type(type.toStdString());
            cmd.set_counter_value(before + counters);
            ResponseContainer rc(0);
            caster->cmdSetCardCounter(cmd, rc, ges);
        }
        const int change = army->getCounter(counterId) - before;
        if (change != 0 && !created) { // a created token's counters go with the token
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::CardCounter;
            step.playerId = caster->getPlayerId();
            step.cardId = army->getId();
            step.counterId = counterId;
            step.counterType = Server_Card::normalizeCounterType(type);
            step.delta = change;
            undoSteps.append(step);
        }
        if (!addType.isEmpty()) {
            EndOfTurnBuff buff;
            buff.targetPlayerId = caster->getPlayerId();
            buff.targetCardId = army->getId();
            buff.duration = serverrules::Duration::permanent();
            buff.addTypes = {addType};
            game->addEotBuffs({buff});
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::Handler;
            step.handler = kFamily;
            step.playerId = buff.targetPlayerId;
            step.cardId = buff.targetCardId;
            step.addedBuffs = {buff};
            undoSteps.append(step);
        }
    }

    /// Q5b: the Army token this effect made (none when it amassed an Army already on the board), so a
    /// `RememberAmass$ True` link's later `Defined$ Remembered` finds it.
    [[nodiscard]] QList<Server_Card *> madeTokens() const override
    {
        return made ? QList<Server_Card *>{made} : QList<Server_Card *>();
    }

private:
    Server_Game *game;
    Server_Player *caster;
    int cardId;
    QString script;
    rules::TokenAppearance look;
    int amount;
    QString addType;
    const rules::CardScriptLibrary *library;
    QList<Server_Player *> players;
    Server_Card *made = nullptr;
};

/// Blight N: each listed player puts N -1/-1 counters on the creature chosen for them.
class BlightEffect : public PlannedEffect
{
public:
    struct Pick
    {
        Server_Player *player;
        int cardId;
    };

    BlightEffect(QList<Pick> _picks,
                 int _amount,
                 Server_Player *_caster,
                 const rules::CardScriptLibrary *_library,
                 QList<Server_Player *> _players)
        : picks(std::move(_picks)), amount(_amount), caster(_caster), library(_library), players(std::move(_players))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        const QString type = QStringLiteral("-1/-1");
        for (const Pick &pick : picks) {
            Server_CardZone *table = pick.player->getZones().value(ZoneNames::TABLE);
            Server_Card *card = table ? table->getCard(pick.cardId) : nullptr;
            if (!card) {
                continue; // it left since the question was asked: skip, never refuse
            }
            const int id = card->counterIdForType(type);
            if (id < 0) {
                continue;
            }
            // COUNTER-WRITERS: each creature's controller's counter lines change what lands on it.
            const int counters = library ? effectsupport::replacedCounterCount(*library, players, card, pick.player,
                                                                               type, amount, caster)
                                         : amount;
            if (counters <= 0) {
                continue;
            }
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::CardCounter;
            step.playerId = pick.player->getPlayerId();
            if (mutators::setCardCounterByType(ges, pick.player->getPlayerId(), table, card, type,
                                               card->getCounter(id) + counters, &step) &&
                step.delta != 0) {
                undoSteps.append(step);
            }
        }
    }

private:
    QList<Pick> picks;
    int amount;
    Server_Player *caster;
    const rules::CardScriptLibrary *library;
    QList<Server_Player *> players;
};

class AmassHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Amass"), QStringLiteral("Blight")};
    }

    QString planBlight(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        const QString who = link.param(QStringLiteral("Defined")).trimmed();
        // ValidTgts$ names one player ("target opponent blights 2"): that player picks the creature.
        const bool playerTarget = ctx.targeted;
        if (!ctx.library || !ctx.caster || !ctx.definedPlayers ||
            (playerTarget ? (!ctx.targetPlayer || ctx.targetCard)
                          : (who != QLatin1String("You") && who != QLatin1String("Opponent") &&
                             !rules::isRememberedPlayer(who)))) {
            return QStringLiteral("this Blight is not resolved by the server yet; blight by hand");
        }
        int amount = 0;
        if (!effectsupport::amountOf(link, QStringLiteral("Num"), ctx, &amount) || amount < 0) {
            return QStringLiteral("Blight has an amount the server can't work out; resolve it by hand");
        }
        if ((ctx.tokensPlanned && *ctx.tokensPlanned > 0) ||
            (ctx.plannedTokenFacts && !ctx.plannedTokenFacts->isEmpty())) {
            return QStringLiteral("a creature made earlier in this resolve could be blighted; blight by hand");
        }
        if (amount > 0) {
            // A line the server can't read could apply to any creature: refuse before anyone is asked.
            if (const Server_Card *replacer = effectsupport::blockingReplacer(
                    *ctx.library, ctx.players, rules::ReplacementSpec::AddCounterEvent)) {
                return QStringLiteral("%1 changes how counters are put on permanents; blight by hand")
                    .arg(nameOf(replacer));
            }
        }
        const QList<Server_Player *> players =
            playerTarget ? QList<Server_Player *>{ctx.targetPlayer} : ctx.definedPlayers(who);
        QList<BlightEffect::Pick> picks;
        for (Server_Player *player : players) {
            Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
            QList<Server_Card *> creatures;
            for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
                if (ctx.isLeaving && ctx.isLeaving(card)) {
                    continue;
                }
                if (card->getFaceDown()) {
                    return QStringLiteral("a face-down permanent is a creature; blight by hand");
                }
                const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, player == ctx.caster);
                if (facts.typesMutable) {
                    return QStringLiteral("a static may change what %1 is; blight by hand").arg(nameOf(card));
                }
                if (!facts.typesKnown) {
                    return QStringLiteral("the types of %1 are not known; blight by hand").arg(nameOf(card));
                }
                if (hasType(facts.types, QStringLiteral("Creature"))) {
                    creatures.append(card);
                }
            }
            if (creatures.isEmpty() || amount == 0) {
                continue; // nothing to blight
            }
            Server_Card *chosen = creatures.first();
            if (creatures.size() > 1) {
                PromptSpec prompt;
                prompt.kind = PromptSpec::PickCards;
                prompt.responderId = player->getPlayerId(); // each player picks their own creature
                prompt.min = 1;
                prompt.max = 1;
                prompt.text = QStringLiteral("Blight %1: choose a creature you control").arg(amount);
                for (Server_Card *card : creatures) {
                    PromptOption o;
                    o.key = QString::number(card->getId());
                    o.label = nameOf(card);
                    o.playerId = player->getPlayerId();
                    o.zoneName = ZoneNames::TABLE;
                    o.cardId = card->getId();
                    prompt.options.append(o);
                }
                QStringList keys;
                if (!ctx.ask(prompt, keys)) {
                    return {};
                }
                chosen = table->getCard(keys.value(0).toInt());
                if (!chosen || !creatures.contains(chosen)) {
                    return QStringLiteral("the chosen creature is no longer on the battlefield");
                }
            }
            picks.append({player, chosen->getId()});
        }
        if (!picks.isEmpty()) {
            out.effects.append(std::make_shared<BlightEffect>(picks, amount, ctx.caster, ctx.library, ctx.players));
        }
        return {};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("Blight")) {
            return planBlight(link, ctx, out);
        }
        // ACTING-PLAYER: `Defined$` names the player who amasses (Azog, Moria's Ruin: the destroyed creature's
        // controller). You or no Defined$ is the caster.
        Server_Player *actor = ctx.caster;
        const QString who = link.param(QStringLiteral("Defined")).trimmed();
        if (!who.isEmpty() && ctx.definedPlayers) {
            const QList<Server_Player *> named = ctx.definedPlayers(who);
            if (named.size() != 1) {
                return QStringLiteral("Amass for %1 is not resolved by the server yet").arg(who);
            }
            actor = named.first();
        }
        if ((ctx.targeted && who.isEmpty()) || !ctx.library || !actor) {
            return QStringLiteral("%1 with a target is not resolved by the server yet").arg(link.api);
        }
        const QString type = link.param(QStringLiteral("Type")).trimmed();
        if (type.isEmpty()) {
            return QStringLiteral("this Amass names no creature type; amass by hand");
        }
        const bool rememberAmass = link.param(QStringLiteral("RememberAmass")).trimmed() == QLatin1String("True");
        int amount = 1;
        if (!effectsupport::amountOf(link, QStringLiteral("Num"), ctx, &amount, QStringLiteral("1")) || amount < 0) {
            return QStringLiteral("Amass with a computed amount is not resolved by the server yet");
        }
        if (amount > 0) {
            // The Army may be a token that isn't on the board yet: a line the server can't read could apply to it.
            if (const Server_Card *replacer = effectsupport::blockingReplacer(
                    *ctx.library, ctx.players, rules::ReplacementSpec::AddCounterEvent)) {
                return QStringLiteral("%1 changes how counters are put on permanents; amass by hand")
                    .arg(nameOf(replacer));
            }
        }
        if (ctx.plannedTokenFacts) {
            for (const rules::CardFacts &facts : *ctx.plannedTokenFacts) {
                if (facts.youControl && hasType(facts.types, QStringLiteral("Army"))) {
                    return QStringLiteral("an Army made earlier in this resolve; amass by hand");
                }
            }
        }
        // The amassing player's Armies, from the live board.
        Server_CardZone *table = actor->getZones().value(ZoneNames::TABLE);
        QList<Server_Card *> armies;
        for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            if (card->getFaceDown() || (ctx.isLeaving && ctx.isLeaving(card))) {
                continue;
            }
            const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true);
            if (facts.typesMutable) {
                return QStringLiteral("a static may change what %1 is; amass by hand").arg(nameOf(card));
            }
            if (!facts.typesKnown) {
                continue; // no script and no type line: it cannot be an Army the server knows of
            }
            if (hasType(facts.types, QStringLiteral("Army"))) {
                armies.append(card);
            }
        }
        if (armies.isEmpty()) {
            QString script =
                QStringLiteral("b_0_0_%1_army").arg(type.toLower().replace(QLatin1Char(' '), QLatin1Char('_')));
            QString addType;
            if (!ctx.library->findToken(script)) {
                script = QStringLiteral("b_0_0_army");
                addType = type;
            }
            const rules::ScriptAbility token =
                rules::ScriptAbility::parse(QStringLiteral("DB$ Token | TokenScript$ %1 | TokenAmount$ 1").arg(script));
            effectsupport::TokenPlan tokenPlan;
            tokenPlan.total = ctx.tokensPlanned ? *ctx.tokensPlanned : 0;
            if (const QString reason = effectsupport::planTokens(*ctx.library, token, tokenPlan); !reason.isEmpty()) {
                return reason;
            }
            // DOUBLE-TOKEN: a second Army would need its own counters; leave that by hand.
            {
                int replaced = 1;
                QString why;
                if (!effectsupport::replacedTokenCount(
                        *ctx.library, ctx.players, actor,
                        effectsupport::plannedTokenFacts(*ctx.library, script, true, false), 1, &replaced, &why)) {
                    return why;
                }
                if (replaced != 1) {
                    return QStringLiteral(
                        "a replacement effect changes how many Army tokens amass creates; amass by hand");
                }
            }
            if (ctx.tokensPlanned) {
                *ctx.tokensPlanned = tokenPlan.total;
            }
            const rules::TokenAppearance look = rules::tokenAppearance(ctx.library->findToken(script)->faces[0]);
            auto effect = std::make_shared<AmassEffect>(ctx.game, actor, -1, script, look, amount, addType, ctx.library,
                                                        ctx.players);
            // REMEMBER-AMASS: the Army token is made when this effect runs, so a later link reads it by token group.
            if (rememberAmass && ctx.remembered && ctx.nextTokenGroup) {
                effect->tokenGroup = (*ctx.nextTokenGroup)++;
                ctx.remembered->pendingTokenGroups.append(effect->tokenGroup);
                ctx.remembered->certainTokenGroup = effect->tokenGroup;
            }
            out.effects.append(effect);
            return {};
        }
        Server_Card *army = armies.first();
        if (armies.size() > 1) {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            prompt.responderId = actor->getPlayerId();
            prompt.min = 1;
            prompt.max = 1;
            prompt.text = QStringLiteral("Amass %1: choose an Army you control").arg(amount);
            for (Server_Card *card : armies) {
                PromptOption o;
                o.key = QString::number(card->getId());
                o.label = nameOf(card);
                o.playerId = actor->getPlayerId();
                o.zoneName = ZoneNames::TABLE;
                o.cardId = card->getId();
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            army = table->getCard(keys.value(0).toInt());
            if (!army || !armies.contains(army)) {
                return QStringLiteral("the chosen Army is no longer on the battlefield");
            }
        }
        const rules::CardFacts facts = serverrules::factsOf(*ctx.library, army, true);
        const QString addType = hasType(facts.types, type) || facts.changeling ? QString() : type;
        out.effects.append(std::make_shared<AmassEffect>(ctx.game, actor, army->getId(), QString(),
                                                         rules::TokenAppearance(), amount, addType, ctx.library,
                                                         ctx.players));
        // REMEMBER-AMASS: an Army already on the board is remembered by card; the Attach that follows finds it.
        if (rememberAmass && ctx.remembered) {
            ctx.remembered->cards.append(army);
            ctx.remembered->produced = true;
        }
        return {};
    }

    // Counters and the token are recorded as ordinary steps, which the resolver undoes itself.
    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Q_UNUSED(game)
        Q_UNUSED(step)
        return {}; // the permanent left or the buff was dropped: nothing to take back
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeEotBuffs(step.addedBuffs);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeAmassHandler()
{
    return std::make_shared<AmassHandler>();
}
