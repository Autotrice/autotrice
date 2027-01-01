// ChangeZoneAll and SacrificeAll: the resolve side. The support side is libcockatrice/rules/effects/zone_all.cpp.
// Moves every card matching a selector from the battlefield, the graveyards or exile to the battlefield, a graveyard,
// exile, a hand or a library (shuffled after, or from exile onto the bottom in a random order), chosen from the live
// zones when the spell resolves. Nothing is asked of the caster.

#include "../../server_response_containers.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_counter_mill.h"
#include "../effect_support_identity.h"
#include "../effect_support_move_verdict.h"
#include "../effect_support_replacement_gates.h"
#include "../effect_support_utils.h"
#include "../server_cant_actions.h"
#include "../server_card.h"
#include "../server_card_effects.h"
#include "../server_cardzone.h"
#include "../server_exile_links.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "exiled_with.h"

#include <QMap>
#include <QPointer>
#include <QRegularExpression>
#include <algorithm>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/link_specs/zone_all_link_spec.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/refusal_reason.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/rules/zone_move_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("ZoneAll");

/// Most cards one resolve moves; the rest are left for the players (design approach, principle 8).
constexpr int kMaxCards = 100;

/// One card to move: @p holder is whose zone it is in now (its controller on the battlefield, its owner in a
/// graveyard or exile) and @p owner whose zone it goes to. A card from exile may only arrive there during this resolve,
/// so its zone is read again when it moves (through a guard: a token ceases to exist on the way).
struct Move
{
    Server_Player *holder;
    Server_Player *owner;
    Server_Card *card;
    QPointer<Server_Card> guard;
    /// Where this card actually goes when its verdict redirects it (an unearthed permanent or "exile it if it would
    /// leave"); empty means the link's destination.
    QString toZone;
    int toX = 0;
};

bool isAura(const rules::CardFace *face)
{
    return face && face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QStringLiteral("Aura"));
}

/// Moves @p card from @p from to @p to at position @p x (table row @p row). ZONE-MOVE-OPTIONS `ExileFaceDown$ True`
/// sends the cards to exile face down: moveCards() has no way to set face_down, so that move goes through the move
/// primitive directly, as every other face-down move does (zone_handler.cpp, library_look_handler.cpp).
void moveOneCard(GameEventStorage &ges,
                 Server_Player *mover,
                 Server_CardZone *from,
                 Server_Card *card,
                 Server_CardZone *to,
                 int x,
                 int row,
                 bool exileFaceDown)
{
    if (exileFaceDown && to && to->getName() == QLatin1String(ZoneNames::EXILE)) {
        CardToMove move;
        move.set_card_id(card->getId());
        move.set_face_down(true);
        mutators::moveCard(mover, ges, from, {&move}, to, x, row);
        return;
    }
    effectsupport::moveCards(ges, mover, from, {card}, to, x);
}

class ZoneAllEffect : public PlannedEffect
{
public:
    ZoneAllEffect(QList<Move> _moves,
                  QString _origin,
                  bool _gainControl,
                  bool _isSacrifice,
                  QString _destination,
                  int _omitted,
                  int _auras,
                  Server_Game *_game,
                  const rules::CardScriptLibrary *_library,
                  Server_Player *_caster,
                  QString _spellName,
                  bool _tapped = false,
                  int _libraryX = -1,
                  rules::TokenEffect::EndStep _atEot = rules::TokenEffect::EndStep::None,
                  bool _exileFaceDown = false,
                  QString _counterType = QString(),
                  int _counterAmount = 0)
        : moves(std::move(_moves)), origin(std::move(_origin)), gainControl(_gainControl), isSacrifice(_isSacrifice),
          destination(std::move(_destination)), omitted(_omitted), auras(_auras), game(_game), library(_library),
          caster(_caster), spellName(std::move(_spellName)), tapped(_tapped), libraryX(_libraryX), atEot(_atEot),
          exileFaceDown(_exileFaceDown), counterType(std::move(_counterType)), counterAmount(_counterAmount)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (origin == ZoneNames::TABLE) {
            leaveBattlefield(ges, undoSteps);
        } else {
            leaveCardZone(ges, undoSteps);
        }
        if (atEot != rules::TokenEffect::EndStep::None) {
            addEndStepDuties(undoSteps);
        }
        if (omitted > 0) {
            rules::reportGap(QStringLiteral("manual:capped"), QString::number(omitted)); // GAP-LOG-2
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::ZONE_ALL_CAPPED);
            notice.set_card_name(spellName.toStdString());
            notice.set_value(omitted);
            notice.set_reason(QStringLiteral("stopped at %1 cards; %2 more left where they are for you to move by hand")
                                  .arg(kMaxCards)
                                  .arg(omitted)
                                  .toStdString());
            ges.enqueueGameEvent(notice, caster->getPlayerId());
        }
        if (auras > 0) {
            rules::reportGap(QStringLiteral("manual:aura-target"), QString::number(auras)); // GAP-LOG-2
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
            notice.set_card_name(spellName.toStdString());
            notice.set_value(auras);
            notice.set_reason(QStringLiteral("%1 Aura card(s) need something to enchant and stay where they are; "
                                             "put them onto the battlefield by hand")
                                  .arg(auras)
                                  .toStdString());
            ges.enqueueGameEvent(notice, caster->getPlayerId());
        }
    }

