// Manifest, ManifestDread and Incubate: the resolve side. The support side is libcockatrice/rules/effects/manifest.cpp.
//
// Manifest N (CR 701.40a): the top N cards of the caster's library go onto the battlefield face down. The face-down
// machinery Morph uses does the rest: a face-down permanent is a 2/2 with no name, text or types (CR 708.2a) in every
// count, static and P/T check, its front face's triggers and replacements don't see it enter, and notices never name
// it. Manifest dread (CR 701.62a): the caster looks at the top two cards, manifests one (PICK_CARDS, options sent only
// to the caster) and puts the other into their graveyard. Turning a manifested creature card face up for its mana
// cost (CR 701.40b) stays manual; a manifested card with Morph or Disguise turns up through Command_FlipCard pay_cost.
// Undo puts every card back on top of the library in its first order.
//
// Incubate N (CR 701.53a): an Incubator token (`incubator_c_0_0_a_phyrexian`) with N +1/+1 counters. Undo removes the
// token through the ordinary CreateTokens step; its counters go with it.

#include "../../server_response_containers.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "token_replace.h"

#include <QVariant>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kManifest = QStringLiteral("Manifest");
const QString kIncubatorScript = QStringLiteral("incubator_c_0_0_a_phyrexian");

QVariantList toVariants(const QList<int> &ids)
{
    QVariantList list;
    for (int id : ids) {
        list.append(id);
    }
    return list;
}

QList<int> fromVariants(const QVariant &value)
{
    QList<int> ids;
    for (const QVariant &v : value.toList()) {
        ids.append(v.toInt());
    }
    return ids;
}

QList<int> topIds(const Server_CardZone *deck, int n)
{
    QList<int> ids;
    for (const Server_Card *card : deck->getCards().mid(0, n)) {
        ids.append(card->getId());
    }
    return ids;
}

int positionOf(const Server_CardZone *deck, int cardId)
{
    const QList<Server_Card *> &cards = deck->getCards();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getId() == cardId) {
            return i;
        }
    }
    return -1;
}

/// Moves the library card @p cardId to @p target (face down on the battlefield). Returns its id there, or -1.
int moveFromLibrary(Server_Player *player, GameEventStorage &ges, int cardId, Server_CardZone *target, bool faceDown)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    const int pos = positionOf(deck, cardId);
    if (pos < 0) {
        return -1;
    }
    Server_Card *card = deck->getCards().at(pos);
    CardToMove move;
    move.set_card_id(pos);
    if (faceDown) {
        move.set_face_down(true);
    }
    const bool table = target->getName() == QLatin1String(ZoneNames::TABLE);
    if (mutators::moveCard(player, ges, deck, {&move}, target, 0, table ? kAutoTableRow : 0) != Response::RespOk) {
        return -1;
    }
    return target->getCard(card->getId()) ? card->getId() : -1;
}

/// One manifest: @p looked is the top of the library when planned (top first); @p manifested and @p graveyard split it.
class ManifestEffect : public PlannedEffect
{
public:
    ManifestEffect(Server_Player *_player, QList<int> _looked, QList<int> _manifested, QList<int> _graveyard)
        : player(_player), looked(std::move(_looked)), manifested(std::move(_manifested)),
          graveyard(std::move(_graveyard))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE);
        if (!deck || !table || !grave || topIds(deck, looked.size()) != looked) {
            return; // the top of the library changed since the plan: skip, never act on the wrong card
        }
        // Where each looked-at card went, in the looked order: "t<id>" on the battlefield, "g<id>" in the graveyard.
        QStringList placed;
        for (int id : looked) {
            int now = -1;
            QString where;
            if (manifested.contains(id)) {
                now = moveFromLibrary(player, ges, id, table, true);
                where = QStringLiteral("t");
            } else if (graveyard.contains(id)) {
                now = moveFromLibrary(player, ges, id, grave, false);
                where = QStringLiteral("g");
            }
            if (now >= 0) {
                placed.append(where + QString::number(now));
            }
        }
        if (placed.isEmpty()) {
            return;
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kManifest;
        step.playerId = player->getPlayerId();
        step.data.insert(QStringLiteral("placed"), placed);
        undoSteps.append(step);
    }

private:
    Server_Player *player;
    QList<int> looked;
    QList<int> manifested;
    QList<int> graveyard;
};

