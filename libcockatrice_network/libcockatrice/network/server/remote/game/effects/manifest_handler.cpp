// Manifest, ManifestDread, Incubate and Cloak: the resolve side. The support side is
// libcockatrice/rules/effects/manifest.cpp.
//
// Cloak N (CR 701.58) is manifest with two differences the server models: the face-down card is marked cloaked (so
// the keyword reader can give it ward {2}) and a cloaked creature card may be turned face up for its mana cost
// (server_morph.cpp). `RememberCloaked$ True` remembers the cards for a later link like RememberManifested.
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
#include "../server_rules_support.h"
#include "../server_trigger_offers.h"
#include "exiled_with.h"
#include "token_replace.h"

#include <QHash>
#include <QVariant>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/valid_selector.h>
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
int moveFromLibrary(Server_Player *player,
                    GameEventStorage &ges,
                    int cardId,
                    Server_CardZone *target,
                    bool faceDown,
                    bool tapped = false)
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
    if (tapped && table) {
        move.set_tapped(true);
    }
    if (mutators::moveCard(player, ges, deck, {&move}, target, 0, table ? kAutoTableRow : 0) != Response::RespOk) {
        return -1;
    }
    return target->getCard(card->getId()) ? card->getId() : -1;
}

/// One manifest (or cloak): @p looked is the top of the library when planned (top first); @p manifested and
/// @p graveyard split it. A cloaked card is also marked as such (ward {2} while face down, CR 701.58).
class ManifestEffect : public PlannedEffect
{
public:
    ManifestEffect(Server_Player *_player,
                   QList<int> _looked,
                   QList<int> _manifested,
                   QList<int> _graveyard,
                   bool _cloaked = false,
                   bool _tapped = false,
                   bool _dread = false)
        : player(_player), looked(std::move(_looked)), manifested(std::move(_manifested)),
          graveyard(std::move(_graveyard)), cloaked(_cloaked), tapped(_tapped), dread(_dread)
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
                now = moveFromLibrary(player, ges, id, table, true, tapped);
                where = QStringLiteral("t");
                if (now >= 0 && cloaked) {
                    if (Server_Card *card = table->getCard(now)) {
                        card->setCloaked(true);
                    }
                }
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
        // Mode$ ManifestDread: the player manifested dread, noted once per instruction after the cards were put
        // where they went (the trigger may read the graveyard card this way).
        Server_Game *game = player->getGame();
        if (dread && game && game->getAutomateCardEffects()) {
            TriggerEvent event;
            event.kind = rules::TriggerSpec::Event::ManifestDread;
            event.controllerId = player->getPlayerId();
            event.turnPlayerId = game->getActivePlayer();
            game->noteTriggerEvent(event);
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
    bool cloaked;
    bool tapped;
    bool dread;
};

/// MANIFEST-DEFINED: manifests cards taken from the Remembered set. Each card leaves the zone it is in (usually exile
/// or the library) and enters @p player's battlefield face down; undo puts each card back where it was, face down
/// again if it was. With @p fromTop the cards were planned as the top cards of their libraries, and one that is no
/// longer on top is skipped. With @p shuffled the cards are a face-down pile that is shuffled first: they enter in a
/// random order, and no other player can tell which one is which.
class ManifestRememberedEffect : public PlannedEffect
{
public:
    ManifestRememberedEffect(Server_Player *_player,
                             QList<Server_Card *> _cards,
                             bool _cloaked = false,
                             bool _tapped = false,
                             bool _fromTop = false,
                             bool _shuffled = false)
        : player(_player), cards(std::move(_cards)), cloaked(_cloaked), tapped(_tapped), fromTop(_fromTop),
          shuffled(_shuffled)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        if (!table) {
            return;
        }
        const QHash<const Server_Card *, Before> pile =
            shuffled ? shufflePile(table) : QHash<const Server_Card *, Before>();
        for (Server_Card *card : cards) {
            Server_CardZone *from = card ? card->getZone() : nullptr;
            if (!from || from == table || !from->getPlayer()) {
                continue; // moved since the plan, or already a permanent
            }
            if (fromTop && (from->getName() != QLatin1String(ZoneNames::DECK) || from->getCards().first() != card)) {
                continue; // the top of the library changed since the plan: never act on the wrong card
            }
            const int ownerId = from->getPlayer()->getPlayerId();
            const int slot = int(from->getCards().indexOf(card));
            const int pileId = card->getId();
            const Before before = pile.value(card, Before{pileId, card->getFaceDown()});
            CardToMove move;
            // A hidden zone addresses its cards by position, every other zone by id.
            move.set_card_id(from->getType() == ServerInfo_Zone::HiddenZone ? slot : pileId);
            move.set_face_down(true);
            move.set_tapped(tapped);
            // The player may look at their own face-down cards (CR 708.5), but their client followed the ids too: a
            // reversed move tells them, and only them, the name. It counts its column back from the end of the zone.
            const int x = shuffled ? int(table->getCards().size()) : 0;
            if (mutators::moveCard(player, ges, from, {&move}, table, x, kAutoTableRow, true, false, shuffled) !=
                Response::RespOk) {
                continue;
            }
            // A face-down move gives the card a new id in the zone it landed in.
            Server_Card *entered = table->getCard(card->getId());
            if (!entered) {
                continue;
            }
            if (cloaked) {
                entered->setCloaked(true);
            }
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::Handler;
            step.handler = kManifest;
            step.playerId = ownerId;
            step.cardId = card->getId();
            step.data.insert(QStringLiteral("origin"), from->getName());
            step.data.insert(QStringLiteral("fromId"), before.id);
            step.data.insert(QStringLiteral("slot"), slot);
            step.data.insert(QStringLiteral("faceDown"), before.faceDown);
            step.data.insert(QStringLiteral("holder"), player->getPlayerId());
            undoSteps.append(step);
        }
    }

private:
    /// How a card of the pile lay before the shuffle, for the undo.
    struct Before
    {
        int id = -1;
        bool faceDown = false;
    };