private:
    /// AtEOT$: one end-step duty per moved card that is a permanent on the battlefield now. Undo drops them (the
    /// EotBuff undo a Pump's duty uses).
    void addEndStepDuties(QList<ResolveUndoStep> &undoSteps)
    {
        for (const Move &m : moves) {
            Server_Player *controller = nullptr;
            for (const auto &[holder, onTable] : serverrules::permanentsInPlay(game, serverrules::Scan::Physical)) {
                if (onTable == m.card) {
                    controller = holder;
                    break;
                }
            }
            if (!controller) {
                continue; // it did not arrive, or left again
            }
            bool already = false;
            for (const EndStepDuty &have : game->getEndStepDuties()) {
                already = already || (have.playerId == controller->getPlayerId() && have.cardId == m.card->getId());
            }
            if (already) {
                continue;
            }
            EndStepDuty duty;
            duty.playerId = controller->getPlayerId();
            duty.cardId = m.card->getId();
            duty.setCard(m.card);
            duty.action = static_cast<int>(atEot);
            duty.source = spellName;
            game->addEndStepDuty(duty);
            ResolveUndoStep undo;
            undo.kind = ResolveUndoStep::EotBuff;
            undo.playerId = controller->getPlayerId();
            undo.cardId = m.card->getId();
            undo.data.insert(QStringLiteral("endStepDuty"), true);
            undoSteps.append(undo);
        }
    }

    /// Same move as DestroyAll: one snapshot per card, a card controlled by someone else goes straight to its
    /// owner's zone (see effectsupport::leaveBattlefield), and the undo is the core LeaveBattlefield undo.
    void leaveBattlefield(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps)
    {
        QList<Move> live;
        QSet<QPair<int, int>> leavingSet;
        for (const Move &m : moves) {
            Server_CardZone *table = m.holder->getZones().value(ZoneNames::TABLE);
            if (!table || table->getCard(m.card->getId()) != m.card) {
                continue; // it left already (an earlier effect of the chain): skip, never refuse
            }
            live.append(m);
            leavingSet.insert({m.holder->getPlayerId(), m.card->getId()});
        }
        ResolveUndoStep step;
        // The core's step: it knows when a later link moved a card on and that move is undone first.
        step.kind = ResolveUndoStep::LeaveBattlefield;
        step.playerId = caster->getPlayerId();
        bool anyToLibrary = false;
        // One card at a time in `moves` order: a batch move would sort the cards and lose a shuffled order.
        QList<ResolveSnapshotCard> snaps;
        // Pass 1: snapshot every card and note the attachments left behind before any move unattaches them.
        for (const Move &m : live) {
            Server_Player *battlefield = m.holder;
            Server_Player *owner = m.owner;
            Server_Card *permanent = m.card;
            const QString toZone = m.toZone.isEmpty() ? destination : m.toZone;
            const int toX = toZone == QLatin1String(ZoneNames::DECK) ? (m.toZone.isEmpty() ? libraryX : m.toX) : 0;
            anyToLibrary = anyToLibrary || toZone == QLatin1String(ZoneNames::DECK);
            if (isSacrifice && game && library) {
                // Mode$ Sacrificed / SacrificedOnce: the trigger event, noted before the move while it is what it was.
                serverrules::noteSacrifice(game, battlefield, permanent);
            }
            snaps.append(
                effectsupport::snapshotCard(permanent, battlefield->getPlayerId(), owner->getPlayerId(), toZone, toX));
            for (Server_Card *attached : permanent->getAttachedCards()) {
                if (attached->getZone() && attached->getZone()->getPlayer()) {
                    const int attOwner = attached->getZone()->getPlayer()->getPlayerId();
                    if (!leavingSet.contains({attOwner, attached->getId()})) {
                        step.detachedAttachments.append({attOwner, attached->getId(), battlefield->getPlayerId(),
                                                         permanent->getId(), attached->isBestowed()});
                    }
                }
            }
        }
        // Pass 2: move each card in order.
        for (int i = 0; i < live.size(); ++i) {
            const Move &m = live.at(i);
            Server_Player *battlefield = m.holder;
            Server_Player *owner = m.owner;
            Server_Card *permanent = m.card;
            const QString toZone = m.toZone.isEmpty() ? destination : m.toZone;
            const int toX = toZone == QLatin1String(ZoneNames::DECK) ? (m.toZone.isEmpty() ? libraryX : m.toX) : 0;
            const Server_AbstractPlayer::CrossOwnerMoves cross(owner);
            moveOneCard(
                ges, owner, battlefield->getZones().value(ZoneNames::TABLE), permanent, owner->getZones().value(toZone),
                toZone == QLatin1String(ZoneNames::TABLE) ? 0 : (toZone == QLatin1String(ZoneNames::DECK) ? toX : -1),
                toZone == QLatin1String(ZoneNames::TABLE) ? kAutoTableRow : 0, exileFaceDown);
            if (!snaps[i].wasToken) {
                snaps[i].movedCardId = permanent->getId();
            }
        }
        if (anyToLibrary) {
            // Each card went to the bottom, so the last one moved is the bottom card: the undo takes the bottom
            // card of a library for each snapshot in turn, so list them last moved first.
            std::reverse(snaps.begin(), snaps.end());
        }
        step.leftBattlefield = snaps;
        if (!step.leftBattlefield.isEmpty()) {
            undoSteps.append(step);
        }
    }

    /// Cards leaving a graveyard or exile go to their owner's zone (or to the caster's battlefield when GainControl$
    /// True). The undo step lists (owner id, id in the destination, slot in the origin) triples in move order, and
    /// the id each card had in the origin ("fromIds") so undo can give it back.
    void leaveCardZone(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps)
    {
        QVariantList moved;
        QVariantList movedFromIds;
        for (const Move &m : moves) {
            if (!m.guard) {
                continue;
            }
            Server_CardZone *from = m.guard->getZone();
            if (!from || from->getName() != origin) {
                continue; // never arrived, or left already: skip, never refuse
            }
            Server_Player *owner = qobject_cast<Server_Player *>(from->getPlayer());
            Server_Player *destPlayer = gainControl ? caster : owner;
            Server_CardZone *to = destPlayer ? destPlayer->getZones().value(destination) : nullptr;
            if (!owner || !to) {
                continue;
            }
            const int slot = from->getCards().indexOf(m.card);
            const int fromId = m.card->getId();
            const int destX = destination == ZoneNames::TABLE ? 0 : (destination == ZoneNames::DECK ? libraryX : -1);
            // The receiver makes the move: only a card a player moves onto their own battlefield is noted as entered,
            // which its enters triggers and replacements need.
            if (origin == ZoneNames::DECK) {
                // Hidden zones address cards by 0-based slot rather than card id.
                CardToMove move;
                move.set_card_id(slot);
                if (exileFaceDown && to->getName() == QLatin1String(ZoneNames::EXILE)) {
                    move.set_face_down(true); // ZONE-MOVE-OPTIONS: the exiled cards are face down
                }
                mutators::moveCard(destPlayer, ges, from, {&move}, to, destX,
                                   destination == ZoneNames::TABLE ? kAutoTableRow : 0);
            } else {
                moveOneCard(ges, destPlayer, from, m.card, to, destX,
                            destination == ZoneNames::TABLE ? kAutoTableRow : 0, exileFaceDown);
            }
            if (tapped && destination == ZoneNames::TABLE && m.card->getZone() == to && !m.card->getTapped()) {
                // `Tapped$ True`: state of this battlefield visit, so undo moving the card back clears it.
                mutators::setCardTapped(destPlayer, ges, m.card->getId(), true, false);
            }
            if (!counterType.isEmpty() && counterAmount > 0 && destination == ZoneNames::TABLE &&
                m.card->getZone() == to) {
                // `WithCountersType$`: like Tapped$, state of this battlefield visit: undo moves the card back and
                // that clears the counters, so the step needs no counter undo of its own.
                for (const QString &eachType : rules::splitTrimmed(counterType, QLatin1Char(','))) {
                    // Now that the card is there, a line that may be about it leaves the counters to the players.
                    effecthandlers::addCounters(
                        ges, destPlayer, to, m.card, eachType,
                        effecthandlers::enterCounterCount(game, m.card, destPlayer, eachType, counterAmount));
                }
            }
            if (origin != QLatin1String(ZoneNames::EXILE)) {
                moved << owner->getPlayerId() << m.card->getId() << slot;
                movedFromIds << fromId;
                continue;
            }
            // One step per card, naming where it was ("fromId" in "origin"): an earlier link of this resolve may have
            // exiled it, and its undo then follows the card's new id.
            ResolveUndoStep step = cardsStep({owner->getPlayerId(), m.card->getId(), slot});
            step.playerId = destPlayer->getPlayerId();
            step.cardId = m.card->getId();
            step.data.insert(QStringLiteral("fromId"), fromId);
            step.data.insert(QStringLiteral("origin"), origin);
            step.data.insert(QStringLiteral("originPlayer"), owner->getPlayerId());
            undoSteps.append(step);
        }
        if (!moved.isEmpty()) {
            undoSteps.append(cardsStep(moved, movedFromIds));
        }
    }

    ResolveUndoStep cardsStep(const QVariantList &cards, const QVariantList &fromIds = QVariantList()) const
    {
        ResolveUndoStep step = effecthandlers::handlerStep(kFamily, caster->getPlayerId(), -1);
        step.data.insert(QStringLiteral("mode"), QStringLiteral("cards"));
        step.data.insert(QStringLiteral("cards"), cards);
        if (!fromIds.isEmpty()) {
            step.data.insert(QStringLiteral("fromIds"), fromIds);
        }
        step.data.insert(QStringLiteral("zone"), destination);
        step.data.insert(QStringLiteral("from"), origin);
        step.data.insert(QStringLiteral("gainControl"), gainControl);
        return step;
    }

    QList<Move> moves;
    QString origin;
    bool gainControl;
    bool isSacrifice;
    QString destination;
    int omitted;
    int auras;
    Server_Game *game;
    const rules::CardScriptLibrary *library;
    Server_Player *caster;
    QString spellName;
    bool tapped;
    int libraryX;
    rules::TokenEffect::EndStep atEot;
    bool exileFaceDown;  ///< ZONE-MOVE-OPTIONS `ExileFaceDown$ True`: the cards arrive in exile face down.
    QString counterType; ///< ZONE-MOVE-OPTIONS `WithCountersType$`: counters each moved card enters with.
    int counterAmount;   ///< `WithCountersAmount$` (1 when only the type is given).
};

QString zoneNamed(rules::ZoneMoveSpec::Zone zone)
{
    using Zone = rules::ZoneMoveSpec::Zone;
    switch (zone) {
        case Zone::Graveyard:
            return ZoneNames::GRAVE;
        case Zone::Exile:
            return ZoneNames::EXILE;
        case Zone::Hand:
            return ZoneNames::HAND;
        case Zone::Battlefield:
            return ZoneNames::TABLE;
        case Zone::Library:
            return ZoneNames::DECK;
        case Zone::Command:
            return ZoneNames::COMMAND;
        default:
            return {};
    }
}

/// "Shuffle your ... into your library" shuffles even when nothing was there to move: true when every
/// alternative of @p valid names only the caster's cards.
bool onlyCastersCards(const QString &valid, bool fromBattlefield)
{
    for (const QString &part : valid.split(QLatin1Char(','))) {
        if (!part.contains(QLatin1String("YouOwn")) && (fromBattlefield || !part.contains(QLatin1String("YouCtrl")))) {
            return false;
        }
    }
    return true;
}

struct SelectorAlt
{
    rules::ValidSelector selector;
    bool needsTargetedPlayerOwn = false;
    bool hasHostSelector = false;
    rules::ValidSelector hostSelector;
};