class IncubateEffect : public PlannedEffect
{
public:
    IncubateEffect(Server_Player *_caster,
                   rules::TokenAppearance _look,
                   int _amount,
                   const rules::CardScriptLibrary *_library,
                   QList<Server_Player *> _players)
        : caster(_caster), look(std::move(_look)), amount(_amount), library(_library), players(std::move(_players))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = caster->getZones().value(ZoneNames::TABLE);
        if (!table) {
            return;
        }
        const int x = qMax(0, table->getFreeGridColumn(-1, look.row, look.name, false));
        Server_Card *token = caster->createTokenCard(table, {look.name, QString()}, x, look.row, look.annotation, true,
                                                     ges, false, look.color, look.pt);
        token->setTokenScript(kIncubatorScript);
        ResolveUndoStep tokenStep;
        tokenStep.kind = ResolveUndoStep::CreateTokens;
        tokenStep.playerId = caster->getPlayerId();
        tokenStep.createdTokenIds.append(token->getId());
        undoSteps.append(tokenStep);
        // COUNTER-WRITERS: the token enters with its counters, so the counter lines of the battlefield change them.
        const int counters =
            library ? effectsupport::replacedCounterCount(*library, players, token, caster, QStringLiteral("+1/+1"),
                                                          amount, caster)
                    : amount;
        if (counters < 1) {
            return; // incubate 0: the Incubator token with no counters (CR 701.53a)
        }
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(token->getId());
        cmd.set_counter_type("+1/+1");
        cmd.set_counter_value(counters);
        ResponseContainer rc(0);
        caster->cmdSetCardCounter(cmd, rc, ges); // the counters go with the token on undo
    }

private:
    Server_Player *caster;
    rules::TokenAppearance look;
    int amount;
    const rules::CardScriptLibrary *library;
    QList<Server_Player *> players;
};

class ManifestHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kManifest;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Manifest"), QStringLiteral("ManifestDread")};
    }

    /// Manifest with several target players: plan() manifests for each in turn.
    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const bool targetsPlayers = link.has(QStringLiteral("ValidTgts"));
        if ((ctx.targeted && !targetsPlayers) || !ctx.caster) {
            return QStringLiteral("%1 with a target is not resolved by the server yet").arg(link.api);
        }
        // MANIFEST-TARGETS: each target player (one or several) manifests from their own library.
        if (targetsPlayers) {
            if (link.api != QLatin1String("Manifest")) {
                return QStringLiteral("%1 with a target is not resolved by the server yet").arg(link.api);
            }
            for (const EffectTarget &each : ctx.targets) {
                if (!each.player || each.card) {
                    return QStringLiteral("Manifest needs a targeted player; target one, or resolve it by hand");
                }
            }
        }
        // MANIFEST-PLAYER: `DefinedPlayer$ TargetedController` is whoever controlled the parent link's single target
        // (read at plan time, before an exile or the like moves it); Opponent / Player name those players; the default
        // is the caster.
        QList<Server_Player *> manifesters{ctx.caster};
        if (targetsPlayers) {
            manifesters.clear();
            for (const EffectTarget &each : ctx.targets) {
                manifesters.append(each.player);
            }
        }
        const QString who = link.param(QStringLiteral("DefinedPlayer")).trimmed();
        if (who == QLatin1String("TargetedController")) {
            if (ctx.parentTargets.size() != 1 || !ctx.parentTargetController) {
                return QStringLiteral("%1 needs the controller of one earlier target").arg(link.api);
            }
            manifesters = {ctx.parentTargetController};
        } else if (who == QLatin1String("Opponent") || who == QLatin1String("Player") ||
                   who == QLatin1String("Player.Opponent")) {
            if (!ctx.definedPlayers) {
                return QStringLiteral("%1 can't name its players here yet").arg(link.api);
            }
            manifesters = ctx.definedPlayers(who);
        } else if (!who.isEmpty() && who != QLatin1String("You")) {
            return QStringLiteral("%1 for another player is not resolved by the server yet").arg(link.api);
        }
        const bool remember = link.param(QStringLiteral("RememberManifested")).trimmed() == QLatin1String("True");
        if (remember && !ctx.remembered) {
            return QStringLiteral("%1 can't remember its cards here yet").arg(link.api);
        }
        const bool dread = link.api == QLatin1String("ManifestDread");
        int amount = 1;
        if (!dread && (!effectsupport::amountOf(link, QStringLiteral("Amount"), ctx, &amount, QStringLiteral("1")) ||
                       amount < 0)) { // a computed 0 manifests nothing
            return QStringLiteral("Manifest with a computed amount is not resolved by the server yet");
        }
        if (remember) {
            ctx.remembered->produced = true; // even when nothing is manifested, the remembering is known (empty)
        }
        for (Server_Player *player : manifesters) {
            if (!player || player->getConceded()) {
                continue;
            }
            const QString why = planOne(link, ctx, out, player, dread, amount, remember);
            if (!why.isEmpty()) {
                return why;
            }
        }
        return {};
    }

    QString planOne(const rules::ScriptAbility &link,
                    const EffectPlanContext &ctx,
                    EffectPlan &out,
                    Server_Player *player,
                    bool dread,
                    int amount,
                    bool remember) const
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        if (!deck) {
            return QStringLiteral("no library to manifest from");
        }
        const QList<Server_Card *> top = deck->getCards().mid(0, dread ? 2 : amount);
        QList<int> looked;
        for (const Server_Card *card : top) {
            looked.append(card->getId());
        }
        if (looked.isEmpty()) {
            return {}; // an empty library: nothing to manifest
        }
        QList<int> manifested = looked;
        QList<int> graveyard;
        if (dread && looked.size() == 2) {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            prompt.responderId = player->getPlayerId();
            prompt.min = 1;
            prompt.max = 1;
            prompt.text =
                QStringLiteral("Manifest dread: choose the card to manifest; the other goes to your graveyard");
            for (int i = 0; i < top.size(); ++i) {
                PromptOption o;
                o.key = QString::number(top[i]->getId());
                o.label = top[i]->getName();
                o.playerId = player->getPlayerId();
                o.zoneName = ZoneNames::DECK;
                o.cardId = i; // the hidden library is addressed by position
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            const int chosen = keys.value(0).toInt();
            if (!looked.contains(chosen)) {
                return QStringLiteral("the chosen card is no longer on top of the library");
            }
            manifested = {chosen};
            for (int id : looked) {
                if (id != chosen) {
                    graveyard.append(id);
                }
            }
        }
        if (remember) {
            // The cards keep their object across zones, so a later link finds them on the battlefield (face down).
            for (Server_Card *card : top) {
                if (manifested.contains(card->getId()) && !ctx.remembered->cards.contains(card)) {
                    ctx.remembered->cards.append(card);
                    ctx.remembered->enteringBattlefield.insert(card, player);
                }
            }
        }
        out.effects.append(std::make_shared<ManifestEffect>(player, looked, manifested, graveyard));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        if (!p) {
            return QStringLiteral("the player who manifested is no longer in the game");
        }
        for (const QString &entry : step.data.value(QStringLiteral("placed")).toStringList()) {
            const bool onTable = entry.startsWith(QLatin1Char('t'));
            Server_CardZone *zone = p->getZones().value(onTable ? ZoneNames::TABLE : ZoneNames::GRAVE);
            Server_Card *card = zone ? zone->getCard(entry.mid(1).toInt()) : nullptr;
            if (!card || (onTable && !card->getFaceDown())) {
                return onTable ? QStringLiteral("a manifested permanent has left the battlefield or was turned face up")
                               : QStringLiteral("a card put into the graveyard by manifest dread has left it");
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
        const QStringList placed = step.data.value(QStringLiteral("placed")).toStringList();
        // Last looked-at card first, each to the top, so the first one ends up on top again.
        for (int i = placed.size() - 1; i >= 0; --i) {
            const bool onTable = placed[i].startsWith(QLatin1Char('t'));
            Server_CardZone *zone = p->getZones().value(onTable ? ZoneNames::TABLE : ZoneNames::GRAVE);
            CardToMove move;
            move.set_card_id(placed[i].mid(1).toInt());
            move.set_face_down(false);
            mutators::moveCard(p, ges, zone, {&move}, deck, 0, 0, false);
        }
    }
};

class IncubateHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return QStringLiteral("Incubate");
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Incubate")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (ctx.targeted || !ctx.library || !ctx.caster) {
            return QStringLiteral("%1 with a target is not resolved by the server yet").arg(link.api);
        }
        int amount = 1;
        if (!effectsupport::amountOf(link, QStringLiteral("Amount"), ctx, &amount, QStringLiteral("1")) || amount < 0) {
            return QStringLiteral("Incubate with a computed amount is not resolved by the server yet");
        }
        if (!ctx.library->findToken(kIncubatorScript)) {
            return QStringLiteral("no Incubator token script on this server; incubate by hand");
        }
        if (amount > 0) {
            // The token is not on the board yet, so any counter line the server can't read could apply to it.
            if (const Server_Card *replacer = effectsupport::blockingReplacer(
                    *ctx.library, ctx.players, rules::ReplacementSpec::AddCounterEvent)) {
                return QStringLiteral("%1 changes how counters are put on permanents; incubate by hand")
                    .arg(nameOf(replacer));
            }
        }
        const rules::ScriptAbility token = rules::ScriptAbility::parse(
            QStringLiteral("DB$ Token | TokenScript$ %1 | TokenAmount$ 1").arg(kIncubatorScript));
        effectsupport::TokenPlan tokenPlan;
        tokenPlan.total = ctx.tokensPlanned ? *ctx.tokensPlanned : 0;
        if (const QString reason = effectsupport::planTokens(*ctx.library, token, tokenPlan); !reason.isEmpty()) {
            return reason;
        }
        int replaced = 1;
        QString why;
        if (!effectsupport::replacedTokenCount(
                *ctx.library, ctx.players, ctx.caster,
                effectsupport::plannedTokenFacts(*ctx.library, kIncubatorScript, true, false), 1, &replaced, &why)) {
            return why;
        }
        if (replaced != 1) {
            return QStringLiteral(
                "a replacement effect changes how many Incubator tokens are created; incubate by hand");
        }
        if (ctx.tokensPlanned) {
            *ctx.tokensPlanned = tokenPlan.total;
        }
        const rules::TokenAppearance look = rules::tokenAppearance(ctx.library->findToken(kIncubatorScript)->faces[0]);
        out.effects.append(std::make_shared<IncubateEffect>(ctx.caster, look, amount, ctx.library, ctx.players));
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

std::shared_ptr<const EffectHandler> effecthandlers::makeManifestHandler()
{
    return std::make_shared<ManifestHandler>();
}

std::shared_ptr<const EffectHandler> effecthandlers::makeIncubateHandler()
{
    return std::make_shared<IncubateHandler>();
}
