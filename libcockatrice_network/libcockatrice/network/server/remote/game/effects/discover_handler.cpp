// Discover N: the resolve side. The support side is libcockatrice/rules/effects/discover.cpp.
// The player Defined$ names (the caster by default) exiles cards from the top of their own library until they
// exile a nonland card with mana value N or
// less. They then choose (a PICK_MODE prompt) to cast it without paying its mana cost, which puts it on their stack, or
// to put it into their hand. Every other exiled card goes to the bottom of the library in a random order. The exile is
// public (a DIG_UNTIL notice names the cards). A library with no such card is exiled whole and goes back to the bottom.
//
// Planning reads the library once and changes nothing; execute rechecks that the top of the library is still what was
// planned and skips (with a notice) if it moved. One undo record puts every card back on top in its first order, so
// the library and each card's zone are restored. A card the server can't read (no mana value or types known), a
// replacement that changes where the cards go and a reveal over kMaxRevealed cards stay manual. The exile, free cast,
// bottoming and undo pieces shared with Cascade live in exile_until.h.

#include "../../server.h"
#include "../../server_room.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_draw.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "../server_trigger_offers.h"
#include "exile_until.h"
#include "library_moves.h"

#include <QVariant>
#include <algorithm>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/link_specs/discover_link_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

using librarymoves::libraryIds;
using librarymoves::moveFromLibrary;

namespace
{

const QString kFamily = QStringLiteral("Discover");
const QString kCastKey = QStringLiteral("cast");
const QString kHandKey = QStringLiteral("hand");

struct DiscoverResult
{
    Server_Player *player = nullptr;
    QList<int> revealed;       ///< the exiled cards, top first (the found card is the last when there is one)
    QStringList revealedNames; ///< their names, for the public notice
    int foundId = -1;
    QString foundName;
    bool cast = false; ///< the found card is cast (onto the stack) rather than put into the hand
    int amount = 0;    ///< the N discovered for (TriggerCount$Amount of the Discover event)
};

class DiscoverEffect : public PlannedEffect
{
public:
    DiscoverEffect(Server_Player *_discoverer, DiscoverResult _result, QString _spellName)
        : discoverer(_discoverer), result(std::move(_result)), spellName(std::move(_spellName))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_Player *player = result.player;
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *exile = player->getZones().value(ZoneNames::EXILE);
        const QString foundZone =
            result.cast ? QString::fromLatin1(ZoneNames::STACK) : QString::fromLatin1(ZoneNames::HAND);
        Server_CardZone *foundTo = player->getZones().value(foundZone);
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::DIG_UNTIL);
        notice.set_card_name(spellName.toStdString());
        notice.set_zone_name(ZoneNames::DECK);
        if (!deck || !exile || !foundTo || libraryIds(deck).mid(0, result.revealed.size()) != result.revealed) {
            rules::reportGap(QStringLiteral("manual:library-changed"), spellName); // GAP-LOG-2
            notice.set_value(0);
            notice.set_card_id(-1);
            notice.set_reason(
                QStringLiteral("the discover was skipped because the top of %1's library changed; do it by hand")
                    .arg(player->getPlayerName())
                    .toStdString());
            ges.enqueueGameEvent(notice, discoverer->getPlayerId());
            return;
        }
        effectsupport::addRevealedCards(notice, deck, result.revealed); // before anything moves
        // Mode$ Discover: the discover happens (a skipped one above did not). The player who discovered is the
        // subject of ValidPlayer$.
        if (Server_Game *game = player->getGame(); game && game->getAutomateCardEffects()) {
            TriggerEvent discovered;
            discovered.kind = rules::TriggerSpec::Event::Discover;
            discovered.controllerId = player->getPlayerId();
            discovered.turnPlayerId = game->getActivePlayer();
            discovered.eventAmount = result.amount; // TriggerCount$Amount: the N discovered for
            game->noteTriggerEvent(discovered);
        }
        QList<int> rest = result.revealed;
        if (result.foundId >= 0) {
            rest.removeAll(result.foundId);
        }
        for (int id : result.revealed) {
            moveFromLibrary(player, ges, id, exile, 0);
        }
        bool found = false;
        QList<QPair<int, int>> castOffers; // the cast's SpellCast triggers, raised here and withdrawn by the undo
        if (result.foundId >= 0) {
            found = exileuntil::placeFoundCard(player, ges, exile, foundTo, result.foundId, result.cast,
                                               result.cast ? int(foundTo->getCards().size()) : 0, castOffers);
        }
        QList<int> placed;
        exileuntil::bottomRestRandomly(player, ges, deck, exile, rest, placed);
        undoSteps.append(exileuntil::makeUndoStep(kFamily, player, result.revealed, found ? result.foundId : -1,
                                                  foundZone, placed, castOffers));

