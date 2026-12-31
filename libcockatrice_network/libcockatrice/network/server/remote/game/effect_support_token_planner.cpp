// Token planning (plannedTokenFacts, planTokens), split out of effect_support.cpp (#4657).

#include "../server.h"
#include "../server_room.h"
#include "defined_resolver.h"
#include "effect_support.h"
#include "effect_support_internal.h"
#include "effects/exiled_with.h"
#include "effects/link_condition_gate.h"
#include "effects/replacement_order.h"
#include "left_effects.h"
#include "server_arrow.h"
#include "server_cant_actions.h"
#include "server_cant_target.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_etb_counters.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_mana.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "server_rules_support.h"

#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <algorithm>
#include <array>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/cant_prevent_static.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/optional_attack_cost.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/triggers/chapter.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <limits>
#include <optional>
#include <set>

namespace effectsupport
{
rules::CardFacts plannedTokenFacts(const rules::CardScriptLibrary &library,
                                   const QString &script,
                                   bool youControl,
                                   bool tapped,
                                   const QString &pt,
                                   const QString &chosenType,
                                   const QString &chosenColor)
{
    rules::CardFacts facts;
    facts.tapped = tapped;
    facts.youControl = youControl;
    facts.commanderKnown = true;
    facts.countersKnown = true;
    facts.tokenKnown = true;
    facts.isToken = true;
    facts.cmcKnown = true; // a token has no mana cost
    const std::shared_ptr<const rules::CardScript> token = library.findToken(script);
    if (!token || token->faces.isEmpty()) {
        return facts;
    }
    const rules::CardFace &face = token->faces.first();
    facts.typesKnown = true;
    facts.types = face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    facts.colorsKnown = rules::faceColors(face.colors, face.manaCost, facts.colors);
    // The chosen creature type joins the script's type line ("Creature" -> "Creature Elf"), as createTokenCard gets it.
    serverrules::applyTokenChosenFacts(chosenType.isEmpty()
                                           ? QString()
                                           : (face.types.isEmpty() ? QStringLiteral("Creature") : face.types) +
                                                 QLatin1Char(' ') + chosenType,
                                       chosenColor, facts);
    facts.keywordsKnown = true;
    facts.keywords = face.keywords;
    if (int p = 0, t = 0; face.basePowerToughness(p, t)) {
        facts.powerKnown = true;
        facts.power = p;
        facts.toughness = t;
    }
    if (bool okP = false, okT = false; !pt.isEmpty()) {
        const int p = pt.section(QLatin1Char('/'), 0, 0).toInt(&okP);
        const int t = pt.section(QLatin1Char('/'), 1, 1).toInt(&okT);
        if (okP && okT) {
            facts.powerKnown = true;
            facts.power = p;
            facts.toughness = t;
        }
    }
    for (const QString &keyword : face.keywords) {
        facts.changeling = facts.changeling || (keyword.trimmed() == QLatin1String("Changeling") &&
                                                facts.types.contains(QStringLiteral("Creature")));
    }
    return facts;
}

QString planTokens(const rules::CardScriptLibrary &library,
                   const rules::ScriptAbility &link,
                   TokenPlan &plan,
                   const EffectPlanContext *ctx,
                   bool countersHandled)
{
    rules::TokenEffect effect = rules::TokenEffect::parse(link, ctx ? svarsOf(*ctx) : nullptr);
    if (!effect.unsupported.isEmpty()) {
        return QStringLiteral("Token is not resolved by the server yet (%1)")
            .arg(effect.unsupported.join(QStringLiteral(", ")));
    }
    plan.tapped = effect.tapped;
    plan.attacking = effect.attacking;
    plan.attackPlayerId = effect.attackPlayerId;
    plan.blockingTriggeredAttacker = effect.blockingTriggeredAttacker;
    plan.attackPlaneswalkers = effect.attackPlaneswalkers;
    plan.owner = effect.owner;
    plan.atEot = effect.atEot;
    plan.atEotCondition = effect.endStepCondition;
    plan.rememberTokens = effect.rememberTokens;
    plan.rememberSource = effect.rememberSource;
    if ((effect.chosenType || effect.chosenColor) && !countersHandled) {
        return QStringLiteral("Token of the chosen type or colour is not resolved by this action yet");
    }
    plan.chosenType = effect.chosenType;
    plan.chosenColor = effect.chosenColor;
    if (effect.addTriggersFromExiled && !countersHandled) {
        return QStringLiteral("Token with another card's triggers is not resolved by this action yet");
    }
    if (effect.rememberExiled && !countersHandled) {
        return QStringLiteral("Token that remembers the cards its cost exiled is not resolved by this action yet");
    }
    plan.addTriggersFromExiled = effect.addTriggersFromExiled;
    plan.rememberExiled = effect.rememberExiled;
    plan.pumpKeywords = effect.pumpKeywords;
    plan.pumpUntilEndOfTurn = effect.pumpUntilEndOfTurn;
    // TOKEN-COUNTERS: only the resolver's own Token step puts counters on the tokens it makes; every other maker
    // refuses rather than dropping them.
    if (!effect.counterType.isEmpty()) {
        if (!countersHandled) {
            return QStringLiteral("Token with counters is not resolved by this action yet");
        }
        if (!effect.counterAmountExpr.isEmpty()) {
            int computed = 0;
            if (!ctx || !amountOf(link, QStringLiteral("WithCountersAmount"), *ctx, &computed)) {
                return QStringLiteral("Token with a computed counter amount is not resolved by the server yet");
            }
            effect.counterAmount = qMax(0, computed);
        }
        plan.counterType = effect.counterType;
        plan.counterAmount = effect.counterAmount;
    }
    if (!effect.amountExpr.isEmpty()) {
        int computed = 0;
        if (!ctx || !amountOf(link, QStringLiteral("TokenAmount"), *ctx, &computed)) {
            const bool missingXPaid = ctx && ctx->svars &&
                                      ctx->svars->value(effect.amountExpr).contains(QLatin1String("Count$xPaid")) &&
                                      (!ctx->spell || ctx->spell->getXPaid() < 0);
            if (missingXPaid) {
                return QStringLiteral(
                    "X was not paid through Pay Cost; use Pay Cost on the stack to set X or resolve this manually");
            }
            return QStringLiteral("Token with a computed amount is not resolved by the server yet");
        }
        effect.amount = qMax(0, computed); // a count below one makes no tokens
    }
    if (!effect.powerExpr.isEmpty() || !effect.toughnessExpr.isEmpty()) {
        // EXPR-COUNT-2: an X/X token. Worked out once, now, for every token this link makes (undo removes them).
        auto amount = [&](const QString &key, const QString &text, int *out) {
            bool ok = false;
            *out = text.trimmed().toInt(&ok);
            return ok || (ctx && amountOf(link, key, *ctx, out));
        };
        // A side the ability does not set stays the token script's printed number (`TokenPower$ X` alone: an X/1).
        // The script prints `*/1` for such a token, so each side is read on its own.
        int scriptPower = 0;
        int scriptToughness = 0;
        bool scriptHasPower = false;
        bool scriptHasToughness = false;
        if (effect.scripts.size() == 1) {
            const auto tokenScript = library.findToken(effect.scripts.first());
            if (tokenScript && !tokenScript->faces.isEmpty()) {
                const QString printed = tokenScript->faces.first().pt;
                scriptPower = printed.section(QLatin1Char('/'), 0, 0).trimmed().toInt(&scriptHasPower);
                scriptToughness = printed.section(QLatin1Char('/'), 1, 1).trimmed().toInt(&scriptHasToughness);
            }
        }
        int power = scriptPower;
        int toughness = scriptToughness;
        const bool powerOk = effect.powerExpr.isEmpty()
                                 ? scriptHasPower
                                 : amount(QStringLiteral("TokenPower"), effect.powerExpr, &power);
        // `TokenPower$ X | TokenToughness$ X` names one X: it is read once, so a random one is rolled once.
        const bool sameX = !effect.powerExpr.isEmpty() && effect.toughnessExpr == effect.powerExpr;
        if (sameX) {
            toughness = power;
        }
        const bool toughnessOk = sameX ? powerOk
                                 : effect.toughnessExpr.isEmpty()
                                     ? scriptHasToughness
                                     : amount(QStringLiteral("TokenToughness"), effect.toughnessExpr, &toughness);
        if (!powerOk || !toughnessOk) {
            return QStringLiteral("the token's power or toughness can't be worked out; create the tokens by hand");
        }
        plan.pt = QStringLiteral("%1/%2").arg(qMax(0, power)).arg(qMax(0, toughness));
    }
    for (const QString &name : effect.scripts) {
        if (effect.amount == 0) {
            break;
        }
        if (!library.findToken(name)) {
            return QStringLiteral("no token script '%1' on this server; create the tokens by hand").arg(name);
        }
        plan.tokens.append({name, effect.amount});
        plan.total += effect.amount;
        if (plan.total > MAX_TOKENS_PER_RESOLVE) {
            return QStringLiteral(
                       "this action would create %1 tokens, which exceeds the %2-token cap and must be resolved "
                       "manually")
                .arg(plan.total)
                .arg(MAX_TOKENS_PER_RESOLVE);
        }
    }
    return {};
}
} // namespace effectsupport