    /// Shuffles @ref cards and hands the ids they have in each zone out again in the new order. Clients saw which card
    /// got which id as it was exiled, and the move to the battlefield names that id. The pile is face down, so a card
    /// that was exiled face up (Jeskai Infiltrator) is turned down first, or its move would name it.
    QHash<const Server_Card *, Before> shufflePile(const Server_CardZone *table)
    {
        QHash<const Server_Card *, Before> before;
        QHash<const Server_CardZone *, QList<int>> ids;
        for (Server_Card *card : cards) {
            const Server_CardZone *from = card ? card->getZone() : nullptr;
            if (!from || from == table || from->getType() == ServerInfo_Zone::HiddenZone) {
                continue;
            }
            before.insert(card, Before{card->getId(), card->getFaceDown()});
            ids[from].append(card->getId());
        }
        for (int i = 0; i + 1 < cards.size(); ++i) {
            cards.swapItemsAt(i, int(rng->rand(i, int(cards.size()) - 1)));
        }
        for (Server_Card *card : std::as_const(cards)) {
            if (before.contains(card)) {
                card->setId(ids[card->getZone()].takeFirst());
                card->setFaceDown(true);
            }
        }
        return before;
    }

    Server_Player *player;
    QList<Server_Card *> cards;
    bool cloaked;
    bool tapped;
    bool fromTop;
    bool shuffled;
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
        Server_Card *token = caster->createTokenCard(table, {look.name, QString(), kIncubatorScript, look.types}, x,
                                                     look.row, look.annotation, true, ges, false, look.color, look.pt);
        ResolveUndoStep tokenStep;
        tokenStep.kind = ResolveUndoStep::CreateTokens;
        tokenStep.playerId = caster->getPlayerId();
        tokenStep.createdTokenIds.append(token->getId());
        undoSteps.append(tokenStep);
        // COUNTER-WRITERS: the token enters with its counters, so the counter lines of the battlefield change them.
        const int counters = library ? effectsupport::replacedCounterCount(*library, players, token, caster,
                                                                           QStringLiteral("+1/+1"), amount, caster)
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
        return {QStringLiteral("Manifest"), QStringLiteral("ManifestDread"), QStringLiteral("Cloak")};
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
        // MANIFEST-FROM-HAND: the cards to manifest are chosen from a hand (`Choices$ ... | ChoiceZone$ Hand`).
        // Only a plain Manifest of the caster's own hand is read (CHOICE-ZONE below); any other form is refused,
        // since taking the top of the library instead would manifest a different card.
        const bool fromHand = link.has(QStringLiteral("Choices")) || link.has(QStringLiteral("ChoiceZone"));
        const bool cloakApi = link.api == QLatin1String("Cloak");
        const QString zoneParam = link.param(QStringLiteral("ChoiceZone")).trimmed();
        // TARGETED-HAND: each target player picks from their own hand (`Choices$ Card.TargetedPlayerOwn`).
        const bool targetedHand =
            fromHand && targetsPlayers && link.api == QLatin1String("Manifest") &&
            link.param(QStringLiteral("Choices")).trimmed() == QLatin1String("Card.TargetedPlayerOwn") &&
            zoneParam == QLatin1String("Hand") &&
            link.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("Targeted") &&
            !link.has(QStringLiteral("Defined"));
        if (fromHand && !targetedHand &&
            ((link.api != QLatin1String("Manifest") && !cloakApi) || targetsPlayers ||
             !link.has(QStringLiteral("Choices")) ||
             (zoneParam != QLatin1String("Hand") && !(cloakApi && zoneParam.isEmpty())) ||
             link.has(QStringLiteral("DefinedPlayer")) || link.has(QStringLiteral("Defined")))) {
            return QStringLiteral("%1 choosing the cards from a hand is not resolved by the server yet").arg(link.api);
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
        if (who == QLatin1String("Targeted")) {
            // MANIFEST-TARGETS: the link's own player targets are the manifesters, set above.
            if (!targetsPlayers) {
                return QStringLiteral("%1 names its targets but takes none").arg(link.api);
            }
        } else if (who == QLatin1String("TargetedController")) {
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
        } else if (who == QLatin1String("RememberedController") || who == QLatin1String("RememberedOwner")) {
            // t8-084: every controller (owner) of the cards an earlier link remembered manifests. Read at plan time,
            // when those cards have not moved yet, so the zone holder is the controller.
            if (targetsPlayers || !ctx.remembered || !ctx.remembered->produced) {
                return QStringLiteral("%1 needs the cards an earlier link remembered; resolve it by hand")
                    .arg(link.api);
            }
            QSet<Server_Player *> named;
            for (Server_Card *card : ctx.remembered->cards) {
                Server_CardZone *zone = card ? card->getZone() : nullptr;
                auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                if (holder) {
                    named.insert(who == QLatin1String("RememberedOwner")
                                     ? effectsupport::cardOwner(ctx.game, card, holder)
                                     : holder);
                }
            }
            manifesters.clear();
            for (Server_Player *p : ctx.players) {
                if (named.contains(p)) {
                    manifesters.append(p);
                }
            }
        } else if (who == QLatin1String("Player.HasCardsInExile_Card.ExiledWithSource_GE1")) {
            // T8-815: every player holding a card in exile that the source exiled manifests (in turn order).
            if (targetsPlayers) {
                return QStringLiteral("%1 needs the cards its source exiled; resolve it by hand").arg(link.api);
            }
            QSet<const Server_Card *> exiled;
            if (const QString reason = effecthandlers::exiledWithSourceCards(ctx, exiled); !reason.isEmpty()) {
                return reason;
            }
            QSet<Server_Player *> named;
            for (const Server_Card *card : exiled) {
                Server_CardZone *zone = card ? card->getZone() : nullptr;
                auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                if (holder && zone->getName() == QLatin1String(ZoneNames::EXILE)) {
                    named.insert(holder);
                }
            }
            manifesters.clear();
            for (Server_Player *p : ctx.players) {
                if (named.contains(p)) {
                    manifesters.append(p);
                }
            }
        } else if (!who.isEmpty() && who != QLatin1String("You")) {
            return QStringLiteral("%1 for another player is not resolved by the server yet").arg(link.api);
        }
        const bool cloak = link.api == QLatin1String("Cloak");
        // CLOAK-TAPPED: the cloaked cards enter the battlefield tapped.
        const bool tapped = cloak && link.param(QStringLiteral("Tapped")).trimmed() == QLatin1String("True");
        const bool remember = link.param(QStringLiteral("RememberManifested")).trimmed() == QLatin1String("True") ||
                              link.param(QStringLiteral("RememberCloaked")).trimmed() == QLatin1String("True");
        if (remember && !ctx.remembered) {
            return QStringLiteral("%1 can't remember its cards here yet").arg(link.api);
        }
        // CHOICE-ZONE: the caster picks cards from their own hand and manifests them face down (Scroll of Fate).
        // The prompt goes to the hand's owner only.
        if (targetedHand) {
            // Each target player in turn; once a question is pending, later players wait for its answer.
            if (remember) {
                ctx.remembered->produced = true; // known (empty) even with no target
            }
            EffectPlanContext inner = ctx;
            bool pending = false;
            if (inner.ask) {
                const auto outerAsk = inner.ask;
                inner.ask = [&pending, outerAsk](const PromptSpec &spec, QStringList &keys) {
                    const bool answered = !pending && outerAsk(spec, keys);
                    pending = pending || !answered;
                    return answered;
                };
            }
            for (Server_Player *each : manifesters) {
                if (!each || each->getConceded()) {
                    continue;
                }
                const QString why = planHandChoices(link, inner, out, each, remember, cloak, tapped);
                if (!why.isEmpty() || pending) {
                    return why;
                }
            }
            return {};
        }
        if (fromHand) {
            return planHandChoices(link, ctx, out, ctx.caster, remember, cloak, tapped);
        }
        const bool dread = link.api == QLatin1String("ManifestDread");
        // ACTING-PLAYER: `Defined$ ValidLibrary Card.TopLibrary+ControlledBy P` (or OwnedBy) names the card, not the
        // manifester: the caster manifests the top card of P's library (CR 701.40a: under the manifesting player's
        // control, whoever owns it).
        const QString defined = link.param(QStringLiteral("Defined")).trimmed();
        if (const QString topPlayer = rules::PlayerSpec::topOfLibraryPlayer(defined); !topPlayer.isEmpty()) {
            if (dread || targetsPlayers || (!who.isEmpty() && who != QLatin1String("You")) ||
                link.param(QStringLiteral("Amount"), QStringLiteral("1")).trimmed() != QLatin1String("1")) {
                return QStringLiteral("%1 from another player's library is not resolved by the server in this form yet")
                    .arg(link.api);
            }
            if (!ctx.definedPlayers) {
                return QStringLiteral("%1 can't name its players here yet").arg(link.api);
            }
            const QList<Server_Player *> libraries = ctx.definedPlayers(topPlayer);
            if (libraries.isEmpty()) {
                return QStringLiteral("%1 names no player whose library to manifest from").arg(link.api);
            }
            QList<Server_Card *> tops;
            for (Server_Player *each : libraries) {
                const Server_CardZone *deck = each->getZones().value(ZoneNames::DECK);
                if (deck && !deck->getCards().isEmpty()) {
                    tops.append(deck->getCards().first());
                }
            }
            if (remember) {
                ctx.remembered->produced = true; // even when every library is empty
            }
            return planCards(ctx, out, ctx.caster, tops, remember, cloak, tapped, true);
        }
        // MANIFEST-DEFINED: `Defined$ Remembered` manifests the cards an earlier link remembered instead of the top
        // of the library, `Amount$` limiting how many (all of them without it). Cloak's default source is the top of
        // the library, which it may name (`Defined$ TopOfLibrary`).
        if (!defined.isEmpty() && !(cloak && defined == QLatin1String("TopOfLibrary"))) {
            if (defined != QLatin1String("Remembered")) {
                return QStringLiteral("%1 can't manifest %2 yet").arg(link.api, defined);
            }
            if (dread || targetsPlayers) {
                return QStringLiteral("%1 of a Remembered set is not resolved by the server yet").arg(link.api);
            }
            if (!ctx.remembered || !ctx.remembered->produced) {
                return QStringLiteral("Manifest has no Remembered cards to read here");
            }
            if (manifesters.size() != 1) {
                return QStringLiteral("Manifest of a Remembered set needs one player");
            }
            int limit = -1; // no Amount$: every remembered card
            if (link.has(QStringLiteral("Amount")) &&
                (!effectsupport::amountOf(link, QStringLiteral("Amount"), ctx, &limit, QStringLiteral("1")) ||
                 limit < 0)) {
                return QStringLiteral("Manifest with a computed amount is not resolved by the server yet");
            }
            const bool shuffled = link.param(QStringLiteral("Shuffle")).trimmed() == QLatin1String("True");
            return planRemembered(ctx, out, manifesters.first(), limit, remember, cloak, tapped, shuffled);
        }
        int amount = 1;
        if (!effectsupport::amountOf(link, QStringLiteral("Amount"), ctx, &amount, QStringLiteral("1")) ||
            amount < 0) { // a computed 0 manifests nothing
            return QStringLiteral("Manifest with a computed amount is not resolved by the server yet");
        }
        if (remember) {
            ctx.remembered->produced = true; // even when nothing is manifested, the remembering is known (empty)
        }
        // Once a question is pending, later links would ask out of order: stop planning there.
        EffectPlanContext inner = ctx;
        bool pending = false;
        if (inner.ask) {
            const auto outerAsk = inner.ask;
            inner.ask = [&pending, outerAsk](const PromptSpec &spec, QStringList &keys) {
                const bool answered = !pending && outerAsk(spec, keys);
                pending = pending || !answered;
                return answered;
            };
        }
        for (Server_Player *player : manifesters) {
            if (!player || player->getConceded()) {
                continue;
            }
            // Manifest dread is done once per Amount$, each looking at the next two cards. Nothing moves while
            // planning, so the cards an earlier one takes are excluded by hand.
            QSet<const Server_Card *> planned;
            for (int i = 0; i < (dread ? amount : 1) && !pending; ++i) {
                const QString why =
                    planOne(link, inner, out, player, dread, dread ? 1 : amount, remember, cloak, tapped, planned);
                if (!why.isEmpty()) {
                    return why;
                }
            }
            if (pending) {
                return {};
            }
        }
        return {};
    }

