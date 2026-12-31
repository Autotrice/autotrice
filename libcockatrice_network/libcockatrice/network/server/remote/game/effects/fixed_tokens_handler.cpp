// Investigate and other fixed-token APIs: the resolve side. The support side is
// libcockatrice/rules/effects/fixed_tokens.cpp. Each API is read as the Token link it stands for and planned by
// the same token planner (effectsupport::planTokens), so the missing-script reason and the 100 token cap are the
// Token effect's own. The undo step is the existing CreateTokens one, undone by the resolver.

#include "../../server.h"
#include "../../server_response_containers.h"
#include "../../server_room.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_token_planner.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_etb_counters.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_trigger_offers.h"
#include "token_replace.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/fixed_tokens.h>
#include <libcockatrice/rules/link_builder.h>
#include <libcockatrice/rules/link_specs/fixed_tokens_link_spec.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

const QString kFamily = QStringLiteral("FixedTokens");

/// Creates the tokens planned for the caster. Appearances are read at plan time so execute() needs no library.
class FixedTokensEffect : public PlannedEffect
{
public:
    struct Batch
    {
        QString script;
        rules::TokenAppearance look;
        int amount;
    };

    FixedTokensEffect(Server_Player *_caster, QList<Batch> _batches, bool _tapped, QString _api)
        : caster(_caster), batches(std::move(_batches)), tapped(_tapped), api(std::move(_api))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        // Mode$ Investigated: the player investigates, once per instruction (the tokens made are its Clues).
        if (api == QLatin1String("Investigate") && caster->getGame() && caster->getGame()->getAutomateCardEffects()) {
            TriggerEvent investigated;
            investigated.kind = rules::TriggerSpec::Event::Investigated;
            investigated.controllerId = caster->getPlayerId();
            investigated.turnPlayerId = caster->getGame()->turn().getActivePlayer();
            caster->getGame()->noteTriggerEvent(investigated);
        }
        Server_CardZone *table = caster->getZones().value(ZoneNames::TABLE);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::CreateTokens;
        undoStep.playerId = caster->getPlayerId();
        for (const Batch &batch : batches) {
            QList<ResolveUndoStep> made;
            for (Server_Card *token :
                 effecthandlers::createTokens(ges, caster, table, batch.look, batch.script, batch.amount, &made)) {
                if (tapped) {
                    mutators::setCardTapped(caster, ges, token->getId(), true, false);
                }
            }
            for (const ResolveUndoStep &step : made) {
                undoStep.createdTokenIds.append(step.createdTokenIds);
            }
        }
        if (!undoStep.createdTokenIds.isEmpty()) {
            undoSteps.append(undoStep);
        }
    }

private:
    Server_Player *caster;
    QList<Batch> batches;
    bool tapped;
    QString api;
};

class FixedTokensHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Investigate")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const rules::FixedTokenMaker *maker = rules::fixedTokenMaker(link.api);
        if (!maker) {
            return QStringLiteral("%1 is not resolved by the server yet").arg(link.api);
        }
        const QString defined = rules::FixedTokensLinkSpec(link).defined().trimmed();
        // DR2c: Defined$ Targeted / ParentTarget / TargetedController names the player who makes the tokens.
        // ValidTgts$ names that player directly ("target player investigates").
        QList<Server_Player *> makers{ctx.caster};
        if (ctx.targeted) {
            if (!ctx.targetPlayer || ctx.targetCard) {
                return QStringLiteral("%1 needs one targeted player; resolve it by hand").arg(link.api);
            }
            makers = {ctx.targetPlayer};
        } else if (!defined.isEmpty() && defined != QLatin1String("You")) {
            const rules::PlayerSpec named = rules::PlayerSpec::parse(defined);
            // `Player.withMostType<Type>`: every player tied for the most makes the tokens, each in turn.
            const bool mostForm = named.kind == rules::PlayerSpec::Kind::MostOfType;
            if (!ctx.definedPlayers ||
                (!mostForm && defined != QLatin1String("Targeted") && defined != QLatin1String("ParentTarget") &&
                 defined != QLatin1String("TargetedController") && defined != QLatin1String("RememberedController"))) {
                return QStringLiteral("%1 for %2 is not resolved by the server yet").arg(link.api, defined);
            }
            // RememberedController of nothing remembered (an optional discard of no cards) makes no tokens.
            if (defined == QLatin1String("RememberedController") && ctx.remembered && ctx.remembered->produced &&
                ctx.remembered->cards.isEmpty()) {
                return {};
            }
            makers = ctx.definedPlayers(defined);
            if (!mostForm && makers.size() != 1) {
                return QStringLiteral("%1 for %2 names no single player; resolve it by hand").arg(link.api, defined);
            }
        }
        const auto read =
            effectsupport::readCount(link, QString::fromLatin1(maker->amountParam), ctx, QStringLiteral("1"));
        if (!read) {
            return QStringLiteral("%1 with a computed amount is not resolved by the server yet").arg(link.api);
        }
        const int amount = *read;
        if (amount == 0) {
            if (rules::FixedTokensLinkSpec(link).rememberInvestigatingPlayers().trimmed() == QLatin1String("True") &&
                ctx.remembered) {
                ctx.remembered->playersProduced = true; // nobody investigated
            }
            return {};
        }
        for (Server_Player *tokenMaker : makers) {
            // RememberInvestigatingPlayers$ True: the investigating player joins this resolve's remembered players,
            // so a later link reads them as `Defined$ Remembered` (the same set a RememberDiscardingPlayers$ Discard
            // fills).
            if (rules::FixedTokensLinkSpec(link).rememberInvestigatingPlayers().trimmed() == QLatin1String("True") &&
                ctx.remembered && tokenMaker) {
                if (!ctx.remembered->players.contains(tokenMaker)) {
                    ctx.remembered->players.append(tokenMaker);
                }
                ctx.remembered->playersProduced = true;
            }
            const rules::ScriptAbility token = rules::LinkBuilder::db("Token")
                                                   .param("TokenScript", QString::fromLatin1(maker->tokenScript))
                                                   .param("TokenAmount", amount)
                                                   .build();
            effectsupport::TokenPlan tokenPlan;
            tokenPlan.total = ctx.tokensPlanned ? *ctx.tokensPlanned : 0;
            if (const QString reason = effectsupport::planTokens(*ctx.library, token, tokenPlan); !reason.isEmpty()) {
                return reason;
            }
            // DOUBLE-TOKEN: the maker of these tokens is the caster, or the named player.
            bool asking = false;
            if (const QString reason = effectsupport::applyTokenReplacements(*ctx.library, ctx.players, tokenMaker,
                                                                             tokenPlan, ctx.ask, &asking);
                !reason.isEmpty()) {
                return asking ? QString() : reason;
            }
            if (ctx.tokensPlanned) {
                *ctx.tokensPlanned = tokenPlan.total;
            }
            QList<FixedTokensEffect::Batch> batches;
            for (const auto &[script, count] : tokenPlan.tokens) {
                batches.append({script, rules::tokenAppearance(ctx.library->findToken(script)->faces[0]), count});
            }
            out.effects.append(std::make_shared<FixedTokensEffect>(tokenMaker, batches, tokenPlan.tapped, link.api));
        }
        return {};
    }

    // The tokens are recorded as an ordinary CreateTokens step, which the resolver undoes itself.
    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeFixedTokensHandler()
{
    return std::make_shared<FixedTokensHandler>();
}
