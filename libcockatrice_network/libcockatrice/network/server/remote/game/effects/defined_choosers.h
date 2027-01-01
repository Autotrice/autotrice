#ifndef EFFECTS_DEFINED_CHOOSERS_H
#define EFFECTS_DEFINED_CHOOSERS_H

// CHANGEZONE-V5: `DefinedPlayer$` on an untargeted ChangeZone pick or search. Each named player makes their own pick
// from their own zone ("each player searches their library", "target opponent puts a creature from their hand onto the
// battlefield"); `You` or no DefinedPlayer$ is the caster alone. Players choose in APNAP order (CR 101.4): the active
// player first, then the others in turn order.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_utils.h"
#include "../server_game.h"
#include "../server_player.h"
#include "vote_expand.h"

#include <QList>
#include <QString>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_specs/defined_choosers_link_spec.h>
#include <libcockatrice/rules/player_spec.h>

namespace effecthandlers
{

/// CHANGEZONE-V6: the players the parent link targeted (a player target itself, or whose zone a card target is in),
/// conceded ones dropped.
inline void parentTargetPlayers(const EffectPlanContext &ctx, QList<Server_Player *> &out)
{
    for (const EffectTarget &each : ctx.parentTargets) {
        Server_Player *who = each.card ? each.controller : each.player;
        if (who && !who->getConceded() && !out.contains(who)) {
            out.append(who);
        }
    }
}

/// W13-CHOOSER: the target players: this link's own, or the parent link's for a link that targets nothing itself.
inline QList<Server_Player *> targetedPlayers(const EffectPlanContext &ctx)
{
    QList<EffectTarget> targets = ctx.parentTargets;
    if (ctx.targeted) {
        targets = effectsupport::linkTargets(ctx);
    }
    QList<Server_Player *> out;
    for (const EffectTarget &each : targets) {
        if (!each.card && each.player && !each.player->getConceded() && !out.contains(each.player)) {
            out.append(each.player);
        }
    }
    return out;
}

/// W13-CHOOSER: who picks from @p owner's zone for `Chooser$`.
inline QString
chooserFor(const rules::ScriptAbility &link, const EffectPlanContext &ctx, Server_Player *owner, Server_Player *&out)
{
    const rules::DefinedChoosersLinkSpec linkSpec{link};
    const QString who = linkSpec.chooser().trimmed();
    out = owner;
    if (who.isEmpty() || who == linkSpec.definedPlayer().trimmed()) {
        return {};
    }
    if (who == QLatin1String("You")) {
        out = ctx.caster;
    } else if (who == QLatin1String("Targeted") || who == QLatin1String("TargetedPlayer")) {
        const QList<Server_Player *> named = targetedPlayers(ctx);
        out = named.size() == 1 ? named.first() : nullptr;
    } else {
        // W21-9 ZONE-CHOOSER: one player the link already names (a trigger's player, the player the source is attached
        // to). `DefendingPlayer` is Forge's spelling of TriggeredDefendingPlayer. Several players (every opponent) or
        // none can't choose as one.
        const rules::PlayerSpec spec = rules::PlayerSpec::parse(
            who == QLatin1String("DefendingPlayer") ? QStringLiteral("TriggeredDefendingPlayer") : who);
        out = nullptr;
        // review-G1 (#4426): a property on an opponent base (`Opponent.withMoreLandsThanYou`) names some opponents,
        // not one chooser; the rules gates refuse it and it is decided by PlayerSpec here too.
        if (spec.kind != rules::PlayerSpec::Kind::Unsupported && spec.kind != rules::PlayerSpec::Kind::Each &&
            spec.kind != rules::PlayerSpec::Kind::Opponents &&
            spec.kind != rules::PlayerSpec::Kind::OppNonTriggeredTarget && !spec.isNarrowedOpponents()) {
            QList<Server_Player *> named;
            if (const QString reason = definedresolver::resolvePlayers(spec, ctx, named); !reason.isEmpty()) {
                return reason;
            }
            named.removeAll(nullptr);
            for (int i = named.size() - 1; i >= 0; --i) {
                if (named[i]->getConceded()) {
                    named.removeAt(i);
                }
            }
            out = named.size() == 1 ? named.first() : nullptr;
        }
    }
    return out ? QString() : QStringLiteral("can't tell who chooses (%1); resolve it by hand").arg(who);
}

/// B2: like chooserFor, but `Chooser$ Opponent` (any PlayerSpec::isOpponentsOnly word) names one opponent of the
/// caster: the only live one, or the one the caster picks when there are several. @p pending is set when that question
/// is still unanswered: the caller must stop at once and return an empty string (the resolver reports the question).
inline QString chooserOrAsk(const rules::ScriptAbility &link,
                            const EffectPlanContext &ctx,
                            Server_Player *owner,
                            Server_Player *&out,
                            bool &pending)
{
    const rules::DefinedChoosersLinkSpec linkSpec{link};
    pending = false;
    const QString who = linkSpec.chooser().trimmed();
    if (!rules::PlayerSpec::parse(who).isOpponentsOnly() || who == linkSpec.definedPlayer().trimmed()) {
        return chooserFor(link, ctx, owner, out);
    }
    out = nullptr;
    QList<Server_Player *> opponents;
    for (Server_Player *p : ctx.players) {
        if (p && p != ctx.caster && !p->getConceded()) {
            opponents.append(p);
        }
    }
    if (opponents.isEmpty()) {
        return QStringLiteral("there is no opponent to choose; resolve it by hand");
    }
    if (opponents.size() == 1) {
        out = opponents.first();
        return {};
    }
    PromptSpec prompt;
    prompt.kind = PromptSpec::PickPlayer;
    prompt.text = QStringLiteral("Choose the opponent who makes the choice");
    for (Server_Player *p : opponents) {
        prompt.options.append({QStringLiteral("p%1").arg(p->getPlayerId()),
                               QString::fromStdString(p->getUserInfo()->name()), p->getPlayerId()});
    }
    QStringList keys;
    if (!ctx.ask(prompt, keys)) {
        pending = true;
        return {};
    }
    const int id = keys.isEmpty() ? -1 : keys.first().mid(1).toInt();
    for (Server_Player *p : opponents) {
        if (p->getPlayerId() == id) {
            out = p;
        }
    }
    return out ? QString() : QStringLiteral("no opponent was chosen; resolve it by hand");
}

/// The players who act for @p link, conceded ones dropped. Returns a refusal reason (with @p out empty) for a form the
/// server does not read; an empty @p out with an empty return means nobody is left to act.
inline QString
definedChoosers(const rules::ScriptAbility &link, const EffectPlanContext &ctx, QList<Server_Player *> &out)
{
    const rules::DefinedChoosersLinkSpec linkSpec{link};
    QString who = linkSpec.definedPlayer().trimmed();
    // W13-CHOOSER: a link that targets a player acts on that player's zone.
    if (who.isEmpty() && ctx.targeted && linkSpec.hasValidTgts() && !targetedPlayers(ctx).isEmpty()) {
        who = QStringLiteral("Targeted");
    }
    if (who.isEmpty() || who == QLatin1String("You")) {
        if (ctx.caster) {
            out.append(ctx.caster);
        }
        return {};
    }
    QList<Server_Player *> named;
    if (who == QLatin1String("Targeted") || who == QLatin1String("TargetedPlayer")) {
        named = targetedPlayers(ctx);
        if (named.isEmpty()) {
            return QStringLiteral("there is no targeted player; resolve it by hand");
        }
    } else if (who == QLatin1String("ParentTarget")) {
        parentTargetPlayers(ctx, named); // CHANGEZONE-V6
    } else if ((who == QLatin1String("ReplacedPlayer") || who == QLatin1String("ReplacedTarget") ||
                who == QLatin1String("ReplacedSourceController")) &&
               ctx.definedPlayers) {
        // t5b: a replacement body names the players of the event it replaces; its context resolves them.
        named = ctx.definedPlayers(who);
    } else if (const QString reason = definedresolver::resolvePlayers(rules::PlayerSpec::parse(who), ctx, named);
               !reason.isEmpty()) {
        return reason;
    }
    // ctx.players is player-id order; walk seat order from the active player instead (the caster if that one is gone).
    Server_Player *first =
        ctx.game ? effecthandlers::findLivePlayer(ctx.game, ctx.game->turn().getActivePlayer()) : nullptr;
    if (!first || !ctx.players.contains(first)) {
        first = ctx.caster;
    }
    QList<Server_Player *> ordered =
        first && ctx.players.contains(first) ? voteexpand::votersFrom(first, ctx.players) : ctx.players;
    for (Server_Player *p : named) {
        if (!ordered.contains(p)) {
            ordered.append(p);
        }
    }
    for (Server_Player *p : ordered) {
        if (p && named.contains(p) && !p->getConceded()) {
            out.append(p);
        }
    }
    return {};
}

/// Runs @p planOne(player, ctx) for each acting player in order. The resolver stops at the first unanswered question,
/// so planning stops there too (a later player's question must not replace it).
template <class PlanOne>
QString planForChoosers(const rules::ScriptAbility &link, const EffectPlanContext &ctx, PlanOne &&planOne)
{
    QList<Server_Player *> choosers;
    if (const QString reason = definedChoosers(link, ctx, choosers); !reason.isEmpty()) {
        return reason;
    }
    bool stopped = false;
    EffectPlanContext inner = ctx;
    inner.ask = [&](const PromptSpec &spec, QStringList &keys) {
        if (ctx.ask(spec, keys)) {
            return true;
        }
        stopped = true;
        return false;
    };
    inner.askRevealingDraw = [&](const PromptSpec &spec, QStringList &keys) {
        if (ctx.askRevealingDraw(spec, keys)) {
            return true;
        }
        stopped = true;
        return false;
    };
    for (Server_Player *player : choosers) {
        if (const QString reason = planOne(player, inner); !reason.isEmpty()) {
            return reason;
        }
        if (stopped) {
            break;
        }
    }
    return {};
}

} // namespace effecthandlers

#endif