    /// MANIFEST-DEFINED: plans the face-down entry of up to @p limit cards of the Remembered set (@p limit below 0:
    /// all of them) under @p player's control.
    QString planRemembered(const EffectPlanContext &ctx,
                           EffectPlan &out,
                           Server_Player *player,
                           int limit,
                           bool remember,
                           bool cloak,
                           bool tapped,
                           bool shuffled) const
    {
        QList<Server_Card *> picked;
        for (Server_Card *card : ctx.remembered->cards) {
            if (limit >= 0 && picked.size() >= limit) {
                break;
            }
            if (!card || !card->getZone()) {
                continue; // gone: nothing to manifest
            }
            // Already a permanent: nothing to manifest. A permanent an earlier link of this resolve exiles is not one
            // by the time this link runs (t8-954: exile it face down, then cloak it).
            if (card->getZone()->getName() == QLatin1String(ZoneNames::TABLE) &&
                !(ctx.isLeaving && ctx.isLeaving(card))) {
                continue;
            }
            picked.append(card);
        }
        return planCards(ctx, out, player, picked, remember, cloak, tapped, false, shuffled);
    }

    /// Plans the face-down entry of @p picked, each from the zone it is in, under @p player's control. @p fromTop: they
    /// are the top cards of their libraries, and must still be when the effect runs.
    static QString planCards(const EffectPlanContext &ctx,
                             EffectPlan &out,
                             Server_Player *player,
                             const QList<Server_Card *> &picked,
                             bool remember,
                             bool cloak,
                             bool tapped,
                             bool fromTop,
                             bool shuffled = false)
    {
        if (picked.isEmpty()) {
            return {};
        }
        if (remember) {
            // The cards keep their object across zones, so a later link finds them on the battlefield (face down).
            for (Server_Card *card : picked) {
                if (!ctx.remembered->cards.contains(card)) {
                    ctx.remembered->cards.append(card);
                }
                ctx.remembered->enteringBattlefield.insert(card, player);
            }
        }
        out.effects.append(
            std::make_shared<ManifestRememberedEffect>(player, picked, cloak, tapped, fromTop, shuffled));
        return {};
    }