QList<SelectorAlt>
parseSelectorAlts(const QString &valid, bool allowTargetedPlayerOwn, const QMap<QString, QString> *svars)
{
    QList<SelectorAlt> alts;
    for (const QString &altText : rules::splitTrimmed(valid, QLatin1Char(','), Qt::KeepEmptyParts)) {
        SelectorAlt alt;
        QString prefix = altText;
        const int plusAt = altText.indexOf(QLatin1String("+AttachedTo "));
        const int dotAt = altText.indexOf(QLatin1String(".AttachedTo "));
        const int attachedIdx = plusAt >= 0 && dotAt >= 0 ? qMin(plusAt, dotAt) : qMax(plusAt, dotAt);
        if (attachedIdx >= 0) {
            prefix = altText.left(attachedIdx);
            const QString host = altText.mid(attachedIdx + 1 + QStringLiteral("AttachedTo ").size()).trimmed();
            alt.hasHostSelector = true;
            alt.hostSelector =
                rules::ValidSelector::parseWithSVars(host.isEmpty() ? QStringLiteral("Card") : host, svars);
        }
        QString checkPrefix = prefix;
        if (allowTargetedPlayerOwn) {
            const int dot = prefix.indexOf(QLatin1Char('.'));
            if (dot >= 0) {
                const QString base = prefix.left(dot);
                QStringList props = prefix.mid(dot + 1).split(QLatin1Char('+'));
                if (props.removeAll(QStringLiteral("TargetedPlayerOwn")) > 0) {
                    alt.needsTargetedPlayerOwn = true;
                    checkPrefix = props.isEmpty() ? base : base + QLatin1Char('.') + props.join(QLatin1Char('+'));
                }
            }
        }
        alt.selector =
            rules::ValidSelector::parseWithSVars(checkPrefix.isEmpty() ? QStringLiteral("Card") : checkPrefix, svars);
        alts.append(alt);
    }
    return alts;
}

class ZoneAllHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ChangeZoneAll"), QStringLiteral("SacrificeAll")};
    }

    /// ChangeZoneAll with several target players: plan() acts on each player's zone in turn.
    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &linkArg, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        rules::ScriptAbility link = linkArg;
        // A plain several-zone list shuffled into a library moves from every zone like UseAllOriginZones$ True (the
        // support check accepts the same shape: distinct Hand/Graveyard/Battlefield, no target, no library position).
        if (link.api == QLatin1String("ChangeZoneAll") && !rules::ZoneAllLinkSpec(link).hasUseAllOriginZones() &&
            rules::ZoneAllLinkSpec(link).destination().trimmed() == QLatin1String("Library") &&
            rules::ZoneAllLinkSpec(link).shuffle().trimmed() == QLatin1String("True") &&
            !rules::ZoneAllLinkSpec(link).hasValidTgts() && !rules::ZoneAllLinkSpec(link).hasLibraryPosition() &&
            !rules::ZoneAllLinkSpec(link).hasRandomOrder()) {
            QSet<QString> seen;
            bool shape = false;
            const QStringList listed =
                rules::splitTrimmed(rules::ZoneAllLinkSpec(link).origin(), QLatin1Char(','), Qt::KeepEmptyParts);
            if (listed.size() >= 2 && listed.size() <= 3) {
                shape = true;
                for (const QString &z : listed) {
                    if ((z != QLatin1String("Hand") && z != QLatin1String("Graveyard") &&
                         z != QLatin1String("Battlefield")) ||
                        seen.contains(z)) {
                        shape = false;
                    }
                    seen.insert(z);
                }
            }
            if (shape) {
                link.params.append({QStringLiteral("UseAllOriginZones"), QStringLiteral("True")});
            }
        }
        auto recordRefusal = [&](const QString &why) -> QString {
            if (!why.isEmpty()) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       why, QStringLiteral("resolve"));
            }
            return why;
        };
        // Several target players (TargetMax$ above 1): each player's zone in turn, as if it were the only target.
        if (link.api == QLatin1String("ChangeZoneAll") && rules::ZoneAllLinkSpec(link).hasValidTgts() &&
            ctx.targets.size() > 1) {
            for (const EffectTarget &each : ctx.targets) {
                if (!each.player || each.card) {
                    return recordRefusal(
                        QStringLiteral("ChangeZoneAll needs a targeted player; target one, or resolve it by hand"));
                }
            }
            for (const EffectTarget &each : ctx.targets) {
                EffectPlanContext one = ctx;
                one.targets = {each};
                one.targetPlayer = each.player;
                one.targetCard = nullptr;
                one.targetController = each.controller;
                if (const QString why = plan(link, one, out); !why.isEmpty()) {
                    return why;
                }
            }
            return {};
        }
        if (ctx.targeted && ctx.targets.size() > 1) {
            return recordRefusal(QStringLiteral("%1 takes one target here; resolve it by hand").arg(link.api));
        }
        // A targeted player acting on several origin zones at once (Identity Crisis: hand + graveyard to exile):
        // one move per origin, each with its own undo step (the support check pairs every origin with the
        // destination).
        if (link.api == QLatin1String("ChangeZoneAll") && !rules::ZoneAllLinkSpec(link).hasUseAllOriginZones() &&
            rules::ZoneAllLinkSpec(link).origin().contains(QLatin1Char(','))) {
            const QStringList origins =
                rules::splitTrimmed(rules::ZoneAllLinkSpec(link).origin(), QLatin1Char(','), Qt::KeepEmptyParts);
            return recordRefusal(effecthandlers::planRecordingExile(link, ctx, out, [&]() -> QString {
                for (const QString &origin : origins) {
                    rules::ScriptAbility one = link;
                    for (auto &param : one.params) {
                        if (param.first == QLatin1String("Origin")) {
                            param.second = origin.trimmed();
                        }
                    }
                    if (const QString why = planMoveAll(one, ctx, out); !why.isEmpty()) {
                        return why;
                    }
                }
                return {};
            }));
        }
        // UseAllOriginZones$ True with one origin zone (Origin$ Battlefield, "all artifacts target player owns") is the
        // plain single-origin move.
        const bool singleOrigin = link.api == QLatin1String("ChangeZoneAll") &&
                                  rules::ZoneAllLinkSpec(link).useAllOriginZones().trimmed() == QLatin1String("True") &&
                                  !rules::ZoneAllLinkSpec(link).origin().contains(QLatin1Char(','));
        if (link.api != QLatin1String("ChangeZoneAll") || !rules::ZoneAllLinkSpec(link).hasUseAllOriginZones() ||
            singleOrigin) {
            rules::ScriptAbility stripped = link;
            if (singleOrigin) {
                stripped.params.removeIf(
                    [](const QPair<QString, QString> &p) { return p.first == QLatin1String("UseAllOriginZones"); });
            }
            return recordRefusal(effecthandlers::planRecordingExile(stripped, ctx, out,
                                                                    [&] { return planMoveAll(stripped, ctx, out); }));
        }
        // UseAllOriginZones$ True (hand + graveyard (+ battlefield) shuffled into the library): one move per origin
        // zone, each with its own undo step, then each owner shuffles once.
        if (rules::ZoneAllLinkSpec(link).useAllOriginZones().trimmed() != QLatin1String("True") ||
            rules::ZoneAllLinkSpec(link).shuffle().trimmed() != QLatin1String("True") ||
            rules::ZoneAllLinkSpec(link).hasLibraryPosition() || rules::ZoneAllLinkSpec(link).hasRandomOrder()) {
            return recordRefusal(QStringLiteral("this ChangeZoneAll is not resolved by the server yet"));
        }
        const QStringList origins =
            rules::splitTrimmed(rules::ZoneAllLinkSpec(link).origin(), QLatin1Char(','), Qt::KeepEmptyParts);
        if (origins.size() < 2 || origins.size() > 3) {
            return recordRefusal(QStringLiteral("this ChangeZoneAll is not resolved by the server yet"));
        }
        QSet<QString> seenOrigins;
        for (const QString &trimmed : origins) {
            if ((trimmed != QLatin1String("Hand") && trimmed != QLatin1String("Graveyard") &&
                 trimmed != QLatin1String("Battlefield")) ||
                seenOrigins.contains(trimmed)) {
                return recordRefusal(QStringLiteral("this ChangeZoneAll is not resolved by the server yet"));
            }
            seenOrigins.insert(trimmed);
        }
        QList<Server_Player *> shuffled;
        const QString reason = effecthandlers::planRecordingExile(link, ctx, out, [&]() -> QString {
            for (const QString &origin : origins) {
                rules::ScriptAbility one = link;
                for (auto &param : one.params) {
                    if (param.first == QLatin1String("Origin")) {
                        param.second = origin.trimmed();
                    }
                }
                one.params.removeIf(
                    [](const QPair<QString, QString> &p) { return p.first == QLatin1String("UseAllOriginZones"); });
                if (const QString why = planMoveAll(one, ctx, out, &shuffled); !why.isEmpty()) {
                    return why;
                }
            }
            return {};
        });
        if (!reason.isEmpty()) {
            return recordRefusal(reason);
        }
        for (Server_Player *who : shuffled) {
            out.effects.append(effecthandlers::makeShuffleEffect(who));
        }
        return {};
    }

    /// A link that reads the target of an earlier link (or its own card target) through Defined$: SacrificeAll
    /// `Defined$ Targeted`, ChangeZoneAll `Defined$ Targeted / TargetedPlayer / TargetedController`.
    static bool namesTarget(const rules::ScriptAbility &link)
    {
        const rules::ZoneAllLinkSpec linkSpec{link};
        if (!linkSpec.hasDefined()) {
            return false;
        }
        const QString who = linkSpec.defined().trimmed();
        if (link.api == QLatin1String("SacrificeAll")) {
            if (rules::DefinedSpec::parse(who).kind != rules::DefinedSpec::Targeted) {
                return false;
            }
            // Its own card ValidTgts$ names the same permanent; a player target names no card to sacrifice.
            if (!linkSpec.hasValidTgts()) {
                return true;
            }
            const rules::TargetSpec target = rules::TargetSpec::parse(linkSpec.validTgts());
            return target.players == rules::TargetSpec::None && target.isSupported();
        }
        if (linkSpec.hasValidTgts()) {
            return false;
        }
        using Kind = rules::PlayerSpec::Kind;
        const Kind kind = rules::PlayerSpec::parse(who).kind;
        return kind == Kind::TargetedPlayer || kind == Kind::TargetedController;
    }

    static QString planMoveAll(const rules::ScriptAbility &link,
                               const EffectPlanContext &ctx,
                               EffectPlan &out,
                               QList<Server_Player *> *deferredShuffle = nullptr)
    {
        const rules::ZoneAllLinkSpec linkSpec{link};
        // STAPLES-1: ChangeZoneAll with `ValidTgts$ Player` acts on the targeted player's graveyard only (Bojuka Bog).
        // A ValidTgts$ naming one permanent instead (Hubris) narrows ChangeType$ to it and what is attached to it.
        const bool hasTargets = link.api == QLatin1String("ChangeZoneAll") && linkSpec.hasValidTgts();
        const rules::TargetSpec tspec =
            hasTargets ? rules::TargetSpec::parse(linkSpec.validTgts()) : rules::TargetSpec();
        const bool cardTargeted =
            hasTargets && tspec.players == rules::TargetSpec::None && tspec.hasCards && tspec.isSupported();
        const bool playerTargeted = hasTargets && !cardTargeted;
        if (cardTargeted) {
            if (!ctx.targeted || !ctx.targetCard) {
                return QStringLiteral("ChangeZoneAll needs a targeted permanent; target one, or resolve it by hand");
            }
        } else if (playerTargeted) {
            if (tspec.players == rules::TargetSpec::None || tspec.hasCards || !tspec.isSupported()) {
                return QStringLiteral("this ChangeZoneAll target is not resolved by the server yet");
            }
            if (!ctx.targeted || !ctx.targetPlayer || ctx.targetCard) {
                return QStringLiteral("ChangeZoneAll needs a targeted player; target one, or resolve it by hand");
            }
            if (tspec.players == rules::TargetSpec::OpponentsOnly && ctx.targetPlayer == ctx.caster) {
                return QStringLiteral("ChangeZoneAll needs an opponent as its target");
            }
        } else if (ctx.targeted && !namesTarget(link)) {
            return QStringLiteral("%1 with a target is not resolved by the server yet").arg(link.api);
        }
        QString valid;
        bool restrictControllers = false;
        QList<Server_Player *> sacrificeControllers;
        bool useDefined = false;
        QList<QPair<Server_Player *, Server_Card *>> definedCards;
        bool fromBattlefield = true;
        bool fromExile = false;
        bool fromHand = false;
        bool fromCommand = false;
        bool fromLibrary = false;
        bool shuffle = false;
        bool bottomRandom = false;
        bool orderedLibrary = false;
        int libraryX = -1;
        bool gainControl = false;
        bool tapped = false;
        bool exileFaceDown = false;
        QString counterType;   ///< ZONE-MOVE-OPTIONS `WithCountersType$`: counters each moved card enters with.
        int counterAmount = 0; ///< `WithCountersAmount$` (1 when only the type is given).
        QString destination = ZoneNames::GRAVE;
        rules::ZoneMoveSpec zoneSpec; ///< the ChangeZoneAll's parsed options (unset for SacrificeAll)
        if (link.api == QLatin1String("SacrificeAll")) {
            valid = linkSpec.validCards();
            // Controller$: whose permanents are sacrificed, resolved by the shared player reader (the caster for
            // You, the trigger's player, the player an earlier choice picked, ...). Only those players' cards go.
            const QString controllerText = linkSpec.controller().trimmed();
            if (!controllerText.isEmpty()) {
                restrictControllers = true;
                const rules::PlayerSpec who = rules::PlayerSpec::parse(controllerText);
                if (const QString reason = definedresolver::resolvePlayers(who, ctx, sacrificeControllers);
                    !reason.isEmpty()) {
                    return reason;
                }
                if (sacrificeControllers.isEmpty()) {
                    return QStringLiteral("SacrificeAll can't tell whose permanents to sacrifice (%1); resolve it by "
                                          "hand")
                        .arg(controllerText);
                }
            }
            if (linkSpec.hasDefined()) {
                const rules::DefinedSpec defined = rules::DefinedSpec::parse(linkSpec.defined());
                if (!defined.isSupported() || linkSpec.hasValidCards()) {
                    return QStringLiteral("this SacrificeAll is not resolved by the server yet");
                }
                QList<EffectTarget> named;
                if (const QString reason = definedresolver::resolveCards(defined, ctx, ZoneNames::TABLE, named);
                    !reason.isEmpty()) {
                    return reason;
                }
                for (const EffectTarget &each : named) {
                    definedCards.append({each.controller, each.card});
                }
                useDefined = true;
            }
        } else {
            zoneSpec = rules::ZoneMoveSpec::parse(link);
            const rules::ZoneMoveSpec &spec = zoneSpec;
            destination = zoneNamed(spec.destination);
            // ZONE-MOVE-OPTIONS: `ExileFaceDown$ True`, already checked to end in exile.
            exileFaceDown = spec.exileFaceDown;
            // ZoneMoveSpec reads Shuffle$ for ChangeZone only.
            QStringList unsupported = spec.unsupported;
            rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:Shuffle")));
            // T8-512: RememberChanged$ may be a selector; the memory write below reads it itself.
            if (linkSpec.hasRememberChanged()) {
                rules::settle(unsupported,
                              rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:RememberChanged")));
            }
            // Beside a Defined$ naming the same player, DefinedPlayer$ only restates whose zone it is (Teferi's Puzzle
            // Box); the support check refuses any other.
            if (linkSpec.hasDefined() && linkSpec.definedPlayer().trimmed() == linkSpec.defined().trimmed()) {
                rules::settle(unsupported,
                              rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:DefinedPlayer")));
            }
            const bool hasShuffle = linkSpec.hasShuffle();
            const QString shuffleVal = linkSpec.shuffle().trimmed();
            shuffle = shuffleVal == QLatin1String("True");
            if (hasShuffle && !shuffle && (shuffleVal != QLatin1String("False") || destination == ZoneNames::DECK)) {
                return QStringLiteral("this ChangeZoneAll is not resolved by the server yet");
            }
            if (spec.origins.size() != 1 || destination.isEmpty()) {
                return QStringLiteral("this ChangeZoneAll is not resolved by the server yet");
            }
            fromBattlefield = spec.origins.first() == rules::ZoneMoveSpec::Zone::Battlefield;
            fromExile = spec.origins.first() == rules::ZoneMoveSpec::Zone::Exile;
            fromHand = spec.origins.first() == rules::ZoneMoveSpec::Zone::Hand;
            fromCommand = spec.origins.first() == rules::ZoneMoveSpec::Zone::Command;
            fromLibrary = spec.origins.first() == rules::ZoneMoveSpec::Zone::Library;
            if ((!fromBattlefield && !fromExile && !fromHand && !fromLibrary && !fromCommand &&
                 spec.origins.first() != rules::ZoneMoveSpec::Zone::Graveyard) ||
                (playerTargeted && (fromExile || fromCommand)) || (fromCommand && destination != ZoneNames::TABLE) ||
                (spec.destination == spec.origins.first() && destination != ZoneNames::DECK)) {
                return QStringLiteral("this ChangeZoneAll is not resolved by the server yet");
            }
            const QString libPosVal = linkSpec.libraryPosition().trimmed();
            bottomRandom = !hasShuffle && destination == ZoneNames::DECK && libPosVal == QLatin1String("-1") &&
                           linkSpec.randomOrder().trimmed() == QLatin1String("True");
            if (bottomRandom) {
                rules::settle(unsupported,
                              rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:LibraryPosition")));
                rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:RandomOrder")));
            } else if (destination == ZoneNames::DECK && !linkSpec.hasRandomOrder() &&
                       (!linkSpec.hasLibraryPosition() || libPosVal == QLatin1String("0") ||
                        libPosVal == QLatin1String("-1"))) {
                libraryX = linkSpec.hasLibraryPosition() ? libPosVal.toInt() : 0;
                orderedLibrary = !hasShuffle;
            } else if (linkSpec.hasLibraryPosition() || linkSpec.hasRandomOrder()) {
                return QStringLiteral("this ChangeZoneAll is not resolved by the server yet");
            }
            if (destination == ZoneNames::DECK && !shuffle && !bottomRandom && !orderedLibrary) {
                return QStringLiteral("this ChangeZoneAll is not resolved by the server yet");
            }
            if (shuffle && destination != ZoneNames::DECK && !fromLibrary) {
                return QStringLiteral("this ChangeZoneAll is not resolved by the server yet");
            }
            if (!unsupported.isEmpty()) {
                return QStringLiteral("this ChangeZoneAll is not resolved by the server yet");
            }
            if (spec.gainControl && (fromBattlefield || destination != ZoneNames::TABLE)) {
                return QStringLiteral("this ChangeZoneAll is not resolved by the server yet");
            }
            gainControl = spec.gainControl;
            // `Tapped$ True` only into the battlefield, from a graveyard, exile, hand or library.
            tapped = spec.tapped;
            if (tapped && (destination != ZoneNames::TABLE || fromBattlefield)) {
                return QStringLiteral("this ChangeZoneAll is not resolved by the server yet");
            }
            // ZONE-MOVE-OPTIONS: `WithCountersType$` / `WithCountersAmount$`: each card enters with these counters
            // (only a move onto the battlefield carries them; the support check judges the names and the amount).
            if (!spec.withCountersType.isEmpty()) {
                if (destination != ZoneNames::TABLE) {
                    return QStringLiteral("this ChangeZoneAll is not resolved by the server yet");
                }
                counterType = spec.withCountersType;
                counterAmount = spec.withCountersAmount;
                if (!spec.withCountersAmountExpr.isEmpty() &&
                    !effectsupport::evalAmount(spec.withCountersAmountExpr, ctx, &counterAmount)) {
                    return QStringLiteral("ChangeZoneAll can't work out the counter amount; resolve it by hand");
                }
                if (counterAmount < 1) {
                    if (spec.withCountersAmountExpr.isEmpty()) {
                        return QStringLiteral("this ChangeZoneAll is not resolved by the server yet");
                    }
                    counterType.clear(); // the amount came to 0: the cards move and enter with no counters
                    counterAmount = 0;
                }
            }
            valid = spec.changeType;
        }
        // Q2a: Forge's `<reference>.sameName` compares a candidate with the reference card, not with the candidate's
        // own base: rewrite it to the shares-name test that names that reference.
        QString selectorText = valid.isEmpty() ? QStringLiteral("Card") : valid;
        // `Self` on a Targeted base is the target itself, not the source: the plain base says so.
        selectorText.replace(QLatin1String("TargetedCard.Self"), QLatin1String("Targeted"));
        selectorText.replace(QLatin1String("Targeted.Self"), QLatin1String("Targeted"));
        selectorText.replace(QLatin1String("TargetedCard.sameName"), QLatin1String("Card.sharesNameWith Targeted"));
        selectorText.replace(QLatin1String("Targeted.sameName"), QLatin1String("Card.sharesNameWith Targeted"));
        selectorText.replace(QLatin1String("TriggeredCard.sameName"),
                             QLatin1String("Card.sharesNameWith TriggeredCard"));
        selectorText.replace(QLatin1String("Remembered.sameName"), QLatin1String("Card.sameName"));
        const QList<SelectorAlt> alts = parseSelectorAlts(selectorText, playerTargeted, ctx.svars);
        bool anyTargetedPlayerOwn = false;
        QStringList xVars;
        for (const SelectorAlt &alt : alts) {
            anyTargetedPlayerOwn = anyTargetedPlayerOwn || alt.needsTargetedPlayerOwn;
            if (alt.selector.usesX()) {
                xVars.append(alt.selector.xVar);
            }
            if (alt.hasHostSelector && alt.hostSelector.usesX()) {
                xVars.append(alt.hostSelector.xVar);
            }
        }
        xVars.removeDuplicates();
        // VALID-SELECTOR-EXT: cmcLEX style tests read their SVar (X, Y or a named one); one value is bound for the
        // whole selector, so every alternative must name the same one.
        std::optional<int> selectorX;
        if (!xVars.isEmpty()) {
            if (xVars.size() > 1) {
                return QStringLiteral("ChangeZoneAll reads two different SVars for %1; resolve it by hand").arg(valid);
            }
            int xv = 0;
            if (!effectsupport::evalAmount(xVars.first(), ctx, &xv)) {
                return QStringLiteral("ChangeZoneAll can't work out %1 for %2; resolve it by hand")
                    .arg(xVars.first(), valid);
            }
            selectorX = xv;
        }
        const QString originZone = fromBattlefield ? QString(ZoneNames::TABLE)
                                   : fromExile     ? QString(ZoneNames::EXILE)
                                   : fromHand      ? QString(ZoneNames::HAND)
                                   : fromCommand   ? QString(ZoneNames::COMMAND)
                                   : fromLibrary   ? QString(ZoneNames::DECK)
                                                   : QString(ZoneNames::GRAVE);
        const QString originName = effectsupport::forgeZone(originZone);
        // A battlefield card an earlier link sends to this link's origin zone is still on the battlefield while the
        // chain is planned, so a scan of that zone can't see it. It comes back as a new object (CR 400.7) that later
        // links would have to act on: that stays manual. A remembered card is followed by the IsRemembered pool.
        if (!fromBattlefield && ctx.leavingDestination && !valid.contains(QLatin1String("IsRemembered"))) {
            for (Server_Player *each : ctx.players) {
                Server_CardZone *table = each ? each->getZones().value(ZoneNames::TABLE) : nullptr;
                for (Server_Card *onBoard : table ? table->getCards() : QList<Server_Card *>()) {
                    if (ctx.leaving(onBoard) && ctx.leavingDestination(onBoard) == originZone) {
                        return QStringLiteral("%1 is moved earlier in this resolve and could move again; resolve it "
                                              "by hand")
                            .arg(nameOf(onBoard));
                    }
                }
            }
        }
        // `ExiledWithSource`: the cards the source's exiled-with records name.
        const bool readsExiledWithSource = fromExile && valid.contains(QLatin1String("ExiledWithSource"));
        QSet<const Server_Card *> exiledWithSource;
        if (readsExiledWithSource) {
            if (const QString reason = effecthandlers::exiledWithSourceCards(ctx, exiledWithSource);
                !reason.isEmpty()) {
                return reason;
            }
        }
        const QString destinationName = effectsupport::forgeZone(destination);

        QList<Move> moves;
        int omitted = 0;
        int auras = 0;
        QList<Server_Player *> scanned =
            playerTargeted
                ? (fromBattlefield && anyTargetedPlayerOwn ? ctx.players : QList<Server_Player *>{ctx.targetPlayer})
                : ctx.players;
        // Defined$ You / Opponent / Player: only those players' zones are looked at.
        // Q2a: the player an earlier link targeted (Targeted / TargetedController / ParentTarget) and the trigger's
        // players (TriggeredCardOwner / TriggeredCardController / TriggeredDefendingPlayer) are resolved from the
        // chain's target or the offered trigger's record.
        const QString definedWho =
            link.api == QLatin1String("ChangeZoneAll") ? linkSpec.defined().trimmed() : QString();
        if (!definedWho.isEmpty()) {
            scanned.clear();
            if (definedWho == QLatin1String("You") || definedWho == QLatin1String("Opponent") ||
                definedWho == QLatin1String("Player")) {
                for (Server_Player *p : ctx.players) {
                    if (definedWho == QLatin1String("Player") ||
                        (definedWho == QLatin1String("You")) == (p == ctx.caster)) {
                        scanned.append(p);
                    }
                }
            } else {
                // Nobody named (no target, or a card where a player is wanted) is a refusal, never a no-op.
                const rules::PlayerSpec who = rules::PlayerSpec::parse(definedWho);
                if (const QString reason = definedresolver::resolvePlayers(who, ctx, scanned); !reason.isEmpty()) {
                    return reason;
                }
                if (scanned.isEmpty()) {
                    return QStringLiteral("ChangeZoneAll can't tell whose zone to move (%1); resolve it by hand")
                        .arg(definedWho);
                }
            }
        }
        // Every (holder, card) the link looks at: the Defined$ cards, else each card of the scanned zones.
        QList<QPair<Server_Player *, Server_Card *>> pool;
        if (useDefined) {
            pool = definedCards;
        } else {
            for (Server_Player *p : scanned) {
                Server_CardZone *zone = p->getZones().value(originZone);
                for (Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
                    if (fromLibrary && ctx.remembered && ctx.remembered->movedFromLibrary.contains(card)) {
                        continue;
                    }
                    pool.append({p, card});
                }
            }
        }
        // A remembered card an earlier link of this resolve is about to move into the origin zone is not there yet
        // (a Surveil's moved cards reach the graveyard only when its step runs). It joins the pool as if it were;
        // ZoneAllEffect skips it when it is not in the origin zone by the time the move runs.
        if (!fromBattlefield && ctx.remembered && ctx.remembered->produced &&
            valid.contains(QLatin1String("IsRemembered"))) {
            for (Server_Card *card : ctx.remembered->cards) {
                Server_CardZone *zone = card ? card->getZone() : nullptr;
                Server_Player *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                if (!holder || zone->getName() == originZone || card->getDestroyOnZoneChange()) {
                    continue;
                }
                if (zone->getName() == QLatin1String(ZoneNames::TABLE)) {
                    Server_Player *owner = holder;
                    if (const QString reason = effectsupport::findOwner(ctx.game, card, holder, owner);
                        !reason.isEmpty()) {
                        return reason;
                    }
                    holder = owner;
                }
                if (!pool.contains({holder, card})) {
                    pool.append({holder, card});
                }
            }
        }
        // `sharesNameWith Targeted`: the name of the card an earlier link targeted, the same for every candidate.
        const rules::CardFacts::NameRef targetedNames = effectsupport::nameRefOf(
            *ctx.library, ctx.targetCard ? QList<Server_Card *>{ctx.targetCard} : QList<Server_Card *>(), true);
        auto fillCardFacts = [&](Server_Player *holder, Server_Card *card, Server_Player *&cardOwner) {
            rules::CardFacts facts = serverrules::factsOf(
                *ctx.library, card, holder == ctx.caster, ctx.sourcePermanent && card == ctx.sourcePermanent,
                ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == card);
            effectsupport::applyCurrentName(facts, *ctx.library, card);
            effectsupport::applySpellChosenType(facts, ctx.remembered);
            effectsupport::applyRememberedPlayers(facts, ctx.remembered, holder);
            // `OwnedBy Player.NotedFor<name>`: the players the game noted under each name, plus those an earlier link
            // of this plan noted that has not run yet.
            if (ctx.game) {
                QHash<QString, QSet<int>> notes = ctx.game->allNotedPlayers();
                if (ctx.remembered) {
                    for (auto it = ctx.remembered->notedPlanned.cbegin(); it != ctx.remembered->notedPlanned.cend();
                         ++it) {
                        notes[it.key()].unite(it.value());
                    }
                }
                facts.notedPlayersKnown = true;
                for (auto it = notes.cbegin(); it != notes.cend(); ++it) {
                    facts.notedPlayers.insert(it.key(), it.value().values());
                }
            }
            facts.offBattlefield = !fromBattlefield;
            // `TargetedPlayerCtrl`: the holder is the controller of a card in a hand or graveyard, as it is on the
            // battlefield; known whenever the resolve has a targeted player.
            facts.targetPlayerKnown = ctx.targetPlayer != nullptr;
            facts.controlledByTarget = ctx.targetPlayer && ctx.targetPlayer == holder;
            cardOwner = fromBattlefield ? effectsupport::cardOwner(ctx.game, card, holder) : holder;
            if (cardOwner) {
                facts.ownerKnown = true;
                facts.ownerId = cardOwner->getPlayerId();
                facts.youOwn = cardOwner == ctx.caster;
            }
            // OWNED-BY: the ids an `OwnedBy <spec>` word can name in this resolve; an id it does not have stays -1,
            // which answers Unknown rather than No.
            facts.ownedBy.chosen = ctx.chosenPlayer ? ctx.chosenPlayer->getPlayerId() : -1;
            facts.ownedBy.targeted = ctx.targetPlayer ? ctx.targetPlayer->getPlayerId() : -1;
            facts.ownedBy.parentTarget = ctx.parentTargetController ? ctx.parentTargetController->getPlayerId() : -1;
            if (ctx.spell && ctx.spell->isOfferedTrigger()) {
                const TriggerEventRecord &event = ctx.spell->getOfferedEvent();
                facts.ownedBy.triggered = event.player;
                facts.ownedBy.triggeredTarget = event.damagedPlayer;
                facts.ownedBy.triggeredDefender = event.defendingPlayer;
                // `DefenderCtrl` (Bone Dancer): controlled by the player the triggering attack is aimed at. A card
                // off the battlefield is controlled by its owner.
                if (event.defendingPlayer >= 0 && cardOwner) {
                    facts.defenderKnown = true;
                    facts.defenderCtrl = cardOwner->getPlayerId() == event.defendingPlayer;
                }
            }
            facts.xValue = selectorX;
            facts.exiledWithSourceKnown = readsExiledWithSource;
            facts.exiledWithSource = exiledWithSource.contains(card);
            // `Card.IsRemembered`: what this resolve remembered (e.g. each player's ChooseCard in a RepeatEach).
            facts.rememberedKnown = ctx.remembered && ctx.remembered->produced;
            facts.isRemembered = facts.rememberedKnown && ctx.remembered->cards.contains(card);
            // T8-601: `Card.IsImprinted`: the cards an earlier link of this resolve imprinted (DigUntil ImprintFound$).
            // An ImprintFound$ link does not set `produced` (only Remember* does), and the source permanent keeps the
            // cards earlier resolves imprinted, so both are read; the answer is known whenever the resolve has a
            // memory.
            facts.imprintedKnown = ctx.remembered != nullptr;
            facts.isImprinted = facts.imprintedKnown && definedresolver::isImprinted(ctx, card);
            // `Card.nonChosenCard`: a ChooseCard link of this resolve keeps its picks on the plan until the resolve
            // runs (a spell has no permanent to keep them on), so they are read from there, not from the source.
            if (ctx.remembered && ctx.remembered->chosenProduced) {
                facts.chosenCardKnown = true;
                facts.isChosenCard = ctx.remembered->chosen.contains(card);
            }
            // Q2a: the card an earlier link targeted (`TargetedCard`, `NotDefinedTargeted`, `sharesNameWith Targeted`).
            effectsupport::applyEffectTargetFacts(facts, ctx, card);
            if (facts.targetedNames.known == false && targetedNames.known) {
                facts.targetedNames = targetedNames;
            }
            // Forge's `sameName` compares with the base word the script writes, not with the source:
            // `Remembered.sameName` was rewritten to `Card.sameName`, which reads this reference.
            if (valid.contains(QLatin1String("Remembered.sameName"))) {
                facts.sourceNameRef = effectsupport::nameRefOf(
                    *ctx.library, ctx.remembered ? ctx.remembered->cards : QList<Server_Card *>(),
                    ctx.remembered && ctx.remembered->produced);
            }
            return facts;
        };
        for (const auto &entry : pool) {
            Server_Player *p = entry.first;
            Server_Card *card = entry.second;
            {
                if (restrictControllers && !sacrificeControllers.contains(p)) {
                    continue;
                }
                if (!serverrules::exists(card)) {
                    continue; // PHASING: it does not exist
                }
                Server_Player *cardOwner = nullptr;
                const rules::CardFacts facts = fillCardFacts(p, card, cardOwner);
                rules::Match m = useDefined ? rules::Match::Yes : rules::Match::No;
                if (!useDefined) {
                    for (const SelectorAlt &alt : alts) {
                        const rules::Match selfMatch = alt.selector.matches(facts);
                        if (selfMatch == rules::Match::Unknown) {
                            return effectsupport::sweepUnknownReason(card, valid);
                        }
                        if (selfMatch != rules::Match::Yes) {
                            continue;
                        }
                        if (alt.hasHostSelector) {
                            if (!fromBattlefield) {
                                continue;
                            }
                            Server_Card *host = card->getParentCard();
                            if (!host || !serverrules::exists(host)) {
                                continue;
                            }
                            Server_Player *hostPlayer =
                                host->getZone() ? qobject_cast<Server_Player *>(host->getZone()->getPlayer()) : nullptr;
                            if (!hostPlayer) {
                                continue;
                            }
                            Server_Player *hostOwner = nullptr;
                            const rules::CardFacts hostFacts = fillCardFacts(hostPlayer, host, hostOwner);
                            const rules::Match hostMatch = alt.hostSelector.matches(hostFacts);
                            if (hostMatch == rules::Match::Unknown) {
                                return effectsupport::sweepUnknownReason(card, valid);
                            }
                            if (hostMatch != rules::Match::Yes) {
                                continue;
                            }
                        }
                        if (alt.needsTargetedPlayerOwn) {
                            if (!cardOwner) {
                                return QStringLiteral("can't find the owner of %1 named in its annotation")
                                    .arg(nameOf(card));
                            }
                            if (cardOwner != ctx.targetPlayer) {
                                continue;
                            }
                        } else if (fromBattlefield && playerTargeted && anyTargetedPlayerOwn && p != ctx.targetPlayer) {
                            continue;
                        }
                        m = rules::Match::Yes;
                        break;
                    }
                }
                if (m != rules::Match::Yes) {
                    continue;
                }
                if (fromExile && card->getFaceDown()) {
                    return QStringLiteral("a face-down card is among the exiled cards; resolve it by hand");
                }
                if (destination == ZoneNames::TABLE && isAura(serverrules::faceOf(*ctx.library, card))) {
                    ++auras; // it needs a host chosen on entry: left for the players
                    continue;
                }
                QString cardDestination = destination;
                int cardX = libraryX;
                if (fromBattlefield) {
                    effectsupport::AutomatedMoveOptions moveOptions;
                    moveOptions.sacrifice = link.api == QLatin1String("SacrificeAll");
                    moveOptions.causePlayer = ctx.caster;
                    const effectsupport::AutomatedMoveResult move =
                        effectsupport::automatedMove(*ctx.library, ctx.players, card, p, cardOwner ? cardOwner : p,
                                                     originName, destinationName, moveOptions);
                    if (move.prohibited) {
                        continue; // "can't be sacrificed/exiled" (Assault Suit, Sigarda, Valiant): it stays
                    }
                    if (!move.refusal.isEmpty()) {
                        return move.refusal;
                    }
                    if (move.verdict.blocker) {
                        return QStringLiteral("%1 changes where cards go; resolve it by hand")
                            .arg(nameOf(move.verdict.blocker));
                    }
                    if (move.verdict.redirector) {
                        // A self-replacement (an unearthed permanent or "exile it if it would leave") sends this card
                        // to exile instead of the link's destination; the verdict says where it goes, so exile this
                        // card and keep moving the rest.
                        if (!effectsupport::selfExileRedirect(move.verdict, card, p)) {
                            return QStringLiteral("%1 changes where cards go; resolve it by hand")
                                .arg(nameOf(move.verdict.redirector));
                        }
                        cardDestination = move.verdict.zone;
                        cardX = 0;
                    }
                } else if (const Server_Card *replacer = effectsupport::blockingReplacer(
                               *ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, card, originName,
                               destinationName)) {
                    return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
                }
                if (fromBattlefield && ctx.leaving(card)) {
                    // Already leaving: the modes are performed in order (CR 608.2c; Farewell's enchantment creature
                    // matches both modes and leaves once), and an earlier move takes the card away before a later
                    // instruction looks at it (CR 400.7), so this link plans nothing for it.
                    continue;
                }
                Server_Player *owner = p;
                if (fromBattlefield) {
                    const QString reason = effectsupport::findOwner(ctx.game, card, p, owner);
                    if (!reason.isEmpty()) {
                        return reason;
                    }
                }
                if (moves.size() >= kMaxCards) {
                    ++omitted;
                    continue;
                }
                if (fromBattlefield && ctx.markLeaving) {
                    ctx.markLeaving(card, cardDestination);
                }
                if (!fromBattlefield && cardDestination == QLatin1String(ZoneNames::TABLE) && ctx.unmarkLeaving &&
                    ctx.leaving(card)) {
                    ctx.unmarkLeaving(card); // returned by this link: a new object the later links act on
                }
                moves.append(
                    {p, owner, card, card, cardDestination == destination ? QString() : cardDestination, cardX});
            }
        }
        const bool changeAll = link.api == QLatin1String("ChangeZoneAll");
        const QString rememberKey =
            changeAll ? QStringLiteral("RememberChanged") : QStringLiteral("RememberSacrificed");
        const bool remembersLki = changeAll && linkSpec.rememberLKI().trimmed() == QLatin1String("True");
        // IMPRINT-SOURCE: the Imprint path below refuses when the source permanent is not on the battlefield. It is
        // checked before any memory write, so a refused resolve leaves the remembered set as it was.
        const bool imprintOnTable = ctx.sourcePermanent && ctx.sourcePermanent->getZone() &&
                                    ctx.sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
        if (ctx.remembered && changeAll && linkSpec.imprint().trimmed() == QLatin1String("True") &&
            ctx.sourcePermanent && !imprintOnTable && !moves.isEmpty()) {
            return QStringLiteral("this imprints on a permanent the server can't follow; resolve it by hand");
        }
        if (ctx.remembered && changeAll && linkSpec.forgetOtherRemembered().trimmed() == QLatin1String("True")) {
            // ForgetOtherRemembered$: only the cards this link moves stay remembered (read before the moved ones are
            // remembered, as ChangeZone's forgetOthers does).
            ctx.remembered->cards.clear();
            ctx.remembered->amount.reset();
            ctx.remembered->pendingTokenGroups.clear();
            ctx.remembered->produced = true;
        }
        if (ctx.remembered && (linkSpec.named(rememberKey).trimmed() == QLatin1String("True") || remembersLki)) {
            // RememberChanged$ / RememberLKI$ / RememberSacrificed$: the cards this link moves (not the capped or Aura
            // ones left behind), even if none.
            for (const Move &m : moves) {
                if (!ctx.remembered->cards.contains(m.card)) {
                    ctx.remembered->cards.append(m.card);
                }
            }
            ctx.remembered->produced = true;
        } else if (ctx.remembered && changeAll && linkSpec.hasRememberChanged()) {
            // T8-512: a RememberChanged$ selector (Collision of Realms: `Card.!token`) remembers only the moved cards
            // it matches. Facts are read now, before the move runs: a token is gone once it leaves the battlefield.
            const QString remember = linkSpec.rememberChanged().trimmed();
            const rules::ValidSelector filter = rules::ValidSelector::parseWithSVars(remember, ctx.svars);
            if (!filter.isSupported()) {
                return QStringLiteral("this RememberChanged$ filter is not resolved by the server yet");
            }
            for (const Move &m : moves) {
                Server_Player *cardOwner = nullptr;
                const rules::CardFacts facts = fillCardFacts(m.holder, m.card, cardOwner);
                const rules::Match match = filter.matches(facts);
                if (match == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                        .arg(nameOf(m.card), remember);
                }
                if (match == rules::Match::Yes && !ctx.remembered->cards.contains(m.card)) {
                    ctx.remembered->cards.append(m.card);
                }
            }
            ctx.remembered->produced = true;
        }
        if (ctx.remembered && changeAll && linkSpec.forgetChanged().trimmed() == QLatin1String("True")) {
            // ForgetChanged$: the moved cards are dropped from the remembered set after they were remembered. Forge's
            // removeRemembered leaves imprinted cards alone, so a card kept by an earlier Imprint stays readable.
            for (const Move &m : moves) {
                ctx.remembered->cards.removeAll(m.card);
            }
        }
        if (ctx.remembered && changeAll && linkSpec.imprint().trimmed() == QLatin1String("True")) {
            // Imprint$: the moved cards are kept on the source for a later Defined$ Imprinted.
            QList<Server_Card *> imprinted;
            for (const Move &m : moves) {
                imprinted.append(m.card);
                if (!ctx.remembered->imprinted.contains(m.card)) {
                    ctx.remembered->imprinted.append(m.card);
                }
            }
            if (!imprinted.isEmpty()) {
                // A spell has no permanent to keep the cards on: this resolve's memory is enough (as in ChangeZone).
                if (imprintOnTable) {
                    out.effects.append(effecthandlers::makeImprintEffect(ctx.sourcePermanent, imprinted));
                }
            }
        }
        if (ctx.remembered && link.api == QLatin1String("SacrificeAll") &&
            linkSpec.imprintSacrificed().trimmed() == QLatin1String("True")) {
            // ImprintSacrificed$: the sacrificed cards stay readable as `Imprinted` (on the source permanent when it
            // is still there, else in this resolve's memory).
            QList<Server_Card *> imprinted;
            for (const Move &m : moves) {
                imprinted.append(m.card);
                if (!ctx.remembered->imprinted.contains(m.card)) {
                    ctx.remembered->imprinted.append(m.card);
                }
            }
            const bool sourceOnTable = ctx.sourcePermanent && ctx.sourcePermanent->getZone() &&
                                       ctx.sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
            if (!imprinted.isEmpty() && sourceOnTable) {
                out.effects.append(effecthandlers::makeImprintEffect(ctx.sourcePermanent, imprinted));
            }
        }
        if (bottomRandom) {
            randompick::shuffle(moves);
        } else if (orderedLibrary) {
            QList<Server_Player *> orderOwners;
            QHash<Server_Player *, QList<int>> byOwner;
            for (int i = 0; i < moves.size(); ++i) {
                if (moves[i].card->getDestroyOnZoneChange()) {
                    continue; // tokens vanish on leaving and take no slot in the library
                }
                if (!byOwner.contains(moves[i].owner)) {
                    orderOwners.append(moves[i].owner);
                }
                byOwner[moves[i].owner].append(i);
            }
            for (Server_Player *owner : orderOwners) {
                const QList<int> &indices = byOwner[owner];
                if (indices.size() < 2) {
                    continue;
                }
                if (!ctx.ask) {
                    return QStringLiteral("ChangeZoneAll needs %1 to order cards for their library")
                        .arg(owner->getPlayerName());
                }
                PromptSpec order;
                order.kind = PromptSpec::OrderCards;
                order.responderId = owner->getPlayerId();
                order.min = order.max = int(indices.size());
                order.text = QStringLiteral("Put the cards %1 your library in any order (first is %2)")
                                 .arg(libraryX == -1 ? QStringLiteral("on the bottom of") : QStringLiteral("on top of"),
                                      libraryX == -1 ? QStringLiteral("highest") : QStringLiteral("on top"));
                QHash<QString, Move> byKey;
                for (const int idx : indices) {
                    const Move &m = moves.at(idx);
                    PromptOption opt;
                    opt.key = QStringLiteral("c%1_%2").arg(m.holder->getPlayerId()).arg(m.card->getId());
                    opt.label = nameOf(m.card);
                    opt.playerId = m.holder->getPlayerId();
                    opt.zoneName = originZone;
                    opt.cardId = m.card->getId();
                    order.options.append(opt);
                    byKey.insert(opt.key, m);
                }
                QStringList keys;
                if (!ctx.ask(order, keys)) {
                    return {};
                }
                QList<Move> ordered;
                for (const QString &key : keys) {
                    if (byKey.contains(key)) {
                        ordered.append(byKey.take(key));
                    }
                }
                if (ordered.size() != indices.size()) {
                    return QStringLiteral("the chosen order doesn't list every card");
                }
                // For top of library (libraryX == 0), moving in reverse order puts the first chosen card on top.
                for (int k = 0; k < indices.size(); ++k) {
                    moves[indices[k]] = libraryX == 0 ? ordered[indices.size() - 1 - k] : ordered[k];
                }
            }
        }
        if (fromLibrary && destination != ZoneNames::DECK && ctx.remembered) {
            for (const Move &m : moves) {
                ctx.remembered->movedFromLibrary.insert(m.card);
            }
        }
        const bool isSacrifice = link.api == QLatin1String("SacrificeAll");
        // R1b: `Duration$ UntilHostLeavesPlay` into exile: the cards come back when the source leaves the battlefield.
        const bool untilHost = linkSpec.duration().trimmed() == QLatin1String("UntilHostLeavesPlay");
        Server_Card *host = ctx.sourcePermanent;
        if (untilHost) {
            if (destination != ZoneNames::EXILE || (!fromBattlefield && originZone != ZoneNames::GRAVE)) {
                return QStringLiteral("this ChangeZoneAll duration is not resolved by the server yet");
            }
            if (!effectsupport::sourceStaysOnBattlefield(ctx)) {
                return QStringLiteral("the source has left the battlefield, so nothing is exiled (it would never "
                                      "return); resolve it by hand");
            }
        }
        // AtEOT$: the end-step duty on the moved permanents (only a move onto the battlefield leaves any).
        const rules::TokenEffect::EndStep atEot = rules::TokenEffect::endStepFromName(linkSpec.atEOT());
        if (linkSpec.hasAtEOT() && atEot == rules::TokenEffect::EndStep::None) {
            const QString reason =
                QStringLiteral("this ChangeZoneAll ends with an effect the server does not run; resolve it by hand");
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        if (!counterType.isEmpty() && counterAmount > 0) {
            // The cards enter with counters: a counter line about them that the server can't apply leaves the move to
            // the players.
            QSet<const Server_Player *> asked;
            for (const Move &m : moves) {
                const Server_Player *enterer = gainControl ? ctx.caster : m.owner;
                if (asked.contains(enterer)) {
                    continue;
                }
                asked.insert(enterer);
                for (const QString &eachType : rules::splitTrimmed(counterType, QLatin1Char(','))) {
                    const effectsupport::EventGateResult gate = effectsupport::counterGate(
                        ctx.game, *ctx.library, ctx.players,
                        effectsupport::CounterPlacement::onNewPermanent(enterer, eachType, enterer, ctx.spell),
                        nameOf(ctx.spell), link.api);
                    if (!gate.allowed()) {
                        return gate.reason;
                    }
                }
            }
        }
        out.effects.append(std::make_shared<ZoneAllEffect>(
            moves, originZone, gainControl, isSacrifice, destination, omitted, auras, ctx.game, ctx.library, ctx.caster,
            ctx.sourceLabel(), tapped, libraryX, atEot, exileFaceDown, counterType, counterAmount));
        // CHANGEZONE-STATIC: after the move, the cards that reached the battlefield get the permanent animation a
        // `StaticEffect$` SVar names. The buff effect sits after the move, so one undo takes back both.
        if (!zoneSpec.staticEffect.isEmpty()) {
            QList<Server_Card *> movedCards;
            for (const Move &m : moves) {
                movedCards.append(m.card);
            }
            if (const QString reason = effecthandlers::planStaticEffectBuff(zoneSpec, ctx, movedCards, out);
                !reason.isEmpty()) {
                return reason;
            }
        }
        if (untilHost) {
            for (const Move &m : moves) {
                if (m.card != host) {
                    out.effects.append(exilelinks::makeLink(ctx.game, host, m.card));
                }
            }
        }
        if ((destination == ZoneNames::DECK && !bottomRandom && shuffle) || (fromLibrary && shuffle)) {
            // Each owner of a moved card shuffles once, as do the targeted player and a caster moving their own.
            QList<Server_Player *> shuffled;
            if (playerTargeted) {
                shuffled.append(ctx.targetPlayer);
            } else if (!definedWho.isEmpty()) {
                shuffled = scanned;
            } else if (onlyCastersCards(valid, fromBattlefield)) {
                shuffled.append(ctx.caster);
            }
            for (const Move &m : moves) {
                if (!shuffled.contains(m.owner)) {
                    shuffled.append(m.owner);
                }
            }
            for (Server_Player *who : shuffled) {
                if (!deferredShuffle) {
                    out.effects.append(effecthandlers::makeShuffleEffect(who));
                } else if (!deferredShuffle->contains(who)) {
                    deferredShuffle->append(who);
                }
            }
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        const QVariantList cards = step.data.value(QStringLiteral("cards")).toList();
        const QString zoneName = step.data.value(QStringLiteral("zone")).toString();
        const bool gainControl = step.data.value(QStringLiteral("gainControl")).toBool();
        const QString fromName = step.data.value(QStringLiteral("from"), QString(ZoneNames::GRAVE)).toString();
        Server_Player *holder = gainControl ? findLivePlayer(game, step.playerId) : nullptr;
        if (gainControl && (!holder || !holder->getZones().value(zoneName))) {
            return QStringLiteral("a player's zones are no longer available");
        }
        for (int i = 0; i + 2 < cards.size(); i += 3) {
            Server_Player *owner = findLivePlayer(game, cards[i].toInt());
            Server_Player *zonePlayer = gainControl ? holder : owner;
            Server_CardZone *zone = zonePlayer ? zonePlayer->getZones().value(zoneName) : nullptr;
            if (!owner || !zone || !owner->getZones().value(fromName) ||
                (gainControl && holder != owner && !owner->getZones().value(ZoneNames::TABLE))) {
                return QStringLiteral("a player's zones are no longer available");
            }
            const Server_Card *card =
                effectsupport::cardInZone(zone, step.cardId >= 0 ? step.cardId : cards[i + 1].toInt());
            if (!card) {
                return QStringLiteral("a card the spell moved is no longer in %1's %2")
                    .arg(zonePlayer->getPlayerName(), zoneName);
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        const QVariantList cards = step.data.value(QStringLiteral("cards")).toList();
        const QVariantList fromIds = step.data.value(QStringLiteral("fromIds")).toList();
        const QString zoneName = step.data.value(QStringLiteral("zone")).toString();
        const bool gainControl = step.data.value(QStringLiteral("gainControl")).toBool();
        const QString fromName = step.data.value(QStringLiteral("from"), QString(ZoneNames::GRAVE)).toString();
        Server_Player *holder = gainControl ? findLivePlayer(game, step.playerId) : nullptr;
        for (int i = static_cast<int>(cards.size()) - 3; i >= 0; i -= 3) {
            const int cardIndex = i / 3;
            Server_Player *owner = findLivePlayer(game, cards[i].toInt());
            Server_CardZone *fromZone = (gainControl ? holder : owner)->getZones().value(zoneName);
            Server_CardZone *home = owner->getZones().value(fromName);
            Server_Card *card =
                effectsupport::cardInZone(fromZone, step.cardId >= 0 ? step.cardId : cards[i + 1].toInt());
            if (!card) {
                continue;
            }
            if (gainControl && holder != owner) {
                Server_CardZone *ownerTable = owner->getZones().value(ZoneNames::TABLE);
                effectsupport::moveCards(ges, holder, fromZone, {card}, ownerTable, 0);
                fromZone = ownerTable;
            }
            CardToMove back;
            // A hidden zone (the library) addresses its cards by position, not id.
            back.set_card_id(fromZone->getName() == QLatin1String(ZoneNames::DECK)
                                 ? static_cast<int>(fromZone->getCards().indexOf(card))
                                 : card->getId());
            mutators::moveCard(owner, ges, fromZone, {&back}, home,
                               qMin(cards[i + 2].toInt(), static_cast<int>(home->getCards().size())), 0, false);
            int oldId = -1;
            if (cardIndex < fromIds.size()) {
                oldId = fromIds.at(cardIndex).toInt();
            } else if (cards.size() == 3 && step.data.contains(QStringLiteral("fromId"))) {
                oldId = step.data.value(QStringLiteral("fromId")).toInt();
            }
            if (oldId >= 0) {
                effectsupport::restoreMovedCardId(game, card, home, oldId);
            }
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeZoneAllHandler()
{
    return std::make_shared<ZoneAllHandler>();
}
