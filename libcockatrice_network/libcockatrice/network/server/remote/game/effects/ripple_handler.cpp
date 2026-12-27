// Ripple (CR 702.60): the resolve side. The support side is libcockatrice/rules/effects/ripple.cpp. CardScript::parse
// expands `K:Ripple:<N>` into a SpellCast trigger on the spell itself that runs `DB$ Ripple | Amount$ N`. The caster is
// asked (PICK_MODE) whether to reveal the top N cards of their library; if so they are revealed (a DIG_UNTIL notice
// names them), and for each revealed card with the same name as the rippling spell the caster is asked whether to cast
// it without paying its mana cost, which puts it on their stack (its own cast triggers, Ripple included, are raised).
// The rest go to the bottom of the library in the order the caster picks (OrderCards prompt, CR 702.60a).
//
// Planning reads the library once and changes nothing; execute rechecks that the top of the library is still what was
// planned and skips (with a notice) if it moved. One undo record puts every card back on top in its first order. A
// replacement that changes where the cards go, a card the server can't read and a reveal over kMaxRevealed cards stay
// manual. The cast spells are all put on the stack first and only then are their cast triggers raised, so every
// Ripple trigger sits above every cast spell (CR 603.3).

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <QVariant>
#include <algorithm>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::forgeZone;

namespace
{

const QString kFamily = QStringLiteral("Ripple");
constexpr int kMaxRevealed = 150;
const QString kRevealKey = QStringLiteral("reveal");
const QString kSkipKey = QStringLiteral("skip");
const QString kCastKey = QStringLiteral("cast");
const QString kDeclineKey = QStringLiteral("decline");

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

QList<int> libraryIds(const Server_CardZone *deck)
{
    QList<int> ids;
    for (const Server_Card *card : deck->getCards()) {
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

bool moveFromLibrary(Server_Player *player, GameEventStorage &ges, int cardId, Server_CardZone *target, int x)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    const int pos = positionOf(deck, cardId);
    if (pos < 0) {
        return false;
    }
    CardToMove move;
    move.set_card_id(pos); // the library addresses cards by position
    return mutators::moveCard(player, ges, deck, {&move}, target, x, 0) == Response::RespOk;
}

bool moveToLibrary(Server_Player *player, GameEventStorage &ges, Server_CardZone *from, int cardId, int x)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    CardToMove move;
    move.set_card_id(cardId);
    return mutators::moveCard(player, ges, from, {&move}, deck, x, 0, false) == Response::RespOk;
}

void arrangeTop(Server_Player *player, GameEventStorage &ges, const QList<int> &ids)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    if (libraryIds(deck).mid(0, ids.size()) == ids) {
        return;
    }
    for (int i = ids.size() - 1; i >= 0; --i) {
        moveFromLibrary(player, ges, ids[i], deck, 0);
    }
}

struct RippleResult
{
    Server_Player *player = nullptr;
    QList<int> revealed;       ///< the revealed cards, top first
    QStringList revealedNames; ///< their names, for the public notice
    QList<int> castIds;        ///< the same-name cards cast for free
    QStringList castNames;
    QList<int> restOrder; ///< the cards that are not cast, in the order they go to the bottom (first is highest)
};

