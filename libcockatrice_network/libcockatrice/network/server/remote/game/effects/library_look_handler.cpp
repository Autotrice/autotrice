// Scry, Surveil and Dig: the resolve side. The support side is libcockatrice/rules/effects/library_look.cpp.
// The looking player is asked through the prompt protocol which of the top N cards of their library to move and in
// what order to put the rest back. The card identities are in the prompt options, which the server sends only to
// the responder; everyone else gets the prompt without options and a LIBRARY_LOOKED notice that names no card.
// Planning reads the library once and changes nothing; the answers are stored as card ids, so an answer that no
// longer fits the library (a shuffle, a draw) refuses the resolve instead of acting on the wrong card.
// WithMayLook$ keeps a permission on the exiled cards so the activator's zone view shows them while they are face
// down; ForceRevealToController$ / ForceRevealToChoser$ send the looked cards to that player privately, ForceReveal$
// to the player it names. DefinedExiler$ records the named player as the one who exiled the cards.

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_etb_counters.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "defined_choosers.h"
#include "exiled_with.h"
#include "server_response_containers.h"

#include <QHash>
#include <QSet>
#include <QVariant>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/set_constraint.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/rules/zone_move_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("LibraryLook");

/// The most cards one look covers (design approach, principle 8); the support check keeps larger ones manual.
constexpr int kMaxLook = 20;

QString keyOf(const Server_Card *card)
{
    return QStringLiteral("c%1").arg(card->getId());
}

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

/// The library is addressed by position, so a card is found by its id.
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

/// Moves the library card with @p cardId to @p target at @p x (the library's own bottom is size - 1).
bool moveFromLibrary(Server_Player *player,
                     GameEventStorage &ges,
                     int cardId,
                     Server_CardZone *target,
                     int x,
                     bool faceDown = false)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    const int pos = positionOf(deck, cardId);
    if (pos < 0) {
        return false;
    }
    CardToMove move;
    move.set_card_id(pos);
    if (faceDown) {
        move.set_face_down(true);
    }
    return mutators::moveCard(player, ges, deck, {&move}, target, x,
                              target->getName() == QLatin1String(ZoneNames::TABLE) ? kAutoTableRow : 0) ==
           Response::RespOk;
}

/// Moves a card from a graveyard or hand back into the library at @p x.
bool moveToLibrary(Server_Player *player, GameEventStorage &ges, Server_CardZone *from, int cardId, int x)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    CardToMove move;
    move.set_card_id(cardId);
    return mutators::moveCard(player, ges, from, {&move}, deck, x, 0, false) == Response::RespOk;
}

/// Puts @p ids at the top of the library in the order given, first on top.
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

/// Puts @p ids at the bottom of the library in the order given, the first of them the highest.
void arrangeBottom(Server_Player *player, GameEventStorage &ges, const QList<int> &ids)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    const QList<int> now = libraryIds(deck);
    if (now.size() >= ids.size() && now.mid(now.size() - ids.size()) == ids) {
        return;
    }
    for (int id : ids) {
        moveFromLibrary(player, ges, id, deck, deck->getCards().size() - 1);
    }
}

/// The zone a Forge destination names, as the game's zone name; empty for one the server doesn't use.
QString zoneOfForge(const QString &forge)
{
    if (forge == QLatin1String("Hand")) {
        return ZoneNames::HAND;
    }
    if (forge == QLatin1String("Graveyard")) {
        return ZoneNames::GRAVE;
    }
    if (forge == QLatin1String("Exile")) {
        return ZoneNames::EXILE;
    }
    if (forge == QLatin1String("Battlefield")) {
        return ZoneNames::TABLE;
    }
    if (forge == QLatin1String("Library")) {
        return ZoneNames::DECK;
    }
    return {};
}

/// True when the card is in the player's exile or on their battlefield (a looked-at card put there stays accounted
/// for).
bool cardElsewhere(Server_Player *player, int id)
{
    for (const char *name : {ZoneNames::EXILE, ZoneNames::TABLE}) {
        Server_CardZone *zone = player->getZones().value(name);
        if (zone && zone->getCard(id)) {
            return true;
        }
    }
    return false;
}

/// What one player's look decided: which of the cards looked at go where.
struct LookResult
{
    Server_Player *player = nullptr;
    QList<int> looked;          ///< the top cards when planned, top first
    QList<int> lookedAt;        ///< the library position of each looked card, for a private reveal
    QList<int> top;             ///< cards that stay on top, top first
    QList<int> bottom;          ///< cards that go to the bottom, the first of them the highest
    QList<int> mid;             ///< cards that go to a fixed place N from the top (`LibraryPosition$ N`, N >= 1)
    QList<int> midAt;           ///< the place of each card of `mid` (0 is the top); placed last to first
    QList<int> grave;           ///< cards that go to the graveyard
    QList<int> hand;            ///< cards that go to the hand
    QList<int> exile;           ///< cards that go to exile
    QList<int> table;           ///< cards that go onto the battlefield
    QString api;                ///< Scry, Surveil or Dig
    QString what;               ///< "scry 2" for the notice
    QStringList announced;      ///< names of the cards the script shows to everyone (a Dig that doesn't say NoReveal)
    bool tapped = false;        ///< DIG-PARAMS: Tapped$, the cards put onto the battlefield enter tapped
    int defenderPlayerId = -1;  ///< Attacking$: defending player joined in combat (-1: none)
    bool exileFaceDown = false; ///< DIG-PARAMS: ExileFaceDown$, the exiled cards go face down
    QString withCountersType;   ///< normalized counter type (e.g. "P1P1") for Dig | DestinationZone$ Battlefield
    int withCountersAmount = 0;
    QHash<int, QString> manualTableReasons; ///< card id -> manual follow-up notice after entering the battlefield
    /// DIG-WITHMAYLOOK: the player who may look at the face-down exiled cards (the activator), -1 without
    /// WithMayLook$.
    int mayLookPlayerId = -1;
    /// DefinedExiler$: the player recorded as having exiled the cards, -1 to keep the move's own record.
    int exilerPlayerId = -1;
    /// ForceReveal$ / ForceRevealToController$ / ForceRevealToChoser$: players shown the looked cards in a private
    /// reveal.
    QList<int> privateRevealTo;
    bool fromBottom = false;   ///< FromBottom$: the bottom cards of the library are looked at, in library order
    QString exileCountersType; ///< ExileWithCounters$: the counter put on each exiled card
    /// DIG-FACEDOWN: `FaceDown$ True`, the cards put onto the battlefield enter face down; `FaceDownPower$` /
    /// `FaceDownToughness$` give them a P/T other than 2/2.
    bool faceDown = false;
    bool hasFaceDownPT = false;
    int faceDownPower = 0;
    int faceDownToughness = 0;
    /// `GainControl$ True`: the caster, who receives the cards on their own battlefield (null: the looked player).
    Server_Player *taker = nullptr;
};