        notice.set_value(result.revealed.size());
        notice.set_card_id(found ? result.foundId : -1);
        notice.set_zone_name(foundZone.toStdString());
        if (found) {
            notice.set_card_name(result.foundName.toStdString());
        }
        QString reason = QStringLiteral("%1 exiled %2 (%3)")
                             .arg(player->getPlayerName(), QString::number(result.revealed.size()),
                                  result.revealedNames.join(QStringLiteral(", ")));
        reason += found ? (result.cast ? QStringLiteral(" and cast %1 for free").arg(result.foundName)
                                       : QStringLiteral(" and put %1 into their hand").arg(result.foundName))
                        : QStringLiteral(" and found no card to discover");
        notice.set_reason(reason.toStdString());
        ges.enqueueGameEvent(notice, player->getPlayerId());
    }

private:
    Server_Player *discoverer;
    DiscoverResult result;
    QString spellName;
};

class DiscoverHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Discover")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const QString manual = QStringLiteral("this discover is not resolved by the server yet");
        // Defined$ names who discovers (You by default). The player who exiles, may cast and is asked is that
        // player, not the caster: one the resolver reads (definedresolver) must come back alone.
        Server_Player *player = ctx.caster;
        const QString defined = rules::DiscoverLinkSpec(link).defined(QStringLiteral("You")).trimmed();
        if (defined != QLatin1String("You")) {
            const QList<Server_Player *> named =
                ctx.definedPlayers ? ctx.definedPlayers(defined) : QList<Server_Player *>();
            if (named.size() != 1 || named.first()->getConceded()) {
                return QStringLiteral("the player who discovers is not known here; resolve it by hand");
            }
            player = named.first();
        }
        Server_CardZone *deck = player ? player->getZones().value(ZoneNames::DECK) : nullptr;
        if (!deck || !player->getZones().value(ZoneNames::EXILE) || !player->getZones().value(ZoneNames::STACK)) {
            return QStringLiteral("the library is unavailable");
        }
        int limit = 0;
        if (!effectsupport::amountOf(link, QStringLiteral("Num"), ctx, &limit) || limit < 0) {
            return manual;
        }

        Server_Card *found = nullptr;
        QList<Server_Card *> revealed;
        const QString refusal =
            exileuntil::revealUntil(ctx, deck, limit, QStringLiteral("discovered"), revealed, found);
        if (!refusal.isEmpty()) {
            return refusal;
        }
        if (revealed.isEmpty()) {
            return {}; // an empty library exiles nothing
        }
        DiscoverResult result;
        result.player = player;
        result.amount = limit;
        if (found) {
            PromptSpec spec;
            spec.kind = PromptSpec::PickMode;
            spec.responderId = player->getPlayerId();
            spec.min = 1;
            spec.max = 1;
            spec.text = QStringLiteral("Discover %1: cast %2 without paying its mana cost, or put it into your hand?")
                            .arg(limit)
                            .arg(found->getName());
            PromptOption cast;
            cast.key = kCastKey;
            cast.label = QStringLiteral("Cast it without paying its mana cost");
            PromptOption hand;
            hand.key = kHandKey;
            hand.label = QStringLiteral("Put it into your hand");
            spec.options = {cast, hand};
            QStringList keys;
            if (!ctx.ask(spec, keys)) {
                return {}; // the resolver reports the question, or why the stored answer no longer fits
            }
            result.cast = keys.value(0) == kCastKey;
            result.foundId = found->getId();
            result.foundName = found->getName();
        }
        for (const Server_Card *card : revealed) {
            result.revealed.append(card->getId());
            result.revealedNames.append(card->getName());
        }
        if (ctx.remembered && rules::DiscoverLinkSpec(link).rememberDiscovered().trimmed() == QLatin1String("True")) {
            // The found card keeps its object across the move, so the later links read it wherever it ends up.
            ctx.remembered->produced = true;
            if (found) {
                ctx.remembered->cards.append(found);
            }
        }
        out.effects.append(std::make_shared<DiscoverEffect>(player, result, nameOf(ctx.spell)));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        return exileuntil::checkUndo(game, step, QStringLiteral("discovered"), QStringLiteral("discover"));
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        exileuntil::undo(game, step, ges);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeDiscoverHandler()
{
    return std::make_shared<DiscoverHandler>();
}