    /// CHOICE-ZONE: asks @p player (the caster, who owns the hand the pool is read from) which cards of their
    /// hand to manifest, then manifests them face down through the same entry a Remembered set uses.
    QString planHandChoices(const rules::ScriptAbility &link,
                            const EffectPlanContext &ctx,
                            EffectPlan &out,
                            Server_Player *player,
                            bool remember,
                            bool cloak,
                            bool tapped) const
    {
        if (!ctx.library) {
            return QStringLiteral("Manifest can't read its Choices here");
        }
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        if (!hand) {
            return QStringLiteral("no hand to manifest from");
        }
        const QString choices = link.param(QStringLiteral("Choices")).trimmed();
        // `Card.TargetedPlayerOwn`: the pool is the target player's whole hand, which is already this player's own.
        const rules::ValidSelector selector = rules::ValidSelector::parse(
            choices == QLatin1String("Card.TargetedPlayerOwn") ? QStringLiteral("Card") : choices);
        if (!selector.unsupported.isEmpty()) {
            return QStringLiteral("Manifest can't read Choices$ %1").arg(choices);
        }
        int amount = 1;
        if (!effectsupport::amountOf(link, QStringLiteral("Amount"), ctx, &amount, QStringLiteral("1")) || amount < 0) {
            return QStringLiteral("Manifest with a computed amount is not resolved by the server yet");
        }
        if (remember) {
            // The remembering is known even when the hand offers nothing (the library path sets it the same way),
            // so a later `Defined$ Remembered` reads this link's set and not stale memory.
            ctx.remembered->produced = true;
        }
        PromptSpec pick;
        pick.kind = PromptSpec::PickCards;
        pick.responderId = player->getPlayerId();
        pick.text = QStringLiteral("Choose cards from your hand to put face down");
        QMap<QString, Server_Card *> byKey;
        const QList<Server_Card *> cards = hand->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            Server_Card *card = cards[i];
            const rules::Match m =
                selector.matches(serverrules::factsOf(*ctx.library, card, true, false, false, ctx.sourcePermanent));
            if (m == rules::Match::Unknown) {
                return QStringLiteral("can't tell whether %1 matches %2; resolve it by hand")
                    .arg(nameOf(card), choices);
            }
            if (m != rules::Match::Yes) {
                continue;
            }
            PromptOption o;
            o.key = QString::number(i);
            o.label = nameOf(card);
            o.playerId = player->getPlayerId();
            o.zoneName = ZoneNames::HAND;
            o.cardId = card->getId(); // a hand addresses its cards by id, not by position
            pick.options.append(o);
            byKey.insert(o.key, card);
        }
        if (pick.options.isEmpty() || amount == 0) {
            return {}; // an empty hand manifests nothing
        }
        pick.min = qMin(amount, int(pick.options.size()));
        pick.max = pick.min;
        QStringList keys;
        if (!ctx.ask || !ctx.ask(pick, keys)) {
            return {}; // asked: the resolver reports the question
        }
        QList<Server_Card *> picked;
        for (const QString &key : keys) {
            Server_Card *card = byKey.value(key, nullptr);
            if (card && !picked.contains(card)) {
                picked.append(card);
            }
        }
        if (picked.isEmpty()) {
            return {};
        }
        if (remember && ctx.remembered) {
            // The cards keep their object across zones, so a later link finds them on the battlefield (face down).
            for (Server_Card *card : picked) {
                if (!ctx.remembered->cards.contains(card)) {
                    ctx.remembered->cards.append(card);
                }
                ctx.remembered->enteringBattlefield.insert(card, player);
            }
        }
        out.effects.append(std::make_shared<ManifestRememberedEffect>(player, picked, cloak, tapped));
        return {};
    }

    QString planOne(const rules::ScriptAbility &link,
                    const EffectPlanContext &ctx,
                    EffectPlan &out,
                    Server_Player *player,
                    bool dread,
                    int amount,
                    bool remember,
                    bool cloak,
                    bool tapped,
                    QSet<const Server_Card *> &planned) const
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        if (!deck) {
            return QStringLiteral("no library to manifest from");
        }
        const int want = dread ? 2 : amount;
        QList<Server_Card *> top;
        for (Server_Card *card : deck->getCards()) {
            if (int(top.size()) >= want) {
                break; // an amount of 0 takes none
            }
            if (planned.contains(card)) {
                continue; // an earlier Manifest dread of this resolve looks past it
            }
            top.append(card);
        }
        QList<int> looked;
        for (const Server_Card *card : top) {
            looked.append(card->getId());
        }
        for (const Server_Card *card : std::as_const(top)) {
            planned.insert(card); // the next dread looks at the cards after these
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
        out.effects.append(
            std::make_shared<ManifestEffect>(player, looked, manifested, graveyard, cloak, tapped, dread));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (step.data.contains(QStringLiteral("fromId"))) {
            // MANIFEST-DEFINED: the card must still be face down on the manifester's battlefield.
            Server_Player *owner = findLivePlayer(game, step.playerId);
            Server_Player *holder = findLivePlayer(game, step.data.value(QStringLiteral("holder")).toInt());
            Server_CardZone *to =
                owner ? owner->getZones().value(step.data.value(QStringLiteral("origin")).toString()) : nullptr;
            Server_CardZone *table = holder ? holder->getZones().value(ZoneNames::TABLE) : nullptr;
            Server_Card *card = table ? table->getCard(step.cardId) : nullptr;
            if (!owner || !to) {
                return QStringLiteral("the player whose card was manifested is no longer in the game");
            }
            if (!card || !card->getFaceDown()) {
                return QStringLiteral("a manifested card has left the battlefield or was turned face up");
            }
            return {};
        }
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
        if (step.data.contains(QStringLiteral("fromId"))) {
            undoRemembered(game, step, ges);
            return;
        }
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

    /// MANIFEST-DEFINED: puts a manifested card back into the zone it came from, at its slot, face down again if it
    /// was.
    static void undoRemembered(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges)
    {
        Server_Player *owner = findLivePlayer(game, step.playerId);
        Server_Player *holder = findLivePlayer(game, step.data.value(QStringLiteral("holder")).toInt());
        Server_CardZone *to =
            owner ? owner->getZones().value(step.data.value(QStringLiteral("origin")).toString()) : nullptr;
        Server_CardZone *table = holder ? holder->getZones().value(ZoneNames::TABLE) : nullptr;
        Server_Card *card = table ? table->getCard(step.cardId) : nullptr;
        if (!card || !to) {
            return;
        }
        if (holder != owner) {
            // The card entered under another player's control: go back to its owner's battlefield first (only the
            // battlefield can change controllers), then to the zone it came from.
            Server_CardZone *ownerTable = owner->getZones().value(ZoneNames::TABLE);
            if (!ownerTable) {
                return;
            }
            CardToMove hop;
            hop.set_card_id(card->getId());
            if (mutators::moveCard(holder, ges, table, {&hop}, ownerTable, 0, 0) != Response::RespOk) {
                return;
            }
            table = ownerTable;
        }
        CardToMove back;
        back.set_card_id(card->getId()); // a control change or a face-down move gives it a new id
        back.set_face_down(step.data.value(QStringLiteral("faceDown")).toBool());
        const int slot = qMin(step.data.value(QStringLiteral("slot")).toInt(), int(to->getCards().size()));
        mutators::moveCard(owner, ges, table, {&back}, to, slot, 0, false);
        // The move may have given the card another id; the earlier undo steps of this resolve still name the one it
        // had in the origin zone (a stacked card keeps its stack order, so it is left alone there).
        const int fromId = step.data.value(QStringLiteral("fromId")).toInt();
        if (card->getZone() == to && to->getName() != QLatin1String(ZoneNames::STACK) && card->getId() != fromId) {
            card->setId(fromId);
            game->markRewindResync(); // the clients only know the id the move gave it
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
        // ACTING-PLAYER: `Defined$` names the player who incubates (Excise the Imperfect: the exiled permanent's
        // controller). You or no Defined$ is the caster.
        Server_Player *actor = ctx.caster;
        const QString who = link.param(QStringLiteral("Defined")).trimmed();
        if (!who.isEmpty() && ctx.definedPlayers) {
            const QList<Server_Player *> named = ctx.definedPlayers(who);
            if (named.size() != 1) {
                return QStringLiteral("Incubate for %1 is not resolved by the server yet").arg(who);
            }
            actor = named.first();
        }
        if ((ctx.targeted && who.isEmpty()) || !ctx.library || !actor) {
            return QStringLiteral("%1 with a target is not resolved by the server yet").arg(link.api);
        }
        int amount = 1;
        if (!effectsupport::amountOf(link, QStringLiteral("Amount"), ctx, &amount, QStringLiteral("1")) || amount < 0) {
            return QStringLiteral("Incubate with a computed amount is not resolved by the server yet");
        }
        // INCUBATE-TIMES: `Times$ N` repeats the incubate, one Incubator token each time.
        int times = 1;
        if (!effectsupport::amountOf(link, QStringLiteral("Times"), ctx, &times, QStringLiteral("1")) || times < 0) {
            return QStringLiteral("Incubate with a computed number of repeats is not resolved by the server yet");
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
        const rules::TokenAppearance look = rules::tokenAppearance(ctx.library->findToken(kIncubatorScript)->faces[0]);
        effectsupport::TokenPlan tokenPlan;
        tokenPlan.total = ctx.tokensPlanned ? *ctx.tokensPlanned : 0;
        for (int i = 0; i < times; ++i) {
            if (const QString reason = effectsupport::planTokens(*ctx.library, token, tokenPlan); !reason.isEmpty()) {
                return reason;
            }
            int replaced = 1;
            QString why;
            if (!effectsupport::replacedTokenCount(
                    *ctx.library, ctx.players, actor,
                    effectsupport::plannedTokenFacts(*ctx.library, kIncubatorScript, true, false), 1, &replaced,
                    &why)) {
                return why;
            }
            if (replaced != 1) {
                return QStringLiteral(
                    "a replacement effect changes how many Incubator tokens are created; incubate by hand");
            }
            out.effects.append(std::make_shared<IncubateEffect>(actor, look, amount, ctx.library, ctx.players));
        }
        if (ctx.tokensPlanned) {
            *ctx.tokensPlanned = tokenPlan.total;
        }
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
