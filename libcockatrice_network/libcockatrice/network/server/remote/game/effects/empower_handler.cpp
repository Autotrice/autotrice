// Empower (`DB$ Empower | Type$ Jace | Num$ N`): the resolve side. The support side is in rules/effects/amass.cpp.
//
// Put N loyalty counters on a <Type> token the caster controls (found by its token script `u_empower_<type>`); with
// none, that token is made first (a planeswalker with no loyalty of its own, and its abilities from the script). Undo:
// the token is removed by the CreateTokens step, counters on an existing token by a CardCounter step.

#include "../../server_response_containers.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "token_replace.h"

#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

class EmpowerEffect : public PlannedEffect
{
public:
    /// With cardId >= 0 the token is already on the caster's battlefield; otherwise it is made from @p script.
    EmpowerEffect(Server_Player *_caster,
                  int _cardId,
                  QString _script,
                  rules::TokenAppearance _look,
                  int _amount,
                  const rules::CardScriptLibrary *_library,
                  QList<Server_Player *> _players)
        : caster(_caster), cardId(_cardId), script(std::move(_script)), look(std::move(_look)), amount(_amount),
          library(_library), players(std::move(_players))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = caster->getZones().value(ZoneNames::TABLE);
        Server_Card *walker = nullptr;
        bool created = false;
        if (cardId >= 0) {
            walker = table ? table->getCard(cardId) : nullptr;
            if (!walker) {
                return; // it left since the plan was made: skip, never refuse
            }
        } else {
            const int x = qMax(0, table->getFreeGridColumn(-1, look.row, look.name, false));
            walker = caster->createTokenCard(table, {look.name, QString()}, x, look.row, look.annotation, true, ges,
                                             false, look.color, look.pt);
            walker->setTokenScript(script);
            created = true;
            ResolveUndoStep tokenStep;
            tokenStep.kind = ResolveUndoStep::CreateTokens;
            tokenStep.playerId = caster->getPlayerId();
            tokenStep.createdTokenIds.append(walker->getId());
            undoSteps.append(tokenStep);
        }
        const QString type = QStringLiteral("loyalty");
        const int counterId = walker->counterIdForType(type);
        const int before = walker->getCounter(counterId);
        const int counters = library ? effectsupport::replacedCounterCount(*library, players, walker, caster, type,
                                                                           amount, caster)
                                     : amount;
        if (counters > 0) {
            Command_SetCardCounter cmd;
            cmd.set_zone(ZoneNames::TABLE);
            cmd.set_card_id(walker->getId());
            cmd.set_counter_type(type.toStdString());
            cmd.set_counter_value(before + counters);
            ResponseContainer rc(0);
            caster->cmdSetCardCounter(cmd, rc, ges);
        }
        const int change = walker->getCounter(walker->counterIdForType(type)) - before;
        if (change != 0 && !created) { // a created token's counters go with the token
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::CardCounter;
            step.playerId = caster->getPlayerId();
            step.cardId = walker->getId();
            step.counterId = walker->counterIdForType(type);
            step.counterType = Server_Card::normalizeCounterType(type);
            step.delta = change;
            undoSteps.append(step);
        }
    }

private:
    Server_Player *caster;
    int cardId;
    QString script;
    rules::TokenAppearance look;
    int amount;
    const rules::CardScriptLibrary *library;
    QList<Server_Player *> players;
};

class EmpowerHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return QStringLiteral("Empower");
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Empower")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (ctx.targeted || !ctx.library || !ctx.caster) {
            return QStringLiteral("Empower with a target is not resolved by the server yet");
        }
        const QString type = link.param(QStringLiteral("Type")).trimmed();
        if (type.isEmpty()) {
            return QStringLiteral("this Empower names no planeswalker type; empower by hand");
        }
        const QString script = QStringLiteral("u_empower_%1").arg(type.toLower().replace(QLatin1Char(' '), QLatin1Char('_')));
        if (!ctx.library->findToken(script)) {
            return QStringLiteral("no %1 token script is loaded; empower by hand").arg(type);
        }
        int amount = 1;
        if (!effectsupport::amountOf(link, QStringLiteral("Num"), ctx, &amount, QStringLiteral("1")) || amount < 0) {
            return QStringLiteral("Empower with a computed amount is not resolved by the server yet");
        }
        if (amount > 0) {
            if (const Server_Card *replacer = effectsupport::blockingReplacer(
                    *ctx.library, ctx.players, rules::ReplacementSpec::AddCounterEvent)) {
                return QStringLiteral("%1 changes how counters are put on permanents; empower by hand")
                    .arg(nameOf(replacer));
            }
        }
        Server_CardZone *table = ctx.caster->getZones().value(ZoneNames::TABLE);
        QList<Server_Card *> walkers;
        for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            if (card->getTokenScript() == script && !(ctx.isLeaving && ctx.isLeaving(card))) {
                walkers.append(card);
            }
        }
        if (walkers.size() > 1) {
            return QStringLiteral("several %1 tokens are on the battlefield; empower by hand").arg(type);
        }
        if (walkers.size() == 1) {
            out.effects.append(std::make_shared<EmpowerEffect>(ctx.caster, walkers.first()->getId(), QString(),
                                                               rules::TokenAppearance(), amount, ctx.library,
                                                               ctx.players));
            return {};
        }
        if (ctx.plannedTokenFacts && !ctx.plannedTokenFacts->isEmpty()) {
            return QStringLiteral("a token made earlier in this resolve could be the %1; empower by hand").arg(type);
        }
        const rules::ScriptAbility token = rules::ScriptAbility::parse(
            QStringLiteral("DB$ Token | TokenScript$ %1 | TokenAmount$ 1").arg(script));
        effectsupport::TokenPlan tokenPlan;
        tokenPlan.total = ctx.tokensPlanned ? *ctx.tokensPlanned : 0;
        if (const QString reason = effectsupport::planTokens(*ctx.library, token, tokenPlan); !reason.isEmpty()) {
            return reason;
        }
        int replaced = 1;
        QString why;
        if (!effectsupport::replacedTokenCount(*ctx.library, ctx.players, ctx.caster,
                                               effectsupport::plannedTokenFacts(*ctx.library, script, true, false), 1,
                                               &replaced, &why)) {
            return why;
        }
        if (replaced != 1) {
            return QStringLiteral("a replacement effect changes how many tokens empower creates; empower by hand");
        }
        if (ctx.tokensPlanned) {
            *ctx.tokensPlanned = tokenPlan.total;
        }
        const rules::TokenAppearance look = rules::tokenAppearance(ctx.library->findToken(script)->faces[0]);
        out.effects.append(std::make_shared<EmpowerEffect>(ctx.caster, -1, script, look, amount, ctx.library,
                                                           ctx.players));
        return {};
    }

    // Counters and the token are recorded as ordinary steps, which the resolver undoes itself.
    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeEmpowerHandler()
{
    return std::make_shared<EmpowerHandler>();
}