/// Does one player's look. Execute rechecks that the top of the library is what was planned; if it moved on the look
/// is skipped and a notice says so, since the answers were about other cards.
class LibraryLookEffect : public PlannedEffect
{
public:
    LibraryLookEffect(Server_Player *_caster,
                      LookResult _result,
                      QString _spellName,
                      Server_Game *_game = nullptr,
                      const rules::CardScriptLibrary *_library = nullptr,
                      QList<Server_Player *> _players = {})
        : game(_game), caster(_caster), result(std::move(_result)), spellName(std::move(_spellName)), library(_library),
          players(std::move(_players))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_Player *player = result.player;
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE);
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::LIBRARY_LOOKED);
        notice.set_card_name(spellName.toStdString());
        notice.set_zone_name(ZoneNames::DECK);
        bool lookedIntact = false;
        if (deck) {
            const QList<int> now = libraryIds(deck);
            const QList<int> expected = result.fromBottom
                                            ? now.mid(qMax<qsizetype>(0, now.size() - result.looked.size()))
                                            : now.mid(0, result.looked.size());
            lookedIntact = expected == result.looked;
        }
        if (!deck || !grave || !hand || !lookedIntact) {
            rules::reportGap(QStringLiteral("manual:library-changed"), spellName); // GAP-LOG-2
            notice.set_value(0);
            notice.set_reason(QStringLiteral("%1 was skipped because the looked-at cards of %2's library changed; do "
                                             "it by hand")
                                  .arg(result.what, player->getPlayerName())
                                  .toStdString());
            ges.enqueueGameEvent(notice, caster->getPlayerId());
            return;
        }
        // ForceRevealToController$ / ForceRevealToChoser$ (and WithMayLook$, as in Forge's revealTo): the activator or
        // the chooser is shown the looked cards in a private reveal, before any of them moves.
        if (!result.privateRevealTo.isEmpty() && !result.looked.isEmpty()) {
            Event_RevealCards reveal;
            reveal.set_zone_name(ZoneNames::DECK);
            for (int i = 0; i < result.looked.size(); ++i) {
                const int position = result.lookedAt.value(i, i);
                Server_Card *card = deck->getCards().value(position, nullptr);
                if (!card || card->getId() != result.looked[i]) {
                    continue;
                }
                reveal.add_card_id(position);
                card->getInfo(reveal.add_cards());
            }
            if (reveal.cards_size() > 0) {
                for (int recipient : result.privateRevealTo) {
                    ges.enqueueGameEvent(reveal, player->getPlayerId(), GameEventStorageItem::SendToPrivate, recipient);
                }
            }
        }
        Server_CardZone *exileZone = player->getZones().value(ZoneNames::EXILE);
        Server_Player *enterer = result.taker ? result.taker : player;
        Server_CardZone *tableZone = enterer->getZones().value(ZoneNames::TABLE);
        QList<int> movedGrave;
        QList<int> movedHand;
        QList<int> movedExile;
        QList<int> movedTable;
        QList<int> movedTableOld; ///< the library id of each card of movedTable, before it moved
        for (int id : result.grave) {
            if (moveFromLibrary(player, ges, id, grave, 0)) {
                movedGrave.append(id);
                if (game && result.api == QLatin1String("Surveil")) {
                    if (Server_Card *surveilled = grave->getCard(id)) {
                        surveilled->setSurveilledEpoch(game->getTurnHistoryEpoch()); // `Card.surveilledThisTurn`
                    }
                }
            }
        }
        for (int id : result.hand) {
            if (moveFromLibrary(player, ges, id, hand, 0)) {
                movedHand.append(id);
            }
        }
        // A face-down move gives the card a new id; the undo finds it by that id and gives the old one back.
        QList<int> exileOldIds;
        for (int id : result.exile) {
            const int pos = positionOf(deck, id); // a library is addressed by position
            Server_Card *card = pos >= 0 ? deck->getCards().at(pos) : nullptr;
            if (exileZone && card && moveFromLibrary(player, ges, id, exileZone, 0, result.exileFaceDown)) {
                movedExile.append(card->getId());
                exileOldIds.append(id);
                // The move recorded the resolving controller; leaving exile again (the undo included) clears it.
                if (result.exilerPlayerId >= 0) {
                    card->setExiledByPlayerId(result.exilerPlayerId);
                }
            }
        }
        // DIG-PARAMS: ExileWithCounters$ marks each exiled card with a counter of that type (the permission a later
        // "cards exiled with a X counter" line reads).
        if (!result.exileCountersType.isEmpty() && exileZone) {
            for (int id : movedExile) {
                if (Server_Card *card = exileZone->getCard(id)) {
                    (void)mutators::setCardCounterByType(ges, player->getPlayerId(), exileZone, card,
                                                         result.exileCountersType, 1);
                }
            }
        }
        // DIG-WITHMAYLOOK: the activator may look at the exiled face-down cards. The permission lives on the card (so
        // their zone view keeps showing it), and they are sent the faces now since the move event hides them.
        if (result.mayLookPlayerId >= 0 && exileZone && !movedExile.isEmpty()) {
            Event_RevealCards reveal;
            reveal.set_zone_name(ZoneNames::EXILE);
            for (int id : movedExile) {
                Server_Card *card = exileZone->getCard(id);
                if (!card) {
                    continue;
                }
                card->addMayLookFaceDown(result.mayLookPlayerId);
                reveal.add_card_id(id);
                card->getInfo(reveal.add_cards(), true);
            }
            if (reveal.cards_size() > 0) {
                ges.enqueueGameEvent(reveal, player->getPlayerId(), GameEventStorageItem::SendToPrivate,
                                     result.mayLookPlayerId);
            }
        }
        for (int id : result.table) {
            if (!tableZone) {
                continue;
            }
            if (result.faceDown || enterer != player) {
                // DIG-FACEDOWN / GainControl$: the card keeps its object but may get a new id on the other
                // battlefield, so it is followed by pointer.
                const int libPos = positionOf(deck, id);
                Server_Card *card = libPos >= 0 ? deck->getCards().value(libPos, nullptr) : nullptr;
                if (!card || !moveFromLibrary(player, ges, id, tableZone, 0, result.faceDown)) {
                    continue;
                }
                movedTable.append(card->getId());
                movedTableOld.append(id);
                if (result.faceDown && result.hasFaceDownPT) {
                    // The player's own number: recomputePtStatics leaves a ptOverride card alone.
                    const QString ptString = QString::number(result.faceDownPower) + QLatin1Char('/') +
                                             QString::number(result.faceDownToughness);
                    enterer->setCardAttrHelper(ges, enterer->getPlayerId(), tableZone->getName(), card->getId(), AttrPT,
                                               ptString);
                    card->setBasePT(ptString);
                    card->setPtOverride(true);
                }
            } else if (moveFromLibrary(player, ges, id, tableZone, 0)) {
                movedTable.append(id);
                movedTableOld.append(id);
            }
        }
        if (result.withCountersAmount > 0 && !result.withCountersType.isEmpty() && tableZone) {
            for (int id : movedTable) {
                if (Server_Card *card = tableZone->getCard(id)) {
                    // COUNTER-WRITERS: the card enters with these counters, so the board's counter lines change them.
                    const int counters = library ? effectsupport::replacedCounterCount(
                                                       *library, players, card, enterer, result.withCountersType,
                                                       result.withCountersAmount, enterer, enteringWith(game, card))
                                                 : result.withCountersAmount;
                    if (counters > 0) {
                        (void)mutators::setCardCounterByType(ges, enterer->getPlayerId(), tableZone, card,
                                                             result.withCountersType, counters);
                    }
                }
            }
        }
        if (result.tapped) {
            for (int id : movedTable) {
                mutators::setCardTapped(enterer, ges, id, true, false);
            }
        }
        if (result.defenderPlayerId >= 0 && game && tableZone) {
            for (int id : movedTable) {
                if (Server_Card *entered = tableZone->getCard(id)) {
                    combat::enterAttacking(game, ges, enterer, entered, result.defenderPlayerId, -1);
                }
            }
        }
        if (tableZone && !result.manualTableReasons.isEmpty()) {
            const int noticePlayerId = caster ? caster->getPlayerId() : player->getPlayerId();
            for (int id : movedTable) {
                if (const QString reason = result.manualTableReasons.value(id); !reason.isEmpty()) {
                    effecthandlers::emitManualEnterNotice(ges, noticePlayerId, tableZone->getCard(id), reason);
                }
            }
        }
        arrangeBottom(player, ges, result.bottom);
        arrangeTop(player, ges, result.top);
        // LibraryPosition$ N: the card goes N cards down. A card put at a place pushes the one already there deeper, so
        // the group is placed last to first and the first of it ends highest.
        // The cards of the group not yet placed still sit near the top; they do not count towards the place.
        for (int i = result.mid.size() - 1; i >= 0; --i) {
            const QSet<int> pending(result.mid.begin(), result.mid.begin() + i);
            const QList<int> now = libraryIds(deck);
            int x = 0;
            int counted = 0;
            for (int id : now) {
                if (counted >= result.midAt[i]) {
                    break;
                }
                if (id != result.mid[i] && !pending.contains(id)) {
                    ++counted;
                }
                ++x;
            }
            if (now.contains(result.mid[i]) && now.indexOf(result.mid[i]) < x) {
                --x; // the card itself leaves from above the place
            }
            moveFromLibrary(player, ges, result.mid[i], deck, qMin<int>(x, now.size() - 1));
        }
        if (game) {
            // Scry and Surveil triggers ("whenever you scry"); a Dig is neither.
            if (result.api == QLatin1String("Scry")) {
                game->notePlayerEvent(rules::TriggerSpec::Event::Scry, player->getPlayerId(), int(result.looked.size()),
                                      -1,
                                      int(result.bottom.size())); // TriggerCount$ScryNum, ScryBottom
            } else if (result.api == QLatin1String("Surveil")) {
                // The cards looked at, for `Count$YouSurveilThisTurn`.
                game->notePlayerEvent(rules::TriggerSpec::Event::Surveil, player->getPlayerId(),
                                      int(result.looked.size()));
            }
        }

        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = player->getPlayerId();
        step.data.insert(QStringLiteral("looked"), toVariants(result.looked));
        step.data.insert(QStringLiteral("fromBottom"), result.fromBottom);
        step.data.insert(QStringLiteral("exileCounters"), result.exileCountersType);
        step.data.insert(QStringLiteral("top"), toVariants(result.top));
        step.data.insert(QStringLiteral("bottom"), toVariants(result.bottom));
        step.data.insert(QStringLiteral("mid"), toVariants(result.mid));
        step.data.insert(QStringLiteral("grave"), toVariants(movedGrave));
        step.data.insert(QStringLiteral("hand"), toVariants(movedHand));
        step.data.insert(QStringLiteral("exile"), toVariants(movedExile));
        step.data.insert(QStringLiteral("exileOld"), toVariants(exileOldIds));
        step.data.insert(QStringLiteral("table"), toVariants(movedTable));
        step.data.insert(QStringLiteral("tableOld"), toVariants(movedTableOld));
        step.data.insert(QStringLiteral("tableHolder"), enterer->getPlayerId());
        undoSteps.append(step);

        QStringList parts;
        if (!result.bottom.isEmpty()) {
            parts.append(QStringLiteral("%1 to the bottom").arg(result.bottom.size()));
        }
        if (!result.mid.isEmpty()) {
            parts.append(QStringLiteral("%1 into the library").arg(result.mid.size()));
        }
        if (!movedGrave.isEmpty()) {
            parts.append(QStringLiteral("%1 to the graveyard").arg(movedGrave.size()));
        }
        if (!movedHand.isEmpty()) {
            parts.append(QStringLiteral("%1 to the hand").arg(movedHand.size()));
        }
        if (!movedExile.isEmpty()) {
            parts.append(QStringLiteral("%1 exiled").arg(movedExile.size()));
        }
        if (!movedTable.isEmpty()) {
            parts.append(QStringLiteral("%1 to the battlefield").arg(movedTable.size()));
        }
        if (!result.announced.isEmpty()) {
            parts.append(QStringLiteral("revealed %1").arg(result.announced.join(QStringLiteral(", "))));
        }
        notice.set_value(result.looked.size());
        notice.set_reason((parts.isEmpty() ? result.what : QStringLiteral("%1: %2").arg(result.what, parts.join(", ")))
                              .toStdString());
        if (result.api == QLatin1String("Scry") || result.api == QLatin1String("Surveil")) {
            // Which cards went where is hidden (CR 701.22a, 701.25a): only the looking player gets the counts.
            ges.enqueueGameEvent(notice, player->getPlayerId(), GameEventStorageItem::SendToPrivate,
                                 player->getPlayerId());
        } else {
            ges.enqueueGameEvent(notice, player->getPlayerId());
        }
    }

private:
    Server_Game *game;
    Server_Player *caster;
    LookResult result;
    QString spellName;
    const rules::CardScriptLibrary *library;
    QList<Server_Player *> players;
};

/// The most cards that can each be given a different kind they fit (`fits[card][kind]`), found with augmenting paths so
/// that a card fitting two kinds never blocks the other.
bool augmentKind(const QList<QList<bool>> &fits, int card, QList<int> &owner, QList<bool> &seen)
{
    for (int k = 0; k < owner.size(); ++k) {
        if (fits[card].value(k) && !seen[k]) {
            seen[k] = true;
            if (owner[k] < 0 || augmentKind(fits, owner[k], owner, seen)) {
                owner[k] = card;
                return true;
            }
        }
    }
    return false;
}