class RippleEffect : public PlannedEffect
{
public:
    RippleEffect(Server_Player *_caster, RippleResult _result, QString _spellName)
        : caster(_caster), result(std::move(_result)), spellName(std::move(_spellName))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_Player *player = result.player;
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::DIG_UNTIL);
        notice.set_card_name(spellName.toStdString());
        notice.set_zone_name(ZoneNames::DECK);
        if (!deck || !stack || libraryIds(deck).mid(0, result.revealed.size()) != result.revealed) {
            rules::reportGap(QStringLiteral("manual:library-changed"), spellName); // GAP-LOG-2
            notice.set_value(0);
            notice.set_card_id(-1);
            notice.set_reason(
                QStringLiteral("the ripple was skipped because the top of %1's library changed; do it by hand")
                    .arg(player->getPlayerName())
                    .toStdString());
            ges.enqueueGameEvent(notice, caster->getPlayerId());
            return;
        }
        effectsupport::addRevealedCards(notice, deck, result.revealed); // before anything moves
        QList<int> rest = result.revealed;
        for (int id : result.castIds) {
            rest.removeAll(id);
        }
        QList<int> cast;
        QStringList castNames;
        QList<QPair<int, int>> castOffers; // the casts' SpellCast triggers, raised here and withdrawn by the undo
        for (int i = 0; i < result.castIds.size(); ++i) {
            // CR 702.60a: the card is cast from the library, never moved to exile first.
            const int pos = positionOf(deck, result.castIds.at(i)); // the library addresses cards by position
            Server_Card *card = pos < 0 ? nullptr : deck->getCards().at(pos);
            if (!card) {
                continue;
            }
            moveFromLibrary(player, ges, card->getId(), stack, int(stack->getCards().size()));
            if (card->getZone() != stack) {
                rest.append(result.castIds.at(i));
                continue;
            }
            cast.append(card->getId());
            castNames.append(result.castNames.value(i));
            // CS3: the free cast pays nothing, so the paid event fires now with zero mana spent.
            card->setManaSpent(QList<int>(6, 0));
            card->setConvoked(0);
            if (Server_Game *game = player->getGame()) {
                game->noteSpellCostPaid(card, &ges);
            }
        }
        // CR 603.3: every cast spell is on the stack before any of their triggers is put there.
        if (Server_Game *game = player->getGame()) {
            for (int id : cast) {
                castOffers.append(game->offerCastTriggers(ges, id));
            }
        }
        if (result.restOrder.size() == rest.size()) {
            QList<int> ordered;
            for (int id : result.restOrder) {
                if (rest.contains(id)) {
                    ordered.append(id);
                }
            }
            if (ordered.size() == rest.size()) {
                rest = ordered;
            }
        }
        QList<int> placed;
        for (int id : rest) {
            if (moveFromLibrary(player, ges, id, deck, int(deck->getCards().size()) - 1)) {
                placed.append(id);
            }
        }

        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = player->getPlayerId();
        step.data.insert(QStringLiteral("revealed"), toVariants(result.revealed));
        step.data.insert(QStringLiteral("cast"), toVariants(cast));
        step.data.insert(QStringLiteral("rest"), toVariants(placed));
        QStringList offers;
        for (const auto &offer : castOffers) {
            offers.append(QStringLiteral("%1:%2").arg(offer.first).arg(offer.second));
        }
        if (!offers.isEmpty()) {
            step.data.insert(QStringLiteral("offers"), offers);
        }
        undoSteps.append(step);

        notice.set_value(result.revealed.size());
        notice.set_card_id(cast.isEmpty() ? -1 : cast.first());
        notice.set_zone_name(ZoneNames::DECK);
        QString reason = QStringLiteral("%1 revealed %2 (%3)")
                             .arg(player->getPlayerName(), QString::number(result.revealed.size()),
                                  result.revealedNames.join(QStringLiteral(", ")));
        if (!cast.isEmpty()) {
            reason += QStringLiteral(" and cast %1 for free").arg(castNames.join(QStringLiteral(", ")));
        } else {
            reason += QStringLiteral(" and cast nothing");
        }
        notice.set_reason(reason.toStdString());
        ges.enqueueGameEvent(notice, player->getPlayerId());
    }

private:
    Server_Player *caster;
    RippleResult result;
    QString spellName;
};

class RippleHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Ripple")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        Server_Player *player = ctx.caster;
        Server_CardZone *deck = player ? player->getZones().value(ZoneNames::DECK) : nullptr;
        if (!deck || !player->getZones().value(ZoneNames::STACK)) {
            return QStringLiteral("the library is unavailable");
        }
        bool ok = false;
        const int amount = link.param(QStringLiteral("Amount")).trimmed().toInt(&ok);
        if (!ctx.triggeredSpell || !ok || amount < 1) {
            return QStringLiteral("this ripple is not resolved by the server yet");
        }
        if (amount > kMaxRevealed) {
            return QStringLiteral("this would reveal more than %1 cards; resolve it by hand").arg(kMaxRevealed);
        }
        const QString spellName = ctx.triggeredSpell->getName();
        QList<Server_Card *> revealed;
        for (Server_Card *card : deck->getCards()) {
            if (revealed.size() >= amount) {
                break;
            }
            revealed.append(card);
        }
        if (revealed.isEmpty()) {
            return {}; // an empty library reveals nothing
        }
        {
            PromptSpec spec;
            spec.kind = PromptSpec::PickMode;
            spec.responderId = player->getPlayerId();
            spec.min = 1;
            spec.max = 1;
            spec.text =
                QStringLiteral("Ripple %1: reveal the top %2 cards of your library?").arg(spellName).arg(amount);
            PromptOption reveal;
            reveal.key = kRevealKey;
            reveal.label = QStringLiteral("Reveal them");
            PromptOption skip;
            skip.key = kSkipKey;
            skip.label = QStringLiteral("Don't reveal");
            spec.options = {reveal, skip};
            QStringList keys;
            if (!ctx.ask(spec, keys)) {
                return {}; // the resolver reports the question, or why the stored answer no longer fits
            }
            if (keys.value(0) != kRevealKey) {
                return {};
            }
        }
        RippleResult result;
        result.player = player;
        for (const Server_Card *card : revealed) {
            result.revealed.append(card->getId());
            result.revealedNames.append(card->getName());
        }
        for (const Server_Card *card : revealed) {
            if (ctx.library->realName(card->getName()) != ctx.library->realName(spellName)) {
                continue;
            }
            const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true, false);
            if (!facts.typesKnown) {
                return QStringLiteral("the server can't read %1 to see whether it can be cast; resolve it by hand")
                    .arg(nameOf(card));
            }
            if (facts.types.contains(QStringLiteral("Land"))) {
                continue; // a land can't be cast
            }
            PromptSpec spec;
            spec.kind = PromptSpec::PickMode;
            spec.responderId = player->getPlayerId();
            spec.min = 1;
            spec.max = 1;
            spec.text = QStringLiteral("Ripple: cast %1 without paying its mana cost?").arg(card->getName());
            PromptOption cast;
            cast.key = kCastKey;
            cast.label = QStringLiteral("Cast it without paying its mana cost");
            PromptOption decline;
            decline.key = kDeclineKey;
            decline.label = QStringLiteral("Don't cast it");
            spec.options = {cast, decline};
            QStringList keys;
            if (!ctx.ask(spec, keys)) {
                return {};
            }
            if (keys.value(0) == kCastKey) {
                result.castIds.append(card->getId());
                result.castNames.append(card->getName());
            }
        }
        for (const Server_Card *card : revealed) {
            if (!result.castIds.contains(card->getId())) {
                continue;
            }
            if (const Server_Card *replacer =
                    effectsupport::blockingReplacer(*ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, card,
                                                    QStringLiteral("Library"), QStringLiteral("Stack"))) {
                return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
            }
        }
        QList<const Server_Card *> rest;
        for (const Server_Card *card : revealed) {
            if (!result.castIds.contains(card->getId())) {
                rest.append(card);
            }
        }
        if (rest.size() > 1) {
            PromptSpec spec;
            spec.kind = PromptSpec::OrderCards;
            spec.responderId = player->getPlayerId();
            spec.min = rest.size();
            spec.max = rest.size();
            spec.text =
                QStringLiteral("Put the revealed cards on the bottom of your library in any order (first is highest)");
            for (const Server_Card *c : rest) {
                PromptOption o;
                o.key = QStringLiteral("c%1").arg(c->getId());
                o.label = c->getName();
                o.playerId = player->getPlayerId();
                o.zoneName = ZoneNames::DECK;
                o.cardId = positionOf(deck, c->getId());
                spec.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(spec, keys)) {
                return {};
            }
            for (const QString &key : keys) {
                result.restOrder.append(key.mid(1).toInt());
            }
            if (result.restOrder.size() != rest.size()) {
                return QStringLiteral("the order given doesn't cover the revealed cards; resolve it by hand");
            }
        }
        out.effects.append(std::make_shared<RippleEffect>(ctx.caster, result, nameOf(ctx.spell)));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *deck = p ? p->getZones().value(ZoneNames::DECK) : nullptr;
        Server_CardZone *stack = p ? p->getZones().value(ZoneNames::STACK) : nullptr;
        if (!deck || !stack) {
            return QStringLiteral("the player who rippled is no longer in the game");
        }
        for (int id : fromVariants(step.data.value(QStringLiteral("cast")))) {
            if (!stack->getCard(id)) {
                return QStringLiteral("a rippled card has left %1's stack").arg(p->getPlayerName());
            }
        }
        const QList<int> library = libraryIds(deck);
        const QList<int> restIds = fromVariants(step.data.value(QStringLiteral("rest")));
        for (int id : restIds) {
            if (!library.contains(id)) {
                return QStringLiteral("a revealed card has left where it was put");
            }
        }
        if (!restIds.isEmpty()) {
            // The rest must still be the bottom of the library, which a shuffle or a later draw would have changed.
            QList<int> bottom = library.mid(qMax<qsizetype>(0, library.size() - restIds.size()));
            QList<int> sortedRest = restIds;
            std::sort(bottom.begin(), bottom.end());
            std::sort(sortedRest.begin(), sortedRest.end());
            if (bottom != sortedRest) {
                return QStringLiteral("%1's library has been changed since the ripple").arg(p->getPlayerName());
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        // The casts' triggers go with the casts, like the offers a record made.
        QList<QPair<int, int>> offers;
        for (const QString &offer : step.data.value(QStringLiteral("offers")).toStringList()) {
            const int sep = offer.indexOf(QLatin1Char(':'));
            if (sep > 0) {
                offers.append({offer.left(sep).toInt(), offer.mid(sep + 1).toInt()});
            }
        }
        effectsupport::withdrawOffers(game, offers, ges);
        Server_Player *p = findLivePlayer(game, step.playerId);
        for (int id : fromVariants(step.data.value(QStringLiteral("cast")))) {
            moveToLibrary(p, ges, p->getZones().value(ZoneNames::STACK), id, 0);
        }
        arrangeTop(p, ges, fromVariants(step.data.value(QStringLiteral("revealed"))));
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeRippleHandler()
{
    return std::make_shared<RippleHandler>();
}
