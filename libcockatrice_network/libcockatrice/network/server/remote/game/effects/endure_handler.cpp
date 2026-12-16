// Endure (CR 701.63): the resolve side. The support side is libcockatrice/rules/effects/endure.cpp.
//
// "This creature endures N": its controller puts N +1/+1 counters on it or creates an N/N white Spirit creature token
// (one PICK_MODE prompt; with the creature gone only the token is possible). N is Num$ (an integer or an SVar count);
// N of 0 does nothing. Counters go through the counter replacement checks like every other counter put; a token that a
// replacement effect would change keeps the link manual. The token comes from the `w_x_x_spirit` script with its size
// set to N. Undo is the ordinary CardCounter and CreateTokens steps. Generic over every card.

#include "../../server_response_containers.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"
#include "token_replace.h"

#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Endure");
const QString kPlusCounter = QStringLiteral("P1P1");
const QString kSpiritScript = QStringLiteral("w_x_x_spirit");

class EndureEffect : public PlannedEffect
{
public:
    /// Counters on @p subject when @p script is empty; otherwise a token of @p look with @p amount as its size.
    EndureEffect(Server_Player *_controller,
                 Server_Card *_subject,
                 int _amount,
                 QString _script,
                 rules::TokenAppearance _look)
        : controller(_controller), subject(_subject), amount(_amount), script(std::move(_script)),
          look(std::move(_look))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!table) {
            return;
        }
        if (!script.isEmpty()) {
            const int x = qMax(0, table->getFreeGridColumn(-1, look.row, look.name, false));
            const QString pt = QStringLiteral("%1/%1").arg(amount);
            Server_Card *token = controller->createTokenCard(table, {look.name, QString(), script, look.types}, x,
                                                             look.row, look.annotation, true, ges, false,
                                                             look.color, pt);
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::CreateTokens;
            step.playerId = controller->getPlayerId();
            step.createdTokenIds.append(token->getId());
            undoSteps.append(step);
            return;
        }
        if (!subject || table->getCard(subject->getId()) != subject) {
            return; // it left since the question was asked: skip, never refuse
        }
        const int counterId = subject->counterIdForType(kPlusCounter);
        const int before = subject->getCounter(counterId);
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(subject->getId());
        cmd.set_counter_type(kPlusCounter.toStdString());
        cmd.set_counter_value(before + amount);
        ResponseContainer rc(0);
        controller->cmdSetCardCounter(cmd, rc, ges);
        const int delta = subject->getCounter(counterId) - before;
        if (delta != 0) {
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::CardCounter;
            step.playerId = controller->getPlayerId();
            step.cardId = subject->getId();
            step.counterId = counterId;
            step.counterType = Server_Card::normalizeCounterType(kPlusCounter);
            step.delta = delta;
            undoSteps.append(step);
        }
    }

private:
    Server_Player *controller;
    Server_Card *subject;
    int amount;
    QString script;
    rules::TokenAppearance look;
};

class EndureHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Endure")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (ctx.targeted || !ctx.library) {
            return QStringLiteral("%1 with a target is not resolved by the server yet").arg(link.api);
        }
        int amount = 0;
        if (!effectsupport::amountOf(link, QStringLiteral("Num"), ctx, &amount, QStringLiteral("1"))) {
            return QStringLiteral("Endure with a computed amount is not resolved by the server yet");
        }
        const QString defined =
            link.has(QStringLiteral("Defined")) ? link.param(QStringLiteral("Defined")) : QStringLiteral("Self");
        QList<EffectTarget> named;
        if (const QString reason =
                definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx, ZoneNames::TABLE, named);
            !reason.isEmpty()) {
            return reason;
        }
        if (named.size() != 1) {
            return named.isEmpty() ? QStringLiteral("no creature is left to endure; resolve it by hand")
                                   : QStringLiteral("several creatures endure; resolve it by hand");
        }
        Server_Card *subject = named.first().card;
        Server_Player *controller = named.first().controller;
        if (!subject || !controller) {
            return QStringLiteral("the enduring creature is not on the battlefield; resolve it by hand");
        }
        if (amount <= 0) {
            return {}; // endures 0: nothing happens
        }
        const bool onTable = !(ctx.isLeaving && ctx.isLeaving(subject));
        // The token side, planned the way Amass plans its Army.
        const rules::ScriptAbility tokenLink = rules::ScriptAbility::parse(
            QStringLiteral("DB$ Token | TokenScript$ %1 | TokenAmount$ 1").arg(kSpiritScript));
        QString tokenWhy;
        effectsupport::TokenPlan tokenPlan;
        tokenPlan.total = ctx.tokensPlanned ? *ctx.tokensPlanned : 0;
        if (!ctx.library->findToken(kSpiritScript)) {
            tokenWhy = QStringLiteral("the Spirit token script is missing");
        } else if (const QString reason = effectsupport::planTokens(*ctx.library, tokenLink, tokenPlan);
                   !reason.isEmpty()) {
            tokenWhy = reason;
        } else {
            int replaced = 1;
            QString why;
            if (!effectsupport::replacedTokenCount(
                    *ctx.library, ctx.players, controller,
                    effectsupport::plannedTokenFacts(*ctx.library, kSpiritScript, true, false), 1, &replaced, &why)) {
                tokenWhy = why;
            } else if (replaced != 1) {
                tokenWhy = QStringLiteral("a replacement effect changes how many tokens endure creates");
            }
        }
        QString counterWhy;
        int counters = amount;
        if (!onTable) {
            counterWhy = QStringLiteral("the creature is gone");
        } else if (const Server_Card *replacer = effectsupport::blockingReplacer(
                       *ctx.library, ctx.players, rules::ReplacementSpec::AddCounterEvent)) {
            counterWhy = QStringLiteral("%1 changes how counters are put").arg(nameOf(replacer));
        } else {
            counters = effectsupport::replacedCounterCount(*ctx.library, ctx.players, subject, controller, kPlusCounter,
                                                           amount, controller);
        }
        bool token = false;
        if (counterWhy.isEmpty() && tokenWhy.isEmpty()) {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickMode;
            prompt.responderId = controller->getPlayerId();
            prompt.min = 1;
            prompt.max = 1;
            prompt.text = QStringLiteral("%1 endures %2").arg(nameOf(subject)).arg(amount);
            PromptOption counter;
            counter.key = QStringLiteral("counters");
            counter.label = QStringLiteral("Put %1 +1/+1 counter(s) on %2").arg(amount).arg(nameOf(subject));
            PromptOption spirit;
            spirit.key = QStringLiteral("token");
            spirit.label = QStringLiteral("Create a %1/%1 white Spirit creature token").arg(amount);
            prompt.options = {counter, spirit};
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // the resolver reports the question
            }
            token = keys.value(0) == QLatin1String("token");
        } else if (counterWhy.isEmpty()) {
            token = false; // only the counters are possible
        } else if (tokenWhy.isEmpty()) {
            token = true; // only the token is possible
        } else {
            return QStringLiteral("endure can't be resolved here (%1; %2); do it by hand").arg(counterWhy, tokenWhy);
        }
        if (token) {
            if (ctx.tokensPlanned) {
                *ctx.tokensPlanned = tokenPlan.total;
            }
            const rules::TokenAppearance look = rules::tokenAppearance(ctx.library->findToken(kSpiritScript)->faces[0]);
            out.effects.append(std::make_shared<EndureEffect>(controller, subject, amount, kSpiritScript, look));
        } else {
            out.effects.append(
                std::make_shared<EndureEffect>(controller, subject, counters, QString(), rules::TokenAppearance()));
        }
        return {};
    }

    // The counters and the token are recorded as ordinary steps, which the resolver undoes itself.
    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeEndureHandler()
{
    return std::make_shared<EndureHandler>();
}