int maxAssignment(const QList<QList<bool>> &fits, int kindCount)
{
    QList<int> owner(kindCount, -1);
    int matched = 0;
    for (int card = 0; card < fits.size(); ++card) {
        QList<bool> seen(kindCount, false);
        if (augmentKind(fits, card, owner, seen)) {
            ++matched;
        }
    }
    return matched;
}

/// Choser$ on a Dig: who picks from @p owner's library (Forge's spelling). The audit accepts the same forms
/// (library_look.cpp): You, the targeted player, an opponent (asked which when several), the player Defined$ already
/// names, or one player the game can name (a chosen player). Empty keeps the old rule: a targeted Dig's caster picks
/// unless Choser$ Targeted asks the target.
QString digChooser(const rules::ScriptAbility &link,
                   const EffectPlanContext &ctx,
                   Server_Player *owner,
                   Server_Player *&out,
                   bool &pending)
{
    pending = false;
    const QString who = link.param(QStringLiteral("Choser")).trimmed();
    if (who.isEmpty()) {
        // T6-VALIDTGTS: a Scry's target player orders their own top cards; a targeted Dig's caster picks unless
        // Choser$ Targeted asks the target.
        const bool scries = link.api == QLatin1String("Scry") || link.api == QLatin1String("Surveil");
        out = ctx.targeted ? (scries ? owner : ctx.caster) : owner;
        return {};
    }
    if ((who == QLatin1String("Targeted") || who == QLatin1String("TargetedPlayer")) && !ctx.targeted) {
        return QStringLiteral("Choser$ Targeted needs a player target; resolve it by hand");
    }
    if (who == link.param(QStringLiteral("Defined")).trimmed()) {
        out = owner; // the player whose library is looked at makes the pick
        return {};
    }
    rules::ScriptAbility asChooser = link;
    asChooser.params.append({QStringLiteral("Chooser"), who});
    return effecthandlers::chooserOrAsk(asChooser, ctx, owner, out, pending);
}

/// Mirrors zone_handler.cpp chooseAttackDefender: picks who a creature entering via Attacking$ attacks (CR 508.4).
/// Stays -1 with no reason when owner is not the active player (CR 506.3b). Sets pending when unanswered.
QString chooseAttackDefender(const EffectPlanContext &ctx, Server_Player *owner, int &defenderPlayerId, bool &pending)
{
    defenderPlayerId = -1;
    pending = false;
    if (!ctx.game || !ctx.game->getCombat().isActive()) {
        return QStringLiteral("this creature doesn't enter the battlefield during combat; resolve its attack by hand");
    }
    if (!owner || owner->getPlayerId() != ctx.game->getActivePlayer()) {
        return {};
    }
    QList<Server_Player *> opponents;
    for (Server_Player *p : ctx.players) {
        if (p != owner) {
            opponents.append(p);
        }
    }
    if (opponents.size() == 1) {
        defenderPlayerId = opponents.first()->getPlayerId();
    } else if (opponents.size() > 1) {
        PromptSpec spec;
        spec.kind = PromptSpec::PickPlayer;
        spec.text = QStringLiteral("Choose the player this creature attacks");
        if (owner != ctx.caster) {
            spec.responderId = owner->getPlayerId();
        }
        for (Server_Player *p : opponents) {
            spec.options.append({QStringLiteral("p%1").arg(p->getPlayerId()),
                                 QString::fromStdString(p->getUserInfo()->name()), p->getPlayerId()});
        }
        QStringList keys;
        if (!ctx.ask(spec, keys)) {
            pending = true;
            return {};
        }
        if (!keys.isEmpty()) {
            defenderPlayerId = keys.first().mid(1).toInt();
        }
    }
    return {};
}

class LibraryLookHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Scry"), QStringLiteral("Surveil"), QStringLiteral("Dig"),
                QStringLiteral("DigMultiple")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const QString api = link.api;
        // W22-13: DigMultiple is a Dig that takes up to one card for each kind in ChangeValid$.
        const bool multiple = api == QLatin1String("DigMultiple");
        const bool isDig = api == QLatin1String("Dig") || multiple;
        const QString countKey =
            isDig ? QStringLiteral("DigNum")
                  : (api == QLatin1String("Scry") ? QStringLiteral("ScryNum") : QStringLiteral("Amount"));
        int count = 0;
        // A Scry without ScryNum$ is scry 1 and a Surveil without Amount$ is surveil 1; the Dig counts have to be
        // written out.
        const QString fallback =
            (api == QLatin1String("Scry") || api == QLatin1String("Surveil")) ? QStringLiteral("1") : QString();
        bool ok = effectsupport::amountOf(link, countKey, ctx, &count, fallback);
        // A computed Dig count may come to nothing ("the rest of them" after taking the only one).
        if (!ok || count < 0) {
            return QStringLiteral("%1 needs a number of cards the server can read; resolve it by hand").arg(api);
        }
        if (count == 0 && !isDig) {
            return {}; // scry or surveil 0 is no scry or surveil: nothing to prompt and no trigger (CR 701.22b,
                       // 701.25c)
        }
        int change = 1;
        const QString changeText = link.param(QStringLiteral("ChangeNum")).trimmed();
        const bool takeAll = isDig && changeText == QLatin1String("All");
        const bool takeAny = isDig && changeText == QLatin1String("Any");
        if (takeAll || takeAny) {
            change = count; // as many as were looked at
        } else if (isDig && link.has(QStringLiteral("ChangeNum"))) {
            if (!effectsupport::amountOf(link, QStringLiteral("ChangeNum"), ctx, &change) || change < 0) {
                return QStringLiteral("Dig needs a number of cards to take the server can read; resolve it by hand");
            }
        }
        QString changeValid = link.param(QStringLiteral("ChangeValid")).trimmed();
        if (changeValid.isEmpty()) {
            changeValid = link.param(QStringLiteral("ChangeType")).trimmed(); // Forge's older spelling of the filter
        }
        // The cap bounds what a player is offered to choose from. Exiling every card looked at ("all but the bottom
        // N") offers nothing, so a library of any size can be done.
        if (count > kMaxLook && !rules::digExilesEveryLookedCard(link)) {
            return QStringLiteral("%1 %2 is more than the server looks at (%3); resolve it by hand")
                .arg(api, QString::number(count), QString::number(kMaxLook));
        }
        // One selector, or one per kind of a DigMultiple (`Creature,Land`).
        QList<rules::ValidSelector> kinds;
        if (multiple) {
            for (const QString &kind : changeValid.split(QLatin1Char(','))) {
                if (!kind.trimmed().isEmpty()) {
                    kinds.append(rules::ValidSelector::parseWithSVars(kind.trimmed(), ctx.svars));
                }
            }
            if (kinds.isEmpty()) {
                kinds.append(rules::ValidSelector::parseWithSVars(QStringLiteral("Card"), ctx.svars));
            }
        } else {
            kinds.append(rules::ValidSelector::parseWithSVars(
                changeValid.isEmpty() ? QStringLiteral("Card") : changeValid, ctx.svars));
        }
        QStringList xVars;
        for (const rules::ValidSelector &kind : kinds) {
            if (!kind.isSupported()) {
                return QStringLiteral("Dig can't check %1; resolve it by hand").arg(changeValid);
            }
            if (kind.usesX()) {
                xVars.append(kind.xVar);
            }
        }
        xVars.removeDuplicates();
        if (multiple) {
            change = int(kinds.size()); // at most one card for each kind
        }
        // VALID-SELECTOR-EXT: cmcLEX style tests read their SVar (X, Y or a named one); one value is bound for the
        // whole selector, so every kind must name the same one.
        std::optional<int> selectorX;
        if (!xVars.isEmpty()) {
            if (xVars.size() > 1) {
                return QStringLiteral("Dig reads two different SVars for %1; resolve it by hand").arg(changeValid);
            }
            int xv = 0;
            if (!effectsupport::evalAmount(xVars.first(), ctx, &xv)) {
                return QStringLiteral("Dig can't work out %1 for %2; resolve it by hand")
                    .arg(xVars.first(), changeValid);
            }
            selectorX = xv;
        }
        const bool noReveal = link.param(QStringLiteral("NoReveal")).trimmed() == QLatin1String("True");
        const QString pickedZone =
            zoneOfForge(link.param(QStringLiteral("DestinationZone"), QStringLiteral("Hand")).trimmed());
        QString restZone =
            zoneOfForge(link.param(QStringLiteral("DestinationZone2"), QStringLiteral("Library")).trimmed());
        // A DigMultiple has one LibraryPosition$, for the rest.
        // -1 is the bottom, 0 the top, N >= 1 the place N cards down.
        auto libraryPosition = [&](const QString &key) {
            bool ok = false;
            const int value = link.param(key, QStringLiteral("-1")).trimmed().toInt(&ok);
            return (ok && value >= -1 && value <= kMaxLook) ? value : -1;
        };
        const int pickedPos = multiple ? -1 : libraryPosition(QStringLiteral("LibraryPosition"));
        int restPos =
            libraryPosition(multiple ? QStringLiteral("LibraryPosition") : QStringLiteral("LibraryPosition2"));
        const bool restOnTop = restPos == 0;
        const bool revealAll = link.param(QStringLiteral("Reveal")).trimmed() == QLatin1String("True");
        // MEMORY-REFS: RevealOptional$ asks the digger whether to show the looked cards. With RememberRevealed$
        // and DigNum$ 1 (the parser accepts only that), the one card is remembered exactly when they say yes, so
        // ChangeValid$ ...IsRemembered reads "the revealed card".
        const bool revealOptional = isDig && !revealAll &&
                                    link.param(QStringLiteral("RevealOptional")).trimmed() == QLatin1String("True") &&
                                    link.param(QStringLiteral("RememberRevealed")).trimmed() == QLatin1String("True");
        const bool randomRest = link.param(QStringLiteral("RestRandomOrder")).trimmed() == QLatin1String("True");
        const bool skipReorder = link.param(QStringLiteral("SkipReorder")).trimmed() == QLatin1String("True");
        const bool remember = link.param(QStringLiteral("RememberChanged")).trimmed() == QLatin1String("True");
        // ImprintRevealed$ is only supported when every looked card is picked (the support check), so it keeps the
        // same cards Imprint$ does.
        const bool imprint = link.param(QStringLiteral("Imprint")).trimmed() == QLatin1String("True") ||
                             link.param(QStringLiteral("ImprintRevealed")).trimmed() == QLatin1String("True");
        QList<Server_Card *> imprintCards;
        // T8-778: `ChangeLater$ True` only picks: every looked card stays where it is for a later link to move;
        // `ImprintRest$ True` keeps the unpicked ones for it.
        const bool changeLater = link.param(QStringLiteral("ChangeLater")).trimmed() == QLatin1String("True");
        const bool imprintRest = link.param(QStringLiteral("ImprintRest")).trimmed() == QLatin1String("True");
        if ((changeLater && (!remember || !ctx.remembered)) || (imprintRest && !changeLater)) {
            const QString reason = QStringLiteral("this pick has no later move to make; resolve it by hand");
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, api, reason,
                              QStringLiteral("resolve"));
            return reason;
        }
        if (isDig && (pickedZone.isEmpty() || restZone.isEmpty() || restZone == QLatin1String(ZoneNames::TABLE))) {
            return QStringLiteral("Dig puts cards somewhere the server doesn't; resolve it by hand");
        }
        const QString pickedName = pickedZone == QLatin1String(ZoneNames::GRAVE)   ? QStringLiteral("graveyard")
                                   : pickedZone == QLatin1String(ZoneNames::EXILE) ? QStringLiteral("exile zone")
                                   : pickedZone == QLatin1String(ZoneNames::TABLE) ? QStringLiteral("battlefield")
                                   : pickedZone == QLatin1String(ZoneNames::DECK)  ? QStringLiteral("library")
                                                                                   : QStringLiteral("hand");
        const bool optional = link.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True");
        const QString defined = link.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
        const QString spellName = nameOf(ctx.spell);
        // DIG-PARAMS: a targeted Dig looks at the target player's library and the caster chooses (Forge's default).
        QList<Server_Player *> lookers;
        // Defined$ beside a target may name another library (`ValidTgts$ Opponent | Defined$ You`).
        const QString definedWord = link.param(QStringLiteral("Defined")).trimmed();
        if (ctx.targeted && (definedWord.isEmpty() || definedWord == QLatin1String("Targeted") ||
                             definedWord == QLatin1String("TargetedPlayer"))) {
            if (!ctx.targetPlayer) {
                const QString reason = QStringLiteral("%1 needs a player target").arg(api);
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), spellName, {}, api, reason,
                                  QStringLiteral("resolve"));
                return reason;
            }
            lookers.append(ctx.targetPlayer);
        } else {
            rules::ScriptAbility who = link;
            if (link.has(QStringLiteral("Defined"))) {
                who.params.prepend({QStringLiteral("DefinedPlayer"), link.param(QStringLiteral("Defined"))});
            }
            const QString playerReason = effecthandlers::definedChoosers(who, ctx, lookers);
            if (!playerReason.isEmpty() || lookers.isEmpty()) {
                const QString reason =
                    !playerReason.isEmpty()
                        ? playerReason
                        : QStringLiteral("%1 names no player the server can find; resolve it by hand").arg(api);
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), spellName, {}, api, reason,
                                  QStringLiteral("resolve"));
                return reason;
            }
        }
        // ForceReveal$ / DefinedExiler$: the one player each names (null without the parameter).
        Server_Player *revealTo = nullptr;
        Server_Player *exiler = nullptr;
        for (const auto &[key, out] : {std::pair{QStringLiteral("ForceReveal"), &revealTo},
                                       std::pair{QStringLiteral("DefinedExiler"), &exiler}}) {
            if (!isDig || !link.has(key)) {
                continue;
            }
            rules::ScriptAbility who = link;
            who.params.prepend({QStringLiteral("DefinedPlayer"), link.param(key)});
            QList<Server_Player *> named;
            QString reason = effecthandlers::definedChoosers(who, ctx, named);
            if (reason.isEmpty() && named.size() != 1) {
                reason = QStringLiteral("can't tell which one player %1$ means; resolve it by hand").arg(key);
            }
            if (!reason.isEmpty()) {
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), spellName, {}, api, reason,
                                  QStringLiteral("resolve"));
                return reason;
            }
            *out = named.first();
        }
        // ForgetOtherRemembered$: what earlier links remembered is forgotten once, before any player's dig adds to it.
        if (isDig && ctx.remembered &&
            link.param(QStringLiteral("ForgetOtherRemembered")).trimmed() == QLatin1String("True")) {
            ctx.remembered->cards.clear();
        }
        const bool tapped = link.param(QStringLiteral("Tapped")).trimmed() == QLatin1String("True");
        const bool hasAttacking = link.has(QStringLiteral("Attacking"));
        // DIG-ATTACKING-DEFENDER: the creature attacks the player the trigger's event defended (Hans Eriksson).
        const bool attackingDefender =
            isDig && link.param(QStringLiteral("Attacking")).trimmed() ==
                         QLatin1String("DefendingPlayer & Valid Planeswalker.ControlledBy DefendingPlayer");
        const bool attacking =
            attackingDefender || (isDig && link.param(QStringLiteral("Attacking")).trimmed() == QLatin1String("True"));
        if (hasAttacking && (!attacking || pickedZone != QLatin1String(ZoneNames::TABLE))) {
            const QString reason =
                QStringLiteral("Dig Attacking$ is only supported for Battlefield; resolve it by hand");
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, api, reason,
                              QStringLiteral("resolve"));
            return reason;
        }
        if (attacking && (!ctx.game || !ctx.game->getCombat().isActive())) {
            const QString reason =
                QStringLiteral("this creature doesn't enter the battlefield during combat; resolve its attack by hand");
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, api, reason,
                              QStringLiteral("resolve"));
            return reason;
        }
        if (attackingDefender) {
            // The controller chooses the defending player or a planeswalker they control; only the plain player case
            // is automated, so a defender with a planeswalker is resolved by hand.
            const int defendingId =
                ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedEvent().defendingPlayer : -1;
            Server_Player *defender = defendingId >= 0 ? findLivePlayer(ctx.game, defendingId) : nullptr;
            const Server_CardZone *table = defender ? defender->getZones().value(ZoneNames::TABLE) : nullptr;
            bool hasPlaneswalker = false;
            if (table) {
                if (!ctx.library) {
                    hasPlaneswalker = true;
                } else {
                    for (Server_Card *permanent : table->getCards()) {
                        if (!serverrules::exists(permanent)) {
                            continue;
                        }
                        const rules::CardFacts facts = serverrules::factsOf(*ctx.library, permanent, false);
                        if (!facts.typesKnown || facts.types.contains(QStringLiteral("Planeswalker"))) {
                            hasPlaneswalker = true;
                            break;
                        }
                    }
                }
            }
            if (hasPlaneswalker) {
                const QString reason =
                    QStringLiteral("the defending player controls a planeswalker, so which it attacks is your choice; "
                                   "resolve the attack by hand");
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, api, reason,
                                  QStringLiteral("resolve"));
                return reason;
            }
        }
        const bool exileFaceDown = link.param(QStringLiteral("ExileFaceDown")).trimmed() == QLatin1String("True");
        // DIG-FACEDOWN: the picked cards enter the battlefield face down (the support check allows it for a Dig that
        // ends on the battlefield only); GainControl$ True puts them under the caster's control.
        const bool faceDown = isDig && link.param(QStringLiteral("FaceDown")).trimmed() == QLatin1String("True");
        const bool gainControl = isDig && link.param(QStringLiteral("GainControl")).trimmed() == QLatin1String("True");
        bool hasFaceDownPT = false;
        int faceDownPower = 0;
        int faceDownToughness = 0;
        if (isDig && (faceDown || gainControl) && pickedZone != QLatin1String(ZoneNames::TABLE)) {
            return QStringLiteral("Dig FaceDown$/GainControl$ is only supported for Battlefield; resolve it by hand");
        }
        if (faceDown && link.has(QStringLiteral("FaceDownPower"))) {
            bool powerOk = false;
            bool toughnessOk = false;
            faceDownPower = link.param(QStringLiteral("FaceDownPower")).trimmed().toInt(&powerOk);
            faceDownToughness = link.param(QStringLiteral("FaceDownToughness")).trimmed().toInt(&toughnessOk);
            if (!powerOk || !toughnessOk) {
                return QStringLiteral("this Dig's face-down power and toughness aren't numbers; resolve it by hand");
            }
            hasFaceDownPT = true;
        }
        // DIG-PARAMS: FromBottom$ looks at the bottom cards of the library; ExileWithCounters$ marks the exiled ones.
        const bool fromBottom = isDig && link.param(QStringLiteral("FromBottom")).trimmed() == QLatin1String("True");
        const QString exileCountersType = isDig ? link.param(QStringLiteral("ExileWithCounters")).trimmed() : QString();
        // DIG-WITHMAYLOOK: the activator may look at the face-down exiled cards, whoever's library they came from
        // (the permission is kept per card). ForceRevealToController$ / ForceRevealToChoser$ show the looked cards to
        // them privately.
        const bool withMayLook = isDig && exileFaceDown && pickedZone == QLatin1String(ZoneNames::EXILE) &&
                                 link.param(QStringLiteral("WithMayLook")).trimmed() == QLatin1String("True");
        const bool forceRevealToController =
            link.param(QStringLiteral("ForceRevealToController")).trimmed() == QLatin1String("True");
        const bool forceRevealToChoser =
            link.param(QStringLiteral("ForceRevealToChoser")).trimmed() == QLatin1String("True");
        QString withCountersType;
        int withCountersAmount = 0;
        if (isDig && (link.has(QStringLiteral("WithCounters")) || link.has(QStringLiteral("WithCountersAmount")))) {
            withCountersType = link.param(QStringLiteral("WithCounters")).trimmed().toUpper();
            bool counterOk = true;
            withCountersAmount = link.has(QStringLiteral("WithCountersAmount"))
                                     ? link.param(QStringLiteral("WithCountersAmount")).trimmed().toInt(&counterOk)
                                     : 1;
            if (pickedZone != QLatin1String(ZoneNames::TABLE) || withCountersType.isEmpty() || !counterOk ||
                withCountersAmount < 1) {
                return QStringLiteral("Dig with counters is not supported for this move; resolve it by hand");
            }
            if (const Server_Card *replacer = effectsupport::blockingReplacer(
                    *ctx.library, ctx.players, rules::ReplacementSpec::AddCounterEvent)) {
                return QStringLiteral("%1 changes how counters are put on permanents; resolve it by hand")
                    .arg(nameOf(replacer));
            }
        }

        for (Server_Player *p : lookers) {
            // GainControl$: the picks enter under the caster's control, so their counters, tapping and attack are the
            // caster's.
            Server_Player *const enteringPlayer = gainControl && ctx.caster ? ctx.caster : p;
            Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
            if (!deck) {
                return QStringLiteral("%1's library is unavailable").arg(p->getPlayerName());
            }
            // Choser$: who makes the pick from this library. The audit reads the same forms (library_look.cpp).
            Server_Player *chooser = nullptr;
            bool chooserPending = false;
            if (const QString reason = digChooser(link, ctx, p, chooser, chooserPending); !reason.isEmpty()) {
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, api, reason,
                                  QStringLiteral("resolve"));
                return reason;
            }
            if (chooserPending) {
                return {};
            }
            // M374: "each opponent / each player may scry N" - the "may" is each scrying player's own, so the
            // generic caster prompt is skipped for this link (library_look::asksEachPlayer) and asked of p here.
            if (optional && !isDig && !ctx.targeted && rules::scryAsksEachPlayer(link)) {
                PromptSpec may;
                may.kind = PromptSpec::Confirm;
                may.responderId = p->getPlayerId();
                may.text = QStringLiteral("Do you want to %1?").arg(api.toLower());
                may.options.append({QStringLiteral("yes"), QStringLiteral("Yes")});
                may.options.append({QStringLiteral("no"), QStringLiteral("No")});
                QStringList mayReply;
                if (!ctx.ask(may, mayReply)) {
                    return {};
                }
                if (mayReply.value(0) != QLatin1String("yes")) {
                    continue;
                }
            }
            // A targeted Dig whose caster picks for the target may not put the target's cards into a hand or onto
            // the battlefield; a Choser$ naming a third player is the script's own intent, and the cards still go to
            // p's zones.
            if (ctx.targeted && p != ctx.caster && chooser == ctx.caster &&
                (pickedZone == QLatin1String(ZoneNames::HAND) || pickedZone == QLatin1String(ZoneNames::TABLE) ||
                 restZone == QLatin1String(ZoneNames::HAND))) {
                return QStringLiteral("Dig puts another player's cards where the server doesn't; resolve it by hand");
            }
            const QString yours = chooser == p ? QStringLiteral("your") : p->getPlayerName() + QStringLiteral("'s");
            const int chooserPlayerId = chooser ? chooser->getPlayerId() : -1;
            const int activatorId = ctx.caster ? ctx.caster->getPlayerId() : -1;
            // "If you would scry a number of cards, scry that many plus N instead": the scrying player's own lines.
            int lookCount = count;
            if (api == QLatin1String("Scry")) {
                const Server_Card *unknown = nullptr;
                lookCount +=
                    effectsupport::replacedEventBonus(*ctx.library, ctx.players, p, rules::ReplacementSpec::ScryEvent,
                                                      rules::ReplacementSpec::ScryAmountLine, &unknown);
                if (unknown || lookCount > kMaxLook) {
                    const QString reason =
                        unknown ? QStringLiteral("%1 changes how this scry is done; resolve it by hand")
                                      .arg(nameOf(unknown))
                                : QStringLiteral("Scry %1 is more than the server looks at; resolve it by hand")
                                      .arg(lookCount);
                    gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, api, reason,
                                      QStringLiteral("resolve"));
                    return reason;
                }
            }
            // The top (or FromBottom$: bottom) cards as they will be once the earlier links have taken theirs out of
            // the library. Both keep library order, top first.
            QList<int> indexes;
            for (int i = fromBottom ? int(deck->getCards().size()) - 1 : 0;
                 fromBottom ? i >= 0 && indexes.size() < lookCount
                            : i < deck->getCards().size() && indexes.size() < lookCount;
                 i += fromBottom ? -1 : 1) {
                Server_Card *card = deck->getCards().at(i);
                if (!ctx.remembered || !ctx.remembered->movedFromLibrary.contains(card)) {
                    if (fromBottom) {
                        indexes.prepend(i);
                    } else {
                        indexes.append(i);
                    }
                }
            }
            QList<Server_Card *> looked;
            QList<int> positions;
            for (int i : indexes) {
                looked.append(deck->getCards().at(i));
                positions.append(i);
            }
            const int n = int(looked.size());
            if (n == 0) {
                if (isDig && ctx.remembered &&
                    (remember || link.has(QStringLiteral("RememberRevealed")) ||
                     link.has(QStringLiteral("RememberMovedToZone")))) {
                    ctx.remembered->produced = true;
                }
                continue; // nothing to look at
            }
            LookResult result;
            result.player = p;
            QHash<QString, Server_Card *> byKey;
            QHash<int, int> positionById;
            for (int i = 0; i < looked.size(); ++i) {
                result.looked.append(looked[i]->getId());
                result.lookedAt.append(positions[i]);
                byKey.insert(keyOf(looked[i]), looked[i]);
                positionById.insert(looked[i]->getId(), positions[i]);
            }
            // MEMORY-REFS: the optional reveal. A yes shows the looked cards to everyone and remembers them (so
            // ChangeValid$ ...IsRemembered matches them); a no shows and remembers nothing.
            bool revealAnswered = false;
            if (revealOptional) {
                revealAnswered = true;
                PromptSpec confirm;
                confirm.kind = PromptSpec::Confirm;
                confirm.responderId = chooser->getPlayerId();
                confirm.hidesAmounts = true; // the looked-at card is named only to the player who looks (#3761)
                confirm.text = looked.size() == 1 ? QStringLiteral("Reveal %1?").arg(looked[0]->getName())
                                                  : QStringLiteral("Reveal these %1 cards?").arg(looked.size());
                confirm.options.append({QStringLiteral("yes"), QStringLiteral("Yes")});
                confirm.options.append({QStringLiteral("no"), QStringLiteral("No")});
                QStringList reply;
                if (!ctx.ask(confirm, reply)) {
                    return {};
                }
                // Answered either way, the remembered set is known: empty after a "no", so the declined card is
                // not IsRemembered and isn't offered.
                if (ctx.remembered) {
                    ctx.remembered->produced = true;
                }
                if (reply.value(0) == QLatin1String("yes")) {
                    for (Server_Card *c : looked) {
                        result.announced.append(c->getName());
                        if (ctx.remembered) {
                            ctx.remembered->cards.append(c);
                        }
                    }
                }
            }
            // As in Forge, ForceReveal$ names who is shown the cards in the activator's place.
            if (revealTo) {
                result.privateRevealTo.append(revealTo->getPlayerId());
            } else if ((forceRevealToController || withMayLook) && activatorId >= 0) {
                result.privateRevealTo.append(activatorId);
            }
            if (forceRevealToChoser && chooserPlayerId >= 0 && !result.privateRevealTo.contains(chooserPlayerId)) {
                result.privateRevealTo.append(chooserPlayerId);
            }
            if (withMayLook) {
                result.mayLookPlayerId = activatorId;
            }
            // The option's card id is the card's place in the library, since the prompt looks cards up in the
            // hidden library by position; the key is the card's id, which stays valid for the stored answers.
            QSet<const Server_Card *> uncheckedCards; // set by the dig before its pick
            auto options = [&](const QList<Server_Card *> &cards) {
                QList<PromptOption> list;
                for (const Server_Card *c : cards) {
                    PromptOption o;
                    o.key = keyOf(c);
                    o.label = uncheckedCards.contains(c) ? effectsupport::uncheckedLabel(c->getName()) : c->getName();
                    o.playerId = p->getPlayerId();
                    o.zoneName = ZoneNames::DECK;
                    o.cardId = positionById.value(c->getId());
                    list.append(o);
                }
                return list;
            };
            // WITH-TOTAL-CMC: the taken cards' mana values may add up to this at most (Dig only).
            bool hasCmcLimit = false;
            int cmcLimit = 0;
            if (isDig && !effectsupport::totalCmcLimit(link, ctx, &hasCmcLimit, &cmcLimit)) {
                return QStringLiteral("this Dig's WithTotalCMC$ can't be worked out; resolve it by hand");
            }
            auto pick = [&](const QString &text, int min, int max, const QList<Server_Card *> &cards,
                            QList<Server_Card *> &chosen) {
                PromptSpec spec;
                spec.kind = PromptSpec::PickCards;
                spec.responderId = chooser->getPlayerId();
                spec.min = min;
                spec.max = max;
                spec.text = text;
                spec.options = options(cards);
                if (hasCmcLimit && isDig) {
                    spec.min = 0;
                    spec.text += QStringLiteral(" (total mana value %1 or less)").arg(cmcLimit);
                    if (!effectsupport::budgetPromptByManaValue(spec, cmcLimit, ctx, cards)) {
                        return false; // unreachable: the eligible cards were checked before this pick
                    }
                }
                QStringList keys;
                if (!ctx.ask(spec, keys)) {
                    return false;
                }
                chosen.clear();
                for (const QString &key : keys) {
                    chosen.append(byKey.value(key));
                }
                return true;
            };
            QList<Server_Card *> chosen;
            if (isDig) {
                // Only cards that match ChangeValid$ can be taken; without it every looked card can.
                QList<Server_Card *> eligible;
                QSet<const Server_Card *> unchecked; // offered by hand, marked; never taken for the player
                // Per eligible card, the kinds it surely fits and the kinds it may fit (a DigMultiple's matching).
                QList<QList<bool>> surelyFits;
                QList<QList<bool>> mayFit;
                // SHARES-VALID-REF: a ChangeValid$ that shares with a nested `Valid <selector>` reads that reference
                // from the board once, not once per looked card.
                rules::CardFacts selectorRefs;
                for (const rules::ValidSelector &kind : kinds) {
                    serverrules::fillSelectorRefFacts(selectorRefs, kind, ctx.game, *ctx.library,
                                                      ctx.caster ? ctx.caster->getPlayerId() : -1, ctx.sourcePermanent);
                }
                for (Server_Card *c : looked) {
                    const bool mine = p == ctx.caster;
                    rules::CardFacts facts = serverrules::factsOf(*ctx.library, c, mine, false);
                    facts.ownerKnown = true; // a library is its owner's
                    facts.youOwn = mine;
                    facts.xValue = selectorX;
                    facts.selectorRefs = selectorRefs.selectorRefs;
                    effectsupport::applySpellChosenType(facts, ctx.remembered); // Q3a: spell's chosen type/colour/name
                    // MEMORY-REFS: the resolve's remembered set, as every other zone reader hands it to a
                    // selector (`IsRemembered`).
                    if (ctx.remembered && ctx.remembered->produced) {
                        facts.rememberedKnown = true;
                        facts.isRemembered = ctx.remembered->cards.contains(c);
                    }
                    QList<bool> sure;
                    QList<bool> may;
                    bool anySure = false;
                    bool anyMay = false;
                    for (const rules::ValidSelector &kind : kinds) {
                        const rules::Match m = kind.matches(facts);
                        sure.append(m == rules::Match::Yes);
                        may.append(m != rules::Match::No);
                        anySure = anySure || m == rules::Match::Yes;
                        anyMay = anyMay || m != rules::Match::No;
                    }
                    if (!anyMay) {
                        continue;
                    }
                    if (!anySure) {
                        unchecked.insert(c); // the player is looking at it anyway; the label says it wasn't checked
                    }
                    eligible.append(c);
                    surelyFits.append(sure);
                    mayFit.append(may);
                }
                for (Server_Card *c : eligible) {
                    // A card that goes to a zone another effect watches, or onto the battlefield, is checked up front.
                    if (pickedZone != QLatin1String(ZoneNames::HAND) && pickedZone != QLatin1String(ZoneNames::DECK)) {
                        if (const Server_Card *replacer = effectsupport::blockingReplacer(
                                *ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, c,
                                QStringLiteral("Library"), effectsupport::forgeZone(pickedZone))) {
                            return QStringLiteral("%1 changes where cards go; resolve it by hand")
                                .arg(nameOf(replacer));
                        }
                    }
                }
                // `ForEachColorPair$` / `WithDifferentPowers$`: what the cards taken must be like as a set.
                rules::SetConstraint constraint;
                constraint.onePerColorPair = link.has(QStringLiteral("ForEachColorPair"));
                constraint.differentPowers = link.has(QStringLiteral("WithDifferentPowers"));
                auto factsFor = [&](const Server_Card *c) {
                    return serverrules::factsOf(*ctx.library, c, p == ctx.caster, false);
                };
                if (constraint.onePerColorPair) {
                    // Only two-colour cards can be taken, and one of each pair among them must be.
                    QList<Server_Card *> twoColored;
                    QSet<QString> pairs;
                    for (Server_Card *c : std::as_const(eligible)) {
                        const rules::CardFacts facts = factsFor(c);
                        if (!facts.colorsKnown) {
                            const QString reason =
                                QStringLiteral("Dig can't read the colors of %1; resolve it by hand").arg(c->getName());
                            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {},
                                              link.api, reason, QStringLiteral("resolve"));
                            return reason;
                        }
                        if (facts.colors.size() != 2) {
                            continue;
                        }
                        QStringList colors = facts.colors;
                        colors.sort();
                        pairs.insert(colors.join(QLatin1Char('/')));
                        twoColored.append(c);
                    }
                    eligible = twoColored;
                    unchecked.clear();
                    change = int(pairs.size());
                }
                int take = qMin(change, int(eligible.size()));
                int sureCount = int(eligible.size() - unchecked.size());
                if (multiple) {
                    // Cards that fill different kinds: no more than the best matching of cards to kinds.
                    take = qMin(take, maxAssignment(mayFit, int(kinds.size())));
                    QList<QList<bool>> sureRows;
                    for (int i = 0; i < eligible.size(); ++i) {
                        if (!unchecked.contains(eligible[i])) {
                            sureRows.append(surelyFits[i]);
                        }
                    }
                    sureCount = maxAssignment(sureRows, int(kinds.size()));
                }
                const int least = (optional || takeAny || hasCmcLimit) ? 0 : qMin(take, sureCount);
                uncheckedCards = unchecked;
                if (hasCmcLimit) {
                    for (const Server_Card *c : std::as_const(eligible)) {
                        int value = 0;
                        if (!effectsupport::pickManaValue(ctx, c, value)) {
                            return QStringLiteral("a card's mana value can't be read, so the WithTotalCMC$ limit can't "
                                                  "be checked; resolve it by hand");
                        }
                    }
                }
                if (take == 0) {
                    // nothing to take
                } else if (!hasCmcLimit && unchecked.isEmpty() && least == eligible.size() && least == take) {
                    chosen = eligible; // nothing to choose
                } else if (!multiple && link.param(QStringLiteral("RandomChange")).trimmed() == QLatin1String("True")) {
                    // RandomChange$: the cards taken are drawn at random from the matching ones, not picked.
                    QList<Server_Card *> pool = eligible;
                    // Each draw is kept on the spell, so a replan (after the OrderCards prompt) or an undo takes the
                    // same cards again instead of rolling a different subset and failing the stored answers as stale.
                    for (int i = 0; i < take; ++i) {
                        const QString shape =
                            QStringLiteral("digRandom|%1#%2#%3").arg(p->getPlayerId()).arg(ctx.plannedLinkIndex).arg(i);
                        const int key = -(11000000 + int(qHash(shape) % 900000)); // negative: dice rolls count from 0
                        std::optional<int> rank = ctx.spell ? ctx.spell->getRolledResult(key) : std::nullopt;
                        if (!rank) {
                            rank = static_cast<int>(rng->rand(0, 1000000));
                            if (ctx.spell) {
                                ctx.spell->setRolledResult(key, *rank);
                            }
                        }
                        chosen.append(pool.takeAt(*rank % int(pool.size())));
                    }
                } else if (!pick(QStringLiteral("Look at the top %1 cards: choose %2 to put into %4 %3%5")
                                         .arg(n)
                                         .arg(multiple ? QStringLiteral("one card for each kind (%1), at most %2")
                                                             .arg(changeValid)
                                                             .arg(take)
                                              : take == 1 ? QStringLiteral("a card")
                                                          : QStringLiteral("up to %1 cards").arg(take),
                                              pickedName, yours,
                                              constraint.onePerColorPair   ? QStringLiteral(" (one of each color pair)")
                                              : constraint.differentPowers ? QStringLiteral(" (different powers)")
                                                                           : QString()) +
                                     effectsupport::uncheckedNote(int(unchecked.size())),
                                 least, take, eligible, chosen)) {
                    return {};
                }
                if (constraint.onePerColorPair || constraint.differentPowers) {
                    QList<rules::CardFacts> facts;
                    for (const Server_Card *c : std::as_const(chosen)) {
                        facts.append(factsFor(c));
                    }
                    if (const QString bad = constraint.violation(facts); !bad.isEmpty()) {
                        return bad;
                    }
                }
                if (multiple && !chosen.isEmpty()) {
                    // One card for each kind at most: the chosen cards must fill different kinds.
                    QList<QList<bool>> rows;
                    for (const Server_Card *c : chosen) {
                        rows.append(mayFit.value(int(eligible.indexOf(const_cast<Server_Card *>(c)))));
                    }
                    if (maxAssignment(rows, int(kinds.size())) != chosen.size()) {
                        return QStringLiteral("those cards can't each be a different kind of %1; nothing was changed")
                            .arg(changeValid);
                    }
                }
                if (revealAll) {
                    for (const Server_Card *c : looked) {
                        result.announced.append(c->getName());
                    }
                } else if (!revealAnswered && !noReveal && !faceDown &&
                           !(exileFaceDown && pickedZone == QLatin1String(ZoneNames::EXILE))) {
                    for (const Server_Card *c : chosen) {
                        result.announced.append(c->getName());
                    }
                }
                if (remember && ctx.remembered) {
                    for (Server_Card *c : chosen) {
                        ctx.remembered->cards.append(c);
                        if (pickedZone == QLatin1String(ZoneNames::TABLE)) {
                            ctx.remembered->enteringBattlefield.insert(c, enteringPlayer);
                        }
                    }
                    ctx.remembered->produced = true;
                }
            } else {
                const QString text =
                    api == QLatin1String("Scry")
                        ? QStringLiteral("Scry %1: choose any cards to put on the bottom of your library").arg(n)
                        : QStringLiteral("Surveil %1: choose any cards to put into your graveyard").arg(n);
                if (!pick(text, 0, n, looked, chosen)) {
                    return {};
                }
            }
            QList<Server_Card *> rest;
            for (Server_Card *c : looked) {
                if (!chosen.contains(c)) {
                    rest.append(c);
                }
            }
            // DIG-PARAMS: DestZone2Optional$ asks whether the rest goes to DestinationZone2$; declined, it stays
            // where the look found it (the top, or the bottom with FromBottom$), in the order it was looked at.
            if (isDig && !rest.isEmpty() &&
                link.param(QStringLiteral("DestZone2Optional")).trimmed() == QLatin1String("True")) {
                PromptSpec confirm;
                confirm.kind = PromptSpec::Confirm;
                confirm.responderId = chooser->getPlayerId();
                confirm.text = QStringLiteral("Put the rest into %1?").arg(effectsupport::forgeZone(restZone));
                confirm.options.append({QStringLiteral("yes"), QStringLiteral("Yes")});
                confirm.options.append({QStringLiteral("no"), QStringLiteral("No, leave them in the library")});
                QStringList answer;
                if (!ctx.ask(confirm, answer)) {
                    return {};
                }
                if (answer.value(0) != QLatin1String("yes")) {
                    restZone = ZoneNames::DECK;
                    restPos = fromBottom ? -1 : 0; // leave the cards where they were looked at
                }
            }
            QList<Server_Card *> ordered = rest;
            if (isDig && restZone != QLatin1String(ZoneNames::DECK)) {
                for (const Server_Card *c : rest) {
                    if (const Server_Card *replacer = effectsupport::blockingReplacer(
                            *ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, c, QStringLiteral("Library"),
                            effectsupport::forgeZone(restZone))) {
                        return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
                    }
                }
            }
            const bool orderRest =
                !changeLater && (!isDig || (restZone == QLatin1String(ZoneNames::DECK) && !randomRest && !skipReorder));
            if (isDig && randomRest) {
                for (int i = 0; i < ordered.size() - 1; ++i) {
                    ordered.swapItemsAt(i, int(rng->rand(i, ordered.size() - 1)));
                }
            }
            if (orderRest && rest.size() > 1) {
                PromptSpec spec;
                spec.kind = PromptSpec::OrderCards;
                spec.responderId = chooser->getPlayerId();
                spec.min = rest.size();
                spec.max = rest.size();
                spec.text =
                    isDig ? (restPos >= 1
                                 ? QStringLiteral("Put the rest %2 cards down in %1 library in any order (first is "
                                                  "highest)")
                                       .arg(yours)
                                       .arg(restPos)
                             : restOnTop
                                 ? QStringLiteral("Put the rest on top of %1 library in any order (first is on top)")
                                       .arg(yours)
                                 : QStringLiteral(
                                       "Put the rest on the bottom of %1 library in any order (first is highest)")
                                       .arg(yours))
                          : QStringLiteral("Put the rest on top of your library in any order (first is on top)");
                spec.options = options(rest);
                QStringList keys;
                if (!ctx.ask(spec, keys)) {
                    return {};
                }
                ordered.clear();
                for (const QString &key : keys) {
                    ordered.append(byKey.value(key));
                }
            }
            if (isDig && ctx.remembered) {
                // RememberMovedToZone$ N: the cards put in the Nth destination (1: the picked one, 2: the rest).
                const QString movedTo = link.param(QStringLiteral("RememberMovedToZone")).trimmed();
                if (movedTo == QLatin1String("1") || movedTo == QLatin1String("2")) {
                    for (Server_Card *c : movedTo == QLatin1String("1") ? chosen : ordered) {
                        ctx.remembered->cards.append(c);
                    }
                    ctx.remembered->produced = true;
                }
                // RememberRevealed$: the cards this Dig revealed (Reveal$ True shows every looked card). The
                // optional reveal already remembered them when it was answered.
                if (!revealAnswered &&
                    link.param(QStringLiteral("RememberRevealed")).trimmed() == QLatin1String("True")) {
                    for (Server_Card *c : looked) {
                        ctx.remembered->cards.append(c);
                    }
                    ctx.remembered->produced = true;
                }
                // A card whose reveal was answered and that then entered the battlefield is known to have
                // entered, as a RememberChanged card is.
                if (revealAnswered) {
                    for (Server_Card *c : looked) {
                        if (chosen.contains(c) && pickedZone == QLatin1String(ZoneNames::TABLE)) {
                            ctx.remembered->enteringBattlefield.insert(c, enteringPlayer);
                        }
                    }
                }
            }
            int defenderPlayerId = -1;
            if (attacking && !chosen.isEmpty()) {
                bool pending = false;
                if (attackingDefender) {
                    defenderPlayerId =
                        ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedEvent().defendingPlayer : -1;
                    if (defenderPlayerId < 0) {
                        const QString reason =
                            QStringLiteral("can't tell which player the trigger defended; resolve the attack by hand");
                        gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, api,
                                          reason, QStringLiteral("resolve"));
                        return reason;
                    }
                } else if (const QString reason = chooseAttackDefender(ctx, enteringPlayer, defenderPlayerId, pending);
                           !reason.isEmpty()) {
                    gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, api, reason,
                                      QStringLiteral("resolve"));
                    return reason;
                }
                if (pending) {
                    return {};
                }
            }
            // Where a card goes: the zone's list, or the top or bottom of the library.
            auto place = [&](int id, const QString &zone, int libPos) {
                if (zone == QLatin1String(ZoneNames::GRAVE)) {
                    result.grave.append(id);
                } else if (zone == QLatin1String(ZoneNames::EXILE)) {
                    result.exile.append(id);
                } else if (zone == QLatin1String(ZoneNames::TABLE)) {
                    result.table.append(id);
                } else if (zone == QLatin1String(ZoneNames::DECK)) {
                    if (libPos >= 1) {
                        result.mid.append(id);
                        result.midAt.append(libPos);
                    } else {
                        (libPos == 0 ? result.top : result.bottom).append(id);
                    }
                } else {
                    result.hand.append(id);
                }
            };
            // ChosenZone$ (DigMultiple): of the chosen cards one goes there and the others to DestinationZone$.
            const Server_Card *chosenZoneCard = nullptr;
            const QString chosenZone = multiple && link.has(QStringLiteral("ChosenZone"))
                                           ? zoneOfForge(link.param(QStringLiteral("ChosenZone")).trimmed())
                                           : QString();
            if (!chosenZone.isEmpty() && !chosen.isEmpty()) {
                if (chosen.size() == 1) {
                    chosenZoneCard = chosen.first();
                } else {
                    QList<Server_Card *> one;
                    if (!pick(QStringLiteral("Choose one of the chosen cards to put onto the %1")
                                  .arg(effectsupport::forgeZone(chosenZone).toLower()),
                              1, 1, chosen, one)) {
                        return {};
                    }
                    chosenZoneCard = one.value(0, nullptr);
                }
                if (chosenZoneCard && chosenZone != QLatin1String(ZoneNames::HAND) &&
                    chosenZone != QLatin1String(ZoneNames::DECK)) {
                    if (const Server_Card *replacer = effectsupport::blockingReplacer(
                            *ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, chosenZoneCard,
                            QStringLiteral("Library"), effectsupport::forgeZone(chosenZone))) {
                        return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
                    }
                }
            }
            if (changeLater && imprintRest) {
                ctx.remembered->imprinted.append(ordered);
                ctx.remembered->imprintedProduced = true;
            }
            for (const Server_Card *c : changeLater ? decltype(chosen){} : chosen) {
                if (api == QLatin1String("Scry")) {
                    result.bottom.append(c->getId());
                } else if (api == QLatin1String("Surveil")) {
                    result.grave.append(c->getId());
                } else {
                    const QString zone = c == chosenZoneCard ? chosenZone : pickedZone;
                    place(c->getId(), zone, pickedPos);
                    // A face-down permanent has no printed abilities to inspect (CR 708.2a).
                    if (zone == QLatin1String(ZoneNames::TABLE) && !faceDown) {
                        if (const QString why = effecthandlers::entersBattlefieldReason(ctx, c); !why.isEmpty()) {
                            result.manualTableReasons.insert(c->getId(), why);
                        }
                    }
                }
            }
            for (const Server_Card *c : changeLater ? decltype(ordered){} : ordered) {
                if (isDig) {
                    place(c->getId(), restZone, restPos);
                    if (restZone == QLatin1String(ZoneNames::TABLE)) {
                        if (const QString why = effecthandlers::entersBattlefieldReason(ctx, c); !why.isEmpty()) {
                            result.manualTableReasons.insert(c->getId(), why);
                        }
                    }
                } else {
                    result.top.append(c->getId());
                }
            }
            if (ctx.remembered) {
                for (Server_Card *c : changeLater ? decltype(looked){} : looked) {
                    const int id = c->getId();
                    if (!result.top.contains(id) && !result.bottom.contains(id) && !result.mid.contains(id)) {
                        ctx.remembered->movedFromLibrary.insert(c);
                    }
                    if (exileFaceDown && result.exile.contains(id)) {
                        ctx.remembered->exiledFaceDown.insert(c);
                    }
                }
                // SURVEIL-REMEMBER: the cards the surveil put into the graveyard (`RememberMoved`) or left on top
                // (`RememberKept`), for the next links of this resolve.
                if (api == QLatin1String("Surveil")) {
                    const bool moved = link.param(QStringLiteral("RememberMoved")).trimmed() == QLatin1String("True");
                    const bool kept = link.param(QStringLiteral("RememberKept")).trimmed() == QLatin1String("True");
                    if (moved || kept) {
                        for (Server_Card *c : moved ? chosen : ordered) {
                            if (!ctx.remembered->cards.contains(c)) {
                                ctx.remembered->cards.append(c);
                            }
                        }
                        ctx.remembered->produced = true;
                    }
                }
            }
            result.api = api;
            result.tapped = tapped;
            result.defenderPlayerId = defenderPlayerId;
            result.exileFaceDown = exileFaceDown;
            result.exilerPlayerId = exiler ? exiler->getPlayerId() : -1;
            result.fromBottom = fromBottom;
            result.exileCountersType = exileCountersType;
            result.faceDown = faceDown;
            result.hasFaceDownPT = hasFaceDownPT;
            result.faceDownPower = faceDownPower;
            result.faceDownToughness = faceDownToughness;
            result.taker = gainControl && ctx.caster != p ? ctx.caster : nullptr;
            result.withCountersType = withCountersType;
            result.withCountersAmount = withCountersAmount;
            result.what = isDig ? QStringLiteral("looked at the top %1").arg(n)
                                : QStringLiteral("%1 %2").arg(api.toLower()).arg(n);
            const auto planLook = [&]() -> QString {
                out.effects.append(std::make_shared<LibraryLookEffect>(ctx.caster, result, spellName, ctx.game,
                                                                       ctx.library, ctx.players));
                // DIG-STATIC: the picked cards that enter the battlefield get the lasting change a `StaticEffect$`
                // SVar names. The buff sits right after the look, so one undo takes back both; it skips a card that
                // is not on the battlefield when it runs.
                if (isDig && link.has(QStringLiteral("StaticEffect")) &&
                    pickedZone == QLatin1String(ZoneNames::TABLE) && !chosen.isEmpty()) {
                    rules::ZoneMoveSpec staticSpec;
                    staticSpec.staticEffect = link.param(QStringLiteral("StaticEffect")).trimmed();
                    staticSpec.destination = rules::ZoneMoveSpec::Zone::Battlefield;
                    return effecthandlers::planStaticEffectBuff(staticSpec, ctx, chosen, out);
                }
                return {};
            };
            // EXILED-WITH: a Dig whose picks go to exile records them as exiled with the source, so the source's own
            // `Defined$ ExiledWith` lines (Hideaway's play line) find them. The snapshot and record effects run around
            // the look, and the records' undo steps belong to the same resolve.
            if (isDig && pickedZone == QLatin1String(ZoneNames::EXILE)) {
                if (const QString reason = effecthandlers::planRecordingExile(link, ctx, out, planLook);
                    !reason.isEmpty()) {
                    return reason;
                }
            } else {
                planLook();
            }
            if (isDig && link.has(QStringLiteral("FaceDownSetType")) && !chosen.isEmpty()) {
                // The types beyond the face-down Creature, put on the cards once they have entered.
                rules::ZoneMoveSpec typeSpec;
                typeSpec.destination = rules::ZoneMoveSpec::Zone::Battlefield;
                typeSpec.hasDestination = true;
                for (const QString &part : link.param(QStringLiteral("FaceDownSetType")).split(QLatin1Char('&'))) {
                    typeSpec.faceDownSetType.append(part.trimmed());
                }
                QList<Server_Card *> enteredCards;
                for (Server_Card *c : chosen) {
                    enteredCards.append(c);
                }
                if (const QString reason = effecthandlers::planStaticEffectBuff(typeSpec, ctx, enteredCards, out);
                    !reason.isEmpty()) {
                    return reason;
                }
            }
            // T8-467: `StaticEffect$ <SVar>` on a Dig to the battlefield: the picked cards get the permanent change
            // once they are on it (ChangeZone's buff, in the same resolve so one undo takes both back). A card that
            // was declined or did not reach the battlefield gets nothing.
            if (isDig && pickedZone == QLatin1String(ZoneNames::TABLE) && link.has(QStringLiteral("StaticEffect")) &&
                !chosen.isEmpty()) {
                rules::ZoneMoveSpec staticSpec;
                staticSpec.destination = rules::ZoneMoveSpec::Zone::Battlefield;
                staticSpec.staticEffect = link.param(QStringLiteral("StaticEffect")).trimmed();
                if (const QString reason = effecthandlers::planStaticEffectBuff(staticSpec, ctx, chosen, out);
                    !reason.isEmpty()) {
                    gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, api, reason,
                                      QStringLiteral("resolve"));
                    return reason;
                }
            }
            if (isDig && imprint) {
                imprintCards.append(chosen);
            }
        }
        // CHOSEN-STATE: Imprint$ True keeps the picked cards on the source permanent (Defined$ Imprinted later), or
        // in this resolve's memory when the source is a spell (no permanent to keep them on).
        if (isDig && imprint) {
            // ImprintRevealed$ is only read for a Dig that takes every looked card to exile with Reveal$ True.
            if (link.param(QStringLiteral("ImprintRevealed")).trimmed() == QLatin1String("True") &&
                link.param(QStringLiteral("Imprint")).trimmed() != QLatin1String("True") &&
                (changeText != QLatin1String("All") ||
                 link.param(QStringLiteral("DestinationZone")).trimmed() != QLatin1String("Exile") ||
                 link.param(QStringLiteral("Reveal")).trimmed() != QLatin1String("True"))) {
                return QStringLiteral("this imprints revealed cards in a form the server does not read; resolve it by "
                                      "hand");
            }
            if (!ctx.remembered) {
                return QStringLiteral("this imprints cards and has nowhere to keep them; resolve it by hand");
            }
            if (!imprintCards.isEmpty()) {
                ctx.remembered->imprinted.append(imprintCards);
                if (ctx.sourcePermanent && ctx.sourcePermanent->getZone() &&
                    ctx.sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                    out.effects.append(effecthandlers::makeImprintEffect(ctx.sourcePermanent, imprintCards, true));
                }
            }
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *deck = p ? p->getZones().value(ZoneNames::DECK) : nullptr;
        Server_CardZone *grave = p ? p->getZones().value(ZoneNames::GRAVE) : nullptr;
        Server_CardZone *hand = p ? p->getZones().value(ZoneNames::HAND) : nullptr;
        if (!deck || !grave || !hand) {
            return QStringLiteral("the player who looked at their library is no longer in the game");
        }
        for (int id : fromVariants(step.data.value(QStringLiteral("grave")))) {
            if (!grave->getCard(id)) {
                return QStringLiteral("a card put into %1's graveyard has left it").arg(p->getPlayerName());
            }
        }
        for (int id : fromVariants(step.data.value(QStringLiteral("hand")))) {
            if (!hand->getCard(id)) {
                return QStringLiteral("a card put into %1's hand has left it").arg(p->getPlayerName());
            }
        }
        for (const char *zoneName : {ZoneNames::EXILE, ZoneNames::TABLE}) {
            const QString key = QLatin1String(zoneName) == QLatin1String(ZoneNames::EXILE) ? QStringLiteral("exile")
                                                                                           : QStringLiteral("table");
            // GainControl$: the cards went onto the caster's battlefield.
            Server_Player *holder =
                findLivePlayer(game, step.data.value(QStringLiteral("tableHolder"), step.playerId).toInt());
            if (key == QLatin1String("table") && !holder && !fromVariants(step.data.value(key)).isEmpty()) {
                return QStringLiteral("the player who took control of the cards is no longer in the game");
            }
            Server_CardZone *zone = (key == QLatin1String("table") ? holder : p)->getZones().value(zoneName);
            for (int id : fromVariants(step.data.value(key))) {
                if (!zone || !zone->getCard(id)) {
                    return QStringLiteral("a card %1 put into %2 has left it").arg(p->getPlayerName(), key);
                }
            }
        }
        // The cards that stayed in the library must still sit where the look left them. A card that is in the hand or
        // graveyard instead was drawn or milled by a later step, which is undone first.
        QList<int> library = libraryIds(deck);
        // Cards put N down sit between the top and bottom groups; they only have to be in the library (or gone with a
        // later step) and are set aside before the top and bottom groups are checked.
        for (int id : fromVariants(step.data.value(QStringLiteral("mid")))) {
            if (library.contains(id)) {
                library.removeAll(id);
            } else if (!hand->getCard(id) && !grave->getCard(id) && !cardElsewhere(p, id)) {
                return QStringLiteral("a card %1 looked at has left their library").arg(p->getPlayerName());
            }
        }
        for (const QString &key : {QStringLiteral("top"), QStringLiteral("bottom")}) {
            const bool top = key == QLatin1String("top");
            QList<int> present;
            for (int id : fromVariants(step.data.value(key))) {
                if (library.contains(id)) {
                    present.append(id);
                } else if (!hand->getCard(id) && !grave->getCard(id) && !cardElsewhere(p, id)) {
                    return QStringLiteral("a card %1 looked at has left their library").arg(p->getPlayerName());
                }
            }
            const QList<int> there =
                top ? library.mid(0, present.size()) : library.mid(qMax<qsizetype>(0, library.size() - present.size()));
            if (there != present) {
                return QStringLiteral("%1's library has been reordered or shuffled since the look")
                    .arg(p->getPlayerName());
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *grave = p->getZones().value(ZoneNames::GRAVE);
        Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
        for (int id : fromVariants(step.data.value(QStringLiteral("grave")))) {
            moveToLibrary(p, ges, grave, id, 0);
        }
        for (int id : fromVariants(step.data.value(QStringLiteral("hand")))) {
            moveToLibrary(p, ges, hand, id, 0);
        }
        const QList<int> exiled = fromVariants(step.data.value(QStringLiteral("exile")));
        const QList<int> exiledFrom = fromVariants(step.data.value(QStringLiteral("exileOld")));
        const QString exileCounters = step.data.value(QStringLiteral("exileCounters")).toString();
        Server_CardZone *exile = p->getZones().value(ZoneNames::EXILE);
        Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
        for (int i = 0; i < exiled.size(); ++i) {
            // The counter ExileWithCounters$ put on the card goes with it: a card changing zones is a new object.
            if (!exileCounters.isEmpty() && exile) {
                if (Server_Card *card = exile->getCard(exiled[i])) {
                    (void)mutators::setCardCounterByType(ges, p->getPlayerId(), exile, card, exileCounters, 0);
                }
            }
            moveToLibrary(p, ges, exile, exiled[i], 0);
            // DIG-PARAMS: a card exiled face down came back with a new id; it gets its library id again.
            const int pos = deck ? positionOf(deck, exiled[i]) : -1;
            Server_Card *card = pos >= 0 ? deck->getCards().at(pos) : nullptr;
            if (card && i < exiledFrom.size() && exiledFrom[i] != exiled[i]) {
                card->setId(exiledFrom[i]);
            }
        }
        Server_Player *tableHolder =
            findLivePlayer(game, step.data.value(QStringLiteral("tableHolder"), step.playerId).toInt());
        const QList<int> onTable = fromVariants(step.data.value(QStringLiteral("table")));
        const QList<int> tableFrom = fromVariants(step.data.value(QStringLiteral("tableOld")));
        for (int i = 0; i < onTable.size(); ++i) {
            // Back to the owner's library (a card taken with GainControl$ was another player's); a face-down card may
            // have a new id, which goes back to its library id.
            Server_CardZone *tableZone = tableHolder ? tableHolder->getZones().value(ZoneNames::TABLE) : nullptr;
            Server_Card *card = tableZone ? tableZone->getCard(onTable[i]) : nullptr;
            const Server_AbstractPlayer::CrossOwnerMoves cross(p); // a taken card goes back to its owner
            if (!tableZone) {
                continue; // checkUndo refuses this case; never fall back to the library owner's own battlefield
            }
            moveToLibrary(p, ges, tableZone, onTable[i], 0);
            if (card && i < tableFrom.size() && tableFrom[i] != onTable[i]) {
                card->setId(tableFrom[i]);
            }
        }
        // Every card looked at is in the library again; put them back in their first order, on top or (FromBottom$)
        // at the bottom.
        if (step.data.value(QStringLiteral("fromBottom")).toBool()) {
            arrangeBottom(p, ges, fromVariants(step.data.value(QStringLiteral("looked"))));
        } else {
            arrangeTop(p, ges, fromVariants(step.data.value(QStringLiteral("looked"))));
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeLibraryLookHandler()
{
    return std::make_shared<LibraryLookHandler>();
}
