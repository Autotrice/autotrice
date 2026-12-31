// ChangeZone: the resolve side. The support side is libcockatrice/rules/effects/zone.cpp.
//
// One targeted card moves, from one of two origins:
//  - the battlefield, to the graveyard, exile, hand or library. This is what the resolver's built-in ChangeZone
//    did before the family existed, and it records the same undo step (ResolveUndoStep::LeaveBattlefield).
//  - a graveyard, to exile, hand, library (top or bottom) or the battlefield (ZONE-S2). Graveyards are public,
//    so nothing hidden is read. The card goes to its owner's zone (a graveyard only holds its owner's cards),
//    enters the battlefield under its owner's control, and gets the same enter-state replacements a hand move
//    gets (enters tapped). A card that needs a choice or counters to enter (Auras, planeswalkers, clones) stays
//    manual, and no enter-the-battlefield trigger is offered, as for every other resolve.
//  - the caster's own hand, untargeted, to the battlefield or the top or bottom of their library (ZONE-S4). The caster
//    picks one card among those matching ChangeType$ through a PICK_CARDS prompt that only they receive (everyone else
//    gets the prompt without options); the pick is stored as a card id and checked against the hand when the resolve
//    is planned again. Library origins are searches (library_search_handler.cpp).

#include "../../server.h"
#include "../../server_room.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_cant_actions.h"
#include "../server_cant_target.h"
#include "../server_card.h"
#include "../server_card_effects.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_effect_statics.h"
#include "../server_enter_event.h"
#include "../server_etb_counters.h"
#include "../server_exile_links.h"
#include "../server_exiled_with.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_keyword_statics.h"
#include "../server_mutators.h"
#include "../server_play_permissions.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "defined_choosers.h"
#include "exiled_with.h"
#include "library_moves.h"
#include "server_response_containers.h"

#include <QPointer>
#include <QRegularExpression>
#include <algorithm>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_attach_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/craft_spec.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/etb_counter.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/refusal_reason.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/set_constraint.h>
#include <libcockatrice/rules/set_state_spec.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/rules/zone_move_spec.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>
#include <utility>

using effecthandlers::enterCounterCount;
using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::findOwner;
using effectsupport::forgeZone;
using effectsupport::moveCards;
using effectsupport::snapshotCard;
using librarymoves::chooseAttackDefender;
using serverrules::hasType;

Q_DECLARE_METATYPE(serverrules::PlayPermission) // T8-917: an ended imprinted permission rides in its undo step

namespace
{

const QString kFamily = QStringLiteral("ChangeZone");

/// The zone (ZoneNames) a Forge zone moves cards to or from, or an empty string for zones not automated.
QString zoneNameFor(rules::ZoneMoveSpec::Zone zone)
{
    using Zone = rules::ZoneMoveSpec::Zone;
    switch (zone) {
        case Zone::Battlefield:
            return ZoneNames::TABLE;
        case Zone::Hand:
            return ZoneNames::HAND;
        case Zone::Graveyard:
            return ZoneNames::GRAVE;
        case Zone::Library:
            return ZoneNames::DECK;
        case Zone::Exile:
            return ZoneNames::EXILE;
        case Zone::Stack:
            return ZoneNames::STACK;
        case Zone::Command:
            return ZoneNames::COMMAND;
        case Zone::Sideboard:
            return ZoneNames::SIDEBOARD; // "outside the game"
        default:
            return {};
    }
}

/// OWNED-BY: fills the player ids an `OwnedBy <spec>` word can name from this resolve's context (the same players
/// `Defined$` reads). An id the resolve does not have stays -1: the property answers Unknown, never No.
void fillOwnedByIds(rules::CardFacts &facts, const EffectPlanContext &ctx)
{
    facts.ownedBy.chosen = ctx.chosenPlayer ? ctx.chosenPlayer->getPlayerId() : -1;
    facts.ownedBy.targeted = ctx.targetPlayer ? ctx.targetPlayer->getPlayerId() : -1;
    facts.ownedBy.parentTarget = ctx.parentTargetController ? ctx.parentTargetController->getPlayerId() : -1;
    if (ctx.spell && ctx.spell->isOfferedTrigger()) {
        const TriggerEventRecord &event = ctx.spell->getOfferedEvent();
        facts.ownedBy.triggered = event.player;
        facts.ownedBy.triggeredTarget = event.damagedPlayer;
        facts.ownedBy.triggeredDefender = event.defendingPlayer;
    }
}

/// W13-COUNTERS-EXPR: how many counters the move gives: the integer, or `WithCountersAmount$ X` / `Count$...` worked
/// out now. False when it can't be worked out (the move then stays manual).
bool counterAmountOf(const rules::ZoneMoveSpec &spec, const EffectPlanContext &ctx, int &amount)
{
    amount = spec.withCountersAmount;
    if (spec.withCountersAmountExpr.isEmpty()) {
        return true;
    }
    // t8-926: `Spawner>TriggeredCard$CardCounters.TYPE[/Minus.N]` inside a delayed trigger's chain: the counters the
    // card that set off the spawning trigger had (its last-known information), less N, never below 0 (Nine-Lives
    // Familiar). The delayed trigger's own event has no card, so evalAmount can't read it.
    if (ctx.spell && ctx.spell->hasSpawnerEvent() && ctx.spell->getSpawnerEvent().cardLki) {
        const QString text = spec.withCountersAmountExpr.trimmed();
        const rules::CardFace *spellFace = ctx.library ? serverrules::faceOf(*ctx.library, ctx.spell) : nullptr;
        const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
        const QString body = svars && svars->contains(text) ? svars->value(text).trimmed() : text;
        static const QRegularExpression shape(
            QStringLiteral("^Spawner>TriggeredCard\\$CardCounters\\.(\\w+)(?:/(Minus|Plus)\\.(\\d+))?$"));
        const QRegularExpressionMatch match = shape.match(body);
        if (match.hasMatch()) {
            const rules::CardFacts &lki = *ctx.spell->getSpawnerEvent().cardLki;
            if (!lki.countersKnown) {
                return false;
            }
            int value = lki.counters.value(match.captured(1), 0);
            if (!match.captured(2).isEmpty()) {
                const int delta = match.captured(3).toInt();
                value += match.captured(2) == QLatin1String("Minus") ? -delta : delta;
            }
            amount = std::max(value, 0);
            return true;
        }
    }
    if (!effectsupport::evalAmount(spec.withCountersAmountExpr, ctx, &amount)) {
        return false;
    }
    amount = std::max(amount, 0);
    return true;
}

/// MaxTotalTargetPower: the current power of @p card for the limit. False when it can't be told (no script).
bool powerForLimit(const EffectPlanContext &ctx, const Server_Card *card, int &value)
{
    if (!ctx.library) {
        return false;
    }
    const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true);
    value = facts.power;
    return facts.powerKnown;
}

/// TargetsWithSameCreatureType: the creature subtypes of @p card (CR 205.3m: only Creature / Kindred / Tribal objects
/// have them). Empty when the type line can't be read, which refuses the constraint.
QSet<QString> creatureSubtypesForLimit(const EffectPlanContext &ctx, const Server_Card *card)
{
    if (!ctx.library) {
        return {};
    }
    const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true);
    if (!facts.typesKnown) {
        return {};
    }
    QSet<QString> out;
    for (const QString &word : facts.types) {
        if (!rules::isCardTypeWord(word)) {
            out.insert(word);
        }
    }
    return out;
}

/// MaxTotalTargetCMC: the mana value of @p card for the limit (X in a cost is 0 off the stack; a double-faced card
/// off the stack counts its front face). False when it can't be told (no script).
bool manaValueForLimit(const EffectPlanContext &ctx, const Server_Card *card, int &value)
{
    return effectsupport::pickManaValue(ctx, card, value);
}

/// Why a card showing @p face can't be put onto the battlefield by the server, or an empty string.
QString faceEntersReason(const rules::CardFace *face, const QString &name, bool attaching = false)
{
    // These need a choice (a host to enchant, a clone's copy) or enter with counters the server can't place.
    // A Saga enters bare: its lore counter (or Read ahead choice) is offered after the resolve (SAGA-S3).
    // `attaching` (CHANGEZONE-ATTACHED): the host is already named, so an Aura needs no choice.
    for (const QString &type : {QStringLiteral("Aura"), QStringLiteral("Planeswalker"), QStringLiteral("Battle")}) {
        if (attaching && type == QLatin1String("Aura")) {
            continue;
        }
        if (hasType(face, type)) {
            return QStringLiteral("%1 needs a choice or counters to enter; resolve its entry by hand").arg(name);
        }
    }
    for (const QString &keyword : face->keywords) {
        // An etbCounter the server can read is applied as the card enters (ETB-COUNTERS); the rest is by hand.
        const bool etbByHand = keyword.startsWith(QLatin1String("etbCounter")) &&
                               !rules::EtbCounter::parse(keyword, face->svars).isValid();
        if (etbByHand || (!attaching && keyword.startsWith(QLatin1String("Enchant")))) {
            return QStringLiteral("%1 enters with counters or a host; resolve its entry by hand").arg(name);
        }
    }
    if (rules::checkSupport(*face).etbVetoed) {
        return QStringLiteral("%1 has a static or replacement the server can't apply; resolve its entry by hand")
            .arg(name);
    }
    return {};
}

/// Whose zone a moved card enters: the taker's battlefield when a card goes onto the battlefield under another player's
/// control (`GainControl$ True`), else the owner's zone of that name. Only the battlefield can change controllers.
Server_Player *entererOf(Server_Player *owner, Server_Player *taker, const QString &destination)
{
    return taker && destination == QLatin1String(ZoneNames::TABLE) ? taker : owner;
}

/// Q2d: puts @p amount of each type in @p counterType on @p card in @p zone (a card exiled with counters) and records
/// an undo step per type. A card keeps its counters through the undo move back unless they are taken back first, so
/// the step names the zone they were put on.
void putZoneCounters(GameEventStorage &ges,
                     Server_Player *holder,
                     Server_CardZone *zone,
                     Server_Card *card,
                     const QString &counterType,
                     int amount,
                     QList<ResolveUndoStep> &undoSteps)
{
    if (amount <= 0 || !holder || !zone || !card) {
        return;
    }
    for (const QString &eachType : counterType.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        if (!mutators::setCardCounterByType(ges, holder->getPlayerId(), zone, card, eachType.trimmed(), amount)) {
            continue;
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::CardCounter;
        step.playerId = holder->getPlayerId();
        step.cardId = card->getId();
        step.counterType = Server_Card::normalizeCounterType(eachType.trimmed());
        step.delta = amount;
        step.counterZone = zone->getName();
        undoSteps.append(step);
    }
}

/// A card leaves the battlefield for the graveyard, exile, hand or library. Undone by the resolver's own
/// LeaveBattlefield undo, which restores the card's state, its attachments and its place.
class LeaveBattlefieldEffect : public PlannedEffect
{
public:
    /// @p _counterType / @p _counterAmount (Q2d): counters the card keeps in exile ("exile it with two time
    /// counters on it").
    LeaveBattlefieldEffect(Server_Card *_card,
                           Server_Player *_battlefield,
                           Server_Player *_owner,
                           QString _destination,
                           int _x,
                           QString _counterType = QString(),
                           int _counterAmount = 0,
                           bool _faceDown = false)
        : card(_card), battlefield(_battlefield), owner(_owner), destination(std::move(_destination)), x(_x),
          counterType(std::move(_counterType)), counterAmount(_counterAmount), faceDown(_faceDown)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = battlefield->getZones().value(ZoneNames::TABLE);
        Server_CardZone *to = owner->getZones().value(destination);
        if (!table || !to || table->getCard(card->getId()) != card) {
            return;
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::LeaveBattlefield;
        undoStep.leftBattlefield.append(
            snapshotCard(card, battlefield->getPlayerId(), owner->getPlayerId(), destination, x));
        undoStep.leftBattlefield.last().damage = card->getDamage();
        // A permanent dragged under another player's control (no effect on the board) keeps it through the undo:
        // record the manual override so the restored permanent is put back under that player, not its owner.
        Server_Game *game = battlefield->getGame();
        const ControlEffect *controlWinner = nullptr;
        if (game) {
            for (const ControlEffect &entry : game->getControlEffects()) {
                if (entry.subject == card && entry.subjectZoneChanges == card->getZoneChanges() &&
                    (!controlWinner || entry.timestamp >= controlWinner->timestamp)) {
                    controlWinner = &entry;
                }
            }
        }
        if (controlWinner && controlWinner->kind == ControlEffect::Kind::ManualOverride) {
            undoStep.data.insert(QStringLiteral("restoreControl"), controlWinner->controllerId);
        }
        for (Server_Card *attached : card->getAttachedCards()) {
            if (attached->getZone() && attached->getZone()->getPlayer()) {
                undoStep.detachedAttachments.append({attached->getZone()->getPlayer()->getPlayerId(), attached->getId(),
                                                     battlefield->getPlayerId(), card->getId(),
                                                     attached->isBestowed()});
            }
        }
        if (faceDown && destination == QLatin1String(ZoneNames::EXILE)) {
            // t8-954 `ExileFaceDown$ True` on a battlefield pick: exiled face down (known to its owner alone). The
            // moves primitive is used directly, as moveCards() cannot set face_down (zone_all_handler's moveOneCard).
            const Server_AbstractPlayer::CrossOwnerMoves cross(owner);
            CardToMove move;
            move.set_card_id(card->getId());
            move.set_face_down(true);
            mutators::moveCard(owner, ges, table, {&move}, to, x, 0);
        } else {
            effectsupport::leaveBattlefield(ges, battlefield, owner, {card}, destination, x);
        }
        ResolveSnapshotCard &snap = undoStep.leftBattlefield.last();
        if (!snap.wasToken) { // for a library too: a stolen card gets a new id on the way, and undo looks for it
            snap.movedCardId = card->getId();
        }
        undoSteps.append(undoStep);
        // Q2d: counters on the exiled card.
        if (destination == QLatin1String(ZoneNames::EXILE) && to->getCard(card->getId()) == card) {
            putZoneCounters(ges, owner, to, card, counterType, counterAmount, undoSteps);
        }
    }

private:
    Server_Card *card;
    Server_Player *battlefield;
    Server_Player *owner;
    QString destination;
    int x;
    QString counterType;
    int counterAmount;
    bool faceDown;
};

/// CHANGEZONE-DURATION: after the exile, the card is linked to the host (`Duration$ UntilHostLeavesPlay`). Skipped when
/// the card did not reach exile or the host has left. Undo (a step of the resolver's undo, run before the move back)
/// drops the link.
class ExileLinkEffect : public PlannedEffect
{
public:
    /// @p _haunt makes a KW-HAUNT link instead: the exiled card haunts @p _host (it never returns when the host
    /// leaves; the link simply ends), and the `HauntedBy` selector reads it.
    ExileLinkEffect(Server_Game *_game, Server_Card *_host, Server_Card *_card, bool _haunt = false)
        : game(_game), host(_host), card(_card), haunt(_haunt)
    {
    }

    /// t8-777: the link also carries the trigger @p _player gets when the card returns (`ReturnAbility$`).
    void setReturnTrigger(const QString &svar, const QString &valid, const QString &text, int player)
    {
        returnSvar = svar;
        returnValid = valid;
        returnText = text;
        returnPlayerId = player;
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_Player *hostController = nullptr;
        for (const auto &[controller, onTable] : serverrules::permanentsInPlay(game, serverrules::Scan::Physical)) {
            if (onTable == host) {
                hostController = controller;
            }
        }
        RememberedObject exiled;
        for (const Server_Player *each : serverrules::livePlayers(game)) {
            const Server_CardZone *exile = each->getZones().value(ZoneNames::EXILE);
            if (exile && exile->getCards().contains(card)) {
                exiled = {card, card->getId(), ZoneNames::EXILE};
            }
        }
        if (!hostController || exiled.card == nullptr) {
            return; // the host left meanwhile (the card stays exiled) or the move did not happen
        }
        EffectStatic entry;
        entry.controllerId = hostController->getPlayerId();
        entry.sourcePlayerId = hostController->getPlayerId();
        entry.sourceCardId = host->getId();
        entry.sourceCard = host;
        entry.sourceSerial = host->getSerial();
        entry.sourceZoneChanges = host->getZoneChanges();
        entry.duration = serverrules::Duration::permanent();
        entry.remembered.append(exiled);
        if (haunt) {
            // KW-HAUNT: the link ends with either card. exileOnMoved drops it when the exiled card leaves exile;
            // hostZoneChanges drops it once the haunted creature leaves the battlefield, as for UntilHostLeavesPlay.
            entry.hauntLink = true;
            entry.hostZoneChanges = host->getZoneChanges();
            entry.exileOnMoved = true;
        } else {
            entry.exileLink = true;
            entry.exileOnMoved = true;
            entry.remembers = true;
        }
        if (!returnSvar.isEmpty()) {
            entry.returnSvar = returnSvar;
            entry.returnValid = returnValid;
            entry.returnText = returnText;
            entry.returnPlayerId = returnPlayerId;
            entry.returnName = host->getName();
            entry.returnProviderId = host->getProviderId();
            entry.returnFace = host->getActiveFace();
        }
        ResolveUndoStep undoStep = effecthandlers::handlerStep(kFamily, hostController->getPlayerId(), -1);
        undoStep.data.insert(QStringLiteral("exileLinkId"), game->addEffectStatic(entry));
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    Server_Card *host;
    Server_Card *card;
    bool haunt;
    QString returnSvar;
    QString returnValid;
    QString returnText;
    int returnPlayerId = -1;
};

/// R1b: links every card in @p cards (other than the host itself) to the source permanent once they are exiled.
void linkToHost(const EffectPlanContext &ctx, const QList<Server_Card *> &cards, EffectPlan &out)
{
    for (Server_Card *card : cards) {
        if (card != ctx.sourcePermanent) {
            out.effects.append(std::make_shared<ExileLinkEffect>(ctx.game, ctx.sourcePermanent, card));
        }
    }
}

/// EXILED-WITH: whether the script of @p host has a link that reads `Defined$ ExiledWith`. Only those hosts keep a
/// record.
bool readsExiledWith(const rules::CardFace *face)
{
    if (!face) {
        return false;
    }
    const auto reads = [](const rules::ScriptAbility &line) {
        // T8-815: a Manifest/Cloak whose players are named by what the source exiled (`DefinedPlayer$ Player.
        // HasCardsInExile_Card.ExiledWithSource_GE1`).
        return line.param(QStringLiteral("Defined")).trimmed() == QLatin1String("ExiledWith") ||
               line.param(QStringLiteral("DefinedPlayer")).contains(QLatin1String("ExiledWithSource")) ||
               line.param(QStringLiteral("DefinedCards")).trimmed() == QLatin1String("ExiledWith") ||
               // MANA-REFLECT-EXILED-WITH: the colours of the cards the host exiled (server_mana.cpp).
               (line.api == QLatin1String("ManaReflected") &&
                line.param(QStringLiteral("Valid")).trimmed() == QLatin1String("Defined.ExiledWith")) ||
               // A granted-ability static hands the exiled cards' abilities to its source (Dark Impostor).
               line.param(QStringLiteral("GainsAbilitiesOf")).contains(QLatin1String("ExiledWithSource")) ||
               line.param(QStringLiteral("GainsTriggerAbsOf")).contains(QLatin1String("ExiledWithSource")) ||
               (line.api == QLatin1String("Play") &&
                line.param(QStringLiteral("Valid")).contains(QLatin1String("ExiledWithSource"))) ||
               // t8-590: a ChooseCard that picks among the cards the host exiled (`Choices$ Card.ExiledWithSource`).
               (line.api == QLatin1String("ChooseCard") &&
                line.param(QStringLiteral("Choices")).contains(QLatin1String("ExiledWithSource"))) ||
               // A Clone that becomes a copy of a card the host exiled (`Choices$ Creature.ExiledWithSource`).
               (line.api == QLatin1String("Clone") &&
                line.param(QStringLiteral("Choices")).contains(QLatin1String("ExiledWithSource"))) ||
               // `Mode$ CantBeCast | ValidCard$ Card.sharesNameWith ExiledWith` (and the `Remembered.ExiledWithSource`
               // / `ValidExile Card.ExiledWithSource` spellings): the static reads the cards the host exiled.
               (line.api == QLatin1String("CantBeCast") &&
                (line.param(QStringLiteral("ValidCard")).contains(QLatin1String("sharesNameWith ExiledWith")) ||
                 line.param(QStringLiteral("ValidCard"))
                     .contains(QLatin1String("sharesNameWith Remembered.ExiledWithSource")) ||
                 line.param(QStringLiteral("ValidCard"))
                     .contains(QLatin1String("sharesNameWith ValidExile Card.ExiledWithSource")))) ||
               // A copy of the cards a selector names in exile (`ValidExile Card.ExiledWithSource`).
               (line.api == QLatin1String("CopyPermanent") &&
                line.param(QStringLiteral("Defined")).contains(QLatin1String("ExiledWithSource"))) ||
               // t8-764: a cost that puts the host's exiled cards into their graveyards (`ExiledMoveToGrave<1/Card.
               // ExiledWithSource/...>`).
               (line.param(QStringLiteral("Cost")).contains(QLatin1String("ExiledMoveToGrave<")) &&
                line.param(QStringLiteral("Cost")).contains(QLatin1String("ExiledWithSource"))) ||
               ((line.api == QLatin1String("ChangeZoneAll") || line.api == QLatin1String("ChangeZone")) &&
                line.param(QStringLiteral("ChangeType")).contains(QLatin1String("ExiledWithSource")));
    };
    return std::any_of(face->abilities.cbegin(), face->abilities.cend(), reads) ||
           std::any_of(face->statics.cbegin(), face->statics.cend(), reads) ||
           std::any_of(face->svars.cbegin(), face->svars.cend(), [&](const QString &line) {
               // A cost static's amount (`Count$TypesSharedWith ValidExile Card.ExiledWithSource`).
               return line.contains(QLatin1String("TypesSharedWith ValidExile Card.ExiledWithSource")) ||
                      // An amount counted over them (`Count$ValidExile Card.ExiledWithSource$CardPower`, Bishop of
                      // Binding).
                      (line.trimmed().startsWith(QLatin1String("Count$ValidExile ")) &&
                       line.contains(QLatin1String("ExiledWithSource"))) ||
                      reads(rules::ScriptAbility::parse(line));
           });
}

QList<Server_Card *> cardsInExile(Server_Game *game)
{
    QList<Server_Card *> cards;
    for (Server_Player *each : serverrules::livePlayers(game)) {
        if (const Server_CardZone *exile = each->getZones().value(ZoneNames::EXILE)) {
            cards.append(exile->getCards());
        }
    }
    return cards;
}

/// EXILED-WITH: runs before a link's moves to exile, noting what is already there (and the tokens on the battlefields,
/// so a token that ceases in exile instead of arriving there is still known).
class ExileSnapshotEffect : public PlannedEffect
{
public:
    ExileSnapshotEffect(Server_Game *_game,
                        std::shared_ptr<QList<Server_Card *>> _before,
                        std::shared_ptr<QList<QPointer<Server_Card>>> _tokensBefore = nullptr)
        : game(_game), before(std::move(_before)), tokensBefore(std::move(_tokensBefore))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &) override
    {
        *before = cardsInExile(game);
        if (!tokensBefore) {
            return;
        }
        tokensBefore->clear();
        for (const auto &[controller, card] : serverrules::permanentsInPlay(game, serverrules::Scan::Physical)) {
            if (card->getDestroyOnZoneChange()) {
                tokensBefore->append(card);
            }
        }
    }

private:
    Server_Game *game;
    std::shared_ptr<QList<Server_Card *>> before;
    std::shared_ptr<QList<QPointer<Server_Card>>> tokensBefore;
};

/// EXILED-WITH: runs after them: every card that arrived in exile is recorded as exiled with @p host. A token that was
/// exiled ceases to exist instead of arriving (CR 111.7); it gets a known-empty record (no remembered card) so a
/// leaves trigger asking for what was exiled with the host resolves as returning nothing. Undo drops the records the
/// same way as an exile link's.
class ExiledWithRecordEffect : public PlannedEffect
{
public:
    ExiledWithRecordEffect(Server_Game *_game,
                           Server_Card *_host,
                           int _hostZoneChanges,
                           QString _exiledByCard,
                           Server_Player *_controller,
                           std::shared_ptr<QList<Server_Card *>> _before,
                           std::shared_ptr<QList<QPointer<Server_Card>>> _tokensBefore = nullptr)
        : game(_game), host(_host), hostZoneChanges(_hostZoneChanges), exiledByCard(std::move(_exiledByCard)),
          controller(_controller), before(std::move(_before)), tokensBefore(std::move(_tokensBefore))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        const auto record = [&](Server_Card *card) {
            ResolveUndoStep undoStep = effecthandlers::handlerStep(kFamily, controller->getPlayerId(), -1);
            undoStep.data.insert(
                QStringLiteral("exileLinkId"),
                effecthandlers::addExiledWithRecord(game, host, hostZoneChanges, exiledByCard, controller, card));
            undoSteps.append(undoStep);
        };
        for (Server_Card *card : cardsInExile(game)) {
            if (card == host || before->contains(card)) {
                continue;
            }
            record(card);
        }
        if (!tokensBefore) {
            return;
        }
        for (const QPointer<Server_Card> &token : *tokensBefore) {
            if (token && token->getZone()) {
                continue; // still on the battlefield: this move did not exile it
            }
            record(nullptr); // a token exiled from the battlefield ceased to exist (CR 111.7)
        }
    }

private:
    Server_Game *game;
    Server_Card *host;
    int hostZoneChanges;
    QString exiledByCard;
    Server_Player *controller;
    std::shared_ptr<QList<Server_Card *>> before;
    std::shared_ptr<QList<QPointer<Server_Card>>> tokensBefore;
};

/// CHANGEZONE-STATIC: after the moves, the cards that reached the battlefield get the permanent animation a
/// `StaticEffect$` SVar stands for. It is stored like an Animate (permanent buff, kept until the permanent leaves), so
/// undo is the Animate handler's.
class StaticEffectBuff : public PlannedEffect
{
public:
    /// @p _moved, when set, holds the cards a LeaveRememberedEffect of this plan really moved: only those get the
    /// buff (a remembered card that was already on the battlefield is skipped by the move and must not get it).
    StaticEffectBuff(Server_Game *_game,
                     QList<Server_Card *> _cards,
                     EndOfTurnBuff _buff,
                     std::shared_ptr<QSet<const Server_Card *>> _moved = nullptr)
        : game(_game), cards(std::move(_cards)), buff(std::move(_buff)), moved(std::move(_moved))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        QList<EndOfTurnBuff> buffs;
        for (Server_Card *card : cards) {
            const Server_CardZone *zone = card->getZone();
            if (!zone || zone->getName() != QLatin1String(ZoneNames::TABLE) || !zone->getPlayer() ||
                (moved && !moved->contains(card))) {
                continue; // the move did not happen, or the card left again
            }
            EndOfTurnBuff one = buff;
            one.targetPlayerId = zone->getPlayer()->getPlayerId();
            one.targetCardId = card->getId();
            buffs.append(one);
        }
        if (buffs.isEmpty()) {
            return;
        }
        effecthandlers::addBuffsWithUndo(game, buffs, QStringLiteral("Animate"), undoSteps);
    }

private:
    Server_Game *game;
    QList<Server_Card *> cards;
    EndOfTurnBuff buff;
    std::shared_ptr<QSet<const Server_Card *>> moved;
};

/// ENTER-COUNTERS: why a permanent entering the battlefield with @p type counters is left to the player: a counter
/// replacement that may be about them and that the server can't apply is on the board. Empty when the counters may be
/// put.
QString enterCountersRefusal(const EffectPlanContext &ctx, const QString &destination, const QString &type, int amount)
{
    if (amount <= 0 || destination != QLatin1String(ZoneNames::TABLE) || !ctx.library) {
        return {};
    }
    for (const QString &eachType : type.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        if (const Server_Card *replacer = effectsupport::counterBlocker(
                *ctx.library, ctx.players,
                effectsupport::CounterPlacement::onNewPermanent(nullptr, eachType.trimmed(), nullptr, ctx.spell))) {
            return QStringLiteral("%1 changes how counters are put; resolve it by hand").arg(nameOf(replacer));
        }
    }
    return {};
}

/// A card leaves a graveyard. Undo records the destination and the card's slot in the graveyard, and is refused
/// once the card has left the destination again.
class LeaveGraveyardEffect : public PlannedEffect
{
public:
    /// @p _taker, when set and not the owner, is who gets the card on the battlefield (`GainControl$ True`).
    /// @p _counterType / @p _counterAmount (CHANGEZONE-V2): counters the card enters the battlefield with.
    /// @p _faceDown (FACEDOWN): the card enters face down (CR 708.2a); @p _hasFaceDownPT, when set, gives it a custom
    /// P/T instead of the usual 2/2 (`FaceDownPower$`/`FaceDownToughness$`).
    /// @p _enterFace, when set, is the back face the card enters with (`Transformed$ True`).
    /// @p _attachPlayer, when set, is the player the card enters attached to (`AttachedToPlayer$`).
    LeaveGraveyardEffect(Server_Game *_game,
                         Server_Card *_card,
                         Server_Player *_owner,
                         QString _destination,
                         int _x,
                         Server_Player *_taker = nullptr,
                         QString _counterType = QString(),
                         int _counterAmount = 0,
                         bool _tapped = false,
                         bool _faceDown = false,
                         bool _hasFaceDownPT = false,
                         int _faceDownPower = 0,
                         int _faceDownToughness = 0,
                         QString _enterFace = QString(),
                         Server_Card *_attachHost = nullptr,
                         Server_Player *_hostController = nullptr,
                         Server_Player *_attachPlayer = nullptr)
        : game(_game), card(_card), owner(_owner), destination(std::move(_destination)), x(_x), taker(_taker),
          counterType(std::move(_counterType)), counterAmount(_counterAmount), tapped(_tapped), faceDown(_faceDown),
          hasFaceDownPT(_hasFaceDownPT), faceDownPower(_faceDownPower), faceDownToughness(_faceDownToughness),
          enterFace(std::move(_enterFace)), attachHost(_attachHost), hostController(_hostController),
          attachPlayer(_attachPlayer)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *grave = owner->getZones().value(ZoneNames::GRAVE);
        Server_Player *enterer = entererOf(owner, taker, destination);
        Server_CardZone *to = enterer->getZones().value(destination);
        if (!grave || !to || grave->getCard(card->getId()) != card) {
            return;
        }
        const int slot = int(grave->getCards().indexOf(card));
        const QString name = card->getName();
        const int fromId = card->getId(); // an earlier step of this resolve may have recorded it
        const int fromZoneChanges = card->getZoneChanges();
        if (faceDown) {
            // FACEDOWN: bypass moveCards() (effect_support.h), which has no way to set face_down; mirrors
            // manifest_handler.cpp's direct mutators::moveCard call for the same reason.
            CardToMove move;
            move.set_card_id(card->getId());
            move.set_face_down(true);
            const bool toTable = destination == QLatin1String(ZoneNames::TABLE);
            mutators::moveCard(owner, ges, grave, {&move}, to, x, toTable ? kAutoTableRow : 0);
            if (toTable && hasFaceDownPT) {
                // The player's own number: recomputePtStatics (server_pt_statics.cpp) leaves a ptOverride card
                // alone, so it does not reset this to Forge's hardcoded face-down 2/2.
                const QString ptString =
                    QString::number(faceDownPower) + QLatin1Char('/') + QString::number(faceDownToughness);
                enterer->setCardAttrHelper(ges, enterer->getPlayerId(), to->getName(), card->getId(), AttrPT, ptString);
                card->setBasePT(ptString);
                card->setPtOverride(true);
            }
        } else {
            // Whoever receives the card moves it: only a card a player moves onto their own battlefield is noted as
            // entered, which its enters triggers and replacements need.
            moveCards(ges, enterer, grave, {card}, to, x, enterFace);
        }
        if (counterAmount > 0 && !counterType.isEmpty() && destination == QLatin1String(ZoneNames::TABLE)) {
            // CHANGEZONE-V2: "return it with a +1/+1 counter on it". The counters are state of this battlefield
            // visit, so undo needs no step of its own: moving the card back to the graveyard clears them.
            // W13-COUNTERS-MULTI: a comma list puts the amount of each named type.
            for (const QString &eachType : counterType.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                effecthandlers::addCounters(ges, enterer, to, card, eachType.trimmed(),
                                            enterCounterCount(game, card, enterer, eachType.trimmed(), counterAmount));
            }
        } else if (destination == QLatin1String(ZoneNames::EXILE)) {
            // Q2d: a card exiled with counters keeps them in exile.
            putZoneCounters(ges, enterer, to, card, counterType, counterAmount, undoSteps);
        }
        if (destination == QLatin1String(ZoneNames::TABLE)) {
            if (tapped && !card->getTapped()) {
                // CHANGEZONE-V4 `Tapped$ True`. State of this battlefield visit: undo moves the card back, which clears
                // it.
                mutators::setCardTapped(enterer, ges, card->getId(), true, false);
            }
        }
        ResolveUndoStep undoStep = effecthandlers::handlerStep(kFamily, owner->getPlayerId(), card->getId());
        undoStep.data.insert(QStringLiteral("fromId"), fromId);
        undoStep.data.insert(QStringLiteral("fromZoneChanges"), fromZoneChanges);
        undoStep.data.insert(QStringLiteral("zone"), destination);
        undoStep.data.insert(QStringLiteral("slot"), slot);
        undoStep.data.insert(QStringLiteral("name"), name);
        undoStep.data.insert(QStringLiteral("bottom"), x == -1);
        if (destination == QLatin1String(ZoneNames::DECK) && x >= 1) {
            // T6: the card was put N cards down from the top; undo takes it from that index.
            undoStep.data.insert(QStringLiteral("libraryIndex"), x);
        }
        if (enterer != owner) {
            undoStep.data.insert(QStringLiteral("holder"), enterer->getPlayerId());
        }
        undoSteps.append(undoStep);

        // CHANGEZONE-ATTACHED `AttachedTo$`: attach the card that just entered to its host. The attachment is state of
        // this battlefield visit, so undo needs no step of its own: moving the card back to the graveyard detaches it.
        if (attachHost && destination == QLatin1String(ZoneNames::TABLE)) {
            effecthandlers::attachEnteredCard(ges, enterer, owner, card, attachHost, hostController);
        }
        if (attachPlayer && destination == QLatin1String(ZoneNames::TABLE)) {
            // CHANGEZONE-HOST `AttachedToPlayer$`: the returned Aura enchants the player the link named.
            card->setEnchantedPlayerId(attachPlayer->getPlayerId());
            Event_AttachCard attached;
            attached.set_start_zone(ZoneNames::TABLE);
            attached.set_card_id(card->getId());
            attached.set_target_player_id(attachPlayer->getPlayerId());
            ges.enqueueGameEvent(attached, owner->getPlayerId());
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::AURA_ATTACHED);
            notice.set_card_id(card->getId());
            notice.set_card_name(nameOf(card).toStdString());
            notice.set_reason(attachPlayer->getPlayerName().toStdString());
            ges.enqueueGameEvent(notice, owner->getPlayerId());
        }

        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::GRAVEYARD_CARD_MOVED);
        notice.set_card_id(card->getId());
        notice.set_card_name(nameOf(card).toStdString());
        notice.set_zone_name(destination.toStdString());
        notice.set_reason(owner->getPlayerName().toStdString());
        ges.enqueueGameEvent(notice, owner->getPlayerId());
    }

private:
    Server_Game *game;
    Server_Card *card;
    Server_Player *owner;
    QString destination;
    int x;
    Server_Player *taker;
    QString counterType;
    int counterAmount;
    bool tapped;
    bool faceDown;
    bool hasFaceDownPT;
    int faceDownPower;
    int faceDownToughness;
    QString enterFace;
    Server_Card *attachHost;       ///< `AttachedTo$`: the permanent the card enters attached to, or null
    Server_Player *hostController; ///< whose battlefield attachHost is on
    Server_Player *attachPlayer;   ///< `AttachedToPlayer$`: the player the card enters attached to, or null
};

/// `ForetoldCost$ True`: the foretell cost of @p card, its mana cost reduced by {2} (only generic mana is reduced,
/// CR 118.7a), written as mana text; `0` for a {1} or {2} card because an empty string means no cost was given.
/// Empty when the effect gives no cost or the card's mana cost can't be read.
QString foretoldCostText(const EffectPlanContext &ctx, const Server_Card *card, const rules::ZoneMoveSpec &spec)
{
    if (!spec.foretold || !spec.foretoldCost || !ctx.library) {
        return {};
    }
    const serverrules::FaceChoice choice = serverrules::chooseFace(*ctx.library, card);
    if (!choice) {
        return {};
    }
    rules::ManaCost mana = rules::ManaCost::parse(choice.script->faces[choice.face].manaCost);
    if (mana.noCost || !mana.valid || mana.shards.isEmpty()) {
        return {};
    }
    int left = 2;
    for (rules::ManaShard &shard : mana.shards) {
        if (shard.kind != rules::ManaShard::Generic || left <= 0) {
            continue;
        }
        const int take = qMin(shard.generic, left);
        shard.generic -= take;
        shard.text = QString::number(shard.generic);
        left -= take;
    }
    QStringList parts;
    for (const rules::ManaShard &shard : mana.shards) {
        if (shard.kind != rules::ManaShard::Generic || shard.generic != 0) {
            parts << shard.text;
        }
    }
    return parts.isEmpty() ? QStringLiteral("0") : parts.join(QLatin1Char(' '));
}

/// A card leaves the caster's hand for the battlefield or the library. Undo records the destination and the card's
/// slot in the hand, and is refused once the card has left the destination again.
class LeaveHandEffect : public PlannedEffect
{
public:
    LeaveHandEffect(Server_Game *_game,
                    Server_Card *_card,
                    Server_Player *_owner,
                    QString _destination,
                    int _x,
                    bool _tapped,
                    QString _counterType = QString(),
                    int _counterAmount = 0,
                    int _depth = 0,
                    QString _origin = QString(ZoneNames::HAND),
                    bool _faceDown = false,
                    Server_Player *_taker = nullptr,
                    Server_Player *_mayLook = nullptr,
                    bool _foretold = false,
                    QString _foretoldCost = QString(),
                    bool _hasFaceDownPT = false,
                    int _faceDownPower = 0,
                    int _faceDownToughness = 0)
        : game(_game), card(_card), owner(_owner), destination(std::move(_destination)), x(_x), tapped(_tapped),
          counterType(std::move(_counterType)), counterAmount(_counterAmount), depth(_depth),
          origin(std::move(_origin)), faceDown(_faceDown), taker(_taker), mayLook(_mayLook), foretold(_foretold),
          foretoldCost(std::move(_foretoldCost)), hasFaceDownPT(_hasFaceDownPT), faceDownPower(_faceDownPower),
          faceDownToughness(_faceDownToughness)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *hand = owner->getZones().value(origin); // the hand, or the command zone for commander ninjutsu
        // Q2d `GainControl$ True`: the card leaves another player's hand onto the caster's battlefield.
        Server_Player *enterer = entererOf(owner, taker, destination);
        Server_CardZone *to = enterer->getZones().value(destination);
        if (!hand || !to || hand->getCard(card->getId()) != card) {
            return; // the hand changed since the pick; nothing is moved
        }
        const int slot = int(hand->getCards().indexOf(card));
        const QString name = card->getName();
        const int fromId = card->getId(); // an earlier Draw step of this resolve may have recorded it
        const int fromZoneChanges = card->getZoneChanges();
        const bool wasCommander = card->isCommander();
        if (faceDown) {
            // Q2c: exiled face down (the card gets a new id; the undo step names both).
            CardToMove move;
            move.set_card_id(card->getId());
            move.set_face_down(true);
            const bool toTable = destination == QLatin1String(ZoneNames::TABLE);
            mutators::moveCard(enterer, ges, hand, {&move}, to, x, toTable ? kAutoTableRow : 0);
            if (toTable && hasFaceDownPT) {
                // The same override LeaveGraveyardEffect gives: recomputePtStatics leaves a ptOverride card alone.
                const QString ptString =
                    QString::number(faceDownPower) + QLatin1Char('/') + QString::number(faceDownToughness);
                enterer->setCardAttrHelper(ges, enterer->getPlayerId(), to->getName(), card->getId(), AttrPT, ptString);
                card->setBasePT(ptString);
                card->setPtOverride(true);
            }
        } else {
            moveCards(ges, enterer, hand, {card}, to, x);
        }
        // Entering a command zone designates the card as a commander (tax and damage counters included); this
        // resolve made it one, so undo takes the designation back after moving the card out again.
        const bool becameCommander = !wasCommander && card->isCommander() && enterer->ownsCommander(card);
        if (foretold) {
            // `Foretold$ True` (CR 702.143): castable from exile on a later turn; a move out of exile clears it.
            card->setForetoldEpoch(game->getTurnEpoch());
            card->setForetoldGrantedCost(foretoldCost);
        }
        if (mayLook) {
            // Z6 `WithMayLook$ True`: the chooser may look at the face-down exiled cards (Scroll Rack). The
            // permission lives on the card and ends when it moves again (server_card.cpp).
            card->addMayLookFaceDown(mayLook->getPlayerId());
        }
        if (counterAmount > 0 && !counterType.isEmpty() && destination == QLatin1String(ZoneNames::TABLE)) {
            // ZONE-COUNTERS: the card lands with counters (a suspend-like move). They are state of this battlefield
            // visit, so undo needs no step of its own: moving the card back to the hand clears them with the rest of
            // its state. W13-COUNTERS-MULTI: a comma list puts the amount of each named type.
            for (const QString &eachType : counterType.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                effecthandlers::addCounters(ges, enterer, to, card, eachType.trimmed(),
                                            enterCounterCount(game, card, enterer, eachType.trimmed(), counterAmount));
            }
        } else if (destination == QLatin1String(ZoneNames::EXILE)) {
            // Q2d: a card exiled with counters keeps them in exile.
            putZoneCounters(ges, enterer, to, card, counterType, counterAmount, undoSteps);
        }
        if (destination == QLatin1String(ZoneNames::TABLE)) {
            if (tapped && !card->getTapped()) {
                mutators::setCardTapped(enterer, ges, card->getId(), true, false);
            }
        }
        ResolveUndoStep undoStep = effecthandlers::handlerStep(kFamily, owner->getPlayerId(), card->getId());
        undoStep.data.insert(QStringLiteral("origin"), origin);
        undoStep.data.insert(QStringLiteral("fromId"), fromId);
        undoStep.data.insert(QStringLiteral("fromZoneChanges"), fromZoneChanges);
        undoStep.data.insert(QStringLiteral("zone"), destination);
        undoStep.data.insert(QStringLiteral("slot"), slot);
        undoStep.data.insert(QStringLiteral("name"), name);
        undoStep.data.insert(QStringLiteral("bottom"), x == -1);
        undoStep.data.insert(QStringLiteral("depth"), depth);
        if (enterer != owner) {
            undoStep.data.insert(QStringLiteral("holder"), enterer->getPlayerId());
        }
        undoSteps.append(undoStep);
        if (becameCommander) {
            ResolveUndoStep commanderStep =
                effecthandlers::handlerStep(QStringLiteral("AlterAttribute"), enterer->getPlayerId(), card->getId());
            commanderStep.data.insert(QStringLiteral("attribute"), QStringLiteral("Commander"));
            undoSteps.append(commanderStep);
        }
    }

private:
    Server_Game *game;
    Server_Card *card;
    Server_Player *owner;
    QString destination;
    int x;
    bool tapped;
    QString counterType;
    int counterAmount;
    int depth; ///< library moves: how many cards of the same move end up beyond this one
    QString origin;
    bool faceDown;          ///< Q2c `ExileFaceDown$ True`: the card goes to exile face down
    Server_Player *taker;   ///< Q2d `GainControl$ True`: who receives the card on the battlefield
    bool foretold;          ///< `Foretold$ True`: the exiled card becomes foretold
    QString foretoldCost;   ///< `ForetoldCost$ True`: the foretell cost it is given (empty: the printed one)
    Server_Player *mayLook; ///< Z6 `WithMayLook$ True`: who may look at the face-down exiled card
    bool hasFaceDownPT;     ///< T8-466 `FaceDownPower$`/`FaceDownToughness$`: a custom P/T for a face-down entry
    int faceDownPower;
    int faceDownToughness;
};

/// KW-NINJUTSU (`Attacking$ True`): the card that just entered the battlefield joins the combat attacking the defender
/// of the attacker returned to pay for the ability (rule 508.4, 702.49c). Nothing happens when the defender is unknown
/// (the combat was reset or the server restarted): the card stays an ordinary permanent and the players fix the board.
class EnterAttackingEffect : public PlannedEffect
{
public:
    EnterAttackingEffect(Server_Game *_game, Server_Card *_card, Server_Player *_owner, int _payerId, int _tokenId)
        : game(_game), card(_card), owner(_owner), payerId(_payerId), tokenId(_tokenId)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> & /*undoSteps*/) override
    {
        const auto pending = game->getCombat().getNinjutsuDefenders().value({payerId, tokenId}, {-1, -1});
        game->getCombat().clearNinjutsuDefender(payerId, tokenId);
        if (pending.first < 0 || !card->getZone() || card->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
            return;
        }
        combat::enterAttacking(game, ges, owner, card, pending.first, pending.second);
    }

private:
    Server_Game *game;
    Server_Card *card;
    Server_Player *owner;
    int payerId;
    int tokenId;
};

/// param:ChangeZone.Attacking (non-KW-NINJUTSU): the card that just entered the battlefield joins the combat
/// attacking the defending player chosen at plan time (chooseAttackDefender). Unlike EnterAttackingEffect, there is
/// no returned attacker to read a defender from: a hand/graveyard pick, a Remembered$ or an ExiledWith$ move reuses
/// fixed_tokens_handler's TOKEN-ATTACKING pattern instead (the only opponent, or asked when there is more than one).
class EnterAttackingDefenderEffect : public PlannedEffect
{
public:
    EnterAttackingDefenderEffect(Server_Game *_game,
                                 Server_Card *_card,
                                 Server_Player *_owner,
                                 int _defenderPlayerId,
                                 int _defenderCardId = -1)
        : game(_game), card(_card), owner(_owner), defenderPlayerId(_defenderPlayerId), defenderCardId(_defenderCardId)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> & /*undoSteps*/) override
    {
        if (!card->getZone() || card->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
            return;
        }
        combat::enterAttacking(game, ges, owner, card, defenderPlayerId, defenderCardId);
    }

private:
    Server_Game *game;
    Server_Card *card;
    Server_Player *owner;
    int defenderPlayerId;
    int defenderCardId;
};

/// CollectEvidence cost (`MinTotalCMC$` on a graveyard exile pick): the cards were exiled as collecting evidence
/// (CR 701.59), which `Mode$ CollectEvidence` triggers hear.
class CollectEvidenceEffect : public PlannedEffect
{
public:
    CollectEvidenceEffect(Server_Game *_game, int _playerId) : game(_game), playerId(_playerId)
    {
    }

    void execute(GameEventStorage & /*ges*/, QList<ResolveUndoStep> & /*undoSteps*/) override
    {
        game->notePlayerEvent(rules::TriggerSpec::Event::CollectEvidence, playerId);
    }

private:
    Server_Game *game;
    int playerId;
};

/// param:ChangeZone.Blocking (`Blocking$ TriggeredAttacker`): the creature that just entered the battlefield blocks
/// the attacker of the event that triggered this ability (Aetherplasm). The combat edit is the Block effect's: one
/// undo unit puts the combat back, and the block triggers are offered after it.
class EnterBlockingAttackerEffect : public PlannedEffect
{
public:
    EnterBlockingAttackerEffect(Server_Game *_game,
                                Server_Card *_card,
                                Server_Player *_owner,
                                int _attackerPlayerId,
                                int _attackerCardId)
        : game(_game), card(_card), owner(_owner), attackerPlayerId(_attackerPlayerId), attackerCardId(_attackerCardId)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (!card->getZone() || card->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
            return; // the card did not stay on the battlefield
        }
        CombatState &state = game->getCombat();
        const CombatAttack *attack = state.findAttack(attackerPlayerId, attackerCardId);
        if (!attack) {
            return; // it left combat since the plan: nothing to block
        }
        const auto snapshot = std::make_shared<CombatState>(state);
        // "Becomes blocked" is reported for every member of a band the blocker is added to.
        QList<combat::BlockChange> changes;
        if (!state.setBlocker(attackerPlayerId, attackerCardId, owner->getPlayerId(), card->getId(), true, &changes)) {
            return;
        }
        combat::sendChanged(game, ges);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.combatBefore = snapshot;
        undoSteps.append(undoStep);
        const rules::CardScriptLibrary *library =
            game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
        if (library && !changes.isEmpty()) {
            combat::offerBlockTriggers(game, *library, ges, changes);
        }
    }

private:
    Server_Game *game;
    Server_Card *card;
    Server_Player *owner;
    int attackerPlayerId;
    int attackerCardId;
};

/// `Attacking$ DefendingPlayer & Valid Planeswalker.ControlledBy DefendingPlayer` (Zara, Renegade Recruiter): the
/// creature enters attacking the trigger's defending player or a planeswalker they control (rule 508.4).
bool attackingDefenderOrPlaneswalker(const rules::ScriptAbility &link)
{
    return link.param(QStringLiteral("Attacking")).trimmed() == rules::attackingDefenderOrPlaneswalkerForm();
}

/// Who the creature this link puts onto the battlefield attacks for `Attacking$ DefendingPlayer & Valid
/// Planeswalker.ControlledBy DefendingPlayer`: the defending player of the trigger being resolved, or one of their
/// planeswalkers; the creature's controller (@p chooser) picks when the defender controls any. @p pending is set when
/// the question is unanswered (return an empty string at once, like chooseAttackDefender).
QString chooseDefenderOrPlaneswalker(const EffectPlanContext &ctx,
                                     Server_Player *chooser,
                                     int &defenderPlayerId,
                                     int &defenderCardId,
                                     bool &pending)
{
    defenderPlayerId = -1;
    defenderCardId = -1;
    pending = false;
    if (!ctx.game->getCombat().isActive()) {
        return QStringLiteral("this creature doesn't enter the battlefield during combat; resolve its attack by hand");
    }
    const int defender = ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedEvent().defendingPlayer : -1;
    Server_Player *defending = nullptr;
    for (Server_Player *p : ctx.players) {
        if (p->getPlayerId() == defender) {
            defending = p;
        }
    }
    if (!defending || !chooser || chooser->getPlayerId() != ctx.game->getActivePlayer()) {
        return QStringLiteral("can't tell which player the trigger defended; resolve the attack by hand");
    }
    QList<Server_Card *> walkers;
    // PHASING: a phased-out planeswalker is not on the battlefield, so it is not offered (CR 702.26b).
    for (Server_Card *card : serverrules::permanentsOf(defending)) {
        if (!ctx.library) {
            return QStringLiteral("can't read the defender's permanents; resolve the attack by hand");
        }
        const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true, false, false, nullptr, false);
        if (!facts.typesKnown) {
            return QStringLiteral("can't tell which permanents are planeswalkers; resolve the attack by hand");
        }
        if (facts.types.contains(QStringLiteral("Planeswalker"))) {
            walkers.append(card);
        }
    }
    defenderPlayerId = defender;
    if (walkers.isEmpty()) {
        return {};
    }
    PromptSpec spec;
    spec.kind = PromptSpec::PickMode;
    spec.text = QStringLiteral("Choose what this creature attacks");
    if (chooser != ctx.caster) {
        spec.responderId = chooser->getPlayerId();
    }
    spec.min = 1;
    spec.max = 1;
    PromptOption player;
    player.key = QStringLiteral("p%1").arg(defender);
    player.label = QString::fromStdString(defending->getUserInfo()->name());
    spec.options.append(player);
    for (Server_Card *walker : walkers) {
        PromptOption option;
        option.key = QStringLiteral("c%1").arg(walker->getId());
        option.label = nameOf(walker);
        spec.options.append(option);
    }
    QStringList keys;
    if (!ctx.ask(spec, keys)) {
        pending = true;
        return {};
    }
    if (!keys.isEmpty() && keys.first().startsWith(QLatin1Char('c'))) {
        defenderCardId = keys.first().mid(1).toInt();
    }
    return {};
}

/// param:ChangeZone.Attacking: @p link is a plain targeted or Defined$ Self return from a graveyard to the
/// battlefield, the only such moves that read `Attacking$ True`. A parameter that remembers the card or changes how it
/// enters stays manual: the same list as returnAttackingReasons in rules/effects/zone.cpp. `GainControl$` rides along:
/// the card enters under the taker's control and that taker is the attacking player.
bool plainReturnAttacks(const rules::ScriptAbility &link,
                        const rules::ZoneMoveSpec &spec,
                        bool targeted,
                        const QString &origin,
                        const QString &destination)
{
    if (origin != QLatin1String(ZoneNames::GRAVE) || destination != QLatin1String(ZoneNames::TABLE) ||
        (!targeted && spec.defined != QLatin1String("Self"))) {
        return false;
    }
    // Q6b: remembering the card (`RememberChanged$`, Olivia, Crimson Bride) and counters put on as it enters
    // (Phoenix Chick) are planned before the attack, so they ride along.
    for (const char *key : {"RememberTargets", "RememberLKI", "ForgetOtherRemembered", "Imprint", "DefinedPlayer",
                            "TargetsWithDefinedController", "StaticEffect", "FaceDown", "Transformed", "AttachedTo"}) {
        if (link.has(QLatin1String(key))) {
            return false;
        }
    }
    return true;
}

/// A remembered card (Defined$ Remembered, ExiledWith, Imprinted or ChosenCard) leaves a graveyard or exile. The card
/// is found by object, not by id: when the move was planned it may still have been in another zone (just milled or
/// exiled by an earlier link of the same resolve), and a card keeps its object across zone changes. Undo is the
/// graveyard family's: it records the zone the card came from.
class LeaveRememberedEffect : public PlannedEffect
{
public:
    /// @p _anyOrigin (`Origin$ All`): the card is looked for in the owner's exile and graveyard, whichever holds it
    /// when the move runs. @p _taker, when set and not the owner, is who gets the card on the battlefield
    /// (`GainControl$ True`).
    /// @p _counterType / @p _counterAmount (W13-COUNTERS): counters the card enters the battlefield with.
    LeaveRememberedEffect(Server_Game *_game,
                          Server_Card *_card,
                          Server_Player *_owner,
                          QString _origin,
                          QString _destination,
                          int _x,
                          bool _tapped,
                          QString _enterFace = QString(),
                          bool _anyOrigin = false,
                          Server_Player *_taker = nullptr,
                          QString _counterType = QString(),
                          int _counterAmount = 0,
                          Server_Card *_attachHost = nullptr,
                          Server_Player *_hostController = nullptr,
                          Server_Player *_attachPlayer = nullptr,
                          bool _revealOutside = false)
        : game(_game), card(_card), owner(_owner), origin(std::move(_origin)), destination(std::move(_destination)),
          x(_x), tapped(_tapped), enterFace(std::move(_enterFace)), anyOrigin(_anyOrigin), taker(_taker),
          counterType(std::move(_counterType)), counterAmount(_counterAmount), attachHost(_attachHost),
          hostController(_hostController), attachPlayer(_attachPlayer), revealOutside(_revealOutside)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (anyOrigin) {
            origin.clear();
            for (const char *name : {ZoneNames::EXILE, ZoneNames::GRAVE}) {
                const Server_CardZone *zone = owner->getZones().value(name);
                if (zone && zone->getCards().contains(card)) {
                    origin = name;
                    break;
                }
            }
        }
        Server_Player *enterer = entererOf(owner, taker, destination);
        Server_CardZone *from = owner->getZones().value(origin);
        Server_CardZone *to = enterer->getZones().value(destination);
        if (origin.isEmpty() || !from || !to || !from->getCards().contains(card)) {
            return; // the card isn't where the earlier link was to leave it; nothing is moved
        }
        // "Enters under the control of an opponent of your choice" can't be honoured by this move: planPreMove refuses
        // it first, and this is the last stop for a plan that reached here without it. The card stays where it is.
        if (destination == QLatin1String(ZoneNames::TABLE) &&
            EnterBatch::refuseUnhonourableHandEntry(game, enterer, card, ges)) {
            return;
        }
        const int slot = int(from->getCards().indexOf(card));
        const QString name = card->getName();
        // A card that lay face down in exile goes back face down on undo, shown to the players who could look at it.
        const bool wasFaceDown = card->getFaceDown();
        QVariantList lookers;
        for (const Server_AbstractPlayer *each : game->getPlayers()) {
            if (wasFaceDown && card->mayLookFaceDown(each->getPlayerId())) {
                lookers.append(each->getPlayerId());
            }
        }
        const int fromId =
            card->getId(); // the id it had in the zone it leaves; an earlier step of this resolve recorded that one
        const int fromZoneChanges = card->getZoneChanges();
        // The receiver makes the move, so the card is noted as entered (see LeaveGraveyardEffect).
        // CR 701.20: a card taken from outside the game (the sideboard) is revealed before it moves only when the
        // effect says to reveal it (`Reveal$ True`); a plain pick (Death Wish) stays secret.
        if (revealOutside && origin == QLatin1String(ZoneNames::SIDEBOARD)) {
            owner->revealCards(from, {card}, {fromId}, false, -1, false, ges);
        }
        // A hidden source zone (a library) addresses its cards by position, not by id.
        CardToMove move;
        move.set_card_id(from->getType() == ServerInfo_Zone::HiddenZone ? slot : card->getId());
        if (!enterFace.isEmpty()) {
            move.set_active_face(enterFace.toStdString());
        }
        const bool toTable = to->getName() == QLatin1String(ZoneNames::TABLE);
        mutators::moveCard(enterer, ges, from, {&move}, to, x, toTable ? kAutoTableRow : 0);
        if (movedLog) {
            movedLog->insert(card);
        }
        if (counterAmount > 0 && !counterType.isEmpty() && destination == QLatin1String(ZoneNames::TABLE)) {
            // W13-COUNTERS: "return it with a counter on it". State of this battlefield visit, so undo needs no step
            // of its own: moving the card back clears them.
            // W13-COUNTERS-MULTI: a comma list puts the amount of each named type.
            for (const QString &eachType : counterType.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                effecthandlers::addCounters(ges, enterer, to, card, eachType.trimmed(),
                                            enterCounterCount(game, card, enterer, eachType.trimmed(), counterAmount));
            }
        } else if (destination == QLatin1String(ZoneNames::EXILE)) {
            // Q2d: a card exiled with counters keeps them in exile.
            putZoneCounters(ges, enterer, to, card, counterType, counterAmount, undoSteps);
        }
        if (destination == QLatin1String(ZoneNames::TABLE)) {
            if (tapped && !card->getTapped()) {
                mutators::setCardTapped(enterer, ges, card->getId(), true, false);
            }
            // CHANGEZONE-HOST: the returned card enters attached to the host the link named. The attachment is
            // state of this battlefield visit, so undo needs no step of its own: moving the card back detaches it.
            if (attachHost) {
                effecthandlers::attachEnteredCard(ges, enterer, owner, card, attachHost, hostController);
            }
            if (attachPlayer) {
                card->setEnchantedPlayerId(attachPlayer->getPlayerId());
                Event_AttachCard attached;
                attached.set_start_zone(ZoneNames::TABLE);
                attached.set_card_id(card->getId());
                attached.set_target_player_id(attachPlayer->getPlayerId());
                ges.enqueueGameEvent(attached, owner->getPlayerId());
                Event_GameLogNotice notice;
                notice.set_notice_type(Event_GameLogNotice::AURA_ATTACHED);
                notice.set_card_id(card->getId());
                notice.set_card_name(nameOf(card).toStdString());
                notice.set_reason(attachPlayer->getPlayerName().toStdString());
                ges.enqueueGameEvent(notice, owner->getPlayerId());
            }
        }
        ResolveUndoStep undoStep = effecthandlers::handlerStep(kFamily, owner->getPlayerId(), card->getId());
        if (enterer != owner) {
            undoStep.data.insert(QStringLiteral("holder"), enterer->getPlayerId());
        }
        undoStep.data.insert(QStringLiteral("origin"), origin);
        undoStep.data.insert(QStringLiteral("fromId"), fromId);
        undoStep.data.insert(QStringLiteral("fromZoneChanges"), fromZoneChanges);
        undoStep.data.insert(QStringLiteral("zone"), destination);
        undoStep.data.insert(QStringLiteral("slot"), slot);
        undoStep.data.insert(QStringLiteral("name"), name);
        if (wasFaceDown) {
            undoStep.data.insert(QStringLiteral("faceDown"), true);
            undoStep.data.insert(QStringLiteral("lookers"), lookers);
        }
        undoStep.data.insert(QStringLiteral("bottom"), x == -1);
        if (destination == QLatin1String(ZoneNames::DECK) && x >= 1) {
            // T6: the card was put N cards down from the top; undo takes it from that index.
            undoStep.data.insert(QStringLiteral("libraryIndex"), x);
        }
        undoSteps.append(undoStep);
    }

    /// CHANGEZONE-STATIC: notes the card in @p log once it has really moved (StaticEffectBuff reads it).
    void setMovedLog(std::shared_ptr<QSet<const Server_Card *>> log)
    {
        movedLog = std::move(log);
    }

private:
    std::shared_ptr<QSet<const Server_Card *>> movedLog;
    Server_Game *game;
    Server_Card *card;
    Server_Player *owner;
    QString origin;
    QString destination;
    int x;
    bool tapped;
    QString enterFace;
    bool anyOrigin;
    Server_Player *taker;
    QString counterType;
    int counterAmount;
    Server_Card *attachHost;       ///< `AttachedTo$`: the permanent the card enters attached to, or null
    Server_Player *hostController; ///< whose battlefield attachHost is on
    Server_Player *attachPlayer;   ///< `AttachedToPlayer$`: the player the card enters attached to, or null
    bool revealOutside;            ///< `Reveal$ True`: a card taken from outside the game is revealed first
};

/// I-009: the zones (ZoneNames) a targeted link picks its target in when it names the stack (`TgtZone$ Stack`, or
/// `Origin$ Battlefield,Stack`), or an empty list for every other link.
QStringList stackLinkZones(const rules::ScriptAbility &link)
{
    const QString written = link.has(QStringLiteral("TgtZone")) ? link.param(QStringLiteral("TgtZone"))
                                                                : link.param(QStringLiteral("Origin"));
    QStringList zones;
    bool sawStack = false;
    for (const QString &part : written.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString name = part.trimmed();
        if (name == QLatin1String("Stack")) {
            sawStack = true;
            zones.append(ZoneNames::STACK);
        } else if (name == QLatin1String("Battlefield")) {
            zones.append(ZoneNames::TABLE);
        } else if (name == QLatin1String("Graveyard")) {
            zones.append(ZoneNames::GRAVE);
        }
    }
    return sawStack ? zones : QStringList();
}

/// I-009: the alternatives of a `ValidTgts$` list that apply to a stack object. When the link also names the
/// battlefield (@p mixed) and some alternative says `inZoneStack`, only those do (the others are for permanents);
/// otherwise every alternative applies. A spell is not a permanent, so `Permanent.nonLand` never picks it.
QString stackAlternatives(const QString &valid, bool mixed)
{
    QStringList stackOnly;
    for (const QString &alternative : valid.split(QLatin1Char(','))) {
        if (alternative.contains(QLatin1String("inZoneStack"))) {
            stackOnly.append(alternative.trimmed());
        }
    }
    return mixed && !stackOnly.isEmpty() ? stackOnly.join(QLatin1Char(',')) : valid;
}

/// I-009: whether @p card on a stack is a spell this resolve may move: not an activated-ability or trigger token,
/// and not the spell that is resolving.
bool stackTargetOk(const EffectPlanContext &ctx, const Server_Card *card, const Server_Card *resolving)
{
    Q_UNUSED(ctx);
    return card != resolving && !card->isOfferedTrigger() && !card->isOfferedAbility();
}

/// A spell cast with an option that exiles it when it leaves the stack (Flashback, Harmonize, Jump-start, Aftermath,
/// Beam me up) is exiled instead of going anywhere else (CR 702.34a). Its owner may still send it to the command zone
/// instead (CR 903.9), so a command zone move is kept. The decision is read from the cast option stored on the spell
/// (and a Play's ReplaceGraveyard$ Exile mark), never from the card's keywords. Returns the destination to use.
QString stackLeaveDestination(const EffectPlanContext &ctx, const Server_Card *card, const QString &destination)
{
    Q_UNUSED(ctx);
    if (!card || card->getFaceDown() || destination == QLatin1String(ZoneNames::EXILE) ||
        destination == QLatin1String(ZoneNames::COMMAND) ||
        card->getCastFromZone() != QLatin1String(ZoneNames::GRAVE)) {
        return destination;
    }
    return card->getCastOptionExilesOnLeave() || card->getExileInsteadOfGrave() ? QString(ZoneNames::EXILE)
                                                                                : destination;
}

/// I-009: a spell leaves the stack without resolving and without being countered (so "can't be countered" does not
/// apply). Records the same undo step a counterspell does (CounterSpell), which puts it back in its stack slot with
/// its full state; a token (a copy) is rebuilt.
class LeaveStackEffect : public PlannedEffect
{
public:
    /// @p _counterType / @p _counterAmount (Q2d): counters the card is exiled with (a suspend-like exile).
    LeaveStackEffect(Server_Game *_game,
                     Server_Card *_card,
                     Server_Player *_holder,
                     QString _destination,
                     int _x,
                     QString _counterType = QString(),
                     int _counterAmount = 0)
        : game(_game), card(_card), holder(_holder), destination(std::move(_destination)), x(_x),
          counterType(std::move(_counterType)), counterAmount(_counterAmount)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *stack = holder->getZones().value(ZoneNames::STACK);
        Server_CardZone *to = holder->getZones().value(destination);
        if (!stack || !to || stack->getCard(card->getId()) != card) {
            return; // the spell left the stack before this link: nothing to move
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::CounterSpell;
        undoStep.playerId = holder->getPlayerId();
        undoStep.countered = snapshotCard(card, holder->getPlayerId(), holder->getPlayerId(), destination, x);
        undoStep.counteredStackIndex = qMax(0, int(stack->getCards().indexOf(card)));
        undoStep.counteredGlobalIndex = game->globalStackIndexOf(holder->getPlayerId(), card->getId());
        // The move deletes the arrows at this spell's targets; undo draws them again.
        snapshotArrowsOf(game, card, undoStep.counteredArrows);
        const QString name = nameOf(card);
        if (card->getFaceDown()) {
            // A face-down spell moves without revealing its face: a public destination (exile) keeps it face down.
            CardToMove move;
            move.set_card_id(card->getId());
            move.set_face_down(true);
            const bool toTable = destination == QLatin1String(ZoneNames::TABLE);
            mutators::moveCard(holder, ges, stack, {&move}, to, x, toTable ? kAutoTableRow : 0);
        } else {
            moveCards(ges, holder, stack, {card}, to, x);
        }
        // A token or a card put into the library gets a new id; so does a face-down card moved between zones.
        const int movedId = card->getId();
        if (!undoStep.countered.wasToken && destination != QLatin1String(ZoneNames::DECK)) {
            undoStep.countered.movedCardId = movedId;
        }
        // Q2d: counters on the exiled card. The counterspell undo restores the stack snapshot, which has none of
        // them, so they need no step of their own.
        if (counterAmount > 0 && !counterType.isEmpty() && destination == QLatin1String(ZoneNames::EXILE) &&
            to->getCard(movedId) == card) {
            for (const QString &eachType : counterType.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                (void)mutators::setCardCounterByType(ges, holder->getPlayerId(), to, card, eachType.trimmed(),
                                                     counterAmount);
            }
        }
        undoSteps.append(undoStep);

        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::SPELL_LEFT_STACK);
        notice.set_card_id(movedId);
        notice.set_card_name(name.toStdString());
        notice.set_zone_name(destination.toStdString());
        notice.set_reason(holder->getPlayerName().toStdString());
        ges.enqueueGameEvent(notice, holder->getPlayerId());
    }

private:
    Server_Game *game;
    Server_Card *card;
    Server_Player *holder;
    QString destination;
    int x;
    QString counterType;
    int counterAmount;
};

class CommitZoneEnterEffect : public PlannedEffect
{
public:
    CommitZoneEnterEffect(Server_Game *_game,
                          const rules::CardScriptLibrary *_library,
                          QList<Server_Card *> _expectedCards,
                          QList<Server_Player *> _controllers,
                          QList<EnterPlan> _plans,
                          rules::TokenEffect::EndStep _atEot = rules::TokenEffect::EndStep::None,
                          bool _leaveExile = false,
                          QString _source = QString())
        : game(_game), library(_library), expectedCards(std::move(_expectedCards)),
          controllers(std::move(_controllers)), plans(std::move(_plans)), atEot(_atEot), leaveExile(_leaveExile),
          dutySource(std::move(_source))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (!game || !library || expectedCards.isEmpty()) {
            return;
        }
        EnterBatch::commitPreMove(game, *library, expectedCards, controllers, plans, ges, undoSteps);
        armEnteredPermanents(undoSteps);
    }

private:
    /// CHANGEZONE-ATEOT / CHANGEZONE-LEAVE: after the cards entered, the end-step duty of `AtEOT$` and the
    /// "exile it if it leaves" state of `LeaveBattlefield$ Exile`. Undo takes both back (EotBuff and Animate undo).
    void armEnteredPermanents(QList<ResolveUndoStep> &undoSteps)
    {
        QList<EndOfTurnBuff> buffs;
        for (Server_Card *card : expectedCards) {
            Server_CardZone *zone = card ? card->getZone() : nullptr;
            auto *controller = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
            if (!controller || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
                continue; // the move did not happen, or the card left again
            }
            if (atEot != rules::TokenEffect::EndStep::None) {
                bool already = false;
                for (const EndStepDuty &have : game->getEndStepDuties()) {
                    already = already || (have.playerId == controller->getPlayerId() && have.cardId == card->getId());
                }
                if (!already) {
                    EndStepDuty duty;
                    duty.playerId = controller->getPlayerId();
                    duty.cardId = card->getId();
                    duty.setCard(card);
                    duty.action = static_cast<int>(atEot);
                    duty.source = dutySource;
                    game->addEndStepDuty(duty);
                    ResolveUndoStep undo;
                    undo.kind = ResolveUndoStep::EotBuff;
                    undo.playerId = controller->getPlayerId();
                    undo.cardId = card->getId();
                    undo.data.insert(QStringLiteral("endStepDuty"), true);
                    undoSteps.append(undo);
                }
            }
            if (leaveExile) {
                EndOfTurnBuff buff;
                buff.targetPlayerId = controller->getPlayerId();
                buff.targetCardId = card->getId();
                buff.exileIfLeaves = true;
                buff.duration = serverrules::Duration::permanent();
                buff.sourceName = dutySource;
                buffs.append(buff);
            }
        }
        if (buffs.isEmpty()) {
            return;
        }
        effecthandlers::addBuffsWithUndo(game, buffs, QStringLiteral("Animate"), undoSteps);
    }

    Server_Game *game;
    const rules::CardScriptLibrary *library;
    QList<Server_Card *> expectedCards;
    QList<Server_Player *> controllers;
    QList<EnterPlan> plans;
    rules::TokenEffect::EndStep atEot;
    bool leaveExile;
    QString dutySource;
};

/// B3 `AttachedTo$` on a hand pick: attaches the card that just entered to its host. The attachment is state of this
/// battlefield visit, so undo needs no step of its own: moving the card back to the hand detaches it.
class AttachEnteredEffect : public PlannedEffect
{
public:
    AttachEnteredEffect(Server_Card *_card, Server_Player *_enterer, Server_Card *_host, Server_Player *_hostController)
        : card(_card), enterer(_enterer), host(_host), hostController(_hostController)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> & /*undoSteps*/) override
    {
        effecthandlers::attachEnteredCard(ges, enterer, enterer, card, host, hostController);
    }

private:
    Server_Card *card;
    Server_Player *enterer;
    Server_Card *host;
    Server_Player *hostController;
};

/// Emits CARD_PARTIALLY_RESOLVED after @p card is moved onto the battlefield when its entry still requires manual
/// steps.
class ManualEnterNoticeEffect : public PlannedEffect
{
public:
    ManualEnterNoticeEffect(Server_Card *_card, Server_Player *_player, QString _reason)
        : card(_card), player(_player), reason(std::move(_reason))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> & /*undoSteps*/) override
    {
        if (!card || !player || reason.isEmpty() || !card->getZone() ||
            card->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
            return;
        }
        effecthandlers::emitManualEnterNotice(ges, player->getPlayerId(), card, reason);
    }

private:
    Server_Card *card;
    Server_Player *player;
    QString reason;
};

const char *const kSourceGone = "its source is no longer the permanent it was, so that card is not moved";
const char *const kSourcePhasedOut =
    "its source has phased out, so it is treated as though it doesn't exist and nothing is done to it";

/// Tells the players that an ability's "put CARDNAME ..." step did nothing, because its source has left the
/// battlefield or phased out. The rest of the ability resolved; nothing is left to do by hand.
class SourceGoneNoticeEffect : public PlannedEffect
{
public:
    SourceGoneNoticeEffect(Server_Player *_caster, QString _name, const char *_reason = kSourceGone)
        : caster(_caster), name(std::move(_name)), reason(_reason)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> & /*undoSteps*/) override
    {
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
        notice.set_card_name(name.toStdString());
        notice.set_value(1);
        notice.set_reason(reason);
        ges.enqueueGameEvent(notice, caster->getPlayerId());
    }

private:
    Server_Player *caster;
    QString name;
    const char *reason;
};

/// Tells the caster when a ChangeZone target outside the named player's zone was skipped (CR 608.2b), naming the
/// skipped card so a misdrawn arrow is visible instead of the spell silently doing less.
class DroppedTargetNoticeEffect : public PlannedEffect
{
public:
    DroppedTargetNoticeEffect(Server_Game *_game, Server_Player *_caster, QString _name, QString _reason)
        : game(_game), caster(_caster), name(std::move(_name)), reason(std::move(_reason))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> & /*undoSteps*/) override
    {
        if (!caster || reason.isEmpty()) {
            return;
        }
        gaplog::noteResolveGap(game, QStringLiteral("partial:step-skipped"), name, {}, QStringLiteral("ChangeZone"),
                               reason, QStringLiteral("resolve"));
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
        notice.set_card_name(name.toStdString());
        notice.set_reason(reason.toStdString());
        ges.enqueueGameEvent(notice, caster->getPlayerId());
    }

private:
    Server_Game *game;
    Server_Player *caster;
    QString name;
    QString reason;
};

PreMoveEnterItem makePreMoveEnterItem(Server_Card *card,
                                      Server_Player *controller,
                                      const QString &initialFace,
                                      bool faceDown,
                                      bool tapped,
                                      const QString &counterType,
                                      int counterAmount)
{
    PreMoveEnterItem item;
    item.card = card;
    item.controller = controller;
    item.initialFace = initialFace;
    item.displayName = card ? card->getName() : QString();
    item.token = false;
    item.faceDown = faceDown;
    item.effectTapped = tapped;
    if (counterAmount > 0 && !counterType.isEmpty()) {
        for (const QString &eachType : counterType.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            item.effectCounters[eachType.trimmed()] += counterAmount;
        }
    }
    return item;
}

/// CHANGEZONE-V8: `ShuffleNonMandatory$ True`: the owner of the library chooses whether it is shuffled after the
/// move. Returns a refusal reason (empty while all is well); @p shuffle is the answer and @p pending says the
/// question is still open.
QString askOptionalShuffle(const EffectPlanContext &ctx, Server_Player *owner, bool &shuffle, bool &pending)
{
    pending = false;
    shuffle = false;
    if (!owner || owner->getConceded()) {
        return {};
    }
    PromptSpec prompt;
    prompt.kind = PromptSpec::PickMode;
    prompt.responderId = owner->getPlayerId();
    prompt.min = 1;
    prompt.max = 1;
    prompt.text = QStringLiteral("Shuffle your library?");
    PromptOption yes;
    yes.key = QStringLiteral("shuffle");
    yes.label = QStringLiteral("Shuffle your library");
    PromptOption no;
    no.key = QStringLiteral("keep");
    no.label = QStringLiteral("Don't shuffle");
    prompt.options = {yes, no};
    QStringList keys;
    if (!ctx.ask(prompt, keys)) {
        pending = true;
        return {};
    }
    if (keys.size() != 1 || (keys.first() != yes.key && keys.first() != no.key)) {
        return QStringLiteral("pick shuffle or don't shuffle");
    }
    shuffle = keys.first() == yes.key;
    return {};
}

QString planPreMoveBatch(const EffectPlanContext &ctx,
                         const QList<PreMoveEnterItem> &enterItems,
                         EffectPlan &out,
                         bool &pending,
                         rules::TokenEffect::EndStep atEot = rules::TokenEffect::EndStep::None,
                         bool leaveExile = false)
{
    pending = false;
    if (enterItems.isEmpty() || !ctx.game) {
        return {};
    }
    if (!ctx.library || !ctx.ask) {
        // Nothing here can plan the enter, so a card that must enter under a chosen player's control can't be moved.
        for (const PreMoveEnterItem &item : enterItems) {
            if (ctx.library && EnterBatch::entersUnderChosenControl(*ctx.library, item.card)) {
                return QStringLiteral(
                           "%1 enters under an opponent's control of its caster's choice; resolve it by hand")
                    .arg(item.displayName);
            }
        }
        return {};
    }
    QSet<const Server_Card *> excludedFromBoard;
    if (ctx.isLeaving) {
        for (Server_Player *p : ctx.players) {
            Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
            for (Server_Card *c : table ? table->getCards() : QList<Server_Card *>()) {
                if (ctx.isLeaving(c)) {
                    excludedFromBoard.insert(c);
                }
            }
        }
    }
    QList<EnterPlan> enterPlans;
    QString staleError;
    QSet<int> usedEffectCopies;
    if (!EnterBatch::planPreMove(ctx.game, *ctx.library, enterItems, ctx.ask, enterPlans, excludedFromBoard,
                                 &staleError, ctx.plannedEffectCopyIds, &usedEffectCopies)) {
        pending = staleError.isEmpty();
        return staleError;
    }
    if (ctx.plannedEffectCopyIds) {
        ctx.plannedEffectCopyIds->unite(usedEffectCopies);
    }
    for (int i = 0; ctx.remembered && i < enterItems.size(); ++i) {
        if (const Server_Card *card = enterItems.at(i).card) {
            ctx.remembered->enteringManaCosts.insert(
                card, EnterBatch::plannedManaCost(ctx.game, *ctx.library, enterItems.at(i), enterPlans.at(i)));
        }
    }
    QList<Server_Card *> expectedCards;
    QList<Server_Player *> controllers;
    expectedCards.reserve(enterItems.size());
    controllers.reserve(enterItems.size());
    for (const PreMoveEnterItem &item : enterItems) {
        expectedCards.append(item.card);
        controllers.append(item.controller);
    }
    out.effects.append(std::make_shared<CommitZoneEnterEffect>(ctx.game, ctx.library, std::move(expectedCards),
                                                               std::move(controllers), std::move(enterPlans), atEot,
                                                               leaveExile, ctx.sourceLabel()));
    return {};
}

/// T8-917: `ChangeZone | Defined$ Imprinted | Origin$ Command | Destination$ Exile`. The Effects a host imprinted
/// (`ImprintOnHost$ True`) are the stored permissions it made; exiling them ends those permissions. The undo step
/// carries the whole book as it was, so undo puts back exactly what this took.
class EndImprintedPermissionsEffect : public PlannedEffect
{
public:
    EndImprintedPermissionsEffect(Server_Game *_game, Server_Card *_host) : game(_game), host(_host)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        const QList<serverrules::PlayPermission> before = game->getPlayBook().snapshot();
        QList<serverrules::PlayPermission> kept = before;
        kept.removeIf([this](const serverrules::PlayPermission &g) {
            return g.imprintHost == host && g.imprintHostChanges == host->getZoneChanges();
        });
        if (kept.size() == before.size()) {
            return; // nothing imprinted: nothing ended, nothing to undo
        }
        game->getPlayBook().restore(kept);
        QVariantList saved;
        for (const serverrules::PlayPermission &g : before) {
            saved.append(QVariant::fromValue(g));
        }
        ResolveUndoStep step = effecthandlers::handlerStep(
            kFamily, host->getZone() ? host->getZone()->getPlayer()->getPlayerId() : -1, host->getId());
        step.data.insert(QStringLiteral("imprintedPermissions"), saved);
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    Server_Card *host;
};

class ZoneHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ChangeZone"), QStringLiteral("Craft")};
    }

    /// The zones a target is offered in when the link names no origin this handler reads (a hand or library move, say);
    /// a link that names its origin answers through targetZonesFor instead.
    QStringList targetZones() const override
    {
        return {ZoneNames::TABLE, ZoneNames::GRAVE};
    }

    QStringList targetZonesFor(const rules::ScriptAbility &link) const override
    {
        const QStringList zones = linkTargetZones(link);
        return zones.isEmpty() ? targetZones() : zones;
    }

    bool multipleTargets() const override
    {
        return true;
    }

    bool legalTargets(const rules::ScriptAbility &link,
                      const EffectPlanContext &ctx,
                      const Server_Card *spell,
                      Response_ValidTargets &out) const override
    {
        const QStringList stackZones = stackLinkZones(link);
        const QStringList scannedZones = linkTargetZones(link);
        const QString valid = link.param(QStringLiteral("ValidTgts")).trimmed();
        const bool allowX = ctx.svars && ctx.svars->contains(QStringLiteral("X")) &&
                            rules::CountExpr::parseAmount(QStringLiteral("X"), *ctx.svars).isSupported();
        const rules::TargetSpec spec = rules::TargetSpec::parse(valid, allowX);
        if (scannedZones.isEmpty() || !spec.isSupported() || !spec.hasCards) {
            return false; // the generic query reports why
        }
        std::optional<int> xValue;
        if (spec.cards.usesX()) {
            int xVal = 0;
            gaplog::QuietProbe probe; // a probe: an unreadable X just leaves the selector open
            if (effectsupport::evalAmount(QStringLiteral("X"), ctx, &xVal)) {
                xValue = xVal;
            }
        }
        const rules::TargetSpec stackSpec =
            stackZones.isEmpty()
                ? spec
                : rules::TargetSpec::parse(stackAlternatives(valid, stackZones.contains(ZoneNames::TABLE)), allowX);
        out.set_status(Response_ValidTargets::OK);
        QStringList seenZones;
        for (const QString &zoneName : scannedZones) {
            if (!seenZones.contains(zoneName)) {
                seenZones.append(zoneName);
                out.add_target_zones(zoneName.toStdString());
            }
        }
        for (const QString &zoneName : scannedZones) {
            for (Server_Player *player : ctx.players) {
                Server_CardZone *zone = player->getZones().value(zoneName);
                for (const Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
                    if (card == spell || !serverrules::exists(card)) {
                        continue;
                    }
                    if (zoneName == QLatin1String(ZoneNames::STACK) && !stackTargetOk(ctx, card, spell)) {
                        continue; // an ability, or the resolving spell itself
                    }
                    rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, player == ctx.caster, false);
                    if (zoneName != QLatin1String(ZoneNames::TABLE)) {
                        facts.offBattlefield = true; // `Permanent` must not match an instant or sorcery
                        facts.ownerKnown = true;     // a graveyard is its owner's
                        facts.ownerId = player->getPlayerId();
                        facts.youOwn = player == ctx.caster;
                    }
                    fillOwnedByIds(facts, ctx);
                    // `RememberedPlayerCtrl` and the cast-time `IsCorrupted` read what the spell remembered.
                    effectsupport::applyTargetPlayerRefFacts(facts, player->getGame(), ctx.players, ctx.caster, spell,
                                                             player);
                    facts.xValue = xValue;
                    const rules::Match m =
                        (zoneName == QLatin1String(ZoneNames::STACK) ? stackSpec : spec).cards.matches(facts);
                    if (m == rules::Match::No) {
                        continue;
                    }
                    // CANT-TARGET: a `Mode$ CantTarget` static names this card.
                    if (zoneName != QLatin1String(ZoneNames::STACK) &&
                        !serverrules::cantTargetCardRefusal(player->getGame(), *ctx.library, ctx.caster, spell, card)
                             .isEmpty()) {
                        continue;
                    }
                    bool legal = m == rules::Match::Yes;
                    bool blocked = false;
                    if (zoneName == QLatin1String(ZoneNames::TABLE)) {
                        // Shroud, Hexproof (and Hexproof from a quality), printed or granted; protection is unknown.
                        QString ignored;
                        const Server_Player *controller = player;
                        switch (targetKeywordVerdict(*ctx.library, card, controller, ctx.caster, spell, ignored)) {
                            case TargetKeywordVerdict::Blocked:
                                blocked = true;
                                break;
                            case TargetKeywordVerdict::Unknown:
                                legal = false; // can't tell: listed as unknown
                                break;
                            case TargetKeywordVerdict::Allowed:
                                break;
                        }
                    }
                    if (blocked) {
                        continue;
                    }
                    Response_ValidTargets::CardRef *ref = legal ? out.add_legal_cards() : out.add_unknown_cards();
                    ref->set_player_id(player->getPlayerId());
                    ref->set_card_id(card->getId());
                    if (zoneName != QLatin1String(ZoneNames::TABLE)) {
                        ref->set_zone(zoneName.toStdString());
                    }
                }
            }
        }
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (ctx.remembered && ctx.remembered->pendingConjure) {
            return planDraftedMove(link, ctx);
        }
        if (link.param(QStringLiteral("Origin")).trimmed() == QLatin1String("Command") &&
            link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Imprinted") &&
            link.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Exile")) {
            // A host that is gone (a token copy that ceased to exist) holds no earlier permission to end.
            if (ctx.sourcePermanent) {
                out.effects.append(std::make_shared<EndImprintedPermissionsEffect>(ctx.game, ctx.sourcePermanent));
            }
            return {};
        }
        if (link.param(QStringLiteral("Unimprint")).trimmed() != QLatin1String("True")) {
            return effecthandlers::planRecordingExile(link, ctx, out, [&] { return planMove(link, ctx, out); });
        }
        // `Unimprint$ True`: what was imprinted before this move is dropped from the source and this resolve's
        // memory; cards this very move imprints (Duplicant's `Imprint$`) stay. One plan, so one undo unit. A move
        // that did not happen (declined `Optional$`, a question still pending) forgets nothing.
        const QList<Server_Card *> before = ctx.remembered ? ctx.remembered->imprinted : QList<Server_Card *>{};
        QList<Server_Card *> old = before;
        Server_Card *holder = ctx.sourcePermanent;
        const bool holds =
            holder && holder->getZone() && holder->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
        if (holds) {
            for (Server_Card *each : holder->getImprintedCards()) {
                if (!old.contains(each)) {
                    old.append(each);
                }
            }
        }
        // Measured around planMove itself: planRecordingExile may append its own exile-record effects even when the
        // move declines or pauses, and those must not count as the move happening.
        qsizetype moveStart = 0;
        qsizetype moveEnd = 0;
        const QString reason = effecthandlers::planRecordingExile(link, ctx, out, [&] {
            moveStart = out.effects.size();
            const QString moveReason = planMove(link, ctx, out);
            moveEnd = out.effects.size();
            return moveReason;
        });
        if (!reason.isEmpty()) {
            return reason;
        }
        if (moveEnd == moveStart) {
            return {};
        }
        const auto effectsBefore = moveStart;
        if (holds && !old.isEmpty()) {
            // Ahead of the move's own effects, so a card the move imprints again is not removed after it is added.
            out.effects.insert(effectsBefore, effecthandlers::makeImprintEffect(holder, old, false,
                                                                                effecthandlers::RememberMode::Remove));
        }
        if (ctx.remembered) {
            // Only the cards this move imprinted: whatever planMove forgot or kept of the old ones is dropped.
            QList<Server_Card *> fresh;
            for (Server_Card *each : ctx.remembered->imprinted) {
                if (!before.contains(each)) {
                    fresh.append(each);
                }
            }
            ctx.remembered->imprinted = fresh;
        }
        return {};
    }

    /// DRAFT-REMEMBER: `Origin$ Hand | Destination$ Battlefield (or Exile) | Defined$ Remembered` right after a
    /// `RememberDrafted$ True` Draft: the drafted card does not exist yet, so the Draft conjures it where this move
    /// sends it (tapped for `Tapped$ True` on the battlefield). One undo step, the Draft's.
    static QString planDraftedMove(const rules::ScriptAbility &link, const EffectPlanContext &ctx)
    {
        const QString manual = QStringLiteral("this move of a drafted card is not resolved by the server yet");
        const QString destination = link.param(QStringLiteral("Destination")).trimmed();
        const bool tapped = link.param(QStringLiteral("Tapped")).trimmed() == QLatin1String("True");
        if (ctx.targeted || link.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Remembered") ||
            link.param(QStringLiteral("Origin")).trimmed() != QLatin1String("Hand") ||
            (destination != QLatin1String("Battlefield") && destination != QLatin1String("Exile")) ||
            (tapped && destination != QLatin1String("Battlefield"))) {
            return manual;
        }
        PlannedEffect *drafted = ctx.remembered->pendingConjure;
        ctx.remembered->pendingConjure = nullptr;
        ctx.remembered->conjured = drafted;
        const QString zoneName =
            destination == QLatin1String("Battlefield") ? QString(ZoneNames::TABLE) : QString(ZoneNames::EXILE);
        if (!drafted->foldConjureMove(zoneName, tapped)) {
            return manual;
        }
        return {};
    }

    /// B4: the resolving spell moves itself off the stack to its owner's hand, the exile, or the top or bottom of the
    /// library (`Shuffle$ True` shuffles it in). The spell is placed here, so the resolver skips its graveyard move.
    /// Refused for what the server can't judge (an offered ability, a copy, Buyback, a flashback or other cast-from
    /// spell, a face-down spell, a commander, a replacement that changes where it goes).
    static QString planOwnSpell(const rules::ScriptAbility &link,
                                const EffectPlanContext &ctx,
                                const rules::ZoneMoveSpec &spec,
                                EffectPlan &out)
    {
        Server_Card *spell = ctx.spell;
        auto refuse = [&](const QString &reason) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        };
        QStringList unsupported = spec.unsupported;
        rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:Shuffle")));
        QString destination = zoneNameFor(spec.destination);
        const bool toLibrary = destination == QLatin1String(ZoneNames::DECK);
        if (!spell || !ctx.caster || !unsupported.isEmpty() || !spec.hasDestination ||
            (destination != QLatin1String(ZoneNames::HAND) && destination != QLatin1String(ZoneNames::EXILE) &&
             !toLibrary) ||
            (spec.shuffle && !toLibrary) || (spec.hasLibraryPosition && spec.libraryPosition > 0) ||
            (spec.hasLibraryPosition && !toLibrary)) {
            return refuse(QStringLiteral("this ChangeZone is not resolved by the server yet"));
        }
        if (spell->isOfferedTrigger() || spell->isOfferedAbility() || spell->getDestroyOnZoneChange()) {
            return refuse(
                QStringLiteral("%1 is not a spell card that can move itself; resolve it by hand").arg(nameOf(spell)));
        }
        // A graveyard cast is read (Flashback exiles instead, CR 702.34a); another zone's cast is not.
        if (spell->isBuybackPaid() ||
            (!spell->getCastFromZone().isEmpty() && spell->getCastFromZone() != QLatin1String(ZoneNames::HAND) &&
             spell->getCastFromZone() != QLatin1String(ZoneNames::GRAVE))) {
            return refuse(QStringLiteral("%1 was cast in a way that changes where it goes; resolve it by hand")
                              .arg(nameOf(spell)));
        }
        // A commander that leaves the stack may go to the command zone: the move is made and the owner is offered it
        // afterwards (Server_Player::notifyCommanderZoneChange), as for any other zone change.
        const QString scriptDestination = destination;
        destination = stackLeaveDestination(ctx, spell, destination);
        const effectsupport::AutomatedMoveResult move = effectsupport::automatedMove(
            *ctx.library, ctx.players, spell, ctx.caster, ctx.caster, QStringLiteral("Stack"), forgeZone(destination));
        if (move.verdict.blocker || move.verdict.redirector) {
            return refuse(QStringLiteral("%1 changes where cards go; resolve it by hand")
                              .arg(nameOf(move.verdict.blocker ? move.verdict.blocker : move.verdict.redirector)));
        }
        const int x =
            destination == QLatin1String(ZoneNames::DECK) && spec.hasLibraryPosition && spec.libraryPosition < 0 ? -1
                                                                                                                 : 0;
        int counterAmount = 0;
        if (!spec.withCountersType.isEmpty() && !counterAmountOf(spec, ctx, counterAmount)) {
            return refuse(QStringLiteral("the number of counters can't be worked out; do it by hand"));
        }
        out.effects.append(std::make_shared<LeaveStackEffect>(ctx.game, spell, ctx.caster, destination, x,
                                                              spec.withCountersType, counterAmount));
        // L474: a self-exile whose card a later link reads back ("exile CARDNAME with ... counters; return it ...").
        if (spec.rememberChanged && ctx.remembered) {
            if (!ctx.remembered->cards.contains(spell)) {
                ctx.remembered->cards.append(spell);
            }
            ctx.remembered->produced = true;
        }
        // A spell exiled instead of moving to the library is not shuffled in.
        if (spec.shuffle && toLibrary && destination == scriptDestination) {
            out.effects.append(effecthandlers::makeShuffleEffect(ctx.caster));
        }
        out.placesSpell = true;
        return {};
    }

    /// L474: a spell on the stack named by the chain moves off it: an earlier link's target (`Targeted`), the spell a
    /// SpellCast trigger is about (`TriggeredSpellAbility`), or the card that set the trigger off
    /// (`TriggeredCardLKICopy`). Destinations: hand, library (top or bottom, shuffled after when asked), exile (with
    /// counters, remembered for a later return) and the command zone.
    static QString planStackDefined(const rules::ScriptAbility &link,
                                    const rules::ZoneMoveSpec &spec,
                                    const EffectPlanContext &ctx,
                                    EffectPlan &out)
    {
        if (!spec.unsupported.isEmpty()) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        Server_Card *card = nullptr;
        if (spec.defined == QLatin1String("Targeted")) {
            // This link has no arrow of its own: the card is the parent link's one target.
            if (ctx.parentTargets.size() == 1) {
                card = ctx.parentTargets.first().card;
            } else if (ctx.targetCard) {
                card = ctx.targetCard;
            }
        } else if (spec.defined == QLatin1String("TriggeredSpellAbility")) {
            card = ctx.triggeredSpell;
        } else if (spec.defined == QLatin1String("TriggeredCardLKICopy")) {
            QList<EffectTarget> named;
            if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(spec.defined), ctx,
                                                                     ZoneNames::STACK, named);
                !reason.isEmpty()) {
                return reason;
            }
            card = named.isEmpty() ? nullptr : named.first().card;
        }
        if (!card) {
            return QStringLiteral("this ChangeZone names a spell the chain doesn't have; resolve it by hand");
        }
        Server_CardZone *zone = card->getZone();
        auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        if (!holder || zone->getName() != QLatin1String(ZoneNames::STACK)) {
            return {}; // CR 608.2b: the spell has left the stack: nothing to move
        }
        int counterAmount = 0;
        if (!spec.withCountersType.isEmpty() && !counterAmountOf(spec, ctx, counterAmount)) {
            return QStringLiteral("the number of counters can't be worked out; do it by hand");
        }
        QString destination = zoneNameFor(spec.destination);
        const int x = spec.hasLibraryPosition && spec.libraryPosition < 0 ? -1 : 0;
        if (const QString reason = planFromStack(link, ctx, card, holder, destination, x, out, spec.withCountersType,
                                                 counterAmount, false);
            !reason.isEmpty()) {
            return reason;
        }
        if (spec.rememberChanged && ctx.remembered) {
            if (!ctx.remembered->cards.contains(card)) {
                ctx.remembered->cards.append(card);
            }
            ctx.remembered->produced = true;
        }
        // T6-REMEMBER: `Imprint$ True` keeps the exiled spell on the source for `Defined$ Imprinted` later
        // (Knowledge Pool, Possibility Storm).
        if (spec.imprint && ctx.remembered && ctx.sourcePermanent && ctx.sourcePermanent->getZone() &&
            ctx.sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
            imprint(ctx, ctx.sourcePermanent, {card}, out);
        }
        if (destination == QLatin1String(ZoneNames::DECK) && spec.shuffle) {
            Server_Player *owner = effectsupport::cardOwner(ctx.game, card, holder);
            bool doShuffle = true;
            bool pending = false;
            if (spec.shuffleNonMandatory) {
                // CHANGEZONE-V8: the owner decides whether to shuffle.
                if (const QString reason = askOptionalShuffle(ctx, owner, doShuffle, pending); !reason.isEmpty()) {
                    return reason;
                }
                if (pending) {
                    return {};
                }
            }
            if (owner && doShuffle) {
                out.effects.append(effecthandlers::makeShuffleEffect(owner));
            }
        }
        return {};
    }

    /// KW-CRAFT (CR 702.167): the synthetic `AB$ Craft` of a `K:Craft` keyword. The mana cost is paid when the
    /// ability is activated; resolving it asks for each material (permanents the caster controls and/or cards in
    /// their graveyard matching the selector, at least the script's minimum), exiles them with the source recorded
    /// as their exiled-with source, then turns the source to its back face in place through SetState, so the back
    /// face's `ExiledWith` reads work. The permanent never leaves the battlefield, so its enters-the-battlefield
    /// replacements do not run; those are left to the player.
    static QString planCraft(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        Server_Card *source = ctx.sourcePermanent;
        Server_CardZone *sourceZone = source ? source->getZone() : nullptr;
        if (!source || !sourceZone || sourceZone->getName() != QLatin1String(ZoneNames::TABLE) ||
            sourceZone->getPlayer() != ctx.caster) {
            return QStringLiteral("only a permanent on your battlefield can be crafted by the server");
        }
        if (!ctx.library || source->getFaceDown()) {
            return QStringLiteral("a face-down permanent is crafted by hand");
        }
        const rules::CraftSpec spec = rules::CraftSpec::parse(link.param(QStringLiteral("Craft")));
        if (!spec.present || !spec.isSupported()) {
            return QStringLiteral("this Craft shape is not read by the server; craft by hand");
        }
        const auto lookup = ctx.library->find(source->getName());
        const rules::FaceLayout layout = lookup ? rules::FaceLayout::of(*lookup.script) : rules::FaceLayout();
        if (!layout.doubleFaced) {
            return QStringLiteral("%1 has no back face to craft into").arg(nameOf(source));
        }
        Server_CardZone *table = ctx.caster->getZones().value(ZoneNames::TABLE);
        Server_CardZone *grave = ctx.caster->getZones().value(ZoneNames::GRAVE);
        if (!table || !grave) {
            return QStringLiteral("your zones are unavailable");
        }
        QSet<int> taken;
        QList<Server_Card *> chosen;
        for (const rules::CraftSpec::Material &material : spec.materials) {
            QList<Server_Card *> candidates;
            auto consider = [&](Server_Card *card, const rules::CardFacts &facts) {
                const rules::Match match = material.selector.matches(facts);
                if (match == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is a %2; craft by hand")
                        .arg(nameOf(card), material.selectorText);
                }
                if (match == rules::Match::Yes) {
                    candidates.append(card);
                }
                return QString();
            };
            for (Server_Card *card : effectsupport::livePermanentsOf(ctx, ctx.caster)) {
                if (taken.contains(card->getId()) || card->getFaceDown()) {
                    continue;
                }
                const QString reason = consider(card, serverrules::factsOf(*ctx.library, card, true, card == source));
                if (!reason.isEmpty()) {
                    return reason;
                }
            }
            for (Server_Card *card : grave->getCards()) {
                if (taken.contains(card->getId())) {
                    continue;
                }
                rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, false, false);
                facts.offBattlefield = true; // a graveyard card is not a permanent
                facts.ownerKnown = true;
                facts.ownerId = ctx.caster->getPlayerId();
                facts.youOwn = true;
                const QString reason = consider(card, facts);
                if (!reason.isEmpty()) {
                    return reason;
                }
            }
            const int least = material.amountIsX ? material.xMin : material.amount;
            const int most = material.amountIsX ? int(candidates.size()) : material.amount;
            if (int(candidates.size()) < least) {
                return QStringLiteral("not enough materials for Craft; craft by hand");
            }
            if (candidates.size() > 100) {
                return QStringLiteral("too many materials to list; craft by hand");
            }
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            prompt.responderId = ctx.caster->getPlayerId();
            prompt.min = least;
            prompt.max = most;
            prompt.text = QStringLiteral("Craft: exile %1").arg(material.selectorText);
            for (Server_Card *card : candidates) {
                PromptOption option;
                option.key = QStringLiteral("c%1").arg(card->getId());
                option.label = nameOf(card);
                option.playerId = card->getZone()->getPlayer()->getPlayerId();
                option.zoneName = card->getZone()->getName();
                option.cardId = card->getId();
                prompt.options.append(option);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // the resolver reports the question, or why the stored answer no longer fits
            }
            if (keys.size() < least || keys.size() > most) {
                return QStringLiteral("the Craft material answer no longer fits; craft by hand");
            }
            for (const QString &key : keys) {
                for (Server_Card *card : candidates) {
                    if (card->getId() == key.mid(1).toInt() && !chosen.contains(card)) {
                        chosen.append(card);
                        taken.insert(card->getId());
                    }
                }
            }
        }
        // Exile the materials (their undo steps are LeaveBattlefield / this family's), then record them as exiled
        // with the source. A token material ceases in exile (CR 111.7) and is noted too.
        const auto before = std::make_shared<QList<Server_Card *>>();
        const auto tokensBefore = std::make_shared<QList<QPointer<Server_Card>>>();
        out.effects.append(std::make_shared<ExileSnapshotEffect>(ctx.game, before, tokensBefore));
        for (Server_Card *card : chosen) {
            Server_CardZone *from = card->getZone();
            if (!from || !from->getPlayer()) {
                continue;
            }
            auto *holder = qobject_cast<Server_Player *>(from->getPlayer());
            Server_Player *owner = holder;
            if (from->getName() == QLatin1String(ZoneNames::TABLE)) {
                if (const QString reason = findOwner(ctx.game, card, holder, owner); !reason.isEmpty()) {
                    return reason;
                }
                out.effects.append(
                    std::make_shared<LeaveBattlefieldEffect>(card, holder, owner, QString(ZoneNames::EXILE), 0));
            } else {
                out.effects.append(
                    std::make_shared<LeaveGraveyardEffect>(ctx.game, card, owner, QString(ZoneNames::EXILE), 0));
            }
        }
        out.effects.append(std::make_shared<ExiledWithRecordEffect>(
            ctx.game, source, source->getZoneChanges(),
            serverrules::linkedCardOfAbility(*ctx.library, ctx.spell, source).value_or(QString()), ctx.caster, before,
            tokensBefore));
        const EffectHandler *setState = EffectHandlerRegistry::instance().find(QStringLiteral("SetState"));
        if (!setState) {
            return QStringLiteral("turning the card over is not available; craft by hand");
        }
        return setState->plan(
            rules::ScriptAbility::parse(QStringLiteral("DB$ SetState | Mode$ Transform | Defined$ Self")), ctx, out);
    }

    /// T8-308-S3: the move reads one origin only, the caster's sideboard ("outside the game").
    static bool originIsSideboardOnly(const rules::ZoneMoveSpec &spec)
    {
        return spec.origins.size() == 1 && spec.origins.first() == rules::ZoneMoveSpec::Zone::Sideboard;
    }

    static QString planMove(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        if (link.api == QLatin1String("Craft")) {
            return planCraft(link, ctx, out);
        }
        rules::ZoneMoveSpec spec = rules::ZoneMoveSpec::parse(link);
        // T8-910: `Origin$ Graveyard,Exile` that names no card moves the source card itself (Quagnoth, Mister
        // Immortal): the same as `Defined$ Self`. The support check (selfFromGraveyardOrExile) judges the same shape.
        if (!ctx.targeted && link.kind == QLatin1String("AB") && spec.defined.isEmpty() && spec.changeType.isEmpty() &&
            spec.chooser.isEmpty() && spec.origins.size() == 2 &&
            spec.origins.contains(rules::ZoneMoveSpec::Zone::Graveyard) &&
            spec.origins.contains(rules::ZoneMoveSpec::Zone::Exile) && !link.has(QStringLiteral("ValidTgts")) &&
            !link.has(QStringLiteral("DefinedPlayer")) && !link.has(QStringLiteral("ChooseFromDefined")) &&
            !spec.atRandom && !spec.hasChangeNum) {
            spec.defined = QStringLiteral("Self");
        }
        // PHASING: an ability whose own source has phased out does nothing to it: the source is treated as though it
        // doesn't exist (CR 702.26b). This is a rules no-op, logged for the players, not a refusal to resolve by hand.
        if (ctx.sourcePermanent && ctx.sourcePermanent->getPhasedOut() && ctx.spell && !ctx.targeted &&
            !link.has(QStringLiteral("ValidTgts")) && spec.origins.contains(rules::ZoneMoveSpec::Zone::Battlefield) &&
            (spec.defined == QLatin1String("Self") ||
             (spec.defined.isEmpty() && spec.changeType.isEmpty() && spec.origins.size() == 1))) {
            if (ctx.remembered && (spec.rememberChanged || spec.rememberTargets || spec.rememberLki)) {
                forgetOthers(spec, ctx);
                ctx.remembered->produced = true; // the move remembered nothing: the source is not there
            }
            out.effects.append(
                std::make_shared<SourceGoneNoticeEffect>(ctx.caster, nameOf(ctx.spell), kSourcePhasedOut));
            return {};
        }
        // `TargetUnique$ True` on a targeted link is enforced for every API where the targets are read, so the move
        // has nothing left to check.
        if (link.has(QStringLiteral("ValidTgts")) &&
            link.param(QStringLiteral("TargetUnique")).trimmed() == QLatin1String("True")) {
            rules::settle(spec.unsupported,
                          rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:TargetUnique")));
        }
        // t8-777: `TargetsWithDifferentControllers$` is enforced for every API where the targets are read, too.
        // `TargetsWithSameController$` is judged by the same shared reader.
        if (link.has(QStringLiteral("ValidTgts"))) {
            rules::settle(spec.unsupported, rules::RefusalReason::fromLegacy(
                                                QStringLiteral("zone-param:TargetsWithDifferentControllers")));
            rules::settle(spec.unsupported,
                          rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:TargetsWithSameController")));
        }
        // CHANGEZONE-V8: `LibraryPosition$ X` (an amount: the paid X, a board count) is worked out once, here, so
        // every path below reads it as a plain number. A position that can't be worked out stays manual.
        if (!spec.libraryPositionExpr.isEmpty()) {
            int position = 0;
            if (!effectsupport::evalAmount(spec.libraryPositionExpr, ctx, &position) || position < 0) {
                return QStringLiteral("can't work out the library position; resolve it by hand");
            }
            spec.libraryPosition = position;
            spec.libraryPositionExpr.clear();
        }
        // T8-442: `DestAltSVar$ [MANDATORY] <expr>` on a targeted return from a graveyard (Zuko's Conviction, Emeria
        // Shepherd): the expression picks the destination once, here, and the rest of the plan reads a plain move.
        // Without MANDATORY the mover is asked when the alternative applies; the answer is kept for a re-plan.
        // A library search makes the same choice itself (planLibrarySearch).
        const bool searchesLibrary =
            spec.origins.size() == 1 && spec.origins.first() == rules::ZoneMoveSpec::Zone::Library;
        if (!searchesLibrary && !spec.destAltSVar.isEmpty() && spec.alternativeDestination) {
            if (!ctx.targeted || spec.origins.size() != 1 ||
                spec.origins.first() != rules::ZoneMoveSpec::Zone::Graveyard) {
                return QStringLiteral("this ChangeZone's DestAltSVar is not resolved by the server yet");
            }
            int value = 0;
            if (!effectsupport::evalAmount(spec.destAltSVar, ctx, &value)) {
                return QStringLiteral("can't work out where the card goes; resolve it by hand");
            }
            bool useAlternative = spec.destAltSVarCompare.test(value, spec.destAltSVarCompare.value);
            if (useAlternative && !spec.destAltSVarMandatory) {
                PromptSpec prompt =
                    twoOptionPrompt(PromptSpec::PickMode, ctx.caster ? ctx.caster->getPlayerId() : 0,
                                    QStringLiteral("Put the card into the alternative zone?"), QStringLiteral("yes"),
                                    QStringLiteral("no"), QStringLiteral("Yes"), QStringLiteral("No"));
                prompt.min = 1;
                prompt.max = 1;
                QStringList keys;
                if (!ctx.ask(prompt, keys)) {
                    return {}; // the question is pending
                }
                useAlternative = keys.value(0) == QLatin1String("yes");
            }
            if (useAlternative) {
                spec.destination = *spec.alternativeDestination;
            }
            spec.destAltSVar.clear();
            spec.alternativeDestination.reset();
        }
        // B1: Forge reads a move with no ValidTgts$ and no Defined$ as a hidden pick even without Hidden$.
        if (!ctx.targeted && !link.has(QStringLiteral("Hidden")) && !link.has(QStringLiteral("ValidTgts")) &&
            !link.has(QStringLiteral("Defined"))) {
            spec.hidden = true;
        }
        // B4: `Origin$ Stack | Defined$ Parent`: the resolving spell moves itself (Beacon of Creation, Time
        // Warp-likes). Q2d: with no Defined$ too ("exile CARDNAME with three time counters on it").
        if (!ctx.targeted && spec.origins.size() == 1 && spec.origins.first() == rules::ZoneMoveSpec::Zone::Stack &&
            (spec.defined == QLatin1String("Parent") || spec.defined == QLatin1String("Self") ||
             spec.defined.isEmpty())) {
            return planOwnSpell(link, ctx, spec, out);
        }
        // L474: a spell on the stack named by an earlier link or target (Narset's Reversal, Krark, Knowledge Pool).
        if (!ctx.targeted && spec.origins.size() == 1 && spec.origins.first() == rules::ZoneMoveSpec::Zone::Stack &&
            (spec.defined == QLatin1String("Targeted") || spec.defined == QLatin1String("TriggeredSpellAbility") ||
             spec.defined == QLatin1String("TriggeredCardLKICopy"))) {
            return planStackDefined(link, spec, ctx, out);
        }
        QStringList unsupported = spec.unsupported;
        // ATTACKING-TRIGGERED-DEFENDER: `Attacking$ TriggeredDefender` (Kaalia of the Vast) enters attacking the
        // player the trigger's event defended. ZoneMoveSpec keeps only the boolean forms of Attacking$, so the value
        // is read from the link here. `Attacking$ TriggeredTarget` (Shark Shredder) attacks the player the trigger's
        // target was, read from the offered event below.
        const QString attackingValue = link.param(QStringLiteral("Attacking")).trimmed();
        const bool attackingTriggeredDefender = attackingValue == QLatin1String("TriggeredDefender");
        const bool attackingTriggeredTarget = attackingValue == QLatin1String("TriggeredTarget");
        const bool attackingDefenderOrPw = attackingDefenderOrPlaneswalker(link);
        if (attackingTriggeredDefender || attackingTriggeredTarget || attackingDefenderOrPw) {
            rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:Attacking")));
        }
        // W15-GAINCONTROL: `GainControl$ <player>` names who gets the card; resolved below.
        const QString controller = link.param(QStringLiteral("GainControl")).trimmed();
        const bool namedTaker =
            !controller.isEmpty() && controller != QLatin1String("True") && controller != QLatin1String("False");
        if (namedTaker) {
            rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:GainControl")));
            spec.gainControl = true;
        }
        rules::settle(unsupported,
                      rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:Optional"))); // read by planChosen
        rules::settle(
            unsupported,
            rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:Reveal"))); // read by planLibrarySearch
        rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:Shuffle")));
        rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:ShuffleNonMandatory")));
        rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:DefinedPlayer")));
        // Z6: a hand pick to face-down exile reads WithMayLook$ itself (planChosen keeps the look permission).
        if (spec.exileFaceDown && spec.origins.size() == 1 && spec.origins.first() == rules::ZoneMoveSpec::Zone::Hand &&
            spec.destination == rules::ZoneMoveSpec::Zone::Exile) {
            rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:WithMayLook")));
            // `Foretold$ True` / `ForetoldCost$ True` on that same hand pick: planChosen marks the exiled card.
            // (A non-pick shape is refused by the ExileFaceDown check below.)
            rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:Foretold")));
            rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:ForetoldCost")));
        }
        // RAMP-SEARCH: a library move reads these itself (planLibrarySearch, planLibraryRemembered).
        if (spec.origins.size() == 1 && spec.origins.first() == rules::ZoneMoveSpec::Zone::Library) {
            for (const QString &key : {QStringLiteral("NoLooking"), QStringLiteral("NoReveal"),
                                       QStringLiteral("ForgetChanged"), QStringLiteral("ConditionDefined"),
                                       QStringLiteral("ConditionPresent"), QStringLiteral("ConditionCompare"),
                                       QStringLiteral("RandomOrder"), QStringLiteral("ShuffleChangedPile")}) {
                rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:") + key));
            }
        }
        // J4d: a pick from a hand shows nothing, so `NoReveal$ True` changes nothing there (the support check reads
        // it).
        if (spec.origins.size() == 1 && spec.origins.first() == rules::ZoneMoveSpec::Zone::Hand) {
            rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:NoReveal")));
        }
        // t8-308-s2: `TargetingPlayer$ TriggeredPlayer` is read where the targets are picked (the trigger's player
        // chooses them), beside the triggered player's own library search (triggeredOwnSearch below).
        if (ctx.targeted &&
            link.param(QStringLiteral("TargetingPlayer")).trimmed() == QLatin1String("TriggeredPlayer") &&
            link.param(QStringLiteral("Chooser")).trimmed() == QLatin1String("TriggeredPlayer") &&
            link.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("TriggeredPlayer")) {
            rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:TargetingPlayer")));
        }
        // W13-CHOOSER: a link that targets a player picks cards from that player's zone; the cards are not targets.
        bool playerPick = false;
        // M2-1: `Origin$ Hand,Graveyard` on a target player: one pick across both of that player's zones, to exile.
        const bool handOrGrave = ctx.targeted && spec.defined.isEmpty() && spec.origins.size() == 2 &&
                                 spec.origins.contains(rules::ZoneMoveSpec::Zone::Hand) &&
                                 spec.origins.contains(rules::ZoneMoveSpec::Zone::Graveyard) && spec.hasDestination &&
                                 spec.destination == rules::ZoneMoveSpec::Zone::Exile && !spec.tapped &&
                                 !spec.attacking && !spec.hasLibraryPosition && !spec.reorder && !spec.shuffle &&
                                 spec.withCountersType.isEmpty() && !spec.atRandom && spec.attachedTo.isEmpty() &&
                                 !spec.imprint && !spec.forgetOtherRemembered &&
                                 !effecthandlers::targetedPlayers(ctx).isEmpty() &&
                                 rules::TargetSpec::parse(link.param(QStringLiteral("ValidTgts")), true).players !=
                                     rules::TargetSpec::None &&
                                 !rules::TargetSpec::parse(link.param(QStringLiteral("ValidTgts")), true).hasCards;
        // Q2a: `Origin$ Graveyard,Hand,Library` on a target player: one pick across all three zones, to exile
        // (Memoricide).
        const bool threeZone = ctx.targeted && spec.defined.isEmpty() && spec.origins.size() == 3 &&
                               spec.origins.contains(rules::ZoneMoveSpec::Zone::Hand) &&
                               spec.origins.contains(rules::ZoneMoveSpec::Zone::Graveyard) &&
                               spec.origins.contains(rules::ZoneMoveSpec::Zone::Library) && spec.hasDestination &&
                               spec.destination == rules::ZoneMoveSpec::Zone::Exile && !spec.tapped &&
                               !spec.attacking && !spec.hasLibraryPosition && !spec.reorder && !spec.shuffle &&
                               spec.withCountersType.isEmpty() && !spec.atRandom && spec.attachedTo.isEmpty() &&
                               !spec.imprint && !spec.forgetOtherRemembered &&
                               !effecthandlers::targetedPlayers(ctx).isEmpty() &&
                               rules::TargetSpec::parse(link.param(QStringLiteral("ValidTgts")), true).players !=
                                   rules::TargetSpec::None &&
                               !rules::TargetSpec::parse(link.param(QStringLiteral("ValidTgts")), true).hasCards;
        if (handOrGrave || threeZone) {
            playerPick = true;
        } else if (ctx.targeted && spec.defined.isEmpty() && spec.origins.size() == 1 &&
                   !effecthandlers::targetedPlayers(ctx).isEmpty()) {
            const rules::TargetSpec aimed = rules::TargetSpec::parse(link.param(QStringLiteral("ValidTgts")), true);
            const rules::ZoneMoveSpec::Zone from = spec.origins.first();
            playerPick =
                aimed.players != rules::TargetSpec::None && !aimed.hasCards &&
                (from == rules::ZoneMoveSpec::Zone::Hand || from == rules::ZoneMoveSpec::Zone::Graveyard ||
                 from == rules::ZoneMoveSpec::Zone::Library || // J4a: the caster searches that player's library
                 (from == rules::ZoneMoveSpec::Zone::Battlefield && !spec.changeType.isEmpty()));
        }
        const bool picking = !ctx.targeted || playerPick;
        // ZONE-EXILE-PICK: an untargeted hidden pick from the caster's exile reads ForgetChanged$ itself (planChosen).
        const bool exilePick = !ctx.targeted && spec.defined.isEmpty() && spec.hidden && spec.origins.size() == 1 &&
                               (spec.origins.first() == rules::ZoneMoveSpec::Zone::Exile ||
                                spec.origins.first() == rules::ZoneMoveSpec::Zone::Command);
        if (exilePick) {
            rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:ForgetChanged")));
        }
        // `Origin$ Graveyard,Exile`: one untargeted pick across both zones (planChosen).
        const bool graveOrExile = !ctx.targeted && spec.defined.isEmpty() && spec.origins.size() == 2 &&
                                  spec.origins.contains(rules::ZoneMoveSpec::Zone::Graveyard) &&
                                  spec.origins.contains(rules::ZoneMoveSpec::Zone::Exile);
        // T8-952: `Origin$ Sideboard,Exile` to the hand: one untargeted pick across the caster's sideboard and face-up
        // exile (Karn, the Great Creator); planChosen reads the pool from both.
        const bool sideOrExile = !ctx.targeted && spec.defined.isEmpty() && spec.origins.size() == 2 &&
                                 spec.origins.contains(rules::ZoneMoveSpec::Zone::Sideboard) &&
                                 spec.origins.contains(rules::ZoneMoveSpec::Zone::Exile) && spec.hasDestination &&
                                 spec.destination == rules::ZoneMoveSpec::Zone::Hand && spec.hidden &&
                                 !link.has(QStringLiteral("DefinedPlayer")) && !link.has(QStringLiteral("Chooser"));
        // Q2b: one untargeted pick across two of the caster's own zones (hand, graveyard, library; or hand and command
        // zone), no DefinedPlayer$ / Chooser$: the hidden zone's cards are shown only to the chooser (planChosen).
        const bool ownTwoZone = !ctx.targeted && spec.defined.isEmpty() && spec.origins.size() == 2 &&
                                !link.has(QStringLiteral("DefinedPlayer")) && !link.has(QStringLiteral("Chooser")) &&
                                (std::all_of(spec.origins.cbegin(), spec.origins.cend(),
                                             [](rules::ZoneMoveSpec::Zone zone) {
                                                 return zone == rules::ZoneMoveSpec::Zone::Hand ||
                                                        zone == rules::ZoneMoveSpec::Zone::Graveyard ||
                                                        zone == rules::ZoneMoveSpec::Zone::Library;
                                             }) ||
                                 (spec.origins.contains(rules::ZoneMoveSpec::Zone::Hand) &&
                                  spec.origins.contains(rules::ZoneMoveSpec::Zone::Command)));
        // The zone the pick's pool is read from first: the hand, then the library, then the graveyard.
        const QString ownTwoZoneZone = spec.origins.contains(rules::ZoneMoveSpec::Zone::Hand) ? QString(ZoneNames::HAND)
                                       : spec.origins.contains(rules::ZoneMoveSpec::Zone::Library)
                                           ? QString(ZoneNames::DECK)
                                           : QString(ZoneNames::GRAVE);
        // Q6a: the same pick across the hand and graveyard of the player the parent link targeted, made by the
        // caster (Memory Leak): planChosen reads the pool from both zones and asks `Chooser$`.
        const QString pickDefined = link.param(QStringLiteral("DefinedPlayer")).trimmed();
        const bool otherTwoZonePick =
            !ctx.targeted && spec.defined.isEmpty() && spec.origins.size() == 2 &&
            spec.origins.contains(rules::ZoneMoveSpec::Zone::Hand) &&
            spec.origins.contains(rules::ZoneMoveSpec::Zone::Graveyard) &&
            (pickDefined == QLatin1String("Targeted") || pickDefined == QLatin1String("TargetedPlayer")) &&
            spec.chooser == QLatin1String("You");
        // T8-308 s1: each acting player (the caster, or every player for `DefinedPlayer$ Player`) picks X cards of
        // their own across the battlefield, hand (and graveyard) and exiles them together (planChosen reads the
        // battlefield as one more zone of the pool). Only a mandatory pick to exile.
        // review-G1: the acting players are read as PlayerSpec words: you, every player, or every opponent.
        const QString acrossWho = link.param(QStringLiteral("DefinedPlayer")).trimmed();
        const rules::PlayerSpec acrossSpec = rules::PlayerSpec::parse(acrossWho);
        const bool acrossBattlefield =
            !ctx.targeted && spec.defined.isEmpty() && spec.chooser.isEmpty() && !link.has(QStringLiteral("Chooser")) &&
            spec.origins.contains(rules::ZoneMoveSpec::Zone::Battlefield) &&
            spec.origins.contains(rules::ZoneMoveSpec::Zone::Hand) &&
            (spec.origins.size() == 2 ||
             (spec.origins.size() == 3 && spec.origins.contains(rules::ZoneMoveSpec::Zone::Graveyard))) &&
            spec.hasDestination && spec.destination == rules::ZoneMoveSpec::Zone::Exile &&
            (acrossWho.isEmpty() || acrossSpec.kind == rules::PlayerSpec::Kind::You ||
             acrossSpec.kind == rules::PlayerSpec::Kind::Each || acrossSpec.isOpponentsOnly()) &&
            link.param(QStringLiteral("Mandatory")).trimmed() == QLatin1String("True") &&
            link.has(QStringLiteral("ChangeNum")) && !spec.tapped && !spec.attacking && !spec.hasLibraryPosition &&
            !spec.reorder && !spec.shuffle && spec.withCountersType.isEmpty() && !spec.atRandom &&
            spec.attachedTo.isEmpty() && !spec.imprint && !spec.forgetOtherRemembered && !spec.gainControl &&
            !spec.faceDown && !spec.exileFaceDown && !spec.rememberChanged && !spec.untilHostLeaves;
        // ZONE-S3: a pick from the caster's hand, graveyard or library reads ChangeNum$ as an X / Count$ amount itself.
        if (picking && spec.defined.isEmpty() &&
            (spec.origins.size() == 1 || graveOrExile || handOrGrave || threeZone || ownTwoZone || otherTwoZonePick ||
             acrossBattlefield || sideOrExile) &&
            (graveOrExile || handOrGrave || threeZone || ownTwoZone || otherTwoZonePick || acrossBattlefield ||
             sideOrExile || exilePick || spec.origins.first() == rules::ZoneMoveSpec::Zone::Hand ||
             spec.origins.first() == rules::ZoneMoveSpec::Zone::Graveyard ||
             spec.origins.first() == rules::ZoneMoveSpec::Zone::Battlefield ||
             spec.origins.first() == rules::ZoneMoveSpec::Zone::Library)) {
            rules::settle(unsupported,
                          rules::RefusalReason::expr(QStringLiteral("ChangeZone"), QStringLiteral("ChangeNum")));
        }
        // WITH-TOTAL-CMC: an untargeted pick of the caster's hand, graveyard or library bounds the summed mana value of
        // the cards it takes (planChosen, planLibrarySearch); no other form reads it.
        if (picking && !ctx.targeted && spec.defined.isEmpty() && spec.origins.size() == 1 &&
            (spec.origins.first() == rules::ZoneMoveSpec::Zone::Hand ||
             spec.origins.first() == rules::ZoneMoveSpec::Zone::Graveyard ||
             spec.origins.first() == rules::ZoneMoveSpec::Zone::Library)) {
            rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:WithTotalCMC")));
        }
        // I-009: a targeted link naming the stack takes a spell off it (alone, or with the battlefield).
        const bool stackLink = ctx.targeted && spec.origins.contains(rules::ZoneMoveSpec::Zone::Stack);
        if (stackLink) {
            rules::settle(unsupported, rules::RefusalReason::fromLegacy(QStringLiteral(
                                           "zone-param:TargetType"))); // the support check allows `Spell` only
            // Judged on the drawn arrow before this link is planned (readTarget).
            rules::settle(unsupported,
                          rules::RefusalReason::fromLegacy(QStringLiteral("zone-param:TargetValidTargeting")));
        }
        // DEFINED-ANYWHERE: a move that names its card with `Defined$ TriggeredNewCardLKICopy` and gives no `Origin$`
        // ("when enchanted creature dies, return that card to the battlefield under your control") moves it from
        // wherever the trigger left it: planCards finds each card's zone when it runs. A listed origin of the zones
        // such a card can be in (Ashnod's Intervention: Graveyard,Exile; Malfegor Avatar: Exile) reads the same.
        // t8-930: a chosen card put onto the battlefield from the hand or the top of the library (Eladamri, Korvecdal:
        // `Origin$ Library,Hand`; Chief Montgomery Scott's second link names no origin): each card is read from
        // whichever of the two holds it when the move is planned.
        const bool chosenFromHandOrLibrary =
            !ctx.targeted && spec.defined == QLatin1String("ChosenCard") &&
            spec.destination == rules::ZoneMoveSpec::Zone::Battlefield &&
            (spec.origins.isEmpty() ||
             (spec.origins.size() == 2 && spec.origins.contains(rules::ZoneMoveSpec::Zone::Hand) &&
              spec.origins.contains(rules::ZoneMoveSpec::Zone::Library)));
        const bool definedOriginList =
            !spec.defined.isEmpty() &&
            std::all_of(spec.origins.cbegin(), spec.origins.cend(), [&](rules::ZoneMoveSpec::Zone zone) {
                return zone == rules::ZoneMoveSpec::Zone::Graveyard || zone == rules::ZoneMoveSpec::Zone::Exile ||
                       zone == rules::ZoneMoveSpec::Zone::Hand || zone == rules::ZoneMoveSpec::Zone::Any ||
                       zone == rules::ZoneMoveSpec::Zone::Command ||
                       (chosenFromHandOrLibrary && zone == rules::ZoneMoveSpec::Zone::Library);
            });
        const bool definedAnywhere = !spec.defined.isEmpty() && (spec.origins.isEmpty() || definedOriginList);
        if (!unsupported.isEmpty() ||
            (spec.origins.size() != 1 && !definedAnywhere && !stackLink && !graveOrExile && !handOrGrave &&
             !threeZone && !ownTwoZone && !otherTwoZonePick && !acrossBattlefield && !sideOrExile) ||
            (!spec.hasDestination && !(spec.exactly && originIsSideboardOnly(spec))) ||
            (spec.exactly && (spec.hasDestination || !link.has(QStringLiteral("Hidden")))) ||
            (stackLink && (spec.gainControl || spec.transformed || spec.imprint))) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        const QString origin = spec.origins.isEmpty()             ? QString()
                               : graveOrExile                     ? QString(ZoneNames::GRAVE)
                               : (handOrGrave || threeZone)       ? QString(ZoneNames::HAND)
                               : (ownTwoZone || otherTwoZonePick) ? ownTwoZoneZone
                               : sideOrExile                      ? QString(ZoneNames::SIDEBOARD)
                               : acrossBattlefield                ? QString(ZoneNames::HAND)
                                                                  : zoneNameFor(spec.origins.first());
        const QString destination = zoneNameFor(spec.destination);
        if (spec.haunting) {
            // KW-HAUNT: the targets are the haunt hosts; the card Defined$ names is the one exiled.
            return planHaunting(link, spec, ctx, origin, destination, out);
        }
        // Q2c: `ExileFaceDown$ True` is read by the hand pick (planChosen), the library search (planLibrarySearch)
        // and the named top card (planLibraryRemembered); any other move stays manual rather than exiling face up.
        if (spec.exileFaceDown &&
            (destination != QLatin1String(ZoneNames::EXILE) ||
             !((picking && spec.defined.isEmpty() && spec.origins.size() == 1 &&
                (origin == QLatin1String(ZoneNames::HAND) || origin == QLatin1String(ZoneNames::DECK))) ||
               // t8-954: an untargeted pick off the battlefield (planPickFromBattlefield) exiles face down too.
               (picking && !ctx.targeted && spec.defined.isEmpty() && spec.origins.size() == 1 &&
                origin == QLatin1String(ZoneNames::TABLE) && !spec.changeType.isEmpty()) ||
               (!ctx.targeted && spec.defined == QLatin1String("TopOfLibrary") &&
                origin == QLatin1String(ZoneNames::DECK))))) {
            return QStringLiteral("this ChangeZone's ExileFaceDown is not resolved by the server yet");
        }
        // T6: a card named by the trigger, or the source itself, goes back into its owner's library at a fixed
        // position ("put it into its owner's library third from the top"): the insert index is read, and the undo
        // addresses the card by that index (libraryIndex).
        const bool definedToLibraryAt =
            !ctx.targeted && destination == QLatin1String(ZoneNames::DECK) && !spec.hasAlternative &&
            (spec.defined == QLatin1String("Self") || spec.defined == QLatin1String("TriggeredNewCardLKICopy") ||
             spec.defined == QLatin1String("TriggeredCardLKICopy")) &&
            (origin == QLatin1String(ZoneNames::GRAVE) || origin == QLatin1String(ZoneNames::EXILE) ||
             origin.isEmpty()) &&
            spec.changeType.isEmpty() && !spec.shuffle && !spec.reorder && !stackLink;
        // CHANGEZONE-V7: `LibraryPosition$ N` (N >= 1, "N cards down from the top") is carried out only for a targeted
        // or Defined$ Self permanent put into a library without a search, shuffle or choice, where the library insert
        // index and the battlefield undo (libraryIndexOf) both address the N-th card. A target that may be a permanent
        // or a spell (Commit) also places the spell at that position (the stack undo records it).
        if (spec.hasLibraryPosition && spec.libraryPosition >= 1 && !definedToLibraryAt &&
            (spec.hasAlternative
                 ? spec.libraryPosition != 1
                 : (origin != QLatin1String(ZoneNames::TABLE) || destination != QLatin1String(ZoneNames::DECK) ||
                    (stackLink && !(ctx.targeted && spec.origins.contains(rules::ZoneMoveSpec::Zone::Battlefield))) ||
                    !spec.changeType.isEmpty() || spec.shuffle || spec.reorder ||
                    (!ctx.targeted && spec.defined != QLatin1String("Self"))))) {
            return QStringLiteral("a library position other than the top or bottom is not resolved by the server for "
                                  "this ChangeZone yet; resolve it by hand");
        }
        // CHANGEZONE-ATTACHED: `AttachedTo$` is read only for the card's own return from a graveyard (Defined$ Self),
        // with no other entering state but counters (put on as it enters); any other shape stays manual rather than
        // entering unattached.
        // B3: or for a search of the caster's own library onto the battlefield (planLibrarySearch finds the host).
        // B3: or for the caster's own pick from their hand (planChosen finds the host; it also enters tapped).
        // CHANGEZONE-HOST: or for a remembered card returned transformed out of exile (a double-faced Saga's last
        // chapter), attached to the parent link's target or the triggering permanent (planCards finds the host).
        const bool attachedSearch =
            !ctx.targeted && spec.defined.isEmpty() &&
            (origin == QLatin1String(ZoneNames::DECK) || origin == QLatin1String(ZoneNames::HAND)) &&
            destination == QLatin1String(ZoneNames::TABLE) && spec.chooser.isEmpty() && !spec.transformed &&
            !spec.faceDown && !spec.attacking && !spec.gainControl && !spec.imprint && !spec.shuffle &&
            spec.staticEffect.isEmpty() && (!spec.tapped || origin == QLatin1String(ZoneNames::HAND));
        const bool attachedSelfReturn =
            !ctx.targeted && spec.defined == QLatin1String("Self") && origin == QLatin1String(ZoneNames::GRAVE) &&
            destination == QLatin1String(ZoneNames::TABLE) && !spec.transformed && !spec.faceDown && !spec.attacking &&
            !spec.imprint && !spec.shuffle && spec.staticEffect.isEmpty() && !spec.tapped;
        // Q2d: a targeted Aura/Equipment returned from a graveyard attached to the source or the parent target.
        const bool attachedTargetedReturn = ctx.targeted && origin == QLatin1String(ZoneNames::GRAVE) &&
                                            destination == QLatin1String(ZoneNames::TABLE) && !spec.transformed &&
                                            !spec.faceDown && !spec.attacking && !spec.imprint && !spec.shuffle &&
                                            spec.staticEffect.isEmpty() && !spec.tapped;
        const bool attachedRememberedTransform =
            !ctx.targeted && spec.defined == QLatin1String("Remembered") && spec.transformed &&
            origin == QLatin1String(ZoneNames::EXILE) && destination == QLatin1String(ZoneNames::TABLE) &&
            !spec.faceDown && !spec.attacking && !spec.imprint && !spec.shuffle && spec.staticEffect.isEmpty();
        // T6: a card named by the trigger returns transformed from a graveyard attached to the parent link's target or
        // the triggering permanent (Vengeful Strangler): planCards finds the host and the Aura back face.
        const bool attachedTriggeredTransform =
            !ctx.targeted &&
            (rules::DefinedSpec::parse(spec.defined).kind == rules::DefinedSpec::Triggered ||
             rules::DefinedSpec::parse(spec.defined).kind == rules::DefinedSpec::TriggeredNew) &&
            spec.transformed && origin == QLatin1String(ZoneNames::GRAVE) &&
            destination == QLatin1String(ZoneNames::TABLE) && !spec.faceDown && !spec.attacking && !spec.imprint &&
            !spec.shuffle && spec.staticEffect.isEmpty();
        // CHANGEZONE-HOST: or for the card's own return from a graveyard transformed, attached to the parent link's
        // target player (a double-faced Curse that died transformed back: Radiant Grace).
        const bool attachedSelfTransform =
            !ctx.targeted && spec.defined == QLatin1String("Self") && spec.transformed &&
            origin == QLatin1String(ZoneNames::GRAVE) && destination == QLatin1String(ZoneNames::TABLE) &&
            !spec.faceDown && !spec.attacking && !spec.imprint && !spec.shuffle && spec.staticEffect.isEmpty();
        // t8-800: remembered Curses (a delayed trigger's cards) return from a graveyard attached to the caster
        // (`AttachedToPlayer$ You`, Lynde): planCards checks each can enchant a player.
        const bool attachedRememberedToYou = !ctx.targeted && spec.defined == QLatin1String("Remembered") &&
                                             spec.attachedToPlayer == QLatin1String("You") && !spec.transformed &&
                                             origin == QLatin1String(ZoneNames::GRAVE) &&
                                             destination == QLatin1String(ZoneNames::TABLE) && !spec.faceDown &&
                                             !spec.attacking && !spec.imprint && !spec.shuffle &&
                                             spec.staticEffect.isEmpty() && !spec.tapped && !spec.gainControl;
        if (!attachedSearch && !attachedSelfReturn && !attachedTargetedReturn && !attachedRememberedTransform &&
            !attachedTriggeredTransform && !attachedSelfTransform && !attachedRememberedToYou &&
            (!spec.attachedTo.isEmpty() || !spec.attachedToPlayer.isEmpty())) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        // Q6b: a pool bounded by the cards a Defined$ value names (or the source's exiled-with cards) can be picked at
        // random too; planChosen reads it.
        const bool boundedRandom =
            !spec.chooseFromDefined.isEmpty() ||
            (origin == QLatin1String(ZoneNames::EXILE) &&
             link.param(QStringLiteral("ChangeType")).contains(QLatin1String("ExiledWithSource")));
        // `AtRandom$ True` is otherwise read by the untargeted hand, graveyard or library pick (planChosen,
        // planLibrarySearch).
        const bool randomOriginOk = origin == QLatin1String(ZoneNames::HAND) ||
                                    origin == QLatin1String(ZoneNames::GRAVE) ||
                                    origin == QLatin1String(ZoneNames::SIDEBOARD) ||
                                    (origin == QLatin1String(ZoneNames::DECK) && !ctx.targeted);
        if (spec.atRandom &&
            ((ctx.targeted && !(playerPick && origin == QLatin1String(ZoneNames::GRAVE))) || !spec.defined.isEmpty() ||
             graveOrExile || !spec.chooser.isEmpty() || (!boundedRandom && !randomOriginOk))) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        // W13-CHOOSER: only the picks read Chooser$; a library search only when the searcher is the chooser.
        const bool pickLink = picking && spec.defined.isEmpty() && origin != QLatin1String(ZoneNames::DECK) &&
                              (origin != QLatin1String(ZoneNames::TABLE) || !spec.changeType.isEmpty());
        // B2: another chooser (`You` or `Opponent`) searches the named player's library; planSearchBy narrows the
        // shapes.
        const bool ownSearch =
            !ctx.targeted && spec.defined.isEmpty() && origin == QLatin1String(ZoneNames::DECK) &&
            (spec.chooser == link.param(QStringLiteral("DefinedPlayer")).trimmed() ||
             spec.chooser == QLatin1String("You") || rules::PlayerSpec::parse(spec.chooser).isOpponentsOnly());
        // B2: `Chooser$ You` on a targeted card move only restates who chose the targets.
        // T8-908: `Chooser$ TargetedController` is read the same way: the targeted card's controller answers the "may"
        // before the plan (server_card_effects.cpp), so the move itself needs no chooser.
        const bool targetedYou =
            ctx.targeted && !playerPick &&
            (spec.chooser == QLatin1String("You") ||
             (spec.chooser == QLatin1String("TargetedController") &&
              link.param(QStringLiteral("DefinedPlayer")).trimmed() == QLatin1String("TargetedController") &&
              link.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True")));
        // J4b: "target player searches ... library" read by `You` (the caster), an opponent of the caster or the
        // target: planLibrarySearch.
        const bool targetedSearch =
            playerPick && origin == QLatin1String(ZoneNames::DECK) &&
            (spec.chooser == QLatin1String("You") || spec.chooser == QLatin1String("Targeted") ||
             spec.chooser == QLatin1String("TargetedPlayer") ||
             rules::PlayerSpec::parse(spec.chooser).isOpponentsOnly());
        // R1b: a battlefield pick (Glorious Protector) or a hand pick (Brain Maggot) into exile carries the link.
        const bool hostPick = (origin == QLatin1String(ZoneNames::TABLE) || origin == QLatin1String(ZoneNames::HAND)) &&
                              destination == QLatin1String(ZoneNames::EXILE);
        // Q2a: `Imprint$ True` on another player's pick (`DefinedPlayer$ Targeted / TargetedOwner /
        // TriggeredTarget`) is read: the picked cards are kept on the source once the pick is answered.
        const QString pickOwner = link.param(QStringLiteral("DefinedPlayer")).trimmed();
        const bool keepsPick = pickOwner == QLatin1String("Targeted") || pickOwner == QLatin1String("TargetedOwner") ||
                               rules::PlayerSpec::parse(pickOwner).kind == rules::PlayerSpec::Kind::TriggeredTarget;
        const bool remembersLibraryPick = keepsPick && spec.rememberChanged &&
                                          destination == QLatin1String(ZoneNames::DECK) && !spec.hasLibraryPosition &&
                                          !spec.tapped;
        // t8-084: the caster searching a targeted player's library remembers what they found (Grinning Totem,
        // Praetor's Grasp): planSearchBy remembers the chosen cards whoever owns the library.
        const bool casterSearchRemembers =
            playerPick && spec.rememberChanged && origin == QLatin1String(ZoneNames::DECK) &&
            destination != QLatin1String(ZoneNames::DECK) && !spec.imprint && !spec.hasLibraryPosition &&
            !spec.reorder && (spec.chooser == QLatin1String("You") || (spec.chooser.isEmpty() && pickOwner.isEmpty()));
        // t8-084: `Chooser$ Targeted` on a pick from the targeted player's hand names the same player as
        // `DefinedPlayer$ Targeted`, so its imprint is kept on the source the same way (Parallax Nexus).
        const bool chooserKeepsPick =
            playerPick && pickOwner.isEmpty() && origin == QLatin1String(ZoneNames::HAND) &&
            (spec.chooser == QLatin1String("Targeted") || spec.chooser == QLatin1String("TargetedPlayer") ||
             (spec.chooser == QLatin1String("You") && destination == QLatin1String(ZoneNames::EXILE) &&
              !spec.rememberChanged)); // t8-813: the caster looks at the target's hand and exiles from it
        // t8-308-s2: `Chooser$ TriggeredPlayer | DefinedPlayer$ TriggeredPlayer` on a targeted library search: the
        // trigger's player searches their own library and the target (chosen by them) only gates the search.
        const bool triggeredOwnSearch = ctx.targeted && playerPick && origin == QLatin1String(ZoneNames::DECK) &&
                                        spec.chooser == QLatin1String("TriggeredPlayer") &&
                                        pickOwner == QLatin1String("TriggeredPlayer");
        if ((!spec.chooser.isEmpty() && !pickLink && !ownSearch && !targetedYou && !targetedSearch &&
             !triggeredOwnSearch) ||
            // A target player's pick is remembered only from a hand or graveyard into a public zone, and never with
            // ForgetOtherRemembered$ (each of several players would forget the one before). Q2a: or a library card
            // the caster searches for and remembers in place (Knowledge Exploitation).
            (playerPick && ((!keepsPick && !chooserKeepsPick && spec.imprint) || spec.forgetOtherRemembered ||
                            (spec.rememberChanged && !remembersLibraryPick && !casterSearchRemembers &&
                             ((origin != QLatin1String(ZoneNames::HAND) && origin != QLatin1String(ZoneNames::GRAVE)) ||
                              (destination != QLatin1String(ZoneNames::TABLE) &&
                               destination != QLatin1String(ZoneNames::EXILE)))))) ||
            (pickLink && ((spec.untilHostLeaves && !hostPick) || (playerPick && spec.transformed)))) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        if (pickLink && spec.untilHostLeaves && !effectsupport::sourceStaysOnBattlefield(ctx)) {
            return QStringLiteral("the source has left the battlefield, so nothing is exiled (it would never return); "
                                  "resolve it by hand");
        }
        // Only the picks and the library search ask for an order.
        if (spec.reorder && (!picking || !spec.defined.isEmpty() || destination != QLatin1String(ZoneNames::DECK) ||
                             origin == QLatin1String(ZoneNames::TABLE))) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        // ORIGIN-ALT: only the caster's own library search reads the extra zones. t8-800: or a targeted player's own
        // search into their hand (`ValidTgts$ Player | Chooser$ Targeted`, Auditore Ambush).
        const bool targetedOwnSearch =
            ctx.targeted && playerPick && targetedSearch &&
            (spec.chooser == QLatin1String("Targeted") || spec.chooser == QLatin1String("TargetedPlayer")) &&
            destination == QLatin1String(ZoneNames::HAND);
        if (!spec.originAlternatives.isEmpty() &&
            ((ctx.targeted && !targetedOwnSearch) || !spec.defined.isEmpty() ||
             origin != QLatin1String(ZoneNames::DECK) ||
             (destination != QLatin1String(ZoneNames::HAND) && destination != QLatin1String(ZoneNames::TABLE)) ||
             link.has(QStringLiteral("DefinedPlayer")) ||
             link.param(QStringLiteral("Shuffle")).trimmed() == QLatin1String("False"))) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        // ZONE-COUNTERS: counters on the moved card are read only for the caster's own card named by Defined$ Self
        // leaving the hand; any other shape stays manual rather than moving the card without them.
        const bool handSelf = !ctx.targeted && spec.defined == QLatin1String("Self") &&
                              (origin == QLatin1String(ZoneNames::HAND) || origin == QLatin1String(ZoneNames::COMMAND));
        // B1: or the caster's untargeted pick among their own commanders (planChosen).
        const bool commandPick = !ctx.targeted && spec.defined.isEmpty() && spec.hidden &&
                                 origin == QLatin1String(ZoneNames::COMMAND) && spec.origins.size() == 1;
        if (origin == QLatin1String(ZoneNames::COMMAND) && !commandPick &&
            (!handSelf || destination != QLatin1String(ZoneNames::TABLE))) {
            return QStringLiteral("ChangeZone from the command zone is not resolved by the server yet");
        }
        // CHANGEZONE-V2: or for a targeted card returned from a graveyard to the battlefield. Q2d: or exiled from
        // there with counters.
        const bool graveCounters =
            ctx.targeted && origin == QLatin1String(ZoneNames::GRAVE) &&
            (destination == QLatin1String(ZoneNames::TABLE) || destination == QLatin1String(ZoneNames::EXILE));
        // "When this dies, return it": Defined$ names the card that set the trigger off, in a graveyard.
        const rules::DefinedSpec::Kind definedKind = rules::DefinedSpec::parse(spec.defined).kind;
        // AUX-PLAYER-TARGET: a player named by ValidTgts$ may only feed a count or an unless-cost (UnlessPayer$
        // Targeted, TargetedPlayer$...): Defined$ stays the moved subject, as the shared reader accepts it.
        const bool auxiliaryPlayerTarget =
            ctx.targeted && rules::definedBesidePlayerTarget(link) && !ctx.targets.isEmpty() &&
            std::all_of(ctx.targets.cbegin(), ctx.targets.cend(),
                        [](const EffectTarget &each) { return each.player && !each.card; });
        const bool triggeredGrave =
            (!ctx.targeted || auxiliaryPlayerTarget) && origin == QLatin1String(ZoneNames::GRAVE) &&
            (definedKind == rules::DefinedSpec::Triggered || definedKind == rules::DefinedSpec::TriggeredNew);
        // Q6b: the card returns transformed from a graveyard: the trigger's card, or the card itself
        // (`Defined$ Self`, a saga or a creature whose dies-trigger returns it: Skin Invasion, Journey to Eternity),
        // with counters and a control change as any other return.
        const bool selfGrave =
            !ctx.targeted && spec.defined == QLatin1String("Self") && origin == QLatin1String(ZoneNames::GRAVE);
        const bool transformedGrave = (triggeredGrave || selfGrave) && spec.transformed &&
                                      destination == QLatin1String(ZoneNames::TABLE) && !spec.faceDown;
        // ZONE-COUNTERS (triggered return): "when this dies, return it with a counter on it", with or without
        // Transformed$ (Luminous Broodmoth, Kastral's finality counter, Ojer Axonil).
        // Mari, the Killing Quill: the dead creature is exiled with counters (LeaveGraveyardEffect keeps them in
        // exile).
        const bool triggeredGraveCounters = triggeredGrave && (destination == QLatin1String(ZoneNames::TABLE) ||
                                                               destination == QLatin1String(ZoneNames::EXILE));
        // B3: the card's own return from a graveyard (`Defined$ Self`), with or without `AttachedTo$`.
        const bool selfGraveCounters = !ctx.targeted && spec.defined == QLatin1String("Self") &&
                                       origin == QLatin1String(ZoneNames::GRAVE) &&
                                       destination == QLatin1String(ZoneNames::TABLE);
        // W13-COUNTERS: or for a remembered / exiled-with card returned from a graveyard or exile to the battlefield
        // (Defined$ Remembered or ExiledWith; J4d: Origin$ All too, planCards finds each card's zone).
        const bool definedCounters =
            !ctx.targeted &&
            (spec.defined == QLatin1String("Remembered") || spec.defined == QLatin1String("ExiledWith")) &&
            ((!spec.origins.isEmpty() && spec.origins.first() == rules::ZoneMoveSpec::Zone::Any) ||
             origin == QLatin1String(ZoneNames::GRAVE) || origin == QLatin1String(ZoneNames::EXILE)) &&
            destination == QLatin1String(ZoneNames::TABLE);
        // W13-COUNTERS-PICK: or for a pick from the caster's hand or a graveyard (including ValidTgts$ Player) onto the
        // battlefield. Q6a: a pick across both (hand and graveyard) carries them too (Kastral).
        const bool pickCounters =
            picking && spec.defined.isEmpty() &&
            (destination == QLatin1String(ZoneNames::TABLE) || destination == QLatin1String(ZoneNames::EXILE)) &&
            (origin == QLatin1String(ZoneNames::HAND) || origin == QLatin1String(ZoneNames::GRAVE)) &&
            (spec.origins.size() == 1 || ownTwoZone);
        // T6: a card returned from a graveyard that an earlier link named (`Defined$ Targeted`, Vigor Mortis) or
        // every matching graveyard card (`Defined$ ValidGraveyard`, Pyrrhic Revival) enters with counters too.
        const bool definedGraveCounters =
            !ctx.targeted && origin == QLatin1String(ZoneNames::GRAVE) &&
            destination == QLatin1String(ZoneNames::TABLE) &&
            (definedKind == rules::DefinedSpec::Targeted || definedKind == rules::DefinedSpec::ValidGraveyard);
        // A card an earlier link chose returns from a graveyard with counters (Drana, the Last Bloodchief).
        const bool chosenGraveCounters = !ctx.targeted && origin == QLatin1String(ZoneNames::GRAVE) &&
                                         destination == QLatin1String(ZoneNames::TABLE) &&
                                         definedKind == rules::DefinedSpec::ChosenCard;
        // t8-930: a card an earlier ChooseCard link chose, put onto the battlefield from the hand or the top of the
        // library with counters (Chief Montgomery Scott): the hand and library moves below place them as it enters.
        const bool chosenHandCounters = !ctx.targeted && definedKind == rules::DefinedSpec::ChosenCard &&
                                        destination == QLatin1String(ZoneNames::TABLE) &&
                                        (chosenFromHandOrLibrary || origin == QLatin1String(ZoneNames::HAND));
        const bool hasCounters = spec.withCountersAmount > 0 || !spec.withCountersAmountExpr.isEmpty();
        // T8-417: a library search that puts the found card onto the battlefield with counters: planLibrarySearch
        // places them after the move (the other library paths do not read them).
        const bool searchCounters =
            origin == QLatin1String(ZoneNames::DECK) && destination == QLatin1String(ZoneNames::TABLE) &&
            spec.defined != QLatin1String("Remembered") && spec.defined != QLatin1String("TopOfLibrary");
        int counterAmount = 0;
        if (hasCounters && !counterAmountOf(spec, ctx, counterAmount)) {
            return QStringLiteral("the number of counters can't be worked out; do it by hand");
        }
        // Q2d: a targeted permanent or spell exiled with counters (Suspend, Etrata).
        const bool targetedExileCounters =
            ctx.targeted && destination == QLatin1String(ZoneNames::EXILE) &&
            (origin == QLatin1String(ZoneNames::TABLE) || origin == QLatin1String(ZoneNames::STACK));
        // t8-590: the permanent exiles itself with counters on it (`Defined$ Self`, battlefield to exile): planCards
        // hands the counters to planFromBattlefield.
        const bool selfExileCounters = !ctx.targeted && spec.defined == QLatin1String("Self") &&
                                       origin == QLatin1String(ZoneNames::TABLE) &&
                                       destination == QLatin1String(ZoneNames::EXILE);
        // T8-629: a targeted card returned from exile to the battlefield with counters (The Darkness Crystal):
        // planCards hands them to planFromExile. And a permanent the caster picks on the battlefield, exiled with
        // counters (The Master, Formed Anew): planPickFromBattlefield hands them to planFromBattlefield.
        const bool exileReturnCounters =
            ctx.targeted && origin == QLatin1String(ZoneNames::EXILE) && destination == QLatin1String(ZoneNames::TABLE);
        const bool battlefieldPickCounters =
            picking && !ctx.targeted && spec.defined.isEmpty() && origin == QLatin1String(ZoneNames::TABLE) &&
            destination == QLatin1String(ZoneNames::EXILE) && !spec.changeType.isEmpty();
        if (hasCounters && (!(handSelf || selfExileCounters || graveCounters || definedCounters ||
                              definedGraveCounters || chosenGraveCounters || chosenHandCounters ||
                              triggeredGraveCounters || selfGraveCounters || pickCounters || targetedExileCounters ||
                              searchCounters || exileReturnCounters || battlefieldPickCounters) ||
                            spec.withCountersType.isEmpty())) {
            return QStringLiteral("a move that adds counters is only resolved for this card leaving your hand or a "
                                  "targeted card returned from a graveyard; do it by hand");
        }
        // CHANGEZONE-V4: `Shuffle$ True` shuffles each owner's library after a targeted or Defined$ move from the
        // battlefield or a graveyard into a library (the library searches read it themselves); any other shape stays
        // manual.
        // An untargeted hand or graveyard pick into a library shuffles it itself (planChosen).
        const bool shufflePick =
            spec.shuffle && picking && spec.defined.isEmpty() && !spec.reorder &&
            destination == QLatin1String(ZoneNames::DECK) &&
            (origin == QLatin1String(ZoneNames::HAND) || origin == QLatin1String(ZoneNames::GRAVE) ||
             origin == QLatin1String(ZoneNames::SIDEBOARD));
        const bool shuffleAfter = spec.shuffle && origin != QLatin1String(ZoneNames::DECK) && !shufflePick;
        // DiscardedCards is not in the refused list below: planCards shuffles it in (it reads the paid discard).
        const bool shuffleOriginOk =
            origin == QLatin1String(ZoneNames::TABLE) || origin == QLatin1String(ZoneNames::GRAVE) ||
            origin == QLatin1String(ZoneNames::EXILE) ||
            (stackLink && origin == QLatin1String(ZoneNames::STACK)); // L474: shuffled in from the stack
        if (shuffleAfter && (destination != QLatin1String(ZoneNames::DECK) || !shuffleOriginOk ||
                             (!ctx.targeted && (spec.defined.isEmpty() ||
                                                (spec.defined == QLatin1String("Remembered") &&
                                                 origin != ZoneNames::TABLE && origin != ZoneNames::GRAVE) ||
                                                spec.defined == QLatin1String("Imprinted") ||
                                                spec.defined == QLatin1String("ChosenCard"))))) {
            return QStringLiteral(
                "this shuffles a library after the move, which the server only does for a targeted card or a "
                "Defined$ card moved from the battlefield or a graveyard; do it by hand");
        }
        // BLINK: `Origin$ All` is only read for a card the link names (a flicker's return, an imprinted card); there
        // is no zone name for it.
        const bool anyOrigin = !spec.origins.isEmpty() && spec.origins.first() == rules::ZoneMoveSpec::Zone::Any;
        if (anyOrigin && (ctx.targeted || spec.transformed || spec.defined.isEmpty())) {
            return QStringLiteral("ChangeZone from any zone is not resolved by the server yet");
        }
        // CHANGEZONE-STATIC: the final targeted / Defined$ move path applies a `StaticEffect$`, and so does planCards
        // for remembered, imprinted or chosen cards returned from a graveyard.
        if (!spec.staticEffect.isEmpty() &&
            (anyOrigin || handSelf || stackLink || spec.transformed || destination != QLatin1String(ZoneNames::TABLE) ||
             (origin != QLatin1String(ZoneNames::TABLE) && origin != QLatin1String(ZoneNames::GRAVE) &&
              !(origin == QLatin1String(ZoneNames::EXILE) && !ctx.targeted &&
                (spec.defined == QLatin1String("Remembered") || spec.defined == QLatin1String("Imprinted") ||
                 spec.defined == QLatin1String("ChosenCard")))) ||
             (!ctx.targeted &&
              (spec.defined.isEmpty() ||
               ((spec.defined == QLatin1String("Remembered") || spec.defined == QLatin1String("Imprinted") ||
                 spec.defined == QLatin1String("ChosenCard")) &&
                origin != QLatin1String(ZoneNames::GRAVE) && origin != QLatin1String(ZoneNames::EXILE)))))) {
            return QStringLiteral("this ChangeZone's StaticEffect$ is applied by hand");
        }
        if (spec.rememberTargets && (!ctx.targeted || !ctx.remembered)) {
            return QStringLiteral("this remembers targets the server can't follow; resolve it by hand");
        }
        if (spec.rememberLki && !ctx.remembered) {
            return QStringLiteral("this remembers the moved cards the server can't follow; resolve it by hand");
        }
        // A card named by the effect (Remembered, ExiledWith), or one leaving a graveyard, a library or a hand, may
        // change controller; so may an exiled card, picked (planChosen) or targeted (planCards moves it out of exile
        // with the taker).
        if (spec.gainControl &&
            (destination != QLatin1String(ZoneNames::TABLE) || !ctx.caster ||
             (spec.defined != QLatin1String("Remembered") && spec.defined != QLatin1String("ExiledWith") &&
              origin != QLatin1String(ZoneNames::GRAVE) && origin != QLatin1String(ZoneNames::DECK) &&
              origin != QLatin1String(ZoneNames::HAND) && !definedAnywhere &&
              !(origin == QLatin1String(ZoneNames::EXILE) &&
                (spec.defined.isEmpty() || spec.defined == QLatin1String("ChosenCard")))))) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        Server_Player *taker = spec.gainControl ? ctx.caster : nullptr;
        // A search of the library (planLibrarySearch) reads the named player itself when it plans the pick.
        const bool searchTaker = namedTaker && origin == QLatin1String(ZoneNames::DECK) && spec.defined.isEmpty();
        if (namedTaker && !searchTaker) {
            // Only a targeted or Defined$ card leaving a graveyard reads a named player.
            // t8-628: a remembered card found wherever an earlier link left it (`Origin$ All`) reads one too.
            const bool rememberedAnywhere = spec.defined == QLatin1String("Remembered") && definedAnywhere &&
                                            destination == QLatin1String(ZoneNames::TABLE) && !playerPick;
            // t8-684: a delayed trigger that carries the card and a player (Plague Reaver: `RememberObjects$ Targeted &
            // SacrificedCards`) returns the remembered card under the remembered player's control.
            const bool delayedTaker = controller == QLatin1String("DelayTriggerRemembered") &&
                                      spec.defined == QLatin1String("Remembered") && ctx.remembered &&
                                      origin == QLatin1String(ZoneNames::GRAVE) && !playerPick;
            if (!rememberedAnywhere && !delayedTaker &&
                (origin != QLatin1String(ZoneNames::GRAVE) || playerPick || (!ctx.targeted && spec.defined.isEmpty()) ||
                 spec.defined == QLatin1String("Remembered") || spec.defined == QLatin1String("ExiledWith"))) {
                return QStringLiteral("this ChangeZone is not resolved by the server yet");
            }
            QList<Server_Player *> named;
            if (controller == QLatin1String("ParentTarget")) {
                effecthandlers::parentTargetPlayers(ctx, named);
            } else if (const QString reason = definedresolver::resolvePlayers(
                           rules::PlayerSpec::parse(delayedTaker ? QStringLiteral("Remembered") : controller), ctx,
                           named);
                       !reason.isEmpty()) {
                return reason;
            }
            if (named.size() != 1 || named.first()->getConceded()) {
                return QStringLiteral("can't tell who gets control; resolve it by hand");
            }
            taker = named.first();
        }
        // FACEDOWN: only the graveyard-to-battlefield path below turns the card face down.
        // T8-466: or the untargeted pick from the caster's own hand (planChosen), Tezzeret's "put cards from your hand
        // onto the battlefield face down".
        const bool faceDownHandPick = origin == QLatin1String(ZoneNames::HAND) &&
                                      destination == QLatin1String(ZoneNames::TABLE) && !ctx.targeted &&
                                      spec.defined.isEmpty() && spec.origins.size() == 1 && !spec.gainControl;
        if (spec.faceDown && !faceDownHandPick &&
            (origin != QLatin1String(ZoneNames::GRAVE) || destination != QLatin1String(ZoneNames::TABLE) ||
             (!ctx.targeted && spec.defined.isEmpty()) || spec.defined == QLatin1String("Remembered"))) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        if (spec.transformed && !transformedGrave && (spec.defined != QLatin1String("Remembered") || ctx.targeted)) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        // CHOSEN-STATE: Imprint$ True keeps the moved cards on the source permanent (Defined$ Imprinted later); only a
        // pick from the hand or a targeted / Defined$ move from the battlefield or graveyard does it, with the source
        // still on the battlefield.
        Server_Card *imprintOn = nullptr;
        bool imprintOnSpell = false;
        if (spec.imprint) {
            Server_Card *source = ctx.sourcePermanent;
            const bool sourceOk =
                source && source->getZone() && source->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
            // Q2b: a spell that chose a library card keeps it in this resolve's imprint memory only (no permanent).
            const bool spellOk = !sourceOk && ctx.spell && !ctx.targeted &&
                                 spec.defined == QLatin1String("ChosenCard") &&
                                 origin == QLatin1String(ZoneNames::DECK);
            // T6-REMEMBER: an exile pick (no target, no Defined$, hidden, ChangeType$) applies the imprint itself
            // after the pick, below.
            const bool exilePickOk = !ctx.targeted && spec.hidden && !spec.changeType.isEmpty() &&
                                     !link.has(QStringLiteral("ValidTgts")) && spec.chooser.isEmpty() &&
                                     !link.has(QStringLiteral("DefinedPlayer")) &&
                                     origin == QLatin1String(ZoneNames::EXILE);
            // A card exiled by this targeted spell is imprinted in this resolve's memory only: a later link of the
            // same resolve returns it (Siren's Ruse).
            const bool targetedExileOk = ctx.targeted && origin == QLatin1String(ZoneNames::TABLE) &&
                                         destination == QLatin1String(ZoneNames::EXILE);
            // A hand pick by an ability whose source already left the battlefield as a cost (The Stone Brain,
            // Unmoored Ego) keeps the picked cards in this resolve's imprint memory for `Imprinted$Amount`.
            const bool sourceGoneHandPick = !sourceOk && !ctx.targeted && spec.defined.isEmpty() &&
                                            origin == ZoneNames::HAND && !spec.changeType.isEmpty();
            if (((!sourceOk && !spellOk && !targetedExileOk && !sourceGoneHandPick) && !exilePickOk) ||
                !ctx.remembered ||
                (!spec.defined.isEmpty() && spec.defined != QLatin1String("Targeted") &&
                 spec.defined != QLatin1String("Self") && spec.defined != QLatin1String("Remembered") && !spellOk) ||
                (!ctx.targeted && spec.defined.isEmpty() && origin != QLatin1String(ZoneNames::HAND) && !exilePickOk)) {
                return QStringLiteral("this imprints on a permanent the server can't follow; resolve it by hand");
            }
            imprintOn = sourceOk ? source : nullptr;
            imprintOnSpell = spellOk || targetedExileOk || sourceGoneHandPick;
        }
        const rules::DefinedSpec defined = rules::DefinedSpec::parse(spec.defined);
        if (!ctx.targeted && spec.defined == QLatin1String("Imprinted") && anyOrigin && ctx.remembered) {
            // `Origin$ All` on the imprinted cards: the first link kept them in this resolve's memory, and the
            // earlier link of the same resolve may still be about to move them (Siren's Ruse: exile it, then return
            // it). planCards reads the zone each card is in (or the exile a battlefield card is about to reach).
            return planCards(spec, ctx, ctx.remembered->imprinted, QString(), destination, libraryX(spec), out);
        }
        // t8-940: an imprinted set listed over the graveyard and exile (Queen Kayla bin-Kroog) is read from both zones
        // by the anywhere reader below; this one-zone read would refuse a card that sits in the other zone.
        const bool imprintedZoneList =
            spec.defined == QLatin1String("Imprinted") && definedAnywhere && spec.origins.size() > 1;
        if (!ctx.targeted && !imprintedZoneList &&
            (spec.defined == QLatin1String("Imprinted") || spec.defined == QLatin1String("ChosenCard") ||
             spec.defined == QLatin1String("ExiledWith") || defined.kind == rules::DefinedSpec::ValidGraveyard ||
             defined.kind == rules::DefinedSpec::ValidZone) &&
            (origin == QLatin1String(ZoneNames::EXILE) || origin == QLatin1String(ZoneNames::GRAVE))) {
            QList<EffectTarget> named;
            if (const QString reason = definedresolver::resolveCards(defined, ctx, origin, named); !reason.isEmpty()) {
                return reason;
            }
            QList<Server_Card *> cards;
            for (const EffectTarget &each : named) {
                cards.append(each.card);
            }
            // t8-1039: the "may" about the card an earlier step imprinted and showed in exile. The resolver paused
            // before this link, so the card is shown and its gate was read on that board; "no" moves nothing.
            if (rules::asksImprintedExileMove(link) && !cards.isEmpty()) {
                QStringList names;
                for (const Server_Card *each : std::as_const(cards)) {
                    names.append(each->getName());
                }
                const QString to = link.param(QStringLiteral("Destination")).trimmed();
                const QString where = to == QLatin1String("Hand")          ? QStringLiteral("into your hand")
                                      : to == QLatin1String("Battlefield") ? QStringLiteral("onto the battlefield")
                                                                           : QStringLiteral("into your graveyard");
                PromptSpec may;
                may.kind = PromptSpec::Confirm;
                may.text = QStringLiteral("Put %1 %2?").arg(names.join(QStringLiteral(", ")), where);
                may.options = {{QStringLiteral("yes"), QStringLiteral("Yes")},
                               {QStringLiteral("no"), QStringLiteral("No")}};
                if (!ctx.ask) {
                    // nobody can be asked the "may" here: refused rather than planned as a decline
                    return QStringLiteral("zone:Imprinted.may-unasked: %1 may be moved; resolve it by hand")
                        .arg(names.join(QStringLiteral(", ")));
                }
                QStringList keys;
                if (!ctx.ask(may, keys) || keys.value(0) != QLatin1String("yes")) {
                    return {}; // declined: the card stays in exile
                }
            }
            return planCards(spec, ctx, cards, origin, destination, libraryX(spec), out);
        }
        // T8-778: imprinted cards going to the bottom of the library are placed by the same planner.
        if (!ctx.targeted &&
            (spec.defined == QLatin1String("Remembered") || spec.defined == QLatin1String("TopOfLibrary") ||
             spec.defined == QLatin1String("BottomOfLibrary") ||
             (spec.defined == QLatin1String("Imprinted") && rules::isRandomLibraryBottom(link))) &&
            origin == QLatin1String(ZoneNames::DECK)) {
            return effecthandlers::planLibraryRemembered(link, spec, ctx, out);
        }
        const bool rememberedLeaves =
            !ctx.targeted && spec.defined == QLatin1String("Remembered") && origin == QLatin1String(ZoneNames::TABLE);
        if (!rememberedLeaves && !ctx.targeted && spec.defined == QLatin1String("Remembered")) {
            return planRemembered(link, spec, ctx, origin, destination, libraryX(spec), out, taker);
        }
        if (anyOrigin && spec.defined.isEmpty()) {
            return QStringLiteral("ChangeZone from any zone is not resolved by the server yet");
        }
        if (!ctx.targeted && spec.defined.isEmpty() && spec.changeType.isEmpty() &&
            origin == QLatin1String(ZoneNames::TABLE) && destination == QLatin1String(ZoneNames::EXILE)) {
            return planSelfExile(link, spec, ctx, out);
        }
        // KW-NINJUTSU: the source card itself, in its owner's hand, goes to the battlefield (tapped, attacking).
        if (handSelf && destination == QLatin1String(ZoneNames::TABLE)) {
            return planSelfFromHand(spec, ctx, origin, destination, out);
        }
        // param:ChangeZone.Attacking (non-KW-NINJUTSU): a hand/graveyard pick (planChosen, below) and the
        // Remembered$/ExiledWith$ paths (planRemembered/planCards, already returned above) read spec.attacking
        // themselves; a plain targeted or Defined$ Self return from a graveyard attacks after the moves below. Any
        // other shape stays manual.
        const bool attackingSupported =
            (picking && spec.defined.isEmpty() && destination == QLatin1String(ZoneNames::TABLE) &&
             (origin == QLatin1String(ZoneNames::HAND) || origin == QLatin1String(ZoneNames::GRAVE))) ||
            (!playerPick && plainReturnAttacks(link, spec, ctx.targeted, origin, destination)) ||
            (attackingTriggeredTarget && ctx.targeted && origin == QLatin1String(ZoneNames::GRAVE) &&
             destination == QLatin1String(ZoneNames::TABLE));
        if (attackingDefenderOrPw &&
            !(picking && spec.defined.isEmpty() && destination == QLatin1String(ZoneNames::TABLE) &&
              origin == QLatin1String(ZoneNames::HAND))) {
            return QStringLiteral("Attacking$ naming the defending player or a planeswalker is only resolved for a "
                                  "hand pick onto the battlefield");
        }
        if ((spec.attacking || attackingTriggeredDefender || attackingTriggeredTarget) && !attackingSupported) {
            return QStringLiteral("Attacking$ is only resolved for a card entering the battlefield from a hand or "
                                  "graveyard pick, a plain return from a graveyard, or a "
                                  "Remembered$/ExiledWith$ move");
        }
        // DEFINED-S1: the card(s) come from Defined$ (Self, Targeted, Enchanted, Equipped) instead of an arrow of
        // this link, then move exactly like targeted ones.
        QList<EffectTarget> named;
        const bool useDefined = (!ctx.targeted || auxiliaryPlayerTarget) && !spec.defined.isEmpty();
        if (useDefined) {
            const bool exileSelf = spec.defined == QLatin1String("Self") && origin == QLatin1String(ZoneNames::EXILE);
            // Q2b: a named card (ChosenCard or Imprinted) leaves the library.
            const bool libraryDefined =
                origin == QLatin1String(ZoneNames::DECK) &&
                (spec.defined == QLatin1String("ChosenCard") || spec.defined == QLatin1String("Imprinted"));
            // A zone-scoped `Valid<Zone>` form names the cards of that zone, so the move works from it.
            const QString originWord = origin == QLatin1String(ZoneNames::HAND)    ? QStringLiteral("Hand")
                                       : origin == QLatin1String(ZoneNames::EXILE) ? QStringLiteral("Exile")
                                       : origin == QLatin1String(ZoneNames::DECK)  ? QStringLiteral("Library")
                                                                                   : QString();
            const bool zoneDefined =
                defined.kind == rules::DefinedSpec::ValidZone && !originWord.isEmpty() && defined.zone == originWord;
            if (origin != QLatin1String(ZoneNames::TABLE) && origin != QLatin1String(ZoneNames::GRAVE) && !handSelf &&
                !exileSelf && !libraryDefined && !definedAnywhere && !zoneDefined) {
                return QStringLiteral("ChangeZone from %1 is not resolved by the server yet")
                    .arg(link.param(QStringLiteral("Origin")));
            }
            if (!defined.reasons(QStringLiteral("ChangeZone"), true).isEmpty()) {
                return QStringLiteral("Defined$ %1 is not resolved by the server yet").arg(spec.defined);
            }
            if (spec.defined == QLatin1String("Self") && origin == QLatin1String(ZoneNames::TABLE) &&
                spec.origins.size() == 1) {
                if (const std::optional<QString> gone = planGoneSource(link, spec, ctx, out)) {
                    return *gone;
                }
            }
            const TriggerEventRecord *event =
                triggeredGrave && ctx.spell && ctx.spell->isOfferedTrigger() ? &ctx.spell->getOfferedEvent() : nullptr;
            if (event && event->newCardZoneChanges >= 0) {
                // CR 400.7: only the object it became is returned. Once it has left that graveyard, nothing happens.
                Server_Card *card = event->newCardPtr();
                Server_CardZone *zone = card ? card->getZone() : nullptr;
                auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                if (!holder || zone->getName() != QLatin1String(ZoneNames::GRAVE)) {
                    forgetOthers(spec, ctx);
                    return {};
                }
                named.append({nullptr, card, holder});
            } else if (rememberedLeaves) {
                if (const QString reason = rememberedOnBattlefield(ctx, named); !reason.isEmpty()) {
                    return reason;
                }
                if (named.isEmpty()) {
                    forgetOthers(spec, ctx);
                    return {}; // none of them is still there: nothing happens (CR 603.7c)
                }
            } else if (defined.kind == rules::DefinedSpec::Enchanted && origin == QLatin1String(ZoneNames::GRAVE) &&
                       ctx.sourcePermanent && !ctx.sourcePermanent->getParentCard() &&
                       ctx.sourcePermanent->getEnchantedGraveCardId() >= 0) {
                // GRAVE-HOST: an Aura that entered attached to a graveyard card (Animate Dead) returns that card. Once
                // it has left that graveyard there is nothing to return, and the Aura is binned by the SBA (CR 400.7).
                Server_Card *hostCard =
                    ctx.game ? serverrules::graveyardHostCard(ctx.game, ctx.sourcePermanent) : nullptr;
                auto *hostOwner = hostCard && hostCard->getZone()
                                      ? qobject_cast<Server_Player *>(hostCard->getZone()->getPlayer())
                                      : nullptr;
                if (!hostCard || !hostOwner) {
                    forgetOthers(spec, ctx);
                    return {};
                }
                named.append({nullptr, hostCard, hostOwner});
            } else if (const QString reason =
                           // #2547: one listed origin names the zone the card is read from, so a zone-scoped form
                           // (ValidHand, ValidGraveyard) keeps its zone and a named card must be in it. Only no origin
                           // or a list of several reads the card wherever it is.
                       definedAnywhere && (spec.origins.size() != 1 || anyOrigin)
                           ? definedresolver::resolveCardsAnywhere(defined, ctx, named)
                           : definedresolver::resolveCards(defined, ctx, origin, named);
                       !reason.isEmpty()) {
                return reason;
            }
            // T8-910: the source card named by a two-zone origin has left both zones: nothing to move (CR 400.7).
            // Only when the listed origins are exactly Graveyard and Exile: a list that also reads Hand (or Any) still
            // moves a named card that sits there.
            if (definedAnywhere && spec.origins.size() == 2 &&
                spec.origins.contains(rules::ZoneMoveSpec::Zone::Graveyard) &&
                spec.origins.contains(rules::ZoneMoveSpec::Zone::Exile) && named.size() == 1 && named.first().card &&
                named.first().card->getZone() &&
                named.first().card->getZone()->getName() != QLatin1String(ZoneNames::GRAVE) &&
                named.first().card->getZone()->getName() != QLatin1String(ZoneNames::EXILE)) {
                forgetOthers(spec, ctx);
                return {};
            }
            // ZONE-SELF: the source card returns from exile like a remembered one.
            if (exileSelf) {
                Server_Card *card = named.first().card;
                forgetOthers(spec, ctx);
                if (spec.rememberChanged && ctx.remembered) {
                    ctx.remembered->cards.append(card);
                    ctx.remembered->produced = true;
                }
                return planCards(spec, ctx, {card}, origin, destination, libraryX(spec), out);
            }
        }
        // T8-308 s1: one pick across the battlefield, hand (and graveyard) for each acting player; the pick asks first.
        if (!useDefined && acrossBattlefield) {
            return effecthandlers::planForChoosers(link, ctx, [&](Server_Player *who, const EffectPlanContext &inner) {
                return planChosen(link, spec, inner, origin, destination, libraryX(spec), out, nullptr, who);
            });
        }
        if (!useDefined && picking && origin == QLatin1String(ZoneNames::TABLE) && !spec.changeType.isEmpty()) {
            if (link.has(QStringLiteral("DefinedPlayer")) || link.has(QStringLiteral("Chooser")) || playerPick) {
                return effecthandlers::planForChoosers(
                    link, ctx, [&](Server_Player *who, const EffectPlanContext &inner) {
                        return planPickFromBattlefield(link, spec, inner, destination, libraryX(spec), out, who);
                    });
            }
            return planPickFromBattlefield(link, spec, ctx, destination, libraryX(spec), out);
        }
        if (!useDefined && picking && origin == QLatin1String(ZoneNames::HAND)) {
            QList<Server_Card *> moved;
            const QString reason =
                effecthandlers::planForChoosers(link, ctx, [&](Server_Player *who, const EffectPlanContext &inner) {
                    return planChosen(link, spec, inner, origin, destination, libraryX(spec), out, &moved, who);
                });
            if (reason.isEmpty() && (imprintOn || imprintOnSpell)) {
                imprint(ctx, imprintOn, moved, out, spec.imprintLast);
            }
            return reason;
        }
        if (!useDefined && picking && origin == QLatin1String(ZoneNames::GRAVE)) {
            return effecthandlers::planForChoosers(link, ctx, [&](Server_Player *who, const EffectPlanContext &inner) {
                return planChosen(link, spec, inner, origin, destination, libraryX(spec), out, nullptr, who);
            });
        }
        // A wish: an untargeted pick out of the caster's sideboard ("outside the game"), to the hand, a library or
        // exile (planChosen reads it like a hand pick; the sideboard is a hidden zone addressed by position).
        // The cards are revealed (T8-308-S3: no Destination$) or an opponent chooses among them (Chooser$ Opponent).
        if (!useDefined && picking && !ctx.targeted && origin == QLatin1String(ZoneNames::SIDEBOARD) &&
            (spec.chooser.isEmpty() || rules::chooserNamesOnePlayer(spec.chooser)) &&
            !link.has(QStringLiteral("DefinedPlayer"))) {
            return planChosen(link, spec, ctx, origin, destination, libraryX(spec), out);
        }
        // ZONE-EXILE-PICK: an untargeted hidden pick from exile (or the command zone). planChosen reads Chooser$ itself
        // (chooserOrAsk); a Chooser$ naming several players stays manual.
        // t8-941: `DefinedPlayer$ TriggeredPlayer` (Omen Machine, Dimensional Breach): the trigger's player owns the
        // exile pool and makes the pick (the checker reads only that player, with no other chooser).
        if (!useDefined && picking && !ctx.targeted && origin == QLatin1String(ZoneNames::EXILE) && spec.hidden &&
            rules::PlayerSpec::parse(link.param(QStringLiteral("DefinedPlayer"))).kind ==
                rules::PlayerSpec::Kind::TriggeredPlayer &&
            (spec.chooser.isEmpty() || spec.chooser == QLatin1String("TriggeredPlayer"))) {
            QList<Server_Card *> moved;
            const QString reason =
                effecthandlers::planForChoosers(link, ctx, [&](Server_Player *who, const EffectPlanContext &inner) {
                    return planChosen(link, spec, inner, origin, destination, libraryX(spec), out, &moved, who);
                });
            if (reason.isEmpty() && spec.imprint && ctx.remembered) {
                imprint(ctx, imprintOn, moved, out, spec.imprintLast);
            }
            return reason;
        }
        if (!useDefined && picking && !ctx.targeted && (origin == QLatin1String(ZoneNames::EXILE) || commandPick) &&
            spec.hidden && !link.has(QStringLiteral("DefinedPlayer"))) {
            if (!spec.chooser.isEmpty() && !rules::chooserNamesOnePlayer(spec.chooser)) {
                return QStringLiteral("ChangeZone from Exile with Chooser$ %1 is not supported yet").arg(spec.chooser);
            }
            QList<Server_Card *> moved;
            const QString reason = planChosen(link, spec, ctx, origin, destination, libraryX(spec), out, &moved);
            // T6-REMEMBER: `Imprint$ True` keeps the picked cards on the source (Anzrag's Rampage animates them). A
            // spell has no permanent, so the resolve's own imprint memory is enough.
            if (reason.isEmpty() && spec.imprint && ctx.remembered) {
                imprint(ctx, imprintOn, moved, out, spec.imprintLast);
            }
            return reason;
        }
        if (imprintOn && !useDefined && !ctx.targeted) {
            return QStringLiteral("this imprints on a permanent the server can't follow; resolve it by hand");
        }
        // T8-952: the sideboard-or-exile pick reads its pool in planChosen (origin is the sideboard).
        if (!useDefined && picking && sideOrExile) {
            return planChosen(link, spec, ctx, origin, destination, libraryX(spec), out);
        }
        // Q2b: a two-zone own pick reads its pool in planChosen, whichever of the zones comes first.
        if (!useDefined && picking && ownTwoZone) {
            return planChosen(link, spec, ctx, origin, destination, libraryX(spec), out);
        }
        if (!useDefined && (!ctx.targeted || playerPick) && origin == QLatin1String(ZoneNames::DECK)) {
            return effecthandlers::planLibrarySearch(link, spec, ctx, out);
        }
        if (!ctx.targeted && !useDefined) {
            return QStringLiteral("a ChangeZone without a target is not resolved by the server yet");
        }
        const int baseX = !spec.hasAlternative && spec.hasLibraryPosition && spec.libraryPosition >= 1
                              ? spec.libraryPosition
                              : libraryX(spec);
        const bool altDeciderOk =
            spec.alternativeDecider.isEmpty() || spec.alternativeDecider == QLatin1String("TargetedOwner");
        if (spec.hasAlternative &&
            (destination != QLatin1String(ZoneNames::DECK) || !altDeciderOk || spec.libraryPositionAlternative < -1)) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        Server_Card *untilHost = nullptr;
        if (spec.untilHostLeaves) {
            // CHANGEZONE-DURATION: a targeted or Defined$ battlefield-to-exile move reads it here (the picks above).
            if (origin != QLatin1String(ZoneNames::TABLE) || destination != QLatin1String(ZoneNames::EXILE)) {
                return QStringLiteral("this ChangeZone is not resolved by the server yet");
            }
            untilHost = ctx.sourcePermanent;
            if (!effectsupport::sourceStaysOnBattlefield(ctx)) {
                return QStringLiteral(
                    "the source has left the battlefield, so nothing is exiled (it would never return); "
                    "resolve it by hand");
            }
        }
        // `ThisDefinedAndTgts$ Self` may run with no target at all (TargetMin$ 0): the source joins below, so the
        // single-target fallback must not invent a targetless entry that would be refused as a player arrow.
        QList<EffectTarget> targets =
            useDefined ? named
                       : (!ctx.targets.isEmpty()
                              ? ctx.targets
                              : (spec.sourceMovesToo
                                     ? QList<EffectTarget>()
                                     : QList<EffectTarget>{{ctx.targetPlayer, ctx.targetCard, ctx.targetController}}));
        if (!spec.targetsController.isEmpty()) {
            // CHANGEZONE-V6: "target card in that player's graveyard": every target is in a named player's zone.
            if (!ctx.targeted || useDefined) {
                return QStringLiteral("this ChangeZone is not resolved by the server yet");
            }
            QList<Server_Player *> named;
            if (spec.targetsController == QLatin1String("ParentTarget")) {
                effecthandlers::parentTargetPlayers(ctx, named);
            } else if (const QString reason = definedresolver::resolvePlayers(
                           rules::PlayerSpec::parse(spec.targetsController), ctx, named);
                       !reason.isEmpty()) {
                return reason;
            }
            // An illegal target is dropped like any other target that no longer matches (CR 608.2b); a link
            // left with fewer than its minimum still refuses, so nothing half-done happens.
            QList<EffectTarget> kept;
            QStringList skipped;
            for (const EffectTarget &each : targets) {
                if (each.card && named.contains(each.controller)) {
                    kept.append(each);
                } else {
                    skipped.append(each.card && effectsupport::isPublicCard(each.card)
                                       ? nameOf(each.card)
                                       : QStringLiteral("a hidden card"));
                }
            }
            int minTargets = 1;
            if (!effectsupport::amountOf(link, QStringLiteral("TargetMin"), ctx, &minTargets, QStringLiteral("1"))) {
                minTargets = 1;
            }
            if (int(kept.size()) < minTargets) {
                return QStringLiteral(
                    "every target must be in the zone of the player the spell names; change an arrow");
            }
            if (!skipped.isEmpty()) {
                const QString reason =
                    skipped.size() == 1
                        ? QStringLiteral("%1 was outside the zone of the player this effect names and was skipped; "
                                         "change the arrow")
                              .arg(skipped.first())
                        : QStringLiteral("%1 were outside the zone of the player this effect names and were skipped; "
                                         "change the arrows")
                              .arg(skipped.join(QStringLiteral(", ")));
                out.effects.append(
                    std::make_shared<DroppedTargetNoticeEffect>(ctx.game, ctx.caster, ctx.sourceLabel(), reason));
            }
            targets = kept;
        }
        if (!spec.maxTotalTargetCmc.isEmpty()) {
            // MaxTotalTargetCMC: the targets' total mana value may not pass the limit. Nothing has moved yet, so a
            // refusal changes nothing. A target that went illegal is already out of `targets` (CR 608.2b: only the
            // legal ones are acted on), so it does not count; a limit or a mana value the server can't work out
            // refuses.
            if (!ctx.targeted || useDefined) {
                return QStringLiteral("this ChangeZone is not resolved by the server yet");
            }
            int limit = 0;
            if (!effectsupport::evalAmount(spec.maxTotalTargetCmc, ctx, &limit)) {
                return QStringLiteral("can't work out the mana value limit of the targets; resolve it by hand");
            }
            int total = 0;
            for (const EffectTarget &each : targets) {
                int value = 0;
                if (!each.card) {
                    return QStringLiteral("this spell targets a card, not a player");
                }
                if (!manaValueForLimit(ctx, each.card, value)) {
                    return QStringLiteral("can't tell the mana value of %1; resolve it by hand")
                        .arg(each.card->getName());
                }
                total += value;
            }
            if (total > std::max(limit, 0)) {
                return QStringLiteral("the targets' total mana value is %1, over the limit of %2; change an arrow")
                    .arg(total)
                    .arg(std::max(limit, 0));
            }
        }
        if (spec.targetsWithDifferentCmc) {
            // TargetsWithDifferentCMC: every remaining legal target must have a known, distinct mana value.
            if (!ctx.targeted || useDefined) {
                return QStringLiteral("this ChangeZone is not resolved by the server yet");
            }
            QSet<int> seenCmcs;
            for (const EffectTarget &each : targets) {
                if (!each.card) {
                    return QStringLiteral("this spell targets a card, not a player");
                }
                int value = 0;
                if (!manaValueForLimit(ctx, each.card, value)) {
                    const QString reason =
                        QStringLiteral("can't tell the mana value of %1; resolve it by hand").arg(each.card->getName());
                    gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                           reason, QStringLiteral("resolve"));
                    return reason;
                }
                if (seenCmcs.contains(value)) {
                    const QString reason = QStringLiteral("targets must have different mana values; change an arrow");
                    gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                           reason, QStringLiteral("resolve"));
                    return reason;
                }
                seenCmcs.insert(value);
            }
        }
        if (!spec.maxTotalTargetPower.isEmpty()) {
            // MaxTotalTargetPower: like MaxTotalTargetCMC, the targets' total power may not pass the limit.
            if (!ctx.targeted || useDefined) {
                return QStringLiteral("this ChangeZone is not resolved by the server yet");
            }
            int limit = 0;
            if (!effectsupport::evalAmount(spec.maxTotalTargetPower, ctx, &limit)) {
                return QStringLiteral("can't work out the power limit of the targets; resolve it by hand");
            }
            int total = 0;
            for (const EffectTarget &each : targets) {
                int value = 0;
                if (!each.card) {
                    return QStringLiteral("this spell targets a card, not a player");
                }
                if (!powerForLimit(ctx, each.card, value)) {
                    return QStringLiteral("can't tell the power of %1; resolve it by hand").arg(each.card->getName());
                }
                total += value;
            }
            if (total > std::max(limit, 0)) {
                return QStringLiteral("the targets' total power is %1, over the limit of %2; change an arrow")
                    .arg(total)
                    .arg(std::max(limit, 0));
            }
        }
        if (spec.targetsWithSameCreatureType) {
            // TargetsWithSameCreatureType: every target must share a creature type with the others.
            if (!ctx.targeted || useDefined || targets.size() < 2) {
                return QStringLiteral("this ChangeZone is not resolved by the server yet");
            }
            QSet<QString> shared;
            bool first = true;
            for (const EffectTarget &each : targets) {
                if (!each.card) {
                    return QStringLiteral("this spell targets a card, not a player");
                }
                const QSet<QString> types = creatureSubtypesForLimit(ctx, each.card);
                if (types.isEmpty()) {
                    return QStringLiteral("can't tell the creature types of %1; resolve it by hand")
                        .arg(each.card->getName());
                }
                if (first) {
                    shared = types;
                    first = false;
                } else {
                    shared.intersect(types);
                }
            }
            if (shared.isEmpty()) {
                return QStringLiteral("the targets must share a creature type; change an arrow");
            }
        }
        if (spec.targetsWithDifferentNames) {
            // TargetsWithDifferentNames: no two targets may share a name.
            if (!ctx.targeted || useDefined) {
                return QStringLiteral("this ChangeZone is not resolved by the server yet");
            }
            QSet<QString> seenNames;
            for (const EffectTarget &each : targets) {
                if (!each.card) {
                    return QStringLiteral("this spell targets a card, not a player");
                }
                const QString name = ctx.library->realName(each.card->getName());
                if (seenNames.contains(name)) {
                    return QStringLiteral("targets must have different names; change an arrow");
                }
                seenNames.insert(name);
            }
        }
        if (spec.sourceMovesToo) {
            // `ThisDefinedAndTgts$ Self`: the source is no target, so no target check applies to it. When it has left
            // the zone the link works on (or is phased out), only the targets move; when it is a target, it moves once.
            // `ParentTarget`: the card the parent link targeted moves instead of the source (Don & Leo).
            if (!ctx.targeted || useDefined || playerPick || !ctx.spell || !ctx.spell->isOfferedTrigger()) {
                return QStringLiteral("this ChangeZone is not resolved by the server yet");
            }
            const auto alreadyTargeted = [&](const Server_Card *card) {
                return std::any_of(targets.cbegin(), targets.cend(),
                                   [&](const EffectTarget &each) { return each.card == card; });
            };
            if (spec.sourceMovesTooForm == QLatin1String("ParentTarget")) {
                for (const EffectTarget &each : ctx.parentTargets) {
                    if (!each.card) {
                        continue;
                    }
                    Server_CardZone *zone = each.card->getZone();
                    auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                    if (holder && zone->getName() == origin && !each.card->getPhasedOut() &&
                        !alreadyTargeted(each.card)) {
                        targets.append({each.player, each.card, holder});
                    }
                }
            } else {
                Server_Card *source = ctx.sourcePermanent;
                if (!source) {
                    // A token that is gone, or an ability put back by an undo of this move: the two can't be told
                    // apart.
                    return QStringLiteral(
                        "the server lost track of the card this ability came from; resolve it by hand");
                }
                Server_CardZone *zone = source->getZone();
                auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                if (holder && zone->getName() == origin && !source->getPhasedOut() && !alreadyTargeted(source)) {
                    targets.append({nullptr, source, holder});
                }
            }
        }
        // CHANGEZONE-ATTACHED: the permanent `AttachedTo$` names, found while the card is still in the graveyard.
        Server_Card *attachHost = nullptr;
        Server_Player *attachController = nullptr;
        // The card that set the trigger off: a card that left the battlefield is the object it became (LKI-TRIGGERED).
        Server_Card *triggerCard = ctx.triggeredCard;
        if (!triggerCard && ctx.spell && ctx.spell->isOfferedTrigger()) {
            triggerCard = ctx.spell->getOfferedEvent().newCardPtr();
        }
        if (!spec.attachedTo.isEmpty()) {
            if (spec.attachedTo == QLatin1String("ParentTarget")) {
                if (ctx.parentTargets.size() == 1) {
                    attachHost = ctx.parentTargets.first().card;
                }
            } else if (spec.attachedTo == QLatin1String("TriggeredCardLKICopy")) {
                attachHost = ctx.triggeredCard;
            } else if (spec.attachedTo == QLatin1String("Self")) {
                attachHost = ctx.sourcePermanent;
            } else if (spec.attachedTo == QLatin1String("Valid Creature.EnchantedBy")) {
                // t8-933: the creature the source Aura enchants as the trigger resolves; none leaves it to hand.
                attachHost = ctx.sourcePermanent ? ctx.sourcePermanent->getParentCard() : nullptr;
            } else if (spec.attachedTo == QLatin1String("ChosenCard")) {
                QList<EffectTarget> chosen;
                if (const QString reason =
                        definedresolver::resolveCards(rules::DefinedSpec::parse(spec.attachedTo), ctx, origin, chosen);
                    !reason.isEmpty()) {
                    return reason;
                }
                if (chosen.size() == 1) {
                    attachHost = chosen.first().card;
                }
            } else if (spec.attachedTo == QLatin1String("DelayTriggerRememberedLKI") && ctx.remembered) {
                // The card the delayed trigger carries (the creature returned by the earlier link).
                for (Server_Card *card : ctx.remembered->cards) {
                    if (card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                        if (attachHost) {
                            attachHost = nullptr; // several candidates: can't tell which one
                            break;
                        }
                        attachHost = card;
                    }
                }
            } else if (targets.size() == 1 && targets.first().card && ctx.caster &&
                       rules::ValidSelector::parse(spec.attachedTo).isSupported() && (ctx.targeted || useDefined) &&
                       (!spec.attachedTo.contains(QLatin1String("TriggeredCardLKICopy")) || triggerCard)) {
                // CARD-HOST: `AttachedTo$ Creature.YouCtrl`: the caster picks, among the permanents the selector names
                // that can host the returning card, the one it enters attached to. One host is taken unasked.
                const rules::ValidSelector hostSelector = rules::ValidSelector::parse(spec.attachedTo);
                Server_Card *returning = targets.first().card;
                // `sharesCreatureTypeWith TriggeredCardLKICopy` reads the card that set the trigger off.
                const serverrules::RefCardsScope hostRefs(nullptr, false, triggerCard, triggerCard != nullptr);
                struct HostChoice
                {
                    Server_Card *card;
                    Server_Player *controller;
                };
                QMap<QString, HostChoice> byKey;
                PromptSpec prompt;
                prompt.kind = PromptSpec::PickCards;
                prompt.responderId = ctx.caster->getPlayerId();
                prompt.min = 1;
                prompt.max = 1;
                prompt.text = QStringLiteral("Choose a permanent to attach %1 to").arg(nameOf(returning));
                for (Server_Player *p : ctx.players) {
                    for (Server_Card *permanent : serverrules::permanentsOf(p)) {
                        if (permanent->isOfferedTrigger() || permanent->getFaceDown() || permanent == returning) {
                            continue;
                        }
                        const rules::Match m =
                            hostSelector.matches(serverrules::factsOf(*ctx.library, permanent, p == ctx.caster));
                        if (m == rules::Match::Unknown) {
                            return QStringLiteral("can't tell whether %1 can host the card; attach it by hand")
                                .arg(nameOf(permanent));
                        }
                        if (m != rules::Match::Yes) {
                            continue;
                        }
                        bool unsure = false;
                        if (!effecthandlers::attachedToRefusal(ctx, returning,
                                                               taker ? taker : targets.first().controller, permanent, p,
                                                               nullptr, &unsure)
                                 .isEmpty()) {
                            if (unsure) {
                                return QStringLiteral("can't tell whether %1 can host the card; attach it by hand")
                                    .arg(nameOf(permanent));
                            }
                            continue;
                        }
                        PromptOption option;
                        option.key = QStringLiteral("c%1:%2").arg(p->getPlayerId()).arg(permanent->getId());
                        option.label = nameOf(permanent);
                        option.playerId = p->getPlayerId();
                        option.zoneName = ZoneNames::TABLE;
                        option.cardId = permanent->getId();
                        prompt.options.append(option);
                        byKey.insert(option.key, {permanent, p});
                        if (prompt.options.size() > 40) {
                            return QStringLiteral("too many permanents can host the card; attach it by hand");
                        }
                    }
                }
                if (prompt.options.isEmpty()) {
                    return QStringLiteral("no permanent can host %1; resolve it by hand").arg(nameOf(returning));
                }
                QString chosenKey;
                if (prompt.options.size() == 1) {
                    chosenKey = prompt.options.first().key;
                } else {
                    QStringList keys;
                    if (!ctx.ask(prompt, keys)) {
                        return {}; // the question is pending
                    }
                    chosenKey = keys.first();
                }
                attachHost = byKey.value(chosenKey).card;
            }
            attachController = attachHost && attachHost->getZone() &&
                                       attachHost->getZone()->getName() == QLatin1String(ZoneNames::TABLE)
                                   ? qobject_cast<Server_Player *>(attachHost->getZone()->getPlayer())
                                   : nullptr;
            if (!attachHost || !attachController) {
                return QStringLiteral("the permanent to attach to is gone or can't be told; resolve it by hand");
            }
        }
        // CHANGEZONE-HOST: the player `AttachedToPlayer$` names, found while the card is still in the graveyard. A
        // search attached to a player is planned elsewhere; here only the return of the card itself reads it.
        Server_Player *attachPlayer = nullptr;
        if (spec.attachedToPlayer == QLatin1String("ParentTarget") && ctx.parentTargets.size() == 1) {
            attachPlayer = ctx.parentTargets.first().player;
        }
        forgetOthers(spec, ctx);
        QList<Server_Player *> positionOwners;
        QList<PreMoveEnterItem> enterItems;
        // Z6: `Optional$ You|True` on a targeted move: after targeting, the caster may still decline (Sword of Light
        // and Shadow). Asked once; ctx.ask keeps the answer, so a re-plan asks nothing again.
        {
            const QString optional = link.param(QStringLiteral("Optional")).trimmed();
            const bool allCards = std::all_of(targets.cbegin(), targets.cend(),
                                              [](const EffectTarget &each) { return each.card != nullptr; });
            // T8-908: with `Chooser$ TargetedController` the targeted card's controller was asked before the plan
            // (server_card_effects.cpp); the caster has no "may" of their own.
            const bool controllerAnswered =
                link.param(QStringLiteral("Chooser")).trimmed() == QLatin1String("TargetedController");
            if (!targets.isEmpty() && allCards && ctx.caster && !controllerAnswered &&
                (optional == QLatin1String("True") || optional == QLatin1String("You"))) {
                PromptSpec may = confirmPrompt(ctx.caster->getPlayerId(), QStringLiteral("Move the targeted card(s)?"));
                QStringList keys;
                if (!ctx.ask(may, keys)) {
                    return {}; // the resolver reports the question
                }
                if (keys.value(0) != QLatin1String("yes")) {
                    return {}; // declined: nothing moves, the chain goes on
                }
            }
        }
        // T8-953: a stack link that also names the graveyard (Endless Detour: `Origin$ Battlefield,Stack,Graveyard`)
        // takes a graveyard card out of its owner's graveyard the way a plain graveyard move does.
        const bool graveListed = stackLink && spec.origins.contains(rules::ZoneMoveSpec::Zone::Graveyard);
        auto graveTargetOfStackLink = [&](const Server_Card *card) {
            return graveListed && card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::GRAVE);
        };
        for (const EffectTarget &each : targets) {
            if (!each.card) {
                return QStringLiteral("this spell targets a card, not a player");
            }
            if ((spec.rememberChanged || spec.rememberTargets || spec.rememberLki) && ctx.remembered &&
                !ctx.remembered->cards.contains(each.card)) {
                ctx.remembered->cards.append(
                    each.card); // remembered once the move is planned (it may still be refused)
                ctx.remembered->produced = true;
            }
            int x = baseX;
            if (baseX >= 1) {
                // Two cards put N down in one library would not each land N from the top: the first is pushed down.
                Server_Player *libraryOwner = nullptr;
                if (const QString reason = findOwner(ctx.game, each.card, each.controller, libraryOwner);
                    !reason.isEmpty()) {
                    return reason;
                }
                if (positionOwners.contains(libraryOwner)) {
                    return QStringLiteral("several cards put into one library at a set position; resolve it by hand");
                }
                positionOwners.append(libraryOwner);
            }
            if (spec.hasAlternative) {
                // CHANGEZONE-V2: "its owner puts it on the top or bottom of their library".
                if (const QString reason = askOwnerPosition(spec, ctx, each, x); !reason.isEmpty() || x == kNoAnswer) {
                    return reason;
                }
            }
            if (stackLink && each.card->getZone() &&
                each.card->getZone()->getName() == QLatin1String(ZoneNames::STACK)) {
                QString eachDestination = destination; // a redirect is per card
                if (const QString reason = planFromStack(link, ctx, each.card, each.controller, eachDestination, x, out,
                                                         spec.withCountersType, counterAmount);
                    !reason.isEmpty()) {
                    return reason;
                }
            } else if (!graveTargetOfStackLink(each.card) &&
                       (origin == QLatin1String(ZoneNames::TABLE) ||
                        (stackLink && spec.origins.contains(rules::ZoneMoveSpec::Zone::Battlefield)))) {
                if (const QString reason = mergedReturnReason(spec, each.card); !reason.isEmpty()) {
                    return reason;
                }
                if (const QString reason = planFromBattlefield(ctx, each.card, each.controller, destination, x, out,
                                                               spec.withCountersType, counterAmount);
                    !reason.isEmpty()) {
                    return reason;
                }
            } else if (chosenFromHandOrLibrary
                           ? (each.card->getZone() && each.card->getZone()->getName() == QLatin1String(ZoneNames::HAND))
                           : origin == QLatin1String(ZoneNames::HAND)) {
                // `Defined$ Self` leaving the hand, or a `ValidHand <selector>` that names hand cards directly.
                if (handSelf && each.controller != ctx.caster) {
                    return QStringLiteral(
                        "only the card's owner can move it out of their hand here; resolve it by hand");
                }
                if (const QString reason = enterCountersRefusal(ctx, destination, spec.withCountersType, counterAmount);
                    !reason.isEmpty()) {
                    return reason;
                }
                out.effects.append(std::make_shared<LeaveHandEffect>(ctx.game, each.card, each.controller, destination,
                                                                     x, spec.tapped, spec.withCountersType,
                                                                     counterAmount));
                if (destination == QLatin1String(ZoneNames::TABLE)) {
                    enterItems.append(makePreMoveEnterItem(each.card, each.controller, QString(), false, spec.tapped,
                                                           spec.withCountersType, counterAmount));
                }
            } else if (graveTargetOfStackLink(each.card) ||
                       (origin == QLatin1String(ZoneNames::GRAVE) &&
                        // T8-910: a listed Graveyard,Exile origin names the card's real zone: one in exile leaves it
                        !(definedAnywhere && spec.origins.size() > 1 && each.card->getZone() &&
                          each.card->getZone()->getName() == QLatin1String(ZoneNames::EXILE))) ||
                       (definedAnywhere && each.card->getZone() &&
                        each.card->getZone()->getName() == QLatin1String(ZoneNames::GRAVE))) {
                // DEFINED-ANYWHERE: the named card was found in a graveyard, planned like an explicit graveyard origin.
                QString enterFace;
                if (const QString reason =
                        planFromGraveyard(ctx, each.card, each.controller, destination, x, out, taker,
                                          spec.withCountersType, counterAmount, spec.tapped, spec.faceDown,
                                          spec.hasFaceDownPower, spec.faceDownPower, spec.faceDownToughness,
                                          spec.transformed, attachHost, attachController, attachPlayer, &enterFace);
                    !reason.isEmpty()) {
                    return reason;
                }
                if (destination == QLatin1String(ZoneNames::TABLE)) {
                    enterItems.append(makePreMoveEnterItem(each.card, taker ? taker : each.controller, enterFace,
                                                           spec.faceDown, spec.tapped, spec.withCountersType,
                                                           counterAmount));
                    // A later link reading the remembered card (turn it face up) finds it on the battlefield.
                    if (spec.rememberChanged && ctx.remembered) {
                        ctx.remembered->enteringBattlefield.insert(each.card, taker ? taker : each.controller);
                    }
                    if (ctx.remembered) {
                        ctx.remembered->returningToBattlefield.insert(each.card, taker ? taker : each.controller);
                    }
                }
            } else if (origin == QLatin1String(ZoneNames::EXILE) ||
                       (definedAnywhere && each.card->getZone() &&
                        each.card->getZone()->getName() == QLatin1String(ZoneNames::EXILE))) {
                // ZONE-EXILE-TARGET: a targeted exiled card leaves exile like a remembered one. DEFINED-ANYWHERE:
                // the named card was found in exile (an imprinted card, `Origin$ All`).
                if (const QString reason = planFromExile(spec, ctx, each.card, each.controller, destination, x, out,
                                                         taker, spec.withCountersType, counterAmount);
                    !reason.isEmpty()) {
                    return reason;
                }
                if (destination == QLatin1String(ZoneNames::TABLE)) {
                    enterItems.append(makePreMoveEnterItem(each.card, taker ? taker : each.controller, QString(), false,
                                                           spec.tapped, spec.withCountersType, counterAmount));
                }
            } else if (chosenFromHandOrLibrary
                           ? (each.card->getZone() && each.card->getZone()->getName() == QLatin1String(ZoneNames::DECK))
                           : origin == QLatin1String(ZoneNames::DECK)) {
                // Q2b: a named card leaves the library. LeaveRememberedEffect addresses a hidden zone by position and
                // records where the card came from, so undo puts it back at its slot.
                out.effects.append(std::make_shared<LeaveRememberedEffect>(
                    ctx.game, each.card, each.controller, origin, destination, x, spec.tapped, QString(), false,
                    nullptr, spec.withCountersType, counterAmount));
                if (destination == QLatin1String(ZoneNames::TABLE)) {
                    enterItems.append(makePreMoveEnterItem(each.card, each.controller, QString(), false, spec.tapped,
                                                           spec.withCountersType, counterAmount));
                }
                if (spec.rememberChanged && ctx.remembered && !ctx.remembered->cards.contains(each.card)) {
                    ctx.remembered->cards.append(each.card);
                    ctx.remembered->produced = true;
                }
                if (link.param(QStringLiteral("ForgetChanged")).trimmed() == QLatin1String("True") && ctx.remembered) {
                    ctx.remembered->cards.removeAll(each.card);
                    ctx.remembered->imprinted.removeAll(each.card);
                }
            } else {
                return QStringLiteral("ChangeZone from %1 is not resolved by the server yet")
                    .arg(link.param(QStringLiteral("Origin")));
            }
        }
        bool enterPending = false;
        if (const QString reason = planPreMoveBatch(ctx, enterItems, out, enterPending, spec.atEot, spec.leaveExile);
            !reason.isEmpty() || enterPending) {
            return reason;
        }
        if (spec.attacking || attackingTriggeredTarget) {
            // param:ChangeZone.Attacking: one defender for every returned card, asked once as for a pick. Only the
            // attacking player's cards attack; without GainControl$ a card enters under its owner's control, with it
            // under the taker's. `Attacking$ TriggeredTarget` attacks the player the trigger's target was.
            auto entererOfTarget = [&](const EffectTarget &each) { return spec.gainControl ? taker : each.controller; };
            Server_Player *attackingPlayer = nullptr;
            for (const EffectTarget &each : targets) {
                Server_Player *enterer = entererOfTarget(each);
                if (!attackingPlayer || (enterer && enterer->getPlayerId() == ctx.game->getActivePlayer())) {
                    attackingPlayer = enterer;
                }
            }
            int defenderPlayerId = -1;
            bool pending = false;
            if (attackingTriggeredTarget) {
                if (!ctx.game->getCombat().isActive()) {
                    return QStringLiteral(
                        "this creature doesn't enter the battlefield during combat; resolve its attack by hand");
                }
                if (attackingPlayer && attackingPlayer->getPlayerId() == ctx.game->getActivePlayer()) {
                    QList<Server_Player *> named;
                    if (const QString reason = definedresolver::resolvePlayers(
                            rules::PlayerSpec::parse(QStringLiteral("TriggeredTarget")), ctx, named);
                        !reason.isEmpty()) {
                        return reason;
                    }
                    if (named.size() != 1) {
                        return QStringLiteral("can't tell which player the trigger's target is; resolve the attack "
                                              "by hand");
                    }
                    defenderPlayerId = named.first()->getPlayerId();
                }
            } else if (const QString reason = chooseAttackDefender(ctx, attackingPlayer, defenderPlayerId, pending);
                       !reason.isEmpty()) {
                return reason;
            }
            if (pending) {
                return {}; // the resolver reports the question
            }
            for (const EffectTarget &each : targets) {
                Server_Player *enterer = entererOfTarget(each);
                if (defenderPlayerId >= 0 && enterer == attackingPlayer) {
                    out.effects.append(
                        std::make_shared<EnterAttackingDefenderEffect>(ctx.game, each.card, enterer, defenderPlayerId));
                }
            }
        }
        if (shuffleAfter) {
            // CHANGEZONE-V4: "its owner shuffles it into their library", once per owner after the moves.
            QList<Server_Player *> shuffled;
            for (const EffectTarget &each : targets) {
                Server_Player *owner = each.controller;
                if (origin == QLatin1String(ZoneNames::TABLE)) {
                    owner = nullptr;
                    if (const QString reason = findOwner(ctx.game, each.card, each.controller, owner);
                        !reason.isEmpty()) {
                        return reason;
                    }
                }
                if (owner && !shuffled.contains(owner)) {
                    shuffled.append(owner);
                    bool doShuffle = true;
                    bool pending = false;
                    if (spec.shuffleNonMandatory) {
                        // CHANGEZONE-V8: the owner decides whether to shuffle.
                        if (const QString reason = askOptionalShuffle(ctx, owner, doShuffle, pending);
                            !reason.isEmpty()) {
                            return reason;
                        }
                        if (pending) {
                            return {};
                        }
                    }
                    if (doShuffle) {
                        out.effects.append(effecthandlers::makeShuffleEffect(owner));
                    }
                }
            }
        }
        if (untilHost) {
            for (const EffectTarget &each : targets) {
                if (each.card != untilHost) {
                    auto link = std::make_shared<ExileLinkEffect>(ctx.game, untilHost, each.card);
                    if (!spec.returnAbility.isEmpty()) {
                        const QString body = ctx.svars ? ctx.svars->value(spec.returnAbility) : QString();
                        link->setReturnTrigger(
                            spec.returnAbility, spec.returnValid,
                            rules::ScriptAbility::parse(body).param(QStringLiteral("SpellDescription")),
                            ctx.caster->getPlayerId());
                    }
                    out.effects.append(link);
                }
            }
        }
        if (imprintOn || imprintOnSpell) {
            QList<Server_Card *> moved;
            for (const EffectTarget &each : targets) {
                moved.append(each.card);
            }
            imprint(ctx, imprintOn, moved, out, spec.imprintLast);
        }
        // `FaceDownSetType$`: types beyond the face-down "Creature" last like a StaticEffect$ does.
        const bool faceDownTypes = std::any_of(spec.faceDownSetType.cbegin(), spec.faceDownSetType.cend(),
                                               [](const QString &type) { return type != QLatin1String("Creature"); });
        if (!spec.staticEffect.isEmpty() || faceDownTypes) {
            QList<Server_Card *> moved;
            for (const EffectTarget &each : targets) {
                moved.append(each.card);
            }
            return planStaticEffect(spec, ctx, moved, out);
        }
        return {};
    }

    /// CHANGEZONE-STATIC: the permanent animation `StaticEffect$` names, applied to @p cards once they are on the
    /// battlefield.
    static QString planStaticEffect(const rules::ZoneMoveSpec &spec,
                                    const EffectPlanContext &ctx,
                                    const QList<Server_Card *> &cards,
                                    EffectPlan &out,
                                    std::shared_ptr<QSet<const Server_Card *>> moved = nullptr)
    {
        const rules::CardFace *spellFace =
            ctx.spell && ctx.library ? serverrules::faceOf(*ctx.library, ctx.spell) : nullptr;
        const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
        static const QMap<QString, QString> none;
        // `StaticEffectCheckSVar$`: a failed test leaves only the face-down types (if any).
        bool wanted = !spec.staticEffect.isEmpty();
        if (wanted && !spec.staticEffectCheck.isEmpty()) {
            int value = 0;
            if (!effectsupport::evalAmount(spec.staticEffectCheck, ctx, &value)) {
                return QStringLiteral("this ChangeZone's StaticEffect$ is applied by hand");
            }
            wanted = spec.staticEffectCompare.test(value, spec.staticEffectCompare.value);
            if (!wanted && spec.faceDownSetType.isEmpty()) {
                return {};
            }
        }
        QStringList reasons;
        bool creaturesOnly = false;
        const rules::AnimateSpec animate =
            wanted ? rules::ZoneMoveSpec::animateOfStaticEffect(spec.staticEffect, svars ? *svars : none, reasons,
                                                                &creaturesOnly)
                   : rules::AnimateSpec();
        if (!reasons.isEmpty() || zoneNameFor(spec.destination) != QLatin1String(ZoneNames::TABLE)) {
            return QStringLiteral("this ChangeZone's StaticEffect$ is applied by hand");
        }
        EndOfTurnBuff buff;
        buff.sourceName = ctx.sourceLabel();
        buff.addKeywords = animate.keywords;
        buff.addTypes = animate.types + animate.subTypes;
        buff.newName = animate.newName;
        buff.duration = serverrules::Duration::permanent();
        buff.exileIfLeaves = animate.exileIfLeaves;
        buff.removeCardTypes = animate.removeCardTypes;
        buff.removeSubTypes = animate.removeSubTypes;
        buff.removeCreatureTypes = animate.removeCreatureTypes;
        buff.removeLandTypes = animate.removeLandTypes;
        buff.removeTypes = animate.removeTypes;
        buff.removeAllAbilities = animate.removeAllAbilities;
        buff.allCreatureTypes = animate.addAllCreatureTypes;
        buff.changesColors = !animate.colors.isEmpty() || animate.overwriteColors;
        buff.overwriteColors = animate.overwriteColors;
        for (const QString &color : animate.colors) {
            if (color != QLatin1String("Colorless") && !buff.colors.contains(color)) {
                buff.colors.append(color);
            }
        }
        if (animate.hasPower) {
            buff.setsPT = true;
            buff.setPower = animate.power;
            buff.setToughness = animate.toughness;
        }
        if (!animate.triggers.isEmpty() || !animate.abilities.isEmpty()) {
            // The granted lines are SVars of the face that moved the card, as for an Animate that grants them.
            if (!ctx.spell || ctx.spell->getFaceDown() || !ctx.spell->getActiveFace().isEmpty()) {
                return QStringLiteral("this ChangeZone's StaticEffect$ is applied by hand");
            }
            buff.addTriggers = animate.triggers;
            buff.addAbilities = animate.abilities;
            buff.grantProviderId = ctx.spell->getProviderId();
        }
        QList<Server_Card *> affected;
        for (Server_Card *card : cards) {
            const rules::CardFace *face =
                creaturesOnly && ctx.library ? serverrules::faceOf(*ctx.library, card) : nullptr;
            if (!creaturesOnly || hasType(face, QStringLiteral("Creature"))) {
                affected.append(card);
            }
        }
        if (wanted) {
            out.effects.append(std::make_shared<StaticEffectBuff>(ctx.game, affected, buff, moved));
        }
        if (!spec.faceDownSetType.isEmpty()) {
            // A buff of its own, after the animation: these types go when the permanent is turned face up.
            EndOfTurnBuff faceDownTypes;
            faceDownTypes.sourceName = buff.sourceName;
            faceDownTypes.addTypes = spec.faceDownSetType;
            // A list without Creature makes the face-down permanent that type instead (CR 708.2, a face-down land).
            faceDownTypes.removeCardTypes = !spec.faceDownSetType.contains(QStringLiteral("Creature"));
            faceDownTypes.whileFaceDown = true;
            faceDownTypes.duration = serverrules::Duration::permanent();
            out.effects.append(std::make_shared<StaticEffectBuff>(ctx.game, cards, faceDownTypes, moved));
        }
        return {};
    }

    /// CHOSEN-STATE: after the moves, @p cards are imprinted on @p source (for this resolve and later ones).
    /// `ImprintLast$ True` keeps only the last moved card (Duplicant reads back the last card exiled with it).
    static void imprint(const EffectPlanContext &ctx,
                        Server_Card *source,
                        const QList<Server_Card *> &cards,
                        EffectPlan &out,
                        bool lastOnly = false)
    {
        const QList<Server_Card *> kept = lastOnly && cards.size() > 1 ? QList<Server_Card *>{cards.last()} : cards;
        ctx.remembered->imprinted.append(kept);
        if (source) { // a spell has no permanent to keep the cards on: this resolve's memory is enough
            out.effects.append(effecthandlers::makeImprintEffect(source, kept));
        }
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (step.data.contains(QStringLiteral("imprintedPermissions"))) {
            return {}; // the book is put back as it was; nothing on a card to check
        }
        if (step.data.contains(QStringLiteral("exileLinkId"))) {
            return {}; // a link already returned or dropped leaves nothing to take back
        }
        if (step.data.contains(QStringLiteral("libMove"))) {
            return libMoveCheck(game, step);
        }
        if (const QString refusal = effecthandlers::libraryUndoRefusal(step); !refusal.isEmpty()) {
            return refusal; // a library search shuffled
        }
        Server_Player *owner = findLivePlayer(game, step.playerId);
        Server_Player *holder = findLivePlayer(game, step.data.value(QStringLiteral("holder"), step.playerId).toInt());
        const QString zoneName = step.data.value(QStringLiteral("zone")).toString();
        Server_CardZone *grave = owner ? owner->getZones().value(originOf(step)) : nullptr;
        Server_CardZone *to = holder ? holder->getZones().value(zoneName) : nullptr;
        if (!grave || !to || !owner->getZones().value(ZoneNames::TABLE)) {
            return QStringLiteral("a player's zones are unavailable");
        }
        const QString name = step.data.value(QStringLiteral("name")).toString();
        if (zoneName == QLatin1String(ZoneNames::DECK)) {
            const QList<Server_Card *> &cards = to->getCards();
            // Several cards put there together are checked where each one lies; undo() takes them back last first.
            const int depth = step.data.value(QStringLiteral("depth")).toInt();
            // T6: a single card put N down from the top is addressed by that index.
            const int libraryIndex = step.data.value(QStringLiteral("libraryIndex"), -1).toInt();
            const int idx = step.data.value(QStringLiteral("bottom")).toBool() ? int(cards.size()) - 1 - depth
                            : libraryIndex >= 0                                ? libraryIndex
                                                                               : depth;
            if (idx < 0 || idx >= cards.size() || cards.at(idx)->getName() != name) {
                QStringList fields;
                for (auto it = step.data.cbegin(); it != step.data.cend(); ++it) {
                    fields.append(it.key() + QLatin1Char('=') + it.value().toString());
                }
                return QStringLiteral("%1 is no longer at its expected position in %2's library (index %3 of %4; "
                                      "handler %5; %6)")
                    .arg(name, owner->getPlayerName())
                    .arg(idx)
                    .arg(cards.size())
                    .arg(step.handler, fields.join(QLatin1Char(' ')));
            }
        } else if (!to->getCard(step.cardId)) {
            return QStringLiteral("%1 is no longer in %2's %3").arg(name, owner->getPlayerName(), zoneName);
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        if (step.data.contains(QStringLiteral("imprintedPermissions"))) {
            QList<serverrules::PlayPermission> saved;
            for (const QVariant &each : step.data.value(QStringLiteral("imprintedPermissions")).toList()) {
                saved.append(each.value<serverrules::PlayPermission>());
            }
            game->getPlayBook().restore(saved);
            return;
        }
        if (step.data.contains(QStringLiteral("exileLinkId"))) {
            game->removeEffectStaticById(step.data.value(QStringLiteral("exileLinkId")).toInt());
            return;
        }
        if (step.data.contains(QStringLiteral("libMove"))) {
            libMoveUndo(game, step, ges);
            return;
        }
        Server_Player *owner = findLivePlayer(game, step.playerId);
        Server_Player *holder = findLivePlayer(game, step.data.value(QStringLiteral("holder"), step.playerId).toInt());
        const QString zoneName = step.data.value(QStringLiteral("zone")).toString();
        Server_CardZone *grave = owner->getZones().value(originOf(step)); // where the card came from
        Server_CardZone *from = holder->getZones().value(zoneName);
        CardToMove back;
        if (step.data.value(QStringLiteral("faceDown")).toBool()) {
            back.set_face_down(true); // it lay face down in exile: nobody else is shown it now
        }
        if (zoneName == QLatin1String(ZoneNames::DECK)) {
            // The library addresses cards by position. T6: a single card put N down from the top sits at index N.
            const int libraryIndex = step.data.value(QStringLiteral("libraryIndex"), -1).toInt();
            back.set_card_id(step.data.value(QStringLiteral("bottom")).toBool() ? int(from->getCards().size()) - 1
                             : libraryIndex >= 0                                ? libraryIndex
                                                                                : 0);
        } else if (holder != owner) {
            // BLINK: a card that entered under another player's control goes back to its owner's battlefield first
            // (only the battlefield can change controllers), where it has a new id, then on to the zone it came from.
            Server_CardZone *ownerTable = owner->getZones().value(ZoneNames::TABLE);
            Server_Card *moved = from->getCard(step.cardId);
            CardToMove hop;
            hop.set_card_id(step.cardId);
            mutators::moveCard(holder, ges, from, {&hop}, ownerTable, 0, 0);
            from = ownerTable;
            back.set_card_id(moved ? moved->getId() : step.cardId);
            const int slot = qMin(step.data.value(QStringLiteral("slot")).toInt(), int(grave->getCards().size()));
            mutators::moveCard(owner, ges, from, {&back}, grave, slot, 0);
            backFaceDown(game, step, moved, grave);
            return;
        } else {
            back.set_card_id(step.cardId);
        }
        const int slot = qMin(step.data.value(QStringLiteral("slot")).toInt(), int(grave->getCards().size()));
        Server_Card *moved = zoneName == QLatin1String(ZoneNames::DECK) ? from->getCards().value(back.card_id())
                                                                        : from->getCard(back.card_id());
        mutators::moveCard(owner, ges, from, {&back}, grave, slot, 0);
        backFaceDown(game, step, moved, grave);
    }

private:
    /// After undo moved @p card back to @p origin: a card that lay face down there is again the one the players who
    /// could look at it know. Whatever the zones and the face-down flag, the move may have given the card a new id;
    /// the earlier undo entries of this resolve and the clients still name the id it had before it, so it gets that
    /// back.
    static void
    backFaceDown(Server_Game *game, const ResolveUndoStep &step, Server_Card *card, const Server_CardZone *origin)
    {
        if (!card || card->getZone() != origin) {
            return;
        }
        if (step.data.value(QStringLiteral("faceDown")).toBool()) {
            for (const QVariant &playerId : step.data.value(QStringLiteral("lookers")).toList()) {
                card->addMayLookFaceDown(playerId.toInt());
            }
            game->markRewindResync();
        }
        if (step.data.contains(QStringLiteral("fromId"))) {
            effectsupport::restoreMovedCardId(game, card, origin, step.data.value(QStringLiteral("fromId")).toInt());
        }
        if (step.data.contains(QStringLiteral("fromZoneChanges"))) {
            const int fromZoneChanges = step.data.value(QStringLiteral("fromZoneChanges")).toInt();
            if (fromZoneChanges >= 0) {
                card->setZoneChanges(fromZoneChanges);
            }
        }
    }

    /// ZO1: the card a `Defined$ TopOfLibrary` move took (its id there, or the last card of the library for a move to
    /// the bottom) must still be where the move left it.
    static Server_Card *libMoved(Server_Game *game, const ResolveUndoStep &step)
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *zone = p ? p->getZones().value(step.data.value(QStringLiteral("zone")).toString()) : nullptr;
        if (!zone) {
            return nullptr;
        }
        if (zone->getName() == QLatin1String(ZoneNames::DECK)) {
            return zone->getCards().isEmpty() ? nullptr : zone->getCards().last();
        }
        const int newId = step.data.value(QStringLiteral("newId")).toInt();
        for (Server_Card *card : zone->getCards()) {
            if (card->getId() == newId) {
                return card;
            }
        }
        return nullptr;
    }

    static QString libMoveCheck(Server_Game *game, const ResolveUndoStep &step)
    {
        Server_Card *card = libMoved(game, step);
        if (!card || card->getName() != step.data.value(QStringLiteral("name")).toString()) {
            return QStringLiteral("%1 is no longer where it was moved to")
                .arg(step.data.value(QStringLiteral("name")).toString());
        }
        return {};
    }

    /// Puts the card back at the library position it was taken from (a face-down exile gets its old id again).
    static void libMoveUndo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges)
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_Card *card = libMoved(game, step);
        Server_CardZone *deck = p ? p->getZones().value(ZoneNames::DECK) : nullptr;
        if (!card || !deck || !card->getZone()) {
            return;
        }
        Server_CardZone *from = card->getZone();
        const bool inLibrary = from == deck;
        const int pos =
            qMin(step.data.value(QStringLiteral("pos")).toInt(), int(deck->getCards().size()) - (inLibrary ? 1 : 0));
        CardToMove back;
        back.set_card_id(inLibrary ? int(deck->getCards().size()) - 1 : card->getId());
        mutators::moveCard(p, ges, from, {&back}, deck, qMax(pos, 0), 0, false);
        const int oldId = step.data.value(QStringLiteral("oldId")).toInt();
        if (Server_Card *restored = deck->getCards().value(qMax(pos, 0))) {
            effectsupport::restoreMovedCardId(game, restored, deck, oldId);
        }
    }

    static constexpr int kNoAnswer = -2; ///< askOwnerPosition: the question is pending (no reason, nothing planned)

    /// CHANGEZONE-V2 / Q6c: the top or the bottom of a library. With `AlternativeDecider$ TargetedOwner` the target's
    /// owner picks; without it the player making the move does (Dream Cache, Arashin Sovereign). Sets @p x to the
    /// chosen index, or to kNoAnswer while the question is open; returns a reason to refuse.
    static QString
    askOwnerPosition(const rules::ZoneMoveSpec &spec, const EffectPlanContext &ctx, const EffectTarget &target, int &x)
    {
        Server_Player *owner = target.controller; // the holder, when the card's owner isn't recorded
        const bool onStack =
            target.card->getZone() && target.card->getZone()->getName() == QLatin1String(ZoneNames::STACK);
        // A spell's controller is not necessarily its owner (CR 108.3): read the owner from the card's annotation,
        // as for a permanent.
        if (const QString reason = findOwner(ctx.game, target.card, target.controller, owner); !reason.isEmpty()) {
            return reason;
        }
        const bool ownerDecides = spec.alternativeDecider == QLatin1String("TargetedOwner");
        Server_Player *decider = ownerDecides ? owner : ctx.caster;
        if (!decider || decider->getConceded()) {
            return QStringLiteral("the player who chooses the position of %1 has left the game; resolve it by hand")
                .arg(nameOf(target.card));
        }
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickMode;
        prompt.responderId = decider->getPlayerId();
        prompt.min = 1;
        prompt.max = 1;
        // CHANGEZONE-V3: "second from the top" (LibraryPosition$ 1) is the top choice's index; only a permanent's undo
        // records it, so a spell on the stack is refused.
        const int topX = spec.hasLibraryPosition && spec.libraryPosition >= 1 ? spec.libraryPosition : 0;
        if (topX > 0 && onStack) {
            return QStringLiteral("a spell can't be put second from the top by the server yet; resolve it by hand");
        }
        prompt.text =
            decider == owner
                ? QStringLiteral("Put %1 on the top or the bottom of your library?").arg(nameOf(target.card))
                : QStringLiteral("Put %1 on the top or the bottom of its owner's library?").arg(nameOf(target.card));
        PromptOption top;
        top.key = QStringLiteral("top");
        top.label = topX > 1   ? QStringLiteral("%1 cards from the top of library").arg(topX)
                    : topX > 0 ? QStringLiteral("Second from the top of library")
                               : QStringLiteral("Top of library");
        PromptOption bottom;
        bottom.key = QStringLiteral("bottom");
        bottom.label = QStringLiteral("Bottom of library");
        prompt.options = {top, bottom};
        QStringList keys;
        if (!ctx.ask(prompt, keys)) {
            x = kNoAnswer;
            return {};
        }
        if (keys.size() != 1 || (keys.first() != top.key && keys.first() != bottom.key)) {
            return QStringLiteral("pick the top or the bottom of the library");
        }
        x = keys.first() == bottom.key ? spec.libraryPositionAlternative : topX;
        return {};
    }

    /// Forge's library positions: 0 is the top, -1 the bottom, N is N cards down.
    static int libraryX(const rules::ZoneMoveSpec &spec)
    {
        if (!spec.hasLibraryPosition) {
            return 0;
        }
        return spec.libraryPosition < 0 ? -1 : spec.libraryPosition;
    }

    /// The zone an undo step's card came from: the hand for hand-origin moves, else the graveyard.
    static QString originOf(const ResolveUndoStep &step)
    {
        return step.data.value(QStringLiteral("origin"), QString(ZoneNames::GRAVE)).toString();
    }

    /// The zone (ZoneNames) the link's target is in, or an empty string for origins the family does not handle.
    static QString originZone(const rules::ScriptAbility &link)
    {
        rules::ZoneMoveSpec::Zone zone;
        if (!rules::ZoneMoveSpec::zoneFromName(link.param(QStringLiteral("Origin")).trimmed(), zone)) {
            return {};
        }
        const QString name = zoneNameFor(zone);
        return name == QLatin1String(ZoneNames::TABLE) || name == QLatin1String(ZoneNames::GRAVE) ||
                       name == QLatin1String(ZoneNames::EXILE)
                   ? name
                   : QString();
    }

    /// The zones a link picks its card target in: the stack when the link names it, else the one zone its Origin$ reads
    /// (the battlefield for KW-HAUNT's Haunting link), else empty when the origin is not one this handler reads.
    /// Shared by targetZonesFor and legalTargets so the prompt's options and the legal-target query cannot name
    /// different zones.
    static QStringList linkTargetZones(const rules::ScriptAbility &link)
    {
        const QStringList stackZones = stackLinkZones(link);
        if (!stackZones.isEmpty()) {
            return stackZones;
        }
        // KW-HAUNT: a Haunting link targets the creature to haunt, on the battlefield; the card it exiles is
        // Defined$, not a target.
        if (link.param(QStringLiteral("Haunting")).trimmed() == QLatin1String("True")) {
            return {ZoneNames::TABLE};
        }
        const QString origin = originZone(link);
        return origin.isEmpty() ? QStringList() : QStringList{origin};
    }

    /// "Exile this permanent" (no target): the source of the ability or offered trigger. It is remembered, and the
    /// support side only lets this through when the next link returns it transformed.
    /// KW-NINJUTSU: `Defined$ Self | Origin$ Hand | Destination$ Battlefield` on an ability the card activated from its
    /// owner's hand. Refused when the card is no longer there (nothing moves).
    static QString planSelfFromHand(const rules::ZoneMoveSpec &spec,
                                    const EffectPlanContext &ctx,
                                    const QString &origin,
                                    const QString &destination,
                                    EffectPlan &out)
    {
        Server_Card *card = ctx.spell ? ctx.spell->getOfferedTriggerSource() : nullptr;
        Server_Player *owner = ctx.caster;
        Server_CardZone *hand = owner ? owner->getZones().value(origin) : nullptr;
        if (destination != QLatin1String(ZoneNames::TABLE) || !card || !hand || hand->getCard(card->getId()) != card) {
            return QStringLiteral("the card is no longer in your %1; resolve it by hand")
                .arg(origin == QLatin1String(ZoneNames::COMMAND) ? QStringLiteral("command zone")
                                                                 : QStringLiteral("hand"));
        }
        out.effects.append(std::make_shared<LeaveHandEffect>(ctx.game, card, owner, destination, 0, spec.tapped,
                                                             QString(), 0, 0, origin));
        if (destination == QLatin1String(ZoneNames::TABLE)) {
            bool enterPending = false;
            if (const QString reason = planPreMoveBatch(
                    ctx, {makePreMoveEnterItem(card, owner, QString(), false, spec.tapped, QString(), 0)}, out,
                    enterPending, spec.atEot, spec.leaveExile);
                !reason.isEmpty() || enterPending) {
                return reason;
            }
        }
        if (spec.attacking) {
            out.effects.append(std::make_shared<EnterAttackingEffect>(
                ctx.game, card, owner, ctx.caster ? ctx.caster->getPlayerId() : -1, ctx.spell->getId()));
        }
        return {};
    }

    /// `ForgetOtherRemembered$`: called once the cards are picked (the pick may read the old ones) and before the moved
    /// ones are remembered; also when nothing moves.
    static void forgetOthers(const rules::ZoneMoveSpec &spec, const EffectPlanContext &ctx)
    {
        if (!ctx.remembered) {
            return;
        }
        if (spec.forgetOtherRemembered) {
            ctx.remembered->cards.clear();
            ctx.remembered->amount.reset();
            ctx.remembered->pendingTokenGroups.clear();
        } else if (!spec.rememberChanged) {
            return;
        }
        // #4209 / CR 608.2b: a RememberChanged$ link that moves or remembers nothing still leaves a known, empty
        // remembered set, so a later link reading `Remembered` sees nothing instead of refusing. It does not clear
        // what earlier links or another player's move of the same resolve remembered.
        ctx.remembered->produced = true;
    }

    /// Whether script text @p line reads the ability's source: by name (`Self`), or through an amount it uses, also
    /// inside a selector (`Creature.cmcLEY` with `Y` = `Count$CardCounters.VOID`).
    static bool readsSource(const QString &line, const QMap<QString, QString> &svars, QSet<QString> &seen)
    {
        if (line.contains(QLatin1String("Self")) || line.contains(QLatin1String("Count$Card"))) {
            return true;
        }
        static const QRegularExpression word(QStringLiteral("[A-Za-z0-9_]+"));
        static const QRegularExpression comparison(QStringLiteral("(?:LE|GE|LT|GT|EQ|NE)([A-Za-z0-9_]+)$"));
        for (auto it = word.globalMatch(line); it.hasNext();) {
            const QString whole = it.next().captured();
            for (const QString &name : {whole, comparison.match(whole).captured(1)}) {
                if (name.isEmpty() || seen.contains(name) || !svars.contains(name)) {
                    continue;
                }
                seen.insert(name);
                if (readsSource(svars.value(name), svars, seen)) {
                    return true;
                }
            }
        }
        return false;
    }

    /// Whether a link after @p link reads the ability's source, so it can't be judged once the source's move is skipped
    /// (Shorecrasher Elemental: exile it, then return it; Sphere of Annihilation: exile what its counters allow).
    static bool laterLinkReadsSource(const rules::ScriptAbility &link, const EffectPlanContext &ctx)
    {
        QString next = link.param(QStringLiteral("SubAbility")).trimmed();
        QSet<QString> links;
        while (!next.isEmpty() && !links.contains(next)) {
            links.insert(next);
            if (!ctx.svars || !ctx.svars->contains(next)) {
                return true; // can't be read
            }
            const QString line = ctx.svars->value(next);
            QSet<QString> seen;
            if (readsSource(line, *ctx.svars, seen)) {
                return true;
            }
            next = rules::ScriptAbility::parse(line).param(QStringLiteral("SubAbility")).trimmed();
        }
        return false;
    }

    /// An ability that moves its own source from the battlefield (CR 400.7): once the source has left, that move does
    /// nothing and the other links still resolve; a source that left and came back is a new object. Returns nullopt
    /// when the source is still that permanent (or the server doesn't know), an empty string when the move is skipped
    /// (the notice is planned), or why it is left by hand: something else in the chain needs the moved card.
    static std::optional<QString> planGoneSource(const rules::ScriptAbility &link,
                                                 const rules::ZoneMoveSpec &spec,
                                                 const EffectPlanContext &ctx,
                                                 EffectPlan &out)
    {
        if (!ctx.spell || !ctx.caster || !ctx.spell->isOfferedTrigger() ||
            ctx.spell->getOfferedSourceZoneChanges() < 0) {
            return std::nullopt;
        }
        const Server_Card *source = ctx.spell->getOfferedTriggerSource();
        if (serverrules::onBattlefield(source) &&
            source->getZoneChanges() == ctx.spell->getOfferedSourceZoneChanges()) {
            return std::nullopt;
        }
        if (spec.rememberChanged || spec.rememberTargets || spec.rememberLki || spec.imprint ||
            laterLinkReadsSource(link, ctx)) {
            return QStringLiteral("%1 is no longer the permanent this ability came from; resolve it by hand")
                .arg(nameOf(ctx.spell));
        }
        forgetOthers(spec, ctx);
        out.effects.append(std::make_shared<SourceGoneNoticeEffect>(ctx.caster, nameOf(ctx.spell)));
        return QString();
    }

    static QString planSelfExile(const rules::ScriptAbility &link,
                                 const rules::ZoneMoveSpec &spec,
                                 const EffectPlanContext &ctx,
                                 EffectPlan &out)
    {
        if (const std::optional<QString> gone = planGoneSource(link, spec, ctx, out)) {
            return *gone;
        }
        Server_Card *card = ctx.sourcePermanent;
        if (spec.rememberChanged && !ctx.remembered) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        if (!serverrules::onBattlefield(card)) {
            return QStringLiteral("the permanent to exile is no longer on the battlefield; resolve it by hand");
        }
        Server_Player *controller = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
        if (card->getFaceDown()) {
            return QStringLiteral("%1 is a copy or face-down card; resolve it by hand").arg(nameOf(card));
        }
        if (spec.rememberChanged) {
            forgetOthers(spec, ctx);
            ctx.remembered->cards.append(card);
            ctx.remembered->produced = true;
        }
        int counterAmount = 0;
        if (!spec.withCountersType.isEmpty() && !counterAmountOf(spec, ctx, counterAmount)) {
            return QStringLiteral("the number of counters can't be worked out; do it by hand");
        }
        if (const QString reason = mergedReturnReason(spec, card); !reason.isEmpty()) {
            return reason;
        }
        return planFromBattlefield(ctx, card, controller, QString(ZoneNames::EXILE), 0, out, spec.withCountersType,
                                   counterAmount);
    }

    /// I-009: one spell on a stack, moved off it without resolving. Refused (by hand) for what the server can't judge:
    /// an ability token, the resolving spell, a replacement that changes where it goes, and a spell the selector
    /// doesn't pick. A face-down spell moves without revealing its face; a commander leaves and its owner is offered
    /// the command zone; a graveyard cast is exiled instead when it would be (see stackLeaveDestination). "Can't be
    /// countered" does not apply: this is not a counter.
    static QString planFromStack(const rules::ScriptAbility &link,
                                 const EffectPlanContext &ctx,
                                 Server_Card *card,
                                 Server_Player *holder,
                                 QString &destination,
                                 int x,
                                 EffectPlan &out,
                                 const QString &counterType = QString(),
                                 int counterAmount = 0,
                                 bool checkTarget = true)
    {
        if (!holder || holder->getConceded()) {
            return QStringLiteral("the controller of %1 has left the game; resolve it by hand").arg(nameOf(card));
        }
        if (card == ctx.spell) {
            return QStringLiteral("%1 can't move itself off the stack that way; resolve it by hand").arg(nameOf(card));
        }
        if (!stackTargetOk(ctx, card, ctx.spell)) {
            return QStringLiteral("%1 is an ability, not a spell").arg(nameOf(card));
        }
        if (checkTarget) {
            const QStringList zones = stackLinkZones(link);
            const rules::TargetSpec stackSpec = rules::TargetSpec::parse(
                stackAlternatives(link.param(QStringLiteral("ValidTgts")).trimmed(), zones.contains(ZoneNames::TABLE)),
                false);
            rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, holder == ctx.caster, false);
            facts.offBattlefield = true; // a spell on the stack is not a permanent
            facts.ownerKnown = true;
            facts.youOwn = holder == ctx.caster;
            fillOwnedByIds(facts, ctx);
            if (!stackSpec.isSupported() || stackSpec.cards.matches(facts) != rules::Match::Yes) {
                return QStringLiteral("%1 is not a legal target (%2); resolve it by hand")
                    .arg(nameOf(card), link.param(QStringLiteral("ValidTgts")).trimmed());
            }
        }
        const QString scriptDestination = destination;
        destination = stackLeaveDestination(ctx, card, destination);
        if (destination != scriptDestination) {
            x = 0;
        }
        const effectsupport::AutomatedMoveResult move = effectsupport::automatedMove(
            *ctx.library, ctx.players, card, holder, holder, QStringLiteral("Stack"), forgeZone(destination));
        if (move.verdict.blocker || move.verdict.redirector) {
            return QStringLiteral("%1 changes where cards go; resolve it by hand")
                .arg(nameOf(move.verdict.blocker ? move.verdict.blocker : move.verdict.redirector));
        }
        out.effects.append(
            std::make_shared<LeaveStackEffect>(ctx.game, card, holder, destination, x, counterType, counterAmount));
        return {};
    }

    static QString planFromBattlefield(const EffectPlanContext &ctx,
                                       Server_Card *card,
                                       Server_Player *controller,
                                       QString destination,
                                       int x,
                                       EffectPlan &out,
                                       const QString &counterType = QString(),
                                       int counterAmount = 0,
                                       bool faceDown = false)
    {
        if (!card) {
            return QStringLiteral("the permanent is not on the battlefield");
        }
        Server_CardZone *cardZone = card->getZone();
        const bool onTable = cardZone && cardZone->getName() == QLatin1String(ZoneNames::TABLE);
        // A remembered card an earlier link of this resolve plans to put onto the battlefield is still in its old
        // zone while the chain is planned: its leave is planned by object, and the effect skips it if it is not on
        // the battlefield when the link runs.
        const bool plannedEntry = !onTable && ctx.remembered && ctx.remembered->enteringBattlefield.contains(card);
        // PHASING: a phased-out permanent does not exist, so the plan refuses it as a source like any card that is
        // not on the battlefield (CR 702.26b).
        if ((!serverrules::onBattlefield(card) && !plannedEntry) || !controller) {
            return QStringLiteral("%1 is not on the battlefield").arg(nameOf(card));
        }
        if (ctx.isLeaving && ctx.isLeaving(card)) {
            return QStringLiteral("%1 would leave the battlefield twice; resolve it by hand").arg(nameOf(card));
        }
        if (ctx.isDamaged && ctx.isDamaged(card)) {
            return QStringLiteral("%1 is damaged and would also leave the battlefield; resolve it by hand")
                .arg(nameOf(card));
        }
        if (effectsupport::exiledIfLeaves(card, controller)) {
            destination = QString(ZoneNames::EXILE);
            x = 0;
        }
        Server_Player *owner = nullptr;
        Server_Player *ownerHolder = controller;
        if (plannedEntry && cardZone) {
            if (auto *holder = qobject_cast<Server_Player *>(cardZone->getPlayer())) {
                ownerHolder = holder;
            }
        }
        if (const QString reason = findOwner(ctx.game, card, ownerHolder, owner); !reason.isEmpty()) {
            return reason;
        }
        effectsupport::AutomatedMoveOptions moveOptions;
        moveOptions.causePlayer = ctx.caster;
        const effectsupport::AutomatedMoveResult move =
            effectsupport::automatedMove(*ctx.library, ctx.players, card, controller, owner,
                                         QStringLiteral("Battlefield"), forgeZone(destination), moveOptions);
        if (move.pending) {
            return {};
        }
        if (!move.refusal.isEmpty()) {
            return move.refusal;
        }
        if (move.verdict.blocker) {
            return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(move.verdict.blocker));
        }
        if (move.verdict.redirector) {
            // A self-replacement (an unearthed permanent or "exile it if it would leave") sends this card to exile
            // instead of the script's destination; the verdict says where it goes, so apply that move.
            if (!effectsupport::selfExileRedirect(move.verdict, card, controller)) {
                return QStringLiteral("%1 changes where cards go; resolve it by hand")
                    .arg(nameOf(move.verdict.redirector));
            }
            destination = move.verdict.zone;
            x = 0;
        }
        if (ctx.markLeaving) {
            ctx.markLeaving(card, destination);
        }
        out.effects.append(std::make_shared<LeaveBattlefieldEffect>(card, controller, owner, destination, x,
                                                                    counterType, counterAmount, faceDown));
        return {};
    }

    /// KW-MUTATE (CR 730.3): an effect that brings a moved permanent back finds every component of a merged one. The
    /// remembered and linked lists hold only the card on the battlefield, so such a move is left to the player.
    static QString mergedReturnReason(const rules::ZoneMoveSpec &spec, const Server_Card *card)
    {
        if (card->isMerged() && (spec.rememberChanged || spec.untilHostLeaves)) {
            return QStringLiteral("%1 is a merged permanent this effect may bring back; resolve it by hand")
                .arg(nameOf(card));
        }
        return {};
    }

    static QString entersBattlefieldReason(const EffectPlanContext &ctx, const Server_Card *card)
    {
        return effecthandlers::entersBattlefieldReason(ctx, card);
    }

    /// The words a question uses for one type of `EACH A & B`: `Saga.YouOwn+IsRemembered` is "Saga", `Land.Basic`
    /// "Basic Land". A type with other properties is named by the type alone.
    static QString selectorNoun(const QString &selector)
    {
        const QString type = selector.section(QLatin1Char('.'), 0, 0).trimmed();
        const QStringList properties = selector.section(QLatin1Char('.'), 1).split(QLatin1Char('+'));
        return properties.contains(QLatin1String("Basic")) ? QStringLiteral("Basic ") + type : type;
    }

    /// Cards of the caster's own hand or graveyard, picked by the caster among those matching ChangeType$ (ZONE-S3: up
    /// to ChangeNum$ of them, an integer or an X amount), go to the battlefield or the library (from the hand) or to
    /// the hand, battlefield, library or exile (from the graveyard). Nothing is asked when the choice is forced (as
    /// many candidates as are allowed and no "may"). GRAVE-EACH: a graveyard pick of `EACH A & B` asks once per type,
    /// up to one card for each; a card that is both can be taken for either, but only once.
    static QString planChosen(const rules::ScriptAbility &link,
                              const rules::ZoneMoveSpec &spec,
                              const EffectPlanContext &ctx,
                              const QString &origin,
                              const QString &destination,
                              int x,
                              EffectPlan &out,
                              QList<Server_Card *> *moved = nullptr,
                              Server_Player *who = nullptr)
    {
        const QString manual = QStringLiteral("this ChangeZone is not resolved by the server yet");
        const bool fromHand = origin == QLatin1String(ZoneNames::HAND);
        // A wish reads the sideboard ("outside the game") like a hand: a hidden zone of the caster, picked by them.
        const bool fromSideboard = origin == QLatin1String(ZoneNames::SIDEBOARD);
        // Q6b: `ChooseFromDefined$` bounds the pick to the cards a Defined$ value names (`TriggeredCards`,
        // `Remembered`, `ExiledWithSource`...). They may still be in another zone while the chain is planned (an
        // earlier link of this resolve moves them), so they are looked for anywhere.
        // t8-1045: `ChangeType$ Land.IsRemembered | Hidden$ True | GainControl$ True` (Rona, Tolarian Obliterator)
        // picks among the cards an earlier link remembered, wherever those are (the earlier link only plans its exile),
        // in any player's zone; the one picked enters under the caster's control. Bounded like `ChooseFromDefined$
        // Remembered`. The link's shape is the support check's reader (rules::rememberedGainControlPick); the zones
        // this pick runs for and the resolve's state are checked here.
        const bool rememberedGainPick =
            rules::rememberedGainControlPick(link) && origin == QLatin1String(ZoneNames::EXILE) &&
            destination == QLatin1String(ZoneNames::TABLE) && spec.gainControl && spec.origins.size() == 1 && !who &&
            !link.has(QStringLiteral("ValidTgts")) && ctx.remembered;
        const bool chooseBounded = !spec.chooseFromDefined.isEmpty() || rememberedGainPick;
        QList<Server_Card *> choosePool;
        if (chooseBounded) {
            QList<EffectTarget> named;
            if (const QString reason = definedresolver::resolveCardsAnywhere(
                    rules::DefinedSpec::parse(rememberedGainPick ? QStringLiteral("Remembered")
                                                                 : spec.chooseFromDefined),
                    ctx, named);
                !reason.isEmpty()) {
                return reason;
            }
            for (const EffectTarget &each : named) {
                choosePool.append(each.card);
            }
        }
        // P3d1: "put a card an opponent owns from exile into its owner's graveyard": the caster picks among the other
        // players' exile, and each card goes to its owner's graveyard.
        const QStringList oppAlternatives = spec.changeType.split(QLatin1Char(','));
        const bool oppExilePick =
            origin == QLatin1String(ZoneNames::EXILE) && destination == QLatin1String(ZoneNames::GRAVE) &&
            spec.origins.size() == 1 && !who && !spec.changeType.isEmpty() &&
            std::all_of(oppAlternatives.cbegin(), oppAlternatives.cend(), [](const QString &each) {
                return each.contains(QLatin1String("OppOwn")) && !each.contains(QLatin1String("!OppOwn"));
            });
        // ZONE-EXILE-PICK: any other pick out of exile into a graveyard (Binding Negotiation, Memory Theft): the card
        // leaves a public zone for another, so every player's exile is searched and each card goes to its owner's
        // graveyard, as for the opponent-owned form above.
        const bool graveExilePick = origin == QLatin1String(ZoneNames::EXILE) &&
                                    destination == QLatin1String(ZoneNames::GRAVE) && !who && spec.origins.size() == 1;
        // A card of a graveyard or library may go to the hand even when the pick's first zone is the hand.
        const bool spansNonHand = spec.origins.contains(rules::ZoneMoveSpec::Zone::Graveyard) ||
                                  spec.origins.contains(rules::ZoneMoveSpec::Zone::Library);
        // T8-308-S3: a sideboard pick with no Destination$ only reveals and remembers (Extrapolate the Impossible).
        const bool revealPick = fromSideboard && spec.exactly && !spec.hasDestination && spec.rememberChanged &&
                                spec.differentNames && who == nullptr;
        if (spec.exactly && !revealPick) {
            return manual;
        }
        const bool destinationOk =
            revealPick || oppExilePick || graveExilePick ||
            (fromHand && destination == QLatin1String(ZoneNames::GRAVE) && spec.origins.size() == 1) ||
            (fromHand && destination == QLatin1String(ZoneNames::COMMAND) && spec.origins.size() == 1) ||
            destination == QLatin1String(ZoneNames::TABLE) || destination == QLatin1String(ZoneNames::DECK) ||
            destination == QLatin1String(ZoneNames::EXILE) ||
            (destination == QLatin1String(ZoneNames::HAND) && (!fromHand || spansNonHand));
        if (!destinationOk) {
            return manual;
        }
        if (!fromHand && !fromSideboard && !spec.hidden) {
            return manual;
        }
        int wanted = 1;
        if (!effectsupport::amountOf(link, QStringLiteral("ChangeNum"), ctx, &wanted, QStringLiteral("1")) ||
            wanted < 0) {
            return manual;
        }
        // WITH-TOTAL-CMC: the picked cards' mana values may add up to this at most.
        bool hasCmcLimit = false;
        int cmcLimit = 0;
        if (!effectsupport::totalCmcLimit(link, ctx, &hasCmcLimit, &cmcLimit)) {
            return manual;
        }
        if (hasCmcLimit &&
            !rules::eachChangeTypes(spec.changeType.isEmpty() ? QStringLiteral("Card") : spec.changeType).isEmpty()) {
            return manual; // an EACH pick asks once per type: the limit is on all of them together
        }
        Server_Player *caster =
            who ? who : ctx.caster; // CHANGEZONE-V5: DefinedPlayer$ names whose zone and choice it is
        Server_CardZone *source = caster ? caster->getZones().value(origin) : nullptr;
        if (!source) {
            return QStringLiteral("the %1 is unavailable").arg(origin);
        }
        const QString valid = spec.changeType.isEmpty() ? QStringLiteral("Card") : spec.changeType;
        const QStringList each = rules::eachChangeTypes(valid);
        if (!each.isEmpty() &&
            ((fromHand && destination != QLatin1String(ZoneNames::TABLE)) || fromSideboard ||
             origin == QLatin1String(ZoneNames::COMMAND) || caster != ctx.caster || spec.gainControl || spec.atRandom ||
             spec.reorder || spec.attacking || wanted != 1 || link.has(QStringLiteral("Mandatory")))) {
            return manual;
        }
        QList<rules::ValidSelector> selectors;
        QList<std::optional<int>> selectorXs;
        for (const QString &want : each.isEmpty() ? QStringList{valid} : each) {
            const rules::ValidSelector selector =
                rules::ValidSelector::parse(want, {.allowX = true, .allowY = true, .allowNamedVar = true});
            if (!selector.isSupported()) {
                return manual;
            }
            // cmcLEX style tests read X from the ability's SVar (xPaid, a sacrificed card's value, a land count, ...).
            std::optional<int> selectorX;
            if (selector.usesX()) {
                int xv = 0;
                if (!effectsupport::evalAmount(selector.xVar, ctx, &xv)) {
                    return manual;
                }
                selectorX = xv;
            }
            selectors.append(selector);
            selectorXs.append(selectorX);
        }
        // SHARES-VALID-REF: the nested `Valid <selector>` references a ChangeType$ shares test names, read from the
        // board once rather than once per candidate card.
        rules::CardFacts selectorRefs;
        for (const rules::ValidSelector &selector : std::as_const(selectors)) {
            serverrules::fillSelectorRefFacts(selectorRefs, selector, ctx.game, *ctx.library,
                                              ctx.caster ? ctx.caster->getPlayerId() : -1, ctx.sourcePermanent);
        }
        // W15-GAINCONTROL: "put a creature card from a graveyard onto the battlefield under your control": every
        // graveyard, unless the script names a player (DefinedPlayer$, a player target) or says the cards are yours.
        const QStringList alternatives = each.isEmpty() ? valid.split(QLatin1Char(',')) : each;
        // J4d: "put a creature card exiled with this onto the battlefield under your control": the cards the source's
        // exiled-with records name, in any player's exile (a card exiled from an opponent's zone stays there).
        // Q6b: the pool is bounded by the cards a Defined$ value names, so a pick among them may carry a control
        // change or a random selection like any other pick of known cards.
        const bool boundedPool = chooseBounded || (origin == QLatin1String(ZoneNames::EXILE) &&
                                                   valid.contains(QLatin1String("ExiledWithSource")));
        const bool exiledWithPick =
            origin == QLatin1String(ZoneNames::EXILE) && spec.origins.size() == 1 && spec.gainControl &&
            !link.has(QStringLiteral("DefinedPlayer")) && !link.has(QStringLiteral("ValidTgts")) && !spec.atRandom &&
            destination == QLatin1String(ZoneNames::TABLE) && valid.contains(QLatin1String("ExiledWithSource"));
        const bool anyGrave =
            !fromHand && !exiledWithPick && !boundedPool && spec.gainControl &&
            !link.has(QStringLiteral("DefinedPlayer")) && !link.has(QStringLiteral("ValidTgts")) &&
            !std::all_of(alternatives.cbegin(), alternatives.cend(), [](const QString &each) {
                return each.contains(QLatin1String("YouOwn")) || each.contains(QLatin1String("YouCtrl"));
            });
        // SHARES-OWNER: `sharesOwnerWith TriggeredCard` names the trigger card's owner, who may be an opponent
        // (Reincarnation on their creature): the pick reads every graveyard, and the owner filter narrows it.
        const bool sharesOwnerPick = !fromHand && (ctx.triggeredCard || (ctx.spell && ctx.spell->isOfferedTrigger())) &&
                                     origin == QLatin1String(ZoneNames::GRAVE) &&
                                     std::any_of(alternatives.cbegin(), alternatives.cend(), [](const QString &each) {
                                         return each.contains(QLatin1String("sharesOwnerWith TriggeredCard"));
                                     });
        const bool rememberedPick =
            !fromHand && std::all_of(alternatives.cbegin(), alternatives.cend(), [](const QString &each) {
                // T8-799: `IsImprinted` names the cards a Mill link kept on the source (Blanchwood Prowler); it is
                // read like the remembered cards.
                return (each.contains(QLatin1String("IsRemembered")) &&
                        !each.contains(QLatin1String("!IsRemembered"))) ||
                       (each.contains(QLatin1String("IsImprinted")) && !each.contains(QLatin1String("!IsImprinted")));
            });
        // M2-1 / Q2a: a pick across the holder's hand, graveyard and library reads every zone in `extraZones`.
        const bool graveOrExile = spec.origins.size() == 2 &&
                                  spec.origins.contains(rules::ZoneMoveSpec::Zone::Graveyard) &&
                                  spec.origins.contains(rules::ZoneMoveSpec::Zone::Exile);
        // The other zone(s) of a multi-zone pick, in a fixed order: the hand's cards first, then the graveyard's, then
        // the library's.
        QStringList extraZones;
        for (const auto &[each, name] :
             {std::pair{rules::ZoneMoveSpec::Zone::Graveyard, QString(ZoneNames::GRAVE)},
              std::pair{rules::ZoneMoveSpec::Zone::Library, QString(ZoneNames::DECK)},
              std::pair{rules::ZoneMoveSpec::Zone::Hand, QString(ZoneNames::HAND)},
              std::pair{rules::ZoneMoveSpec::Zone::Command, QString(ZoneNames::COMMAND)},
              // T8-308 s1: the permanents the holder controls (to exile only; planMove
              // reads the shape).
              std::pair{rules::ZoneMoveSpec::Zone::Battlefield, QString(ZoneNames::TABLE)}}) {
            if (spec.origins.contains(each) && name != origin) {
                extraZones.append(name);
            }
        }
        // Q2b: a pick that spans the caster's library is private to the chooser (no reveal of the cards it names).
        const bool ownLibraryPick = !ctx.targeted && spec.origins.contains(rules::ZoneMoveSpec::Zone::Library);
        if (graveOrExile && (!rememberedPick || destination == QLatin1String(ZoneNames::EXILE))) {
            return manual;
        }
        // T8-952: the caster's sideboard and face-up exile, to the hand (Karn, the Great Creator).
        const bool sideOrExile = fromSideboard && spec.origins.size() == 2 &&
                                 spec.origins.contains(rules::ZoneMoveSpec::Zone::Exile) &&
                                 destination == QLatin1String(ZoneNames::HAND) && !who && !spec.gainControl &&
                                 !spec.atRandom && !spec.reorder && !spec.shuffle && !spec.exactly;
        if (fromSideboard && spec.origins.size() == 2 && !sideOrExile) {
            return manual;
        }
        const bool commandOnly = origin == QLatin1String(ZoneNames::COMMAND);
        const bool exileOnly = (origin == QLatin1String(ZoneNames::EXILE) || commandOnly) && !graveOrExile;
        if (exileOnly &&
            (anyGrave || (spec.gainControl && !exiledWithPick && !boundedPool) || (spec.atRandom && !boundedPool) ||
             spec.reorder || spec.shuffle || !spec.withCountersType.isEmpty() ||
             destination == QLatin1String(ZoneNames::EXILE) || destination == QLatin1String(ZoneNames::DECK))) {
            return manual;
        }
        QList<QList<Server_Card *>> matching(selectors.size()); // per type of EACH; one list otherwise
        QList<Server_Card *> candidates;                        // the cards of every list, each once
        QList<Server_Card *> pool;
        QHash<Server_Card *, Server_Player *> holders; // only the cards of another player's graveyard
        QHash<const Server_Card *, QString> otherZone; // only the cards that are not in `origin`
        QList<Server_Player *> owners{caster};
        if (oppExilePick) {
            owners.clear();
            for (Server_Player *p : ctx.players) {
                if (p != caster) {
                    owners.append(p);
                }
            }
        } else if (anyGrave || sharesOwnerPick || exiledWithPick || graveExilePick || !choosePool.isEmpty()) {
            for (Server_Player *p : ctx.players) {
                if (p != caster) {
                    owners.append(p);
                }
            }
        }
        for (Server_Player *p : owners) {
            Server_CardZone *zone = p->getZones().value(origin);
            // Q6b: a pick bounded by `ChooseFromDefined$` takes its cards from that list, wherever they are now (an
            // earlier link of this resolve may still move them into the origin zone).
            QList<Server_Card *> cards;
            if (chooseBounded) {
                for (Server_Card *card : choosePool) {
                    Server_CardZone *at = card->getZone();
                    auto *holder = at ? qobject_cast<Server_Player *>(at->getPlayer()) : nullptr;
                    if (holder == p) {
                        cards.append(card);
                    }
                }
            } else {
                cards = zone ? zone->getCards() : QList<Server_Card *>();
            }
            cards.removeIf([](const Server_Card *card) { return !serverrules::exists(card); });
            if (commandOnly) {
                // The command zone also holds emblems, the ring and dungeons; only commanders are cards to move.
                cards.erase(std::remove_if(cards.begin(), cards.end(),
                                           [](const Server_Card *card) { return !card->isCommander(); }),
                            cards.end());
            }
            for (const QString &extraName : std::as_const(extraZones)) {
                Server_CardZone *extra = p->getZones().value(extraName);
                for (Server_Card *card : extra ? extra->getCards() : QList<Server_Card *>()) {
                    if (!serverrules::exists(card)) {
                        continue;
                    }
                    const bool emblem = extraName == QLatin1String(ZoneNames::COMMAND) && !card->isCommander();
                    // A permanent already set to leave this resolve can't be picked a second time.
                    const bool leaving =
                        extraName == QLatin1String(ZoneNames::TABLE) && ctx.isLeaving && ctx.isLeaving(card);
                    if (!emblem && !leaving && !cards.contains(card)) {
                        otherZone.insert(card, extraName);
                        cards.append(card);
                    }
                }
            }
            Server_CardZone *exiled = (graveOrExile || sideOrExile) ? p->getZones().value(ZoneNames::EXILE) : nullptr;
            for (Server_Card *card : exiled ? exiled->getCards() : QList<Server_Card *>()) {
                if (!card->getFaceDown()) {
                    otherZone.insert(card, QString(ZoneNames::EXILE));
                    cards.append(card);
                }
            }
            // The plan is made before anything moves: a remembered card still in the library is one an earlier Mill
            // link is about to put into the graveyard (CR 701.17c).
            // t8-1045: the remembered cards are already the pool (choosePool), wherever they are now.
            if (rememberedPick && ctx.remembered && !rememberedGainPick) {
                // Imprinted cards join the pool here; the facts loop below sets imprintedKnown / isImprinted for them.
                QList<Server_Card *> named = ctx.remembered->cards;
                for (Server_Card *card : ctx.remembered->imprinted) {
                    if (!named.contains(card)) {
                        named.append(card);
                    }
                }
                for (Server_Card *card : std::as_const(named)) {
                    Server_CardZone *at = card->getZone();
                    if (!at || at->getPlayer() != p) {
                        continue;
                    }
                    if (at->getName() == QLatin1String(ZoneNames::DECK)) {
                        cards.append(card);
                    } else if (at->getName() == QLatin1String(ZoneNames::TABLE) ||
                               at->getName() == QLatin1String(ZoneNames::HAND)) {
                        return QStringLiteral("can't tell where %1 will be; resolve it by hand").arg(nameOf(card));
                    }
                }
            }
            // Q6b: only the cards the Defined$ value named stay in the pick (none when it named none).
            if (chooseBounded) {
                cards.erase(std::remove_if(cards.begin(), cards.end(),
                                           [&](Server_Card *card) { return !choosePool.contains(card); }),
                            cards.end());
            }
            // B1: a pick that is not among the remembered cards reads the whole exile. A face-down card there is
            // known only to its controller, so the filter can't be read from it.
            if (exileOnly && !rememberedPick) {
                for (Server_Card *card : cards) {
                    if (card->getFaceDown()) {
                        return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                            .arg(QStringLiteral("a face-down exiled card"), valid);
                    }
                }
            }
            // A graveyard card an earlier link of this resolve (an earlier pass of a Repeat) already exiles is gone;
            // it can't be offered or picked again.
            if (ctx.isExiledFromGrave && origin == QLatin1String(ZoneNames::GRAVE) &&
                destination == QLatin1String(ZoneNames::EXILE)) {
                cards.erase(std::remove_if(cards.begin(), cards.end(),
                                           [&](const Server_Card *card) { return ctx.isExiledFromGrave(card); }),
                            cards.end());
            }
            for (Server_Card *card : cards) {
                if (p != caster) {
                    holders.insert(card, p);
                }
                pool.append(card);
            }
        }
        auto originOf = [&](const Server_Card *card) { return otherZone.value(card, origin); };
        auto holderOf = [&](const Server_Card *card) { return holders.value(const_cast<Server_Card *>(card), caster); };
        const QList<Server_Card *> drawn =
            fromHand && ctx.plannedDrawn ? ctx.plannedDrawn->value(caster) : QList<Server_Card *>();
        pool.append(drawn); // PROMPT-AFTER: "draw a card, then put a land from your hand" may take the drawn one
        QSet<const Server_Card *> exiledWithSource;
        const bool readsExiledWithSource = exileOnly && valid.contains(QLatin1String("ExiledWithSource"));
        if (readsExiledWithSource) {
            if (const QString reason = effecthandlers::exiledWithSourceCards(ctx, exiledWithSource);
                !reason.isEmpty()) {
                return reason;
            }
        }
        // The card whose trigger this is: the source recorded on the offer token, as the same object (or the object it
        // became on leaving the battlefield), never the event's card (CR 400.7).
        const Server_Card *triggerSource = effectsupport::triggerSourceFor(ctx.spell);
        for (Server_Card *card : pool) {
            const bool yours = holderOf(card) == caster;
            rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, yours, card == triggerSource);
            // `ChangeType$ ...ControlledByTargeted`: the holder is the link's player target.
            facts.targetPlayerKnown = ctx.targetPlayer != nullptr;
            facts.controlledByTarget = ctx.targetPlayer != nullptr && holderOf(card) == ctx.targetPlayer;
            // T8-675: `Card.targetedBy` is the card the spell targeted (Whirlpool Whelm's clash branch moves it).
            effectsupport::applyEffectTargetFacts(facts, ctx, card);
            facts.exiledWithSourceKnown = readsExiledWithSource;
            facts.exiledWithSource = exiledWithSource.contains(card);
            facts.offBattlefield = originOf(card) != QLatin1String(ZoneNames::TABLE); // `Permanent`: no instants
            facts.ownerKnown = true; // a hand or graveyard holds its owner's cards
            facts.ownerId = holderOf(card)->getPlayerId();
            // A pick from the targeted player's own zone: "YouOwn" / "OppOwn" are read from the ability's controller,
            // not from whoever's zone is picked. Other picks keep the picker as "you" (an opponent paying a cost).
            facts.youOwn = ctx.targetPlayer && ctx.caster && holderOf(card) == ctx.targetPlayer
                               ? holderOf(card) == ctx.caster
                               : yours;
            if (ctx.spell && ctx.spell->isOfferedTrigger() && ctx.spell->getOfferedEvent().owner >= 0) {
                facts.triggeredCardOwnerId = ctx.spell->getOfferedEvent().owner; // recorded when the card moved
            } else if (ctx.triggeredCard && ctx.triggeredCard->getZone() && ctx.triggeredCard->getZone()->getPlayer()) {
                facts.triggeredCardOwnerId = ctx.triggeredCard->getZone()->getName() == QLatin1String(ZoneNames::TABLE)
                                                 ? ctx.triggeredCard->getOwnerPlayerId()
                                                 : ctx.triggeredCard->getZone()->getPlayer()->getPlayerId();
            }
            fillOwnedByIds(facts, ctx);
            facts.rememberedKnown = ctx.remembered && ctx.remembered->produced;
            facts.isRemembered = ctx.remembered && ctx.remembered->cards.contains(card);
            // `Card.ChosenCard`: the cards an earlier ChooseCard of this resolve planned (a RepeatEach pass narrows
            // them to its own card).
            if (ctx.remembered && ctx.remembered->chosenProduced) {
                facts.chosenCardKnown = true;
                facts.isChosenCard = ctx.remembered->chosen.contains(card);
            }
            // T8-601: `Card.IsImprinted`: the cards an earlier link of this resolve imprinted (e.g. Invasion of Alara).
            facts.imprintedKnown = ctx.remembered != nullptr;
            facts.isImprinted = facts.imprintedKnown && definedresolver::isImprinted(ctx, card);
            // #2527: a RepeatEach pass frames its player as the remembered one, so a ChangeType$ selector's
            // RememberedPlayerCtrl reads the cards that player holds.
            effectsupport::applyRememberedPlayers(facts, ctx.remembered, holderOf(card));
            // t8-941: `ControlledBy TriggeredPlayer` (Omen Machine): true when the player holding the exiled card (the
            // controller the filter asks about) is the trigger's player. The holder's id is the one compared with the
            // trigger's player inside applyTriggeredTargetFacts, so a card in another player's exile never matches.
            if (origin == QLatin1String(ZoneNames::EXILE)) {
                if (const Server_Player *holder = holderOf(card)) {
                    effectsupport::applyTriggeredTargetFacts(facts, ctx.spell, holder->getPlayerId());
                }
            }
            effectsupport::applySpellChosenType(facts, ctx.remembered); // N2: `Card.NamedCard` from a spell's name
            facts.selectorRefs = selectorRefs.selectorRefs;
            for (int i = 0; i < selectors.size(); ++i) {
                facts.xValue = selectorXs[i];
                const rules::Match m = selectors[i].matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; resolve it by hand").arg(nameOf(card), valid);
                }
                if (m == rules::Match::Yes) {
                    matching[i].append(card);
                    if (!candidates.contains(card)) {
                        candidates.append(card);
                    }
                }
            }
        }
        if (ctx.remembered) {
            ctx.remembered->produced = true;
        }
        // `MinTotalCMC$ N` (a CollectEvidence cost): the pick is any number of the cards whose mana values total at
        // least N. A pool that cannot reach N refuses the whole payment, so nothing moves.
        int minTotalCmc = 0;
        if (link.has(QStringLiteral("MinTotalCMC"))) {
            if (!effectsupport::amountOf(link, QStringLiteral("MinTotalCMC"), ctx, &minTotalCmc) || minTotalCmc < 1 ||
                origin != QLatin1String(ZoneNames::GRAVE) || destination != QLatin1String(ZoneNames::EXILE)) {
                return manual;
            }
            // A card an earlier link of this cost already exiles can't be exiled again.
            if (ctx.isExiledFromGrave) {
                candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
                                                [&](const Server_Card *card) { return ctx.isExiledFromGrave(card); }),
                                 candidates.end());
            }
            // A card whose mana value can't be read is left out of the pick; known cards that already reach N still
            // pay.
            int available = 0;
            const Server_Card *unreadable = nullptr;
            QList<Server_Card *> readable;
            for (Server_Card *card : std::as_const(candidates)) {
                const rules::CardFacts facts =
                    serverrules::factsOf(*ctx.library, card, holderOf(card) == caster, false);
                if (!facts.cmcKnown) {
                    unreadable = unreadable ? unreadable : card;
                    continue;
                }
                available += facts.cmc;
                readable.append(card);
            }
            if (available < minTotalCmc && unreadable) {
                return QStringLiteral("can't tell the mana value of %1; resolve it by hand").arg(nameOf(unreadable));
            }
            candidates = readable;
            // Neither a card the cost exiles first nor an unreadable one may be offered or counted by the pick.
            for (QList<Server_Card *> &list : matching) {
                list.erase(std::remove_if(list.begin(), list.end(),
                                          [&](Server_Card *card) { return !candidates.contains(card); }),
                           list.end());
            }
            if (available < minTotalCmc) {
                return QStringLiteral("the graveyard has mana value %1, not the %2 needed to collect evidence")
                    .arg(available)
                    .arg(minTotalCmc);
            }
            wanted = int(candidates.size());
        }
        if (candidates.isEmpty() || wanted == 0) {
            forgetOthers(spec, ctx);
            // CR 701.20 / 701.24: "put ... into your library. Shuffle" shuffles even when no card was put there.
            if (spec.shuffle && destination == QLatin1String(ZoneNames::DECK)) {
                out.effects.append(effecthandlers::makeShuffleEffect(caster));
            }
            return {}; // nothing to put
        }
        // B3 `AttachedTo$ Self | ParentTarget` on a hand pick: the permanent the picked card enters attached to. The
        // pick is private, so a card that can't go onto the host refuses the whole move without naming it.
        Server_Card *attachHost = nullptr;
        Server_Player *attachController = nullptr;
        if (!spec.attachedTo.isEmpty()) {
            if (!fromHand || destination != QLatin1String(ZoneNames::TABLE) || wanted != 1 || caster != ctx.caster ||
                link.has(QStringLiteral("DefinedPlayer")) || spec.gainControl) {
                return manual;
            }
            if (spec.attachedTo == QLatin1String("Self")) {
                attachHost = ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell;
            } else if (spec.attachedTo == QLatin1String("ParentTarget") && ctx.parentTargets.size() == 1) {
                attachHost = ctx.parentTargets.first().card;
            } else if (spec.attachedTo == QLatin1String("TriggeredSourceLKICopy")) {
                // Holy Avenger: the creature that dealt the damage the trigger is about.
                attachHost = ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedEvent().damageSourcePtr()
                                                                        : nullptr;
            }
            Server_CardZone *hostZone = attachHost ? attachHost->getZone() : nullptr;
            if (hostZone && hostZone->getName() == QLatin1String(ZoneNames::TABLE)) {
                attachController = qobject_cast<Server_Player *>(hostZone->getPlayer());
            }
            if (!attachHost || !attachController) {
                return QStringLiteral("the permanent to attach to is gone or can't be told; resolve it by hand");
            }
            for (Server_Card *candidate : candidates) {
                if (!effecthandlers::attachedToRefusal(ctx, candidate, caster, attachHost, attachController)
                         .isEmpty()) {
                    return QStringLiteral("a card this pick can take can't be attached to the permanent, or the "
                                          "server can't tell; put it by hand");
                }
            }
        }
        // `AnyNumber$ True`: the chooser takes none up to all of the candidates (up to ChangeNum$ when it is given);
        // never forced.
        const bool anyNumber = link.param(QStringLiteral("AnyNumber")).trimmed() == QLatin1String("True");
        if (anyNumber && !link.has(QStringLiteral("ChangeNum"))) {
            wanted = int(candidates.size());
        }
        const bool mustChoose = !anyNumber &&
                                link.param(QStringLiteral("Mandatory")).trimmed() == QLatin1String("True") &&
                                link.param(QStringLiteral("Optional")).trimmed().isEmpty();
        const int most = qMin(wanted, int(candidates.size()));
        QList<Server_Card *> chosen;
        // Exactly the number named, or none: too few cards with different names reveals nothing.
        if (revealPick) {
            QSet<QString> distinct;
            for (const Server_Card *each : std::as_const(candidates)) {
                distinct.insert(ctx.library->realName(each->getName()));
            }
            if (wanted < 2 || int(distinct.size()) < wanted) {
                forgetOthers(spec, ctx);
                return {};
            }
        }
        // `AtRandom$ True`: the server picks `most` of the candidates itself; nobody is asked. Q6b: a pool bounded by
        // cards the effect knows (ExiledWithSource, ChooseFromDefined) may hold another player's cards.
        // A random pick across every graveyard (Call from the Grave) enters under the caster's control like the
        // picked one: the other graveyards' cards are the point, not a reason to refuse.
        if (spec.atRandom &&
            (!ctx.spell || !rng || spec.reorder || graveOrExile || (!holders.isEmpty() && !boundedPool && !anyGrave))) {
            return manual;
        }
        const bool forced = !spec.atRandom && !hasCmcLimit && mustChoose && candidates.size() <= wanted;
        Server_Player *decider = nullptr;
        // Q2d: a card taken from another player's hand under the caster's control (GainControl$ True) is chosen by the
        // caster, not by the hand's owner.
        Server_Player *choiceOwner = spec.gainControl && fromHand && ctx.caster ? ctx.caster : caster;
        if (!spec.atRandom && (!forced || (spec.reorder && candidates.size() > 1))) {
            bool pending = false;
            if (const QString reason = effecthandlers::chooserOrAsk(link, ctx, choiceOwner, decider, pending);
                !reason.isEmpty() || pending) {
                return reason;
            }
        }
        const bool own = decider == caster;
        // A library addresses its cards by position, and those positions can equal the ids of cards in other zones:
        // a pick that spans the library keys its options by zone too.
        auto slotOf = [&](const Server_Card *card) {
            const Server_CardZone *zone = card->getZone();
            // A hidden zone (the library, the sideboard) addresses its cards by position.
            if ((ownLibraryPick || fromSideboard) && zone && zone->getType() == ServerInfo_Zone::HiddenZone) {
                return int(zone->getCards().indexOf(const_cast<Server_Card *>(card)));
            }
            return card->getId();
        };
        auto keyOf = [&](const Server_Card *card) {
            // card ids are per player, so a card of another graveyard names its holder too
            const Server_Player *holder = holderOf(card);
            const QString where = (ownLibraryPick || sideOrExile) ? originOf(card) + QLatin1Char(':') : QString();
            return holder == caster
                       ? QStringLiteral("%1c%2").arg(where).arg(slotOf(card))
                       : QStringLiteral("p%1%2c%3").arg(holder->getPlayerId()).arg(where).arg(slotOf(card));
        };
        auto optionFor = [&](const Server_Card *card) {
            PromptOption o;
            o.key = keyOf(card);
            o.label = card->getName();
            o.playerId = holderOf(card)->getPlayerId();
            o.zoneName = originOf(card);
            o.cardId = slotOf(card);
            return o;
        };
        auto askAbout = [&](const PromptSpec &prompt, const QList<Server_Card *> &shown, QStringList &keys) {
            // A card still in the library (about to be milled) is revealed by the question, as a drawn one is. A
            // pick across the library is private to the chooser: nothing is revealed to the table.
            const bool revealsDrawn =
                !ownLibraryPick && std::any_of(shown.cbegin(), shown.cend(), [&](Server_Card *card) {
                    return drawn.contains(card) ||
                           (card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::DECK));
                });
            return (revealsDrawn ? ctx.askRevealingDraw : ctx.ask)(prompt, keys);
        };
        if (forced) {
            chosen = candidates;
        } else if (spec.atRandom) {
            // Every card gets a random rank kept on the spell, so planning again after a prompt answer picks the same
            // cards instead of drawing anew (the keys are negative: dice rolls count from 0).
            // Card ids are only unique per player: the key names the player holding the card.
            chosen.append(effectsupport::randomSubset(ctx.spell, candidates, most, 1000000, [&](const Server_Card *c) {
                return -(5000000 + holderOf(c)->getPlayerId() * 100000 + c->getId() + 1);
            }));
        } else {
            for (int type = 0; type < matching.size(); ++type) {
                QList<Server_Card *> offered;
                for (Server_Card *card : std::as_const(matching[type])) {
                    if (!chosen.contains(card)) { // already taken for an earlier EACH type
                        offered.append(card);
                    }
                }
                if (offered.isEmpty()) {
                    continue;
                }
                PromptSpec prompt;
                prompt.kind = PromptSpec::PickCards;
                prompt.responderId = decider->getPlayerId(); // only the chooser gets the options
                prompt.min = mustChoose ? most : 0;
                prompt.max = most;
                const QString what = !each.isEmpty() ? QStringLiteral("up to one %1 card").arg(selectorNoun(each[type]))
                                     : wanted == 1   ? QStringLiteral("a card")
                                                     : QStringLiteral("up to %1 cards").arg(wanted);
                const QString whose = own ? QStringLiteral("your") : QStringLiteral("that player's");
                // One name for a pick across several of the caster's zones ("your hand or library").
                QString zonesText;
                if (spec.origins.size() >= 2 &&
                    std::all_of(spec.origins.cbegin(), spec.origins.cend(), [](rules::ZoneMoveSpec::Zone zone) {
                        return zone == rules::ZoneMoveSpec::Zone::Hand ||
                               zone == rules::ZoneMoveSpec::Zone::Graveyard ||
                               zone == rules::ZoneMoveSpec::Zone::Library || zone == rules::ZoneMoveSpec::Zone::Command;
                    })) {
                    QStringList zoneNames;
                    for (const auto &[each, name] :
                         {std::pair{rules::ZoneMoveSpec::Zone::Hand, QStringLiteral("hand")},
                          std::pair{rules::ZoneMoveSpec::Zone::Graveyard, QStringLiteral("graveyard")},
                          std::pair{rules::ZoneMoveSpec::Zone::Library, QStringLiteral("library")},
                          std::pair{rules::ZoneMoveSpec::Zone::Command, QStringLiteral("command zone")}}) {
                        if (spec.origins.contains(each)) {
                            zoneNames.append(name);
                        }
                    }
                    zonesText = QStringLiteral(" ") + zoneNames.join(QStringLiteral(" or "));
                }
                const QString where = oppExilePick     ? QStringLiteral("an opponent's exile")
                                      : graveExilePick ? QStringLiteral("exile")
                                      : anyGrave       ? QStringLiteral("a graveyard")
                                                       : whose + (!zonesText.isEmpty() ? zonesText
                                                                  : fromHand           ? QStringLiteral(" hand")
                                                                  : sideOrExile        ? QStringLiteral(" sideboard or exile")
                                                                  : fromSideboard      ? QStringLiteral(" sideboard")
                                                                  : graveOrExile       ? QStringLiteral(" graveyard or exile")
                                                                  : commandOnly        ? QStringLiteral(" command zone")
                                                                                       : QStringLiteral(" graveyard"));
                prompt.text =
                    revealPick ? QStringLiteral("Reveal exactly %1 cards you own with different names from outside the "
                                                "game, or none")
                                     .arg(wanted)
                    : destination == QLatin1String(ZoneNames::TABLE)
                        ? QStringLiteral("Choose %1 from %2 to put onto the battlefield").arg(what, where)
                    : destination == QLatin1String(ZoneNames::HAND)
                        ? QStringLiteral("Choose %1 from %2 to return to %3 hand")
                              .arg(what, where, own ? QStringLiteral("your") : QStringLiteral("their"))
                    : destination == QLatin1String(ZoneNames::EXILE)
                        ? QStringLiteral("Choose %1 from %2 to exile").arg(what, where)
                    : destination == QLatin1String(ZoneNames::GRAVE)
                        ? QStringLiteral("Choose %1 from %2 to put into its owner's graveyard").arg(what, where)
                    : destination == QLatin1String(ZoneNames::COMMAND)
                        ? QStringLiteral("Choose %1 from %2 to put into the command zone").arg(what, where)
                        : QStringLiteral("Choose %1 from %2 to put %3 %4 library")
                              .arg(what, where,
                                   x == -1 ? QStringLiteral("on the bottom of") : QStringLiteral("on top of"),
                                   own ? QStringLiteral("your") : QStringLiteral("their"));
                if (spec.differentNames && most > 1) {
                    prompt.text += QStringLiteral(" (different names)");
                }
                if (link.has(QStringLiteral("DifferentCMC"))) {
                    prompt.text += QStringLiteral(" (different mana values)");
                }
                for (const Server_Card *card : std::as_const(offered)) {
                    prompt.options.append(optionFor(card));
                }
                if (hasCmcLimit) {
                    prompt.min = 0;
                    prompt.text += QStringLiteral(" (total mana value %1 or less)").arg(cmcLimit);
                    if (!effectsupport::budgetPromptByManaValue(prompt, cmcLimit, ctx, offered)) {
                        return QStringLiteral("a card's mana value can't be read, so the WithTotalCMC$ limit can't be "
                                              "checked; resolve it by hand");
                    }
                }
                QStringList keys;
                if (!askAbout(prompt, offered, keys)) {
                    return {}; // the resolver reports the question, or why the stored answer no longer fits
                }
                for (const QString &key : keys) {
                    Server_Card *picked = nullptr;
                    for (Server_Card *card : std::as_const(offered)) {
                        if (keyOf(card) == key) {
                            picked = card;
                        }
                    }
                    if (!picked) {
                        return QStringLiteral("the chosen card is no longer in the %1").arg(origin);
                    }
                    if (!chosen.contains(picked)) {
                        chosen.append(picked);
                    }
                }
                if (chosen.size() > (type + 1) * wanted) {
                    return QStringLiteral("more cards were chosen than the effect allows");
                }
            }
        }
        if (hasCmcLimit) {
            int total = 0;
            for (const Server_Card *picked : std::as_const(chosen)) {
                int value = 0;
                if (!effectsupport::pickManaValue(ctx, picked, value)) {
                    return QStringLiteral("a chosen card's mana value can't be read, so the WithTotalCMC$ limit can't "
                                          "be checked");
                }
                total += value;
            }
            if (total > cmcLimit) {
                return QStringLiteral("the chosen cards' mana values total %1, more than %2").arg(total).arg(cmcLimit);
            }
        }
        if (minTotalCmc > 0) {
            int total = 0;
            for (const Server_Card *picked : std::as_const(chosen)) {
                const rules::CardFacts facts =
                    serverrules::factsOf(*ctx.library, picked, holderOf(picked) == caster, false);
                total += facts.cmcKnown ? facts.cmc : 0;
            }
            if (total < minTotalCmc) {
                return QStringLiteral("the chosen cards total mana value %1, less than the %2 needed")
                    .arg(total)
                    .arg(minTotalCmc);
            }
        }
        // `DifferentNames$ True` (Eerie Ultimatum): no two of the picked cards share a name. The pick is refused, so
        // nothing moves; the player picks again.
        // `DifferentCMC$`, `WithTotalPower$`, `WithTotalCardTypes$`: the picks as one set.
        rules::SetConstraint constraint;
        constraint.differentCmcs = link.has(QStringLiteral("DifferentCMC"));
        constraint.minTotalCardTypes = link.param(QStringLiteral("WithTotalCardTypes")).trimmed().toInt();
        if (link.has(QStringLiteral("WithTotalPower"))) {
            int most = 0;
            if (!effectsupport::amountOf(link, QStringLiteral("WithTotalPower"), ctx, &most, QStringLiteral("0"))) {
                return manual;
            }
            constraint.maxTotalPower = most;
        }
        if (constraint.differentCmcs || constraint.minTotalCardTypes > 0 || constraint.maxTotalPower) {
            QList<rules::CardFacts> facts;
            for (const Server_Card *picked : std::as_const(chosen)) {
                facts.append(serverrules::factsOf(*ctx.library, picked, holderOf(picked) == caster, false));
            }
            if (const QString bad = constraint.violation(facts); !bad.isEmpty()) {
                return bad;
            }
        }
        if (spec.differentNames) {
            QSet<QString> names;
            for (const Server_Card *picked : std::as_const(chosen)) {
                const QString name = ctx.library->realName(picked->getName());
                if (names.contains(name)) {
                    return QStringLiteral("the chosen cards must all have different names");
                }
                names.insert(name);
            }
        }
        if (revealPick) {
            // Exactly ChangeNum$ cards or none. The cards stay in the sideboard; the next link reads them as the
            // remembered ones (nothing moves, so there is nothing to undo here).
            if (!chosen.isEmpty() && int(chosen.size()) != wanted) {
                return QStringLiteral("exactly %1 cards must be revealed, or none").arg(wanted);
            }
            forgetOthers(spec, ctx);
            if (ctx.remembered) {
                for (Server_Card *card : std::as_const(chosen)) {
                    if (!ctx.remembered->cards.contains(card)) {
                        ctx.remembered->cards.append(card);
                    }
                }
                ctx.remembered->produced = true;
            }
            return {};
        }
        // Q6c: the top or the bottom of the library for the picked cards (Dream Cache): asked once, after the pick.
        if (spec.hasAlternative && destination == QLatin1String(ZoneNames::DECK) && !chosen.isEmpty()) {
            EffectTarget subject{nullptr, chosen.first(), caster};
            if (const QString reason = askOwnerPosition(spec, ctx, subject, x); !reason.isEmpty()) {
                return reason;
            }
            if (x == kNoAnswer) {
                return {};
            }
        }
        // `Reorder$ True`: the chooser orders them, the first the highest in the library.
        if (spec.reorder && chosen.size() > 1) {
            PromptSpec order;
            order.kind = PromptSpec::OrderCards;
            order.responderId = decider->getPlayerId();
            order.min = order.max = int(chosen.size());
            order.text = QStringLiteral("Put the cards %1 %2 library in any order (first is %3)")
                             .arg(x == -1 ? QStringLiteral("on the bottom of") : QStringLiteral("on top of"),
                                  own ? QStringLiteral("your") : QStringLiteral("their"),
                                  x == -1 ? QStringLiteral("highest") : QStringLiteral("on top"));
            for (const Server_Card *card : chosen) {
                order.options.append(optionFor(card));
            }
            QStringList keys;
            if (!askAbout(order, chosen, keys)) {
                return {};
            }
            QList<Server_Card *> ordered;
            for (const QString &key : keys) {
                for (Server_Card *card : chosen) {
                    if (keyOf(card) == key && !ordered.contains(card)) {
                        ordered.append(card);
                    }
                }
            }
            if (ordered.size() != chosen.size()) {
                return QStringLiteral("the chosen order doesn't list every card");
            }
            chosen = ordered;
        }
        QHash<const Server_Card *, QString> manualEnterReasons;
        for (Server_Card *card : chosen) {
            if (card->getFaceDown()) {
                return QStringLiteral("%1 is a copy or face-down card; resolve it by hand").arg(nameOf(card));
            }
            if (const Server_Card *replacer =
                    effectsupport::blockingReplacer(*ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, card,
                                                    forgeZone(originOf(card)), forgeZone(destination))) {
                return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
            }
            if (destination == QLatin1String(ZoneNames::TABLE)) {
                if (const QString reason = effecthandlers::entersBattlefieldReason(ctx, card, attachHost != nullptr);
                    !reason.isEmpty()) {
                    manualEnterReasons.insert(card, reason);
                }
            }
        }
        // param:ChangeZone.Attacking: the one defender for every card this link puts onto the battlefield, asked
        // once (chooseAttackDefender) before any of them move. `Attacking$ TriggeredDefender` (Kaalia of the Vast)
        // takes the player the trigger's event defended instead of asking.
        const bool attackingTriggeredDefender =
            link.param(QStringLiteral("Attacking")).trimmed() == QLatin1String("TriggeredDefender");
        int attackDefenderPlayerId = -1;
        int attackDefenderCardId = -1;
        const bool attackingDefenderOrPw = attackingDefenderOrPlaneswalker(link);
        if ((spec.attacking || attackingTriggeredDefender || attackingDefenderOrPw) &&
            destination == QLatin1String(ZoneNames::TABLE) && !chosen.isEmpty()) {
            if (attackingDefenderOrPw) {
                bool pending = false;
                if (const QString reason =
                        chooseDefenderOrPlaneswalker(ctx, spec.gainControl ? ctx.caster : caster,
                                                     attackDefenderPlayerId, attackDefenderCardId, pending);
                    !reason.isEmpty()) {
                    return reason;
                }
                if (pending) {
                    return {}; // the resolver reports the question
                }
            } else if (attackingTriggeredDefender) {
                const int defender =
                    ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedEvent().defendingPlayer : -1;
                if (defender < 0) {
                    return QStringLiteral("can't tell which player the trigger defended; resolve the attack by hand");
                }
                attackDefenderPlayerId = defender;
            } else {
                bool pending = false;
                if (const QString reason = chooseAttackDefender(ctx, caster, attackDefenderPlayerId, pending);
                    !reason.isEmpty()) {
                    return reason;
                }
                if (pending) {
                    return {}; // the resolver reports the question
                }
            }
        }
        // param:ChangeZone.Blocking: the entered creature blocks the trigger's attacker (Aetherplasm). The record is
        // the one `Defined$ TriggeredAttacker` reads; the combat key keeps the attacker's controller as it attacked.
        const bool blockingTriggeredAttacker = spec.blocking == QLatin1String("TriggeredAttacker");
        int blockAttackerPlayerId = -1;
        int blockAttackerCardId = -1;
        if (blockingTriggeredAttacker && destination == QLatin1String(ZoneNames::TABLE) && !chosen.isEmpty()) {
            Server_Card *attacker =
                ctx.spell && ctx.spell->isOfferedTrigger() ? ctx.spell->getOfferedEvent().attackerPtr() : nullptr;
            if (attacker) {
                for (const CombatAttack &attack : ctx.game->getCombat().getAttacks()) {
                    if (attack.attackerCardId == attacker->getId()) {
                        blockAttackerPlayerId = attack.attackerPlayerId;
                        blockAttackerCardId = attack.attackerCardId;
                        break;
                    }
                }
            }
            if (blockAttackerPlayerId < 0) {
                return QStringLiteral("can't tell which creature this blocks; resolve the block by hand");
            }
            for (Server_Card *card : chosen) {
                if (!ctx.library) {
                    return manual;
                }
                const rules::CardFacts facts =
                    serverrules::factsOf(*ctx.library, card, card->getZone() && card->getZone()->getPlayer() == caster,
                                         false, false, nullptr, false);
                if (!facts.typesKnown || !facts.types.contains(QStringLiteral("Creature"))) {
                    return QStringLiteral("only a creature can enter blocking; resolve it by hand");
                }
            }
        }
        // Each card put on top covers the one before it, so the first of the order moves last.
        if (spec.reorder && x == 0) {
            std::reverse(chosen.begin(), chosen.end());
        }
        forgetOthers(spec, ctx);
        // W13-COUNTERS-PICK: the picked cards land on the battlefield with counters. Q2d: or in exile with them.
        QString pickCounterType;
        int pickCounterAmount = 0;
        if ((destination == QLatin1String(ZoneNames::TABLE) || destination == QLatin1String(ZoneNames::EXILE)) &&
            !spec.withCountersType.isEmpty() &&
            (spec.withCountersAmount > 0 || !spec.withCountersAmountExpr.isEmpty())) {
            if (!counterAmountOf(spec, ctx, pickCounterAmount)) {
                return manual;
            }
            pickCounterType = spec.withCountersType;
        }
        int depth = int(chosen.size());
        QList<Server_Player *> toShuffle;
        QList<PreMoveEnterItem> enterItems;
        for (Server_Card *card : chosen) {
            --depth;
            if (moved) {
                moved->append(card);
            }
            if (const QString reason = enterCountersRefusal(ctx, destination, pickCounterType, pickCounterAmount);
                !reason.isEmpty()) {
                return reason;
            }
            const bool leavesHand = originOf(card) == QLatin1String(ZoneNames::HAND);
            // T8-308 s1: a permanent picked across the zones leaves the battlefield like any other (a token ceases to
            // exist); one the server can't bring back faithfully stays manual.
            if (originOf(card) == QLatin1String(ZoneNames::TABLE)) {
                if (card->getFaceDown() || card->isMerged()) {
                    return QStringLiteral("%1 is a copy, face-down or merged card; resolve it by hand")
                        .arg(nameOf(card));
                }
                if (const QString reason = planFromBattlefield(ctx, card, holderOf(card), destination, x, out);
                    !reason.isEmpty()) {
                    return reason;
                }
                continue;
            }
            // Q2d `GainControl$ True`: a card taken from another player's hand enters the caster's battlefield.
            Server_Player *enterer =
                fromHand ? (spec.gainControl ? ctx.caster : caster) : (spec.gainControl ? ctx.caster : holderOf(card));
            if (leavesHand) {
                out.effects.append(std::make_shared<LeaveHandEffect>(
                    ctx.game, card, caster, destination, x, spec.tapped, pickCounterType, pickCounterAmount, depth,
                    QString(ZoneNames::HAND), spec.exileFaceDown || spec.faceDown,
                    spec.gainControl ? ctx.caster : nullptr,
                    link.param(QStringLiteral("WithMayLook")).trimmed() == QLatin1String("True") ? caster : nullptr,
                    spec.foretold, foretoldCostText(ctx, card, spec), spec.faceDown && spec.hasFaceDownPower,
                    spec.faceDownPower, spec.faceDownToughness));
            } else {
                out.effects.append(std::make_shared<LeaveRememberedEffect>(
                    ctx.game, card, holderOf(card), originOf(card), destination, x, spec.tapped, QString(), false,
                    spec.gainControl ? ctx.caster : nullptr, pickCounterType, pickCounterAmount, nullptr, nullptr,
                    nullptr, link.param(QStringLiteral("Reveal")).trimmed() == QLatin1String("True")));
            }
            // Remembered once its move is planned: a card the plan does not move has no LKI to keep. It marks the
            // set produced so a later link of this resolve reads it (a `Remembered$Amount` gate included).
            if ((spec.rememberChanged || spec.rememberTargets || spec.rememberLki) && ctx.remembered) {
                if (!ctx.remembered->cards.contains(card)) {
                    ctx.remembered->cards.append(card);
                }
                ctx.remembered->produced = true;
            }
            if (destination == QLatin1String(ZoneNames::TABLE)) {
                enterItems.append(makePreMoveEnterItem(card, enterer, QString(), spec.faceDown, spec.tapped,
                                                       pickCounterType, pickCounterAmount));
                // A later link reading the remembered card (a declined unless cost sacrificing it) finds it entering.
                if (spec.rememberChanged && ctx.remembered) {
                    ctx.remembered->enteringBattlefield.insert(card, enterer);
                }
                // A face-down entry shows no name, so the "enters" notice stays out of the log.
                if (const QString reason = manualEnterReasons.value(card); !reason.isEmpty() && !spec.faceDown) {
                    out.effects.append(std::make_shared<ManualEnterNoticeEffect>(card, enterer, reason));
                }
            }
            Server_Player *owner = fromHand ? caster : holderOf(card);
            if (spec.shuffle && destination == QLatin1String(ZoneNames::DECK) && owner && !toShuffle.contains(owner)) {
                toShuffle.append(owner);
            }
        }
        // Q6b: `ForgetChanged$ True` drops the moved cards from the remembered set ("return that card to your hand.
        // Forget it"), after any `RememberChanged$` of the same link has put them there.
        if (spec.forgetChanged && ctx.remembered) {
            for (const Server_Card *card : chosen) {
                ctx.remembered->cards.removeAll(const_cast<Server_Card *>(card));
                ctx.remembered->imprinted.removeAll(const_cast<Server_Card *>(card));
            }
        }
        if (minTotalCmc > 0 && !chosen.isEmpty()) {
            out.effects.append(std::make_shared<CollectEvidenceEffect>(ctx.game, caster->getPlayerId()));
        }
        bool enterPending = false;
        if (const QString reason = planPreMoveBatch(ctx, enterItems, out, enterPending, spec.atEot, spec.leaveExile);
            !reason.isEmpty() || enterPending) {
            return reason;
        }
        if (attachHost) {
            for (Server_Card *card : chosen) {
                out.effects.append(std::make_shared<AttachEnteredEffect>(card, caster, attachHost, attachController));
            }
        }
        if (attackDefenderPlayerId >= 0) {
            for (Server_Card *card : chosen) {
                out.effects.append(std::make_shared<EnterAttackingDefenderEffect>(
                    ctx.game, card, spec.gainControl ? ctx.caster : caster, attackDefenderPlayerId,
                    attackDefenderCardId));
            }
        }
        if (blockAttackerPlayerId >= 0) {
            // After the cards entered (planPreMoveBatch above), so the new creature is on the battlefield when it
            // joins the combat as a blocker.
            for (Server_Card *card : chosen) {
                out.effects.append(std::make_shared<EnterBlockingAttackerEffect>(
                    ctx.game, card, caster, blockAttackerPlayerId, blockAttackerCardId));
            }
        }
        if (spec.untilHostLeaves) {
            linkToHost(ctx, chosen, out); // R1b: the picked cards return when the host leaves
        }
        // Declining an optional pick still shuffles the picker's library.
        if (chosen.isEmpty() && spec.shuffle && destination == QLatin1String(ZoneNames::DECK) && caster) {
            toShuffle.append(caster);
        }
        // `Shuffle$ True` into a library: each owner shuffles once, after every card has moved.
        for (Server_Player *owner : toShuffle) {
            bool doShuffle = true;
            bool pending = false;
            if (spec.shuffleNonMandatory) {
                // CHANGEZONE-V8: the owner decides whether to shuffle.
                if (const QString reason = askOptionalShuffle(ctx, owner, doShuffle, pending); !reason.isEmpty()) {
                    return reason;
                }
                if (pending) {
                    return {};
                }
            }
            if (doShuffle) {
                out.effects.append(effecthandlers::makeShuffleEffect(owner));
            }
        }
        // T8-466 `FaceDownSetType$`: types beyond the face-down "Creature" (Tezzeret's artifact creatures), added once
        // the picked cards are on the battlefield.
        if (spec.faceDown && destination == QLatin1String(ZoneNames::TABLE) && !chosen.isEmpty() &&
            std::any_of(spec.faceDownSetType.cbegin(), spec.faceDownSetType.cend(),
                        [](const QString &type) { return type != QLatin1String("Creature"); })) {
            return planStaticEffect(spec, ctx, chosen, out);
        }
        return {};
    }

    /// CZ-TYPE: the caster picks up to ChangeNum$ permanents among those matching ChangeType$ (any player's, unless
    /// the selector says YouCtrl) and they leave the battlefield for the hand, graveyard, exile or library. Nothing is
    /// asked when the choice is forced (as many candidates as are allowed and `Mandatory$ True`).
    static QString planPickFromBattlefield(const rules::ScriptAbility &link,
                                           const rules::ZoneMoveSpec &spec,
                                           const EffectPlanContext &ctx,
                                           const QString &destination,
                                           int x,
                                           EffectPlan &out,
                                           Server_Player *who = nullptr)
    {
        const QString manual = QStringLiteral("this ChangeZone is not resolved by the server yet");
        // CHANGEZONE-V5: with DefinedPlayer$ the named player picks among the permanents they control.
        Server_Player *chooser = who ? who : ctx.caster;
        // W21-9 ZONE-CHOOSER: a Chooser$ naming one player the trigger already carries (`Chooser$
        // TriggeredTarget`) makes that player the picker. The other Chooser$ forms keep their own reader.
        const QString chooserWord = link.param(QStringLiteral("Chooser")).trimmed();
        if (chooser && rules::PlayerSpec::parse(chooserWord == QLatin1String("DefendingPlayer")
                                                    ? QStringLiteral("TriggeredDefendingPlayer")
                                                    : chooserWord)
                           .usesTriggered()) {
            if (const QString reason = effecthandlers::chooserFor(link, ctx, chooser, chooser); !reason.isEmpty()) {
                return reason;
            }
            who = chooser;
        }
        // Q6b: `RememberChanged$ True` keeps the picked permanents for the later links of the resolve.
        if (!spec.hidden || !chooser || spec.transformed || spec.tapped ||
            (destination != QLatin1String(ZoneNames::HAND) && destination != QLatin1String(ZoneNames::GRAVE) &&
             destination != QLatin1String(ZoneNames::EXILE) && destination != QLatin1String(ZoneNames::DECK))) {
            return manual;
        }
        int wanted = 1;
        if (!effectsupport::amountOf(link, QStringLiteral("ChangeNum"), ctx, &wanted, QStringLiteral("1")) ||
            wanted < 0) {
            return manual;
        }
        const rules::ValidSelector selector =
            rules::ValidSelector::parse(spec.changeType, {.allowX = true, .allowY = true, .allowNamedVar = true});
        if (!selector.isSupported()) {
            return manual;
        }
        // cmcLEX style tests read X from the ability's SVar (xPaid, a sacrificed card's value, a land count, ...).
        std::optional<int> selectorX;
        if (selector.usesX()) {
            int xv = 0;
            if (!effectsupport::evalAmount(selector.xVar, ctx, &xv)) {
                return manual;
            }
            selectorX = xv;
        }
        QList<Server_Card *> candidates;
        // SHARES-VALID-REF: the nested `Valid <selector>` references a ChangeType$ shares test names.
        rules::CardFacts selectorRefs;
        serverrules::fillSelectorRefFacts(selectorRefs, selector, ctx.game, *ctx.library,
                                          ctx.caster ? ctx.caster->getPlayerId() : -1, ctx.sourcePermanent);
        for (Server_Player *p : ctx.players) {
            if (who && p != who) {
                continue;
            }
            for (Server_Card *card : serverrules::permanentsOf(p)) {
                rules::CardFacts facts = serverrules::factsOf(
                    *ctx.library, card, p == chooser, ctx.sourcePermanent && card == ctx.sourcePermanent,
                    ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == card);
                fillOwnedByIds(facts, ctx);
                facts.targetPlayerKnown = ctx.targetPlayer != nullptr;
                facts.controlledByTarget = ctx.targetPlayer != nullptr && p == ctx.targetPlayer;
                facts.ownedBy.targeted = ctx.targetPlayer ? ctx.targetPlayer->getPlayerId() : -1;
                // W21-9 ZONE-CHOOSER: the trigger's players, so a ChangeType$ naming them (ControlledBy
                // TriggeredTarget / TriggeredCardController) can be read from the permanents.
                effectsupport::applyTriggeredTargetFacts(facts, ctx.spell, p->getPlayerId());
                facts.xValue = selectorX;
                facts.selectorRefs = selectorRefs.selectorRefs;
                effectsupport::applySpellChosenType(facts, ctx.remembered);
                // T8-675: `Card.targetedBy` is the card the spell targeted (Whirlpool Whelm's clash branch moves it).
                effectsupport::applyEffectTargetFacts(facts, ctx, card);
                const rules::Match m = selector.matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                        .arg(nameOf(card), spec.changeType);
                }
                if (m == rules::Match::Yes && !(ctx.isLeaving && ctx.isLeaving(card))) {
                    candidates.append(card);
                }
            }
        }
        if (candidates.isEmpty() || wanted == 0) {
            return {}; // nothing to move
        }
        const bool mustChoose = link.param(QStringLiteral("Mandatory")).trimmed() == QLatin1String("True") &&
                                link.param(QStringLiteral("Optional")).trimmed().isEmpty();
        const int most = qMin(wanted, int(candidates.size()));
        QList<Server_Card *> chosen;
        if (mustChoose && candidates.size() <= wanted) {
            chosen = candidates;
        } else {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            Server_Player *decider = nullptr;
            bool pending = false;
            if (const QString reason = effecthandlers::chooserOrAsk(link, ctx, chooser, decider, pending);
                !reason.isEmpty() || pending) {
                return reason;
            }
            prompt.responderId = decider->getPlayerId();
            prompt.min = mustChoose ? most : 0;
            prompt.max = most;
            const QString what =
                wanted == 1 ? QStringLiteral("a permanent") : QStringLiteral("up to %1 permanents").arg(wanted);
            prompt.text = destination == QLatin1String(ZoneNames::HAND)
                              ? QStringLiteral("Choose %1 to return to its owner's hand").arg(what)
                          : destination == QLatin1String(ZoneNames::GRAVE)
                              ? QStringLiteral("Choose %1 to put into a graveyard").arg(what)
                          : destination == QLatin1String(ZoneNames::EXILE)
                              ? QStringLiteral("Choose %1 to exile").arg(what)
                              : QStringLiteral("Choose %1 to put into its owner's library").arg(what);
            for (const Server_Card *card : candidates) {
                const Server_Player *holder =
                    card->getZone() ? qobject_cast<Server_Player *>(card->getZone()->getPlayer()) : nullptr;
                PromptOption o;
                o.key = QStringLiteral("p%1c%2").arg(holder ? holder->getPlayerId() : -1).arg(card->getId());
                o.label = card->getName();
                o.playerId = holder ? holder->getPlayerId() : -1;
                o.zoneName = QString(ZoneNames::TABLE);
                o.cardId = card->getId();
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            for (const QString &key : keys) {
                Server_Card *picked = nullptr;
                for (Server_Card *card : candidates) {
                    const Server_Player *holder =
                        card->getZone() ? qobject_cast<Server_Player *>(card->getZone()->getPlayer()) : nullptr;
                    if (key == QStringLiteral("p%1c%2").arg(holder ? holder->getPlayerId() : -1).arg(card->getId())) {
                        picked = card;
                        break;
                    }
                }
                if (!picked) {
                    return QStringLiteral("the chosen permanent is no longer on the battlefield");
                }
                if (!chosen.contains(picked)) {
                    chosen.append(picked);
                }
            }
            if (chosen.size() > wanted) {
                return QStringLiteral("more cards were chosen than the effect allows");
            }
        }
        forgetOthers(spec, ctx);
        // T8-629: counters the picked permanents are exiled with.
        int counterAmount = 0;
        if (!spec.withCountersType.isEmpty() && !counterAmountOf(spec, ctx, counterAmount)) {
            return QStringLiteral("the number of counters can't be worked out; do it by hand");
        }
        for (Server_Card *card : chosen) {
            Server_Player *controller =
                card->getZone() ? qobject_cast<Server_Player *>(card->getZone()->getPlayer()) : nullptr;
            // A token may be picked too: it leaves and ceases to exist, even when linked to return (nothing comes
            // back). Only a face-down permanent is left to the players.
            if (card->getFaceDown()) {
                return QStringLiteral("%1 is a copy or face-down card; resolve it by hand").arg(nameOf(card));
            }
            if (const QString reason = mergedReturnReason(spec, card); !reason.isEmpty()) {
                return reason;
            }
            if (const QString reason = planFromBattlefield(ctx, card, controller, destination, x, out,
                                                           spec.withCountersType, counterAmount, spec.exileFaceDown);
                !reason.isEmpty()) {
                return reason;
            }
        }
        // Remembered only once the move really is planned: a card the plan leaves where it is has no LKI to keep.
        if ((spec.rememberChanged || spec.rememberTargets || spec.rememberLki) && ctx.remembered) {
            for (Server_Card *card : chosen) {
                if (!ctx.remembered->cards.contains(card)) {
                    ctx.remembered->cards.append(card);
                }
            }
            ctx.remembered->produced = true;
        }
        if (spec.untilHostLeaves) {
            linkToHost(ctx, chosen, out); // R1b: the picked permanents return when the host leaves
        }
        return {};
    }

    /// F3-5: the cards `Defined$ Remembered` names. An earlier link of this resolve wins; with none, the source
    /// permanent's stored cards (on the battlefield, memory known) stand in. False when neither is available.
    static bool rememberedCards(const EffectPlanContext &ctx, QList<Server_Card *> &cards)
    {
        if (ctx.remembered && ctx.remembered->produced) {
            cards = ctx.remembered->cards;
            return true;
        }
        const Server_Card *holder = ctx.sourcePermanent;
        if (holder && holder->isRememberedKnown() && holder->getZone() &&
            holder->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
            cards = holder->getRememberedCards();
            return true;
        }
        return false;
    }

    /// The remembered permanents a `Origin$ Battlefield` link moves. A remembered card that is not on the battlefield
    /// is skipped, as Forge's ChangeZone only moves cards in its origin zone; in a delayed trigger's offer one that
    /// has left the battlefield since it was remembered is skipped even if it came back (CR 400.7). A card an earlier
    /// link of this resolve plans to put onto the battlefield is still in its old zone while the chain is planned and
    /// is read from the planned battlefield.
    static QString rememberedOnBattlefield(const EffectPlanContext &ctx, QList<EffectTarget> &named)
    {
        QList<Server_Card *> remembered;
        if ((ctx.remembered && !ctx.remembered->pendingTokenGroups.isEmpty()) || !rememberedCards(ctx, remembered)) {
            return QStringLiteral("this moves cards remembered by another effect, which the server doesn't keep; "
                                  "resolve it by hand");
        }
        const EffectStatic *delayed = nullptr;
        if (ctx.spell && ctx.spell->isOfferedTrigger() && rules::isEffectTriggerOffer(ctx.spell->getOfferedTrigger())) {
            const int id = rules::effectIdOfOffer(ctx.spell->getOfferedTrigger());
            for (const EffectStatic &entry : ctx.game->getEffectStatics()) {
                if (entry.id == id && entry.delayed) {
                    delayed = &entry;
                }
            }
        }
        for (Server_Card *card : remembered) {
            Server_CardZone *zone = card->getZone();
            auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
            const bool onTable = holder && zone->getName() == QLatin1String(ZoneNames::TABLE);
            if (delayed) {
                const bool same = std::any_of(
                    delayed->remembered.begin(), delayed->remembered.end(), [&](const RememberedObject &object) {
                        return (object.serial != 0 ? object.serial == card->getSerial() : object.card == card) &&
                               object.zone == QLatin1String(ZoneNames::TABLE) &&
                               object.zoneChanges == card->getZoneChanges();
                    });
                if (!onTable || !same) {
                    continue;
                }
            } else if (!onTable) {
                // A card an earlier link of this resolve plans to put onto the battlefield is still in its old zone
                // while the chain is planned; read the planned zone (as SacrificeAll's Defined$ Remembered does).
                // Any other remembered card is in another zone and is not moved by an `Origin$ Battlefield` link.
                Server_Player *enterer =
                    ctx.remembered ? ctx.remembered->enteringBattlefield.value(card, nullptr) : nullptr;
                if (!enterer) {
                    continue;
                }
                if (ctx.isLeaving && ctx.isLeaving(card)) {
                    return QStringLiteral("%1 would leave the battlefield before this effect; resolve it by hand")
                        .arg(nameOf(card));
                }
                named.append({nullptr, card, enterer});
                continue;
            }
            named.append({nullptr, card, holder});
        }
        return {};
    }

    /// Every remembered card, from a graveyard or exile, to the hand, battlefield, graveyard, exile or library. No
    /// choice is asked: all of them move. The cards are where earlier links of this resolve will have put them, so
    /// each is checked at execute time (LeaveRememberedEffect); a card that isn't there is skipped.
    static QString planRemembered(const rules::ScriptAbility &link,
                                  const rules::ZoneMoveSpec &spec,
                                  const EffectPlanContext &ctx,
                                  const QString &origin,
                                  const QString &destination,
                                  int x,
                                  EffectPlan &out,
                                  Server_Player *controllerTaker = nullptr)
    {
        QList<Server_Card *> cards;
        if (!rememberedCards(ctx, cards)) {
            return QStringLiteral("this moves cards remembered by another effect, which the server doesn't keep; "
                                  "resolve it by hand");
        }
        forgetOthers(spec, ctx);
        // The "may" about a card an earlier step showed: "no" moves nothing, and the old memory is gone either way.
        if (rules::asksRememberedExileMove(link) && !cards.isEmpty()) {
            QStringList names;
            for (const Server_Card *card : std::as_const(cards)) {
                names.append(card->getName());
            }
            PromptSpec may;
            may.kind = PromptSpec::Confirm;
            may.text = QStringLiteral("Put %1 onto the battlefield?").arg(names.join(QStringLiteral(", ")));
            may.options = {{QStringLiteral("yes"), QStringLiteral("Yes")},
                           {QStringLiteral("no"), QStringLiteral("No")}};
            QStringList keys;
            if (!ctx.ask || !ctx.ask(may, keys) || keys.value(0) != QLatin1String("yes")) {
                return {};
            }
        }
        const QString reason = planCards(spec, ctx, cards, origin, destination, x, out, controllerTaker);
        if (!reason.isEmpty()) {
            return reason;
        }
        if ((spec.rememberChanged || spec.rememberTargets || spec.rememberLki) &&
            ctx.remembered) { // the moved cards are (again) the remembered ones
            for (Server_Card *card : cards) {
                if (!ctx.remembered->cards.contains(card)) {
                    ctx.remembered->cards.append(card);
                }
            }
            ctx.remembered->produced = true;
        }
        // Q6b: `ForgetChanged$ True` drops the moved cards from the remembered set ("return that card to your hand.
        // Forget it"), and `Imprint$ True` keeps them on the source permanent for `Defined$ Imprinted` later.
        if (spec.forgetChanged && ctx.remembered) {
            for (const Server_Card *card : cards) {
                ctx.remembered->cards.removeAll(const_cast<Server_Card *>(card));
                ctx.remembered->imprinted.removeAll(const_cast<Server_Card *>(card));
            }
        }
        if (spec.imprint && ctx.sourcePermanent && ctx.sourcePermanent->getZone() &&
            ctx.sourcePermanent->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
            imprint(ctx, ctx.sourcePermanent, cards, out, spec.imprintLast);
        }
        return {};
    }

    /// KW-HAUNT: `Haunting$ True` on a targeted ChangeZone moves the card `Defined$` names (the haunted card's last
    /// known object, in a graveyard) to exile and links it to the creatures this link targets. The targets are the
    /// haunt hosts only: they are never moved.
    static QString planHaunting(const rules::ScriptAbility &link,
                                const rules::ZoneMoveSpec &spec,
                                const EffectPlanContext &ctx,
                                const QString &origin,
                                const QString &destination,
                                EffectPlan &out)
    {
        const bool untargeted = !ctx.targeted && !link.has(QStringLiteral("ValidTgts"));
        if (!ctx.targeted && !untargeted) {
            return QStringLiteral("this Haunting move needs a target creature; resolve it by hand");
        }
        if (origin != QLatin1String(ZoneNames::GRAVE) || destination != QLatin1String(ZoneNames::EXILE)) {
            return QStringLiteral("this Haunting move is only resolved from a graveyard to exile; resolve it by hand");
        }
        // The card that set the trigger off: once it has left the graveyard again, nothing happens (CR 400.7).
        const TriggerEventRecord *event =
            ctx.spell && ctx.spell->isOfferedTrigger() ? &ctx.spell->getOfferedEvent() : nullptr;
        Server_Card *moved = event ? event->newCardPtr() : nullptr;
        Server_CardZone *movedZone = moved ? moved->getZone() : nullptr;
        if (!movedZone || movedZone->getName() != QLatin1String(ZoneNames::GRAVE)) {
            return {};
        }
        QList<Server_Card *> hosts;
        if (untargeted) {
            // CR 702.99a: encoding is untargeted; the Optional$ "may" is asked here, once a creature can be picked,
            // and then the controller picks a creature.
            if (!ctx.caster || !ctx.library || !ctx.ask) {
                return QStringLiteral("can't choose a creature to encode on; resolve it by hand");
            }
            const rules::ValidSelector hostSelector = rules::ValidSelector::parse(QStringLiteral("Creature.YouCtrl"));
            QMap<QString, Server_Card *> byKey;
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            prompt.responderId = ctx.caster->getPlayerId();
            prompt.min = 1;
            prompt.max = 1;
            prompt.text = QStringLiteral("Choose a creature you control to encode the card on");
            for (Server_Card *permanent : serverrules::permanentsOf(ctx.caster)) {
                if (permanent->isOfferedTrigger()) {
                    continue;
                }
                const rules::Match m = hostSelector.matches(serverrules::factsOf(*ctx.library, permanent, true));
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is a creature; resolve it by hand")
                        .arg(nameOf(permanent));
                }
                if (m != rules::Match::Yes) {
                    continue;
                }
                PromptOption option;
                option.key = QStringLiteral("c%1").arg(permanent->getId());
                option.label = nameOf(permanent);
                option.playerId = ctx.caster->getPlayerId();
                option.zoneName = ZoneNames::TABLE;
                option.cardId = permanent->getId();
                prompt.options.append(option);
                byKey.insert(option.key, permanent);
            }
            if (prompt.options.isEmpty()) {
                return {}; // no creature to encode on: skip the "may", the card stays in the graveyard
            }
            if (link.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True")) {
                PromptSpec may = confirmPrompt(ctx.caster->getPlayerId(), QStringLiteral("Do you want to ChangeZone?"));
                QStringList mayKeys;
                if (!ctx.ask(may, mayKeys)) {
                    return {}; // the resolver reports the question
                }
                if (mayKeys.value(0) != QLatin1String("yes")) {
                    return {}; // declined: the card stays in the graveyard
                }
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // the resolver reports the question
            }
            if (keys.size() != 1 || !byKey.contains(keys.first())) {
                return QStringLiteral("pick a creature to encode the card on");
            }
            hosts.append(byKey.value(keys.first()));
        }
        for (const EffectTarget &each : ctx.targets) {
            if (!each.card) {
                return QStringLiteral("this spell targets a card, not a player");
            }
            hosts.append(each.card);
        }
        if (hosts.isEmpty()) {
            return {}; // no creature to haunt: the card stays in the graveyard
        }
        QList<EffectTarget> named;
        if (const QString reason =
                definedresolver::resolveCards(rules::DefinedSpec::parse(spec.defined), ctx, origin, named);
            !reason.isEmpty()) {
            return reason;
        }
        for (const EffectTarget &each : named) {
            if (!each.card || !each.controller) {
                return QStringLiteral("can't find the card this effect exiles; resolve it by hand");
            }
            if (const QString reason = planFromGraveyard(ctx, each.card, each.controller, destination, 0, out);
                !reason.isEmpty()) {
                return reason;
            }
            for (Server_Card *host : hosts) {
                out.effects.append(std::make_shared<ExileLinkEffect>(ctx.game, host, each.card, true));
            }
        }
        return {};
    }

    /// Moves @p cards (remembered, or named by Defined$ Imprinted / ChosenCard) out of the graveyard or exile.
    static QString planCards(const rules::ZoneMoveSpec &spec,
                             const EffectPlanContext &ctx,
                             const QList<Server_Card *> &cards,
                             const QString &originArg,
                             const QString &destination,
                             int x,
                             EffectPlan &out,
                             Server_Player *controllerTaker = nullptr)
    {
        const bool anyOrigin = originArg.isEmpty();
        // A defined card returns from the battlefield to the command zone (a commander the delayed trigger put
        // there, Hellkite Courser); the move itself is the usual zone change, recorded for undo.
        const bool toCommand =
            originArg == QLatin1String(ZoneNames::TABLE) && destination == QLatin1String(ZoneNames::COMMAND);
        const bool fromOk = anyOrigin || originArg == QLatin1String(ZoneNames::GRAVE) ||
                            originArg == QLatin1String(ZoneNames::EXILE) ||
                            originArg == QLatin1String(ZoneNames::HAND) || toCommand;
        // Q6b: a remembered card returns transformed from exile (a Saga's final chapter) or from a graveyard (a
        // double-faced card that died transformed back: Biolume Egg, Golden Guardian).
        if (spec.transformed &&
            ((originArg != QLatin1String(ZoneNames::EXILE) && originArg != QLatin1String(ZoneNames::GRAVE)) ||
             destination != QLatin1String(ZoneNames::TABLE))) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        if (!fromOk || destination.isEmpty() || (!anyOrigin && destination == originArg) ||
            !spec.changeType.isEmpty() || (spec.hasChangeNum && spec.changeNum < 1)) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        // CHANGEZONE-HOST: the permanent or player a transformed return enters attached to, found while the card is
        // still in exile.
        Server_Card *attachHost = nullptr;
        Server_Player *attachHostController = nullptr;
        Server_Player *attachPlayer = nullptr;
        if (!spec.attachedTo.isEmpty()) {
            if (spec.attachedTo == QLatin1String("ParentTarget") && ctx.parentTargets.size() == 1) {
                attachHost = ctx.parentTargets.first().card;
            } else if (spec.attachedTo == QLatin1String("TriggeredCardLKICopy")) {
                attachHost = ctx.triggeredCard;
            }
            attachHostController = attachHost && attachHost->getZone() &&
                                           attachHost->getZone()->getName() == QLatin1String(ZoneNames::TABLE)
                                       ? qobject_cast<Server_Player *>(attachHost->getZone()->getPlayer())
                                       : nullptr;
            if (!attachHost || !attachHostController) {
                return QStringLiteral("the permanent to attach to is gone or can't be told; resolve it by hand");
            }
        } else if (!spec.attachedToPlayer.isEmpty()) {
            if (spec.attachedToPlayer == QLatin1String("ParentTarget") && ctx.parentTargets.size() == 1) {
                attachPlayer = ctx.parentTargets.first().player;
            } else if (spec.attachedToPlayer == QLatin1String("You") && !spec.transformed) {
                attachPlayer = ctx.caster; // t8-800: the controller of the (delayed) ability
            }
            if (!attachPlayer || attachPlayer->getConceded()) {
                return QStringLiteral("the player to attach to is gone or can't be told; resolve it by hand");
            }
        }
        QList<PreMoveEnterItem> enterItems;
        QList<QPair<Server_Card *, Server_Player *>> attackers;
        // CHANGEZONE-STATIC: the cards the moves below really make, for the StaticEffect$ buff at the end.
        const auto movedLog = std::make_shared<QSet<const Server_Card *>>();
        for (Server_Card *const card : cards) {
            // BLINK: for `Origin$ All` the zone the card is in now (or, from the battlefield, the exile an earlier link
            // of this resolve is about to put it in) stands in for the origin of the checks below; the move looks for
            // it when it runs.
            QString origin = originArg;
            // t8-926: a card an earlier link of this resolve is still about to move off the battlefield (Heart-Shaped
            // Herb's sacrificed creature, `Origin$ Graveyard,Exile`) is looked for in the graveyard and exile when the
            // move runs, like `Origin$ All`.
            bool cardAnyOrigin = anyOrigin;
            if (anyOrigin) {
                const QString here = card->getZone() ? card->getZone()->getName() : QString();
                if (here == QLatin1String(ZoneNames::GRAVE) || here == QLatin1String(ZoneNames::EXILE)) {
                    origin = here;
                } else if (here == QLatin1String(ZoneNames::TABLE)) {
                    origin = ZoneNames::EXILE;
                } else {
                    return QStringLiteral("can't tell where %1 will be; resolve it by hand").arg(nameOf(card));
                }
            } else if (spec.origins.size() > 1) {
                // A defined card whose origin list names several zones: address the one that holds it now.
                const QString here = card->getZone() ? card->getZone()->getName() : QString();
                if (here == QLatin1String(ZoneNames::GRAVE) || here == QLatin1String(ZoneNames::EXILE) ||
                    here == QLatin1String(ZoneNames::HAND)) {
                    origin = here;
                } else if (here == QLatin1String(ZoneNames::TABLE) &&
                           spec.origins.contains(rules::ZoneMoveSpec::Zone::Graveyard) &&
                           spec.origins.contains(rules::ZoneMoveSpec::Zone::Exile)) {
                    origin = ZoneNames::GRAVE;
                    cardAnyOrigin = true;
                } else {
                    return QStringLiteral("can't tell where %1 is; resolve it by hand").arg(nameOf(card));
                }
            }
            // t8-934: a face-down card in exile (Ugin, the Ineffable's Dig) is no copy: it turns face up as it leaves.
            const bool faceDownOutsideExile =
                card->getFaceDown() &&
                !(card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::EXILE));
            if (faceDownOutsideExile) {
                return QStringLiteral("%1 is a copy or face-down card; resolve it by hand").arg(nameOf(card));
            }
            // On the battlefield the owner is found from the card; in any other zone the zone's player owns it.
            Server_Player *owner = nullptr;
            Server_Player *holder =
                card->getZone() ? qobject_cast<Server_Player *>(card->getZone()->getPlayer()) : nullptr;
            if (!holder) {
                return QStringLiteral("can't find where %1 is; resolve it by hand").arg(nameOf(card));
            }
            if (card->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
                if (const QString reason = findOwner(ctx.game, card, holder, owner); !reason.isEmpty()) {
                    return reason;
                }
                // t8-926: Heart-Shaped Herb returns the creature under its OWNER's control, but GainControl$ True
                // gives it to the caster. A creature the caster sacrificed that they only controlled (stolen) is
                // not theirs to get back: leave it to the player.
                if (!anyOrigin && cardAnyOrigin && spec.gainControl && owner != holder) {
                    return QStringLiteral("%1 is controlled by someone other than its owner, so it must return under "
                                          "its owner's control; resolve it by hand")
                        .arg(nameOf(card));
                }
            } else {
                owner = holder;
            }
            if (const Server_Card *replacer =
                    effectsupport::blockingReplacer(*ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, card,
                                                    forgeZone(origin), forgeZone(destination))) {
                return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
            }
            QString enterFace;
            QString manualEnterReason;
            if (spec.transformed) {
                const bool attaching = attachHost != nullptr || attachPlayer != nullptr;
                if (const QString reason = backFaceToEnter(ctx, card, enterFace, &manualEnterReason, attaching);
                    !reason.isEmpty()) {
                    return reason;
                }
                // No GainControl$: the card returns under its owner's control, whichever player ran the chapter
                // (CR 400.7, 110.2a). GainControl$ True returns it under the caster's control instead (the taker
                // below).
                if (attaching) {
                    const auto lookup = ctx.library->find(card->getName());
                    const rules::CardFace *enterFaceScript =
                        lookup && lookup.script->faces.size() == 2 ? &lookup.script->faces[1] : nullptr;
                    if (!enterFaceScript) {
                        return QStringLiteral("no card script for %1; attach it by hand").arg(nameOf(card));
                    }
                    if (attachHost) {
                        if (const QString reason = effecthandlers::attachedToRefusal(
                                ctx, card, owner, attachHost, attachHostController, enterFaceScript);
                            !reason.isEmpty()) {
                            return reason;
                        }
                    } else if (!hasType(enterFaceScript, QStringLiteral("Aura"))) {
                        return QStringLiteral("%1 is not an Aura, so it can't enter attached to a player; resolve it "
                                              "by hand")
                            .arg(nameOf(card));
                    } else {
                        const rules::AttachSpec attach = rules::AttachSpec::parse(*enterFaceScript);
                        if (attach.enchants.size() != 1 || !attach.enchants.first().playerTarget ||
                            !attach.enchants.first().isSupported()) {
                            return QStringLiteral("the server can't tell that %1 can enchant a player; attach it by "
                                                  "hand")
                                .arg(nameOf(card));
                        }
                    }
                }
            }
            if (attachPlayer && !spec.transformed) {
                // t8-800: the card itself must be an Aura that enchants a player (a Curse), or it would enter
                // attached to somebody it can't enchant.
                const auto lookup = ctx.library->find(card->getName());
                const rules::CardFace *face =
                    lookup && !lookup.script->faces.isEmpty() ? &lookup.script->faces[0] : nullptr;
                if (!face || !hasType(face, QStringLiteral("Aura"))) {
                    return QStringLiteral("%1 is not an Aura, so it can't enter attached to a player; resolve it by "
                                          "hand")
                        .arg(nameOf(card));
                }
                const rules::AttachSpec attach = rules::AttachSpec::parse(*face);
                if (attach.enchants.size() != 1 || !attach.enchants.first().playerTarget ||
                    !attach.enchants.first().isSupported()) {
                    return QStringLiteral("the server can't tell that %1 can enchant a player; attach it by hand")
                        .arg(nameOf(card));
                }
            }
            if (destination == QLatin1String(ZoneNames::TABLE) && !spec.transformed) {
                manualEnterReason = entersBattlefieldReason(ctx, card);
            }
            // t8-628: `controllerTaker` is the caster, or the one player a `GainControl$ <player>` names.
            Server_Player *taker = nullptr;
            Server_Player *const wanted = controllerTaker ? controllerTaker : ctx.caster;
            if (spec.gainControl && destination == QLatin1String(ZoneNames::TABLE) && wanted && wanted != owner) {
                if (wanted->getConceded()) {
                    return QStringLiteral("%1 can't take control of %2; resolve it by hand")
                        .arg(wanted->getPlayerName(), nameOf(card));
                }
                taker = wanted;
            }
            int rememberedCounterAmount = 0;
            if (!counterAmountOf(spec, ctx, rememberedCounterAmount)) {
                return QStringLiteral("the number of counters can't be worked out; do it by hand");
            }
            if (const QString reason =
                    enterCountersRefusal(ctx, destination, spec.withCountersType, rememberedCounterAmount);
                !reason.isEmpty()) {
                return reason;
            }
            // CR 701.59a / 118.12: a card this link exiles from a graveyard is gone for a later link of the same cost
            // (a CollectEvidence pick after `ExileAnyGrave`), which must not count or pick it again. It isn't marked as
            // leaving: a later link may still use the exiled card.
            if (ctx.markExiledFromGrave && origin == QLatin1String(ZoneNames::GRAVE) &&
                destination == QLatin1String(ZoneNames::EXILE)) {
                ctx.markExiledFromGrave(card);
            }
            auto leave = std::make_shared<LeaveRememberedEffect>(
                ctx.game, card, owner, origin, destination, x, spec.tapped, enterFace, cardAnyOrigin, taker,
                spec.withCountersType, rememberedCounterAmount, attachHost, attachHostController, attachPlayer);
            leave->setMovedLog(movedLog);
            out.effects.append(leave);
            Server_Player *entererCtl = taker ? taker : owner;
            if (destination == QLatin1String(ZoneNames::TABLE)) {
                if (!manualEnterReason.isEmpty()) {
                    out.effects.append(std::make_shared<ManualEnterNoticeEffect>(card, entererCtl, manualEnterReason));
                }
                enterItems.append(makePreMoveEnterItem(card, entererCtl, enterFace, false, spec.tapped,
                                                       spec.withCountersType, rememberedCounterAmount));
                // T8-918: a later link reading the remembered card (the delayed return's `Pump | Defined$ Remembered
                // | KW$ Haste`) finds it entering the battlefield, not still in exile.
                if (ctx.remembered && spec.defined.trimmed() == QLatin1String("Remembered")) {
                    ctx.remembered->enteringBattlefield.insert(card, entererCtl);
                }
                if (spec.attacking) {
                    attackers.append({card, entererCtl});
                }
            }
        }
        bool enterPending = false;
        if (const QString reason = planPreMoveBatch(ctx, enterItems, out, enterPending, spec.atEot, spec.leaveExile);
            !reason.isEmpty() || enterPending) {
            return reason;
        }
        for (const auto &[attackerCard, attackerCtrl] : attackers) {
            int defenderPlayerId = -1;
            bool pending = false;
            if (const QString reason = chooseAttackDefender(ctx, attackerCtrl, defenderPlayerId, pending);
                !reason.isEmpty()) {
                return reason;
            }
            if (pending) {
                return {}; // the resolver reports the question
            }
            if (defenderPlayerId >= 0) {
                out.effects.append(std::make_shared<EnterAttackingDefenderEffect>(ctx.game, attackerCard, attackerCtrl,
                                                                                  defenderPlayerId));
            }
        }
        // CHANGEZONE-V4: `Shuffle$ True` into a library shuffles each owner's library after the moves, as the move path
        // for arrows does; an undo then refuses (the old order is not kept).
        if (spec.shuffle && destination == QLatin1String(ZoneNames::DECK)) {
            QList<Server_Player *> shuffled;
            for (Server_Card *card : cards) {
                Server_CardZone *zone = card->getZone();
                auto *owner = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                if (owner && !shuffled.contains(owner)) {
                    shuffled.append(owner);
                    out.effects.append(effecthandlers::makeShuffleEffect(owner));
                }
            }
        }
        // CHANGEZONE-STATIC: the remembered, imprinted or chosen cards that reached the battlefield get the
        // `StaticEffect$` animation (the move guard keeps this to a graveyard origin).
        if (!spec.staticEffect.isEmpty() && destination == QLatin1String(ZoneNames::TABLE)) {
            return planStaticEffect(spec, ctx, cards, out, movedLog);
        }
        return {};
    }

    /// The name of the other face of @p card (the second face of its own script), which it enters with when returned
    /// transformed. Returns why the server can't do that, or an empty string; when @p manualReasonOut is given and the
    /// back face still needs manual follow-up (e.g. a Planeswalker's loyalty counters), records it there.
    static QString backFaceToEnter(const EffectPlanContext &ctx,
                                   const Server_Card *card,
                                   QString &enterFace,
                                   QString *manualReasonOut = nullptr,
                                   bool attaching = false)
    {
        const auto lookup = ctx.library->find(card->getName());
        if (!lookup || !card->getTokenScript().isEmpty() || !card->getCopyOf().isEmpty()) {
            return QStringLiteral("no card script for %1; return it by hand").arg(nameOf(card));
        }
        const rules::FaceLayout layout = rules::FaceLayout::of(*lookup.script);
        if (!layout.doubleFaced || layout.faceNames.size() != 2 || lookup.script->faces.size() != 2) {
            return QStringLiteral("%1 has no other face to return as; do it by hand").arg(nameOf(card));
        }
        enterFace = layout.faceNames.at(1);
        const QString reason = faceEntersReason(&lookup.script->faces[1], enterFace, attaching);
        if (manualReasonOut) {
            *manualReasonOut = reason;
            return {};
        }
        return reason;
    }

    /// ZONE-EXILE-TARGET: a targeted card leaves exile (a card exiled with the source, a face-up card, a flashback
    /// card). It moves like a remembered card out of exile: LeaveRememberedEffect finds it by object, records the zone
    /// it came from for undo, and carries counters, tapping, a control change and an attached host.
    static QString planFromExile(const rules::ZoneMoveSpec &spec,
                                 const EffectPlanContext &ctx,
                                 Server_Card *card,
                                 Server_Player *holder,
                                 const QString &destination,
                                 int x,
                                 EffectPlan &out,
                                 Server_Player *taker,
                                 const QString &counterType,
                                 int counterAmount)
    {
        Server_CardZone *exile = holder ? holder->getZones().value(ZoneNames::EXILE) : nullptr;
        if (!card) {
            return QStringLiteral("no card to move; resolve it by hand");
        }
        if (!card->getZone() || card->getZone()->getName() != QLatin1String(ZoneNames::EXILE) || !exile ||
            exile->getCard(card->getId()) != card) {
            return QStringLiteral("%1 is not in exile").arg(nameOf(card));
        }
        if (destination == QLatin1String(ZoneNames::EXILE) || destination.isEmpty()) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        // t8-934: a face-down card in exile (Ugin, the Ineffable) is no copy: it turns face up as it leaves.
        if (const Server_Card *replacer =
                effectsupport::blockingReplacer(*ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, card,
                                                QStringLiteral("Exile"), forgeZone(destination))) {
            return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
        }
        QString manualEnterReason;
        if (destination == QLatin1String(ZoneNames::TABLE)) {
            manualEnterReason = entersBattlefieldReason(ctx, card);
        }
        if (taker && taker->getConceded()) {
            return QStringLiteral("%1 can't take control of %2; resolve it by hand")
                .arg(taker->getPlayerName(), nameOf(card));
        }
        if (const QString reason = enterCountersRefusal(ctx, destination, counterType, counterAmount);
            !reason.isEmpty()) {
            return reason;
        }
        out.effects.append(std::make_shared<LeaveRememberedEffect>(ctx.game, card, holder, QString(ZoneNames::EXILE),
                                                                   destination, x, spec.tapped, QString(), false, taker,
                                                                   counterType, counterAmount));
        if (!manualEnterReason.isEmpty() && destination == QLatin1String(ZoneNames::TABLE)) {
            out.effects.append(std::make_shared<ManualEnterNoticeEffect>(card, entererOf(holder, taker, destination),
                                                                         manualEnterReason));
        }
        // CHANGEZONE-V4: `Shuffle$ True` into a library shuffles the owner's library after the move, as planCards does.
        if (spec.shuffle && destination == QLatin1String(ZoneNames::DECK)) {
            out.effects.append(effecthandlers::makeShuffleEffect(holder));
        }
        return {};
    }

    static QString planFromGraveyard(const EffectPlanContext &ctx,
                                     Server_Card *card,
                                     Server_Player *owner,
                                     const QString &destination,
                                     int x,
                                     EffectPlan &out,
                                     Server_Player *taker = nullptr,
                                     const QString &counterType = QString(),
                                     int counterAmount = 0,
                                     bool tapped = false,
                                     bool faceDown = false,
                                     bool hasFaceDownPT = false,
                                     int faceDownPower = 0,
                                     int faceDownToughness = 0,
                                     bool transformed = false,
                                     Server_Card *attachHost = nullptr,
                                     Server_Player *hostController = nullptr,
                                     Server_Player *attachPlayer = nullptr,
                                     QString *enterFaceOut = nullptr)
    {
        Server_CardZone *grave = owner ? owner->getZones().value(ZoneNames::GRAVE) : nullptr;
        if (!card->getZone() || card->getZone()->getName() != QLatin1String(ZoneNames::GRAVE) || !grave ||
            grave->getCard(card->getId()) != card) {
            return QStringLiteral("%1 is not in a graveyard").arg(nameOf(card));
        }
        if (destination == QLatin1String(ZoneNames::GRAVE) || destination.isEmpty()) {
            return QStringLiteral("this ChangeZone is not resolved by the server yet");
        }
        if (card->getFaceDown()) {
            return QStringLiteral("%1 is a copy or face-down card; resolve it by hand").arg(nameOf(card));
        }
        if (const Server_Card *replacer =
                effectsupport::blockingReplacer(*ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, card,
                                                QStringLiteral("Graveyard"), forgeZone(destination))) {
            return QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(replacer));
        }
        // FACEDOWN: a face-down permanent's printed face has no triggers or statics while it is face down (CR
        // 708.2a), so the usual entersBattlefieldReason checks (which read the printed face) do not apply.
        QString enterFace;
        QString manualEnterReason;
        if (destination == QLatin1String(ZoneNames::TABLE) && !faceDown) {
            const rules::CardFace *enterFaceScript = attachHost ? serverrules::faceOf(*ctx.library, card) : nullptr;
            if (attachHost) {
                if (!enterFaceScript) {
                    return QStringLiteral("no card script for %1; attach it by hand").arg(nameOf(card));
                }
                manualEnterReason = faceEntersReason(enterFaceScript, nameOf(card), true);
            } else if (transformed) {
                if (const QString reason = backFaceToEnter(ctx, card, enterFace, &manualEnterReason);
                    !reason.isEmpty()) {
                    return reason;
                }
            } else {
                manualEnterReason = entersBattlefieldReason(ctx, card);
            }
        }
        if (enterFaceOut) {
            *enterFaceOut = enterFace;
        }
        if (taker && taker->getConceded()) {
            return QStringLiteral("%1 can't take control of %2; resolve it by hand")
                .arg(taker->getPlayerName(), nameOf(card));
        }
        if (attachHost) {
            if (const QString reason =
                    effecthandlers::attachedToRefusal(ctx, card, taker ? taker : owner, attachHost, hostController);
                !reason.isEmpty()) {
                return reason;
            }
        }
        if (const QString reason = enterCountersRefusal(ctx, destination, counterType, counterAmount);
            !reason.isEmpty()) {
            return reason;
        }
        // CR 701.59a / 118.12: a card this link exiles from a graveyard is gone for a later link of the same cost
        // (`ExileAnyGrave<1/Card.TriggeredNewCard>` then a CollectEvidence pick), which must not count or pick it
        // again. It isn't marked as leaving: a later link may still use the exiled card (Dimir Doppelganger).
        if (ctx.markExiledFromGrave && destination == QLatin1String(ZoneNames::EXILE)) {
            ctx.markExiledFromGrave(card);
        }
        out.effects.append(std::make_shared<LeaveGraveyardEffect>(
            ctx.game, card, owner, destination, x, taker, counterType, counterAmount, tapped, faceDown, hasFaceDownPT,
            faceDownPower, faceDownToughness, enterFace, attachHost, hostController, attachPlayer));
        if (!manualEnterReason.isEmpty() && destination == QLatin1String(ZoneNames::TABLE)) {
            out.effects.append(std::make_shared<ManualEnterNoticeEffect>(card, entererOf(owner, taker, destination),
                                                                         manualEnterReason));
        }
        return {};
    }
};

} // namespace

/// ENTER-COUNTERS: how many counters of @p type a permanent that just entered under @p enterer really gets when the
/// effect puts @p amount on it, after the board's counter lines (the card is on the battlefield by now, so lines
/// about the permanent itself apply too). Card effects off or no library: @p amount unchanged.
int effecthandlers::enterCounterCount(Server_Game *game,
                                      const Server_Card *card,
                                      const Server_Player *enterer,
                                      const QString &type,
                                      int amount)
{
    const rules::CardScriptLibrary *library = game && game->getRoom() && game->getRoom()->getServer()
                                                  ? game->getRoom()->getServer()->getCardScriptLibrary()
                                                  : nullptr;
    if (!library || !game->getAutomateCardEffects()) {
        return amount;
    }
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    return effectsupport::replacedCounterCount(*library, players, card, enterer, type, amount, enterer,
                                               enteringWith(game, card));
}

QString effecthandlers::planStaticEffectBuff(const rules::ZoneMoveSpec &spec,
                                             const EffectPlanContext &ctx,
                                             const QList<Server_Card *> &cards,
                                             EffectPlan &out,
                                             std::shared_ptr<QSet<const Server_Card *>> moved)
{
    return ZoneHandler::planStaticEffect(spec, ctx, cards, out, std::move(moved));
}

/// CHANGEZONE-ATTACHED: why @p card can't enter the battlefield attached to @p host, or empty. An Equipment goes on
/// a creature, an Aura on what its single `Enchant` restriction allows (a Curse, or any form the server can't read,
/// stays manual); a host with protection from the card, or protection the server can't judge, stays manual.
void effecthandlers::attachEnteredCard(GameEventStorage &ges,
                                       Server_Player *enterer,
                                       Server_Player *logPlayer,
                                       Server_Card *card,
                                       Server_Card *host,
                                       Server_Player *hostController)
{
    Server_CardZone *hostTable = hostController ? hostController->getZones().value(ZoneNames::TABLE) : nullptr;
    Server_CardZone *entered = enterer ? enterer->getZones().value(ZoneNames::TABLE) : nullptr;
    if (!hostTable || !entered || hostTable->getCard(host->getId()) != host ||
        entered->getCard(card->getId()) != card) {
        return;
    }
    Command_AttachCard cmd;
    cmd.set_start_zone(ZoneNames::TABLE);
    cmd.set_card_id(card->getId());
    cmd.set_target_player_id(hostController->getPlayerId());
    cmd.set_target_zone(ZoneNames::TABLE);
    cmd.set_target_card_id(host->getId());
    ResponseContainer rc(0);
    if (enterer->cmdAttachCard(cmd, rc, ges) == Response::RespOk) {
        Event_GameLogNotice attached;
        attached.set_notice_type(Event_GameLogNotice::AURA_ATTACHED);
        attached.set_card_id(card->getId());
        attached.set_card_name(nameOf(card).toStdString());
        attached.set_value(host->getId());
        attached.set_reason(nameOf(host).toStdString());
        ges.enqueueGameEvent(attached, logPlayer->getPlayerId());
    }
}

QString effecthandlers::attachedToRefusal(const EffectPlanContext &ctx,
                                          Server_Card *card,
                                          Server_Player *owner,
                                          Server_Card *host,
                                          Server_Player *hostController,
                                          const rules::CardFace *enterFace,
                                          bool *unsure)
{
    if (unsure) {
        *unsure = false;
    }
    Server_CardZone *hostTable = hostController ? hostController->getZones().value(ZoneNames::TABLE) : nullptr;
    if (!hostTable || hostTable->getCard(host->getId()) != host || host == card) {
        return QStringLiteral("%1 is not on the battlefield to attach %2 to; resolve it by hand")
            .arg(nameOf(host), nameOf(card));
    }
    // cmdAttachCard refuses a host that is itself attached to a permanent. Not "unsure": it is an Aura or Equipment
    // that isn't a creature while attached (bestow, reconfigure).
    if (host->getParentCard()) {
        return QStringLiteral("%1 is attached to another permanent, so %2 can't be attached to it; attach it by hand")
            .arg(nameOf(host), nameOf(card));
    }
    // The first check the server can't answer. A later check that surely forbids the host wins over it.
    QString uncertain;
    const rules::CardFace *face = enterFace ? enterFace : serverrules::faceOf(*ctx.library, card);
    // t8-411: an `Event$ Attached` colour choice (Sanctuary Blade) is made by the attach handler, which this path
    // doesn't go through, so the card would enter attached with no colour: attach it by hand.
    if (face && !rules::ReplacementSpec::attachedChooseSvars(*face).isEmpty()) {
        return QStringLiteral("%1 asks for a choice as it becomes attached; attach it by hand").arg(nameOf(card));
    }
    const QString types = face ? face->types : QString();
    const rules::CardFacts facts = serverrules::factsOf(*ctx.library, host, hostController == owner);
    rules::Match match = rules::Match::Unknown;
    if (types.contains(QLatin1String("Equipment"))) {
        // Any creature: `K:Equip:<cost>:<valid>` only limits what that equip ability can target (CR 702.6), not what
        // another effect attaches the Equipment to. An Equipment that is a creature can't equip (CR 301.5c), except
        // with reconfigure, which is left to the player.
        if (!types.contains(QLatin1String("Creature"))) {
            match = rules::ValidSelector::parse(QStringLiteral("Creature")).matches(facts);
        } else if (face->keywords.filter(QStringLiteral("Reconfigure")).isEmpty()) {
            match = rules::Match::No;
        }
    } else if (types.contains(QLatin1String("Aura")) && face) {
        const rules::AttachSpec attach = rules::AttachSpec::parse(*face);
        if (attach.enchants.size() == 1 && !attach.enchants.first().playerTarget &&
            attach.enchants.first().isSupported()) {
            match = attach.enchants.first().selector.matches(facts);
        }
    }
    if (match == rules::Match::No) {
        return QStringLiteral("%1 can't be attached to %2; attach it by hand").arg(nameOf(card), nameOf(host));
    }
    if (match == rules::Match::Unknown) {
        uncertain = QStringLiteral("the server can't tell that %1 can be attached to %2; attach it by hand")
                        .arg(nameOf(card), nameOf(host));
    }
    const rules::Match protection = protectedFrom(*ctx.library, host, card);
    if (protection != rules::Match::No) {
        const QString reason =
            QStringLiteral("%1 may have protection from %2; attach it by hand").arg(nameOf(host), nameOf(card));
        if (protection == rules::Match::Yes) {
            return reason;
        }
        if (uncertain.isEmpty()) {
            uncertain = reason;
        }
    }
    bool staticUnsure = false;
    if (const QString reason = enteringCantAttachRefusal(ctx, card, face, owner, host, &staticUnsure);
        !reason.isEmpty()) {
        if (!staticUnsure) {
            return reason;
        }
        if (uncertain.isEmpty()) {
            uncertain = reason;
        }
    }
    if (unsure) {
        *unsure = !uncertain.isEmpty();
    }
    return uncertain;
}

QString effecthandlers::entersBattlefieldReason(const EffectPlanContext &ctx, const Server_Card *card, bool attaching)
{
    const rules::CardFace *face = serverrules::faceOf(*ctx.library, card);
    if (!face) {
        return QStringLiteral("no card script for %1; resolve its entry by hand").arg(nameOf(card));
    }
    return faceEntersReason(face, nameOf(card), attaching);
}

void effecthandlers::emitManualEnterNotice(GameEventStorage &ges,
                                           int casterPlayerId,
                                           const Server_Card *card,
                                           const QString &reason)
{
    if (reason.isEmpty()) {
        return;
    }
    rules::reportGap(QStringLiteral("manual:enter-notice"), reason);
    effecthandlers::notice(ges, casterPlayerId, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED, nameOf(card), reason, 0,
                           card ? card->getId() : -1, ZoneNames::TABLE);
}

std::shared_ptr<PlannedEffect>
effecthandlers::makeGraveyardExileEffect(Server_Game *game, Server_Card *card, Server_Player *owner)
{
    return std::make_shared<LeaveGraveyardEffect>(game, card, owner, QString::fromLatin1(ZoneNames::EXILE), 0);
}

std::shared_ptr<const EffectHandler> effecthandlers::makeZoneHandler()
{
    return std::make_shared<ZoneHandler>();
}

bool exilelinks::hostStays(const Server_Game *game, const EffectStatic &link)
{
    const Server_Card *host = serverrules::findEffectSource(const_cast<Server_Game *>(game), link);
    const Server_CardZone *table = host ? host->getZone() : nullptr;
    // one that left and came back is a new object (CR 400.7): the one that exiled the card is gone
    return table && table->getName() == QLatin1String(ZoneNames::TABLE) &&
           (link.sourceZoneChanges < 0 || host->getZoneChanges() == link.sourceZoneChanges);
}

/// t8-777: the `ReturnAbility$` trigger for @p card, just returned: offered to the player who exiled it when the card
/// matches `ReturnValid$` as they see it. @p record withdraws the offer when the return is undone.
static void offerReturnTrigger(Server_Game *game,
                               const rules::CardScriptLibrary &library,
                               const EffectStatic &entry,
                               Server_Card *card,
                               GameEventStorage &ges,
                               ResolveRecord &record)
{
    Server_Player *player = nullptr;
    Server_Player *controller = nullptr;
    for (Server_Player *seat : serverrules::livePlayers(game)) {
        if (seat->getPlayerId() == entry.returnPlayerId) {
            player = seat;
        }
    }
    for (const auto &[holder, permanent] : serverrules::permanentsInPlay(game, serverrules::Scan::Physical)) {
        if (permanent == card) {
            controller = holder;
        }
    }
    Server_CardZone *stack = player ? player->getZones().value(ZoneNames::STACK) : nullptr;
    if (!stack || !controller) {
        return;
    }
    if (!entry.returnValid.isEmpty()) {
        rules::CardFacts facts = serverrules::factsOf(library, card, controller == player);
        facts.rememberedKnown = true;
        facts.isRemembered = true;
        if (rules::ValidSelector::parse(entry.returnValid).matches(facts) != rules::Match::Yes) {
            return;
        }
    }
    // The host as it was: it has left since, and may be a face-down card by now.
    Server_Card *offer =
        player->createTokenCard(stack, {entry.returnName, entry.returnProviderId}, stack->getCards().size(), 0,
                                entry.returnText, true, ges, false, QString(), QString(),
                                AbilityTokenMark{qobject_cast<Server_Card *>(entry.sourceObject.data()), -1,
                                                 rules::kImmediateTriggerOffer, nullptr, entry.sourceZoneChanges});
    if (!offer) {
        return;
    }
    if (!entry.returnFace.isEmpty()) {
        offer->setActiveFace(entry.returnFace);
    }
    offer->setOfferedTriggerSvar(entry.returnSvar);
    TriggerEventRecord event;
    event.player = controller->getPlayerId();
    event.cardController = controller->getPlayerId();
    event.card = card;
    event.cardZoneChanges = card->getZoneChanges();
    event.newCard = card;
    event.newCardZoneChanges = card->getZoneChanges();
    event.returnedFromExile = true;
    offer->setOfferedEvent(event);
    offer->setRemembered({card}, {}, true);
    record.offeredTokens.append({player->getPlayerId(), offer->getId()});
}

void exilelinks::returnOrphaned(Server_Game *game, GameEventStorage &ges)
{
    if (!game || !game->getAutomateCardEffects() || !game->getGameStarted()) {
        return;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    ResolveRecord record;
    record.noSpell = true;
    record.spellName = QStringLiteral("Exiled until the source left the battlefield");
    int casterId = -1;
    const QList<EffectStatic> entries = game->getEffectStatics(); // a copy: the loop drops entries
    for (const EffectStatic &entry : entries) {
        if (!entry.exileLink || entry.remembered.isEmpty()) {
            continue;
        }
        if (hostStays(game, entry)) {
            continue;
        }
        game->removeEffectStaticById(entry.id);
        if (!serverrules::rememberedObjectPresent(game, entry.remembered.first())) {
            continue; // it left exile since: what is there now is another object
        }
        Server_Card *card = nullptr;
        Server_Player *owner = nullptr;
        for (Server_Player *each : serverrules::livePlayers(game)) {
            const Server_CardZone *exile = each->getZones().value(ZoneNames::EXILE);
            if (!exile) {
                continue;
            }
            for (Server_Card *candidate : exile->getCards()) {
                if (serverrules::isRememberedCard(entry.remembered.first(), candidate) &&
                    candidate->getId() == entry.remembered.first().cardId) {
                    card = candidate;
                    owner = each;
                }
            }
        }
        if (!card || !owner || owner->getConceded()) {
            continue;
        }
        const rules::CardFace *face = library ? serverrules::faceOf(*library, card) : nullptr;
        const QString manualReason =
            face ? faceEntersReason(face, nameOf(card))
                 : QStringLiteral("no card script for %1; resolve its entry by hand").arg(nameOf(card));
        Server_CardZone *from = owner->getZones().value(ZoneNames::EXILE);
        Server_CardZone *to = owner->getZones().value(ZoneNames::TABLE);
        if (!from || !to) {
            continue;
        }
        LeaveRememberedEffect effect(game, card, owner, ZoneNames::EXILE, ZoneNames::TABLE, 0, false);
        effect.execute(ges, record.steps);
        if (!manualReason.isEmpty() && to->getCard(card->getId()) == card) {
            effecthandlers::emitManualEnterNotice(ges, owner->getPlayerId(), card, manualReason);
        }
        if (!entry.returnSvar.isEmpty() && library) {
            offerReturnTrigger(game, *library, entry, card, ges, record);
        }
        if (casterId < 0) {
            // The host's last controller owns the effect, so theirs is the undo; once they are out, the card owner's.
            casterId = findLivePlayer(game, entry.controllerId) ? entry.controllerId : owner->getPlayerId();
        }
    }
    if (!record.steps.isEmpty()) {
        record.casterPlayerId = casterId;
        game->pushResolveRecord(record);
        game->recomputeStatics(ges);
        game->offerTriggers(ges); // enter triggers of what just returned
    }
}

/// EXILED-WITH: only ChangeZone and ChangeZoneAll record what they exile. True when @p face has another way to exile
/// (a Dig, a mill, an exile cost CostPayer does not pick), so the record may be missing cards.
static bool exilesUnrecorded(const rules::CardFace *face, bool costExilesRecorded)
{
    if (!face) {
        return true;
    }
    const auto unrecorded = [costExilesRecorded](const rules::ScriptAbility &line) {
        // `ExiledMoveToGrave<...>` moves a card out of exile; it is not an exile.
        QString cost = line.param(QStringLiteral("Cost"));
        cost.remove(QRegularExpression(QStringLiteral("ExiledMoveToGrave<[^>]*>")));
        // A cost exile CostPayer recorded with the host is known (CR 607.2a); one paid by hand (an alternative cost,
        // a second pick part, a cost it could not read) is not.
        if (costExilesRecorded) {
            cost.remove(QRegularExpression(QStringLiteral("\\bExile(?:FromGrave|FromHand)?<[^>]*>")));
        }
        if (cost.contains(QLatin1String("Exile"))) {
            return true;
        }
        if (line.api == QLatin1String("ChangeZone") || line.api == QLatin1String("ChangeZoneAll")) {
            return false;
        }
        return line.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Exile") ||
               line.param(QStringLiteral("DestinationZone")).trimmed() == QLatin1String("Exile");
    };
    return std::any_of(face->abilities.cbegin(), face->abilities.cend(), unrecorded) ||
           std::any_of(face->svars.cbegin(), face->svars.cend(),
                       [&](const QString &line) { return unrecorded(rules::ScriptAbility::parse(line)); });
}

int effecthandlers::costPickParts(const rules::Cost &paid)
{
    int count = 0;
    for (const rules::CostPart &part : paid.parts) {
        if (part.kind == QLatin1String("Reveal") || part.kind == QLatin1String("Behold")) {
            // Only one the server can ask for; another (`Reveal<X/Card.White>`) is left to the player.
            rules::AltCostPick readable;
            QStringList unread;
            count += rules::AltCostPick::fromAbilityCostPart(part, readable, unread) ? 1 : 0;
            continue;
        }
        count += (part.kind == QLatin1String("Sac") || part.kind == QLatin1String("Discard") ||
                  part.kind == QLatin1String("Return") || part.kind == QLatin1String("Exile") ||
                  part.kind == QLatin1String("ExileFromGrave") || part.kind == QLatin1String("ExileFromHand") ||
                  part.kind == QLatin1String("tapXType") || part.kind == QLatin1String("Unattach"))
                     ? 1
                     : 0;
    }
    return count;
}

/// EXILED-WITH: the face the ability @p spell is printed on, read the way the resolver reads it. Empty for a spell, a
/// granted ability (the grantor's face is not linked to the host) and a merged permanent: then the face @p host shows
/// answers.
static serverrules::FaceChoice
linkedFaceOf(const rules::CardScriptLibrary &library, const Server_Card *spell, const Server_Card *host)
{
    if (!spell || !host || host->isMerged() || !(spell->isOfferedTrigger() || spell->isOfferedAbility())) {
        return {};
    }
    const bool granted = spell->isOfferedAbility() ? spell->getOfferedAbility() == rules::kGrantedAbilityOffer
                                                   : spell->getOfferedTrigger() == rules::kGrantedTriggerOffer;
    return granted ? serverrules::FaceChoice{} : serverrules::chooseFace(library, spell);
}

QString
effecthandlers::exiledWithSourceCards(const EffectPlanContext &ctx, QSet<const Server_Card *> &out, bool noneIsFine)
{
    const bool offered = ctx.spell && (ctx.spell->isOfferedTrigger() || ctx.spell->isOfferedAbility());
    // The host is always the source recorded on the offer token (CR 400.7), never the event's card or a name match.
    const Server_Card *host = offered ? ctx.spell->getOfferedTriggerSource() : ctx.spell;
    if (!host) {
        // An activated ability's token may not carry its source; the permanent it came from is the host then.
        host = ctx.sourcePermanent;
    }
    bool costRecorded = false;
    if (host) {
        const serverrules::ExiledWithReader reader =
            serverrules::exiledWithReaderOfAbility(ctx.game, ctx.library, ctx.spell, host);
        for (const EffectStatic &entry : ctx.game->getEffectStatics()) {
            costRecorded = costRecorded || (entry.fromCost && serverrules::readsExiledWithRecord(reader, entry));
        }
    }
    // The reader's own face says how its card exiles, whatever the host is a copy of by now (CR 607.2a).
    const serverrules::FaceChoice source = linkedFaceOf(*ctx.library, ctx.spell, host);
    if (host &&
        exilesUnrecorded(source ? &source.script->faces[source.face] : serverrules::printedFaceOf(*ctx.library, host),
                         costRecorded)) {
        return QStringLiteral("the server may not know every card exiled with this; resolve it by hand");
    }
    QList<EffectTarget> named;
    if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(QStringLiteral("ExiledWith")),
                                                             ctx, ZoneNames::EXILE, named);
        !reason.isEmpty()) {
        return noneIsFine && reason == definedresolver::kNoExiledWithRecord ? QString() : reason;
    }
    for (const EffectTarget &each : named) {
        out.insert(each.card);
    }
    return {};
}

QString effecthandlers::planRecordingExile(const rules::ScriptAbility &link,
                                           const EffectPlanContext &ctx,
                                           EffectPlan &out,
                                           const std::function<QString()> &planMove)
{
    Server_Card *host = nullptr;
    // ChangeZone spells the destination `Destination$`, Dig `DestinationZone$`; both name the same move to exile.
    const bool movesToExile = link.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Exile") ||
                              link.param(QStringLiteral("DestinationZone")).trimmed() == QLatin1String("Exile");
    if (ctx.spell && ctx.library && ctx.caster && movesToExile) {
        // An offer stands for its source permanent's ability; anything else on the stack is a spell, its own source.
        const bool offered = ctx.spell->isOfferedTrigger() || ctx.spell->isOfferedAbility();
        host = offered ? ctx.spell->getOfferedTriggerSource() : ctx.spell;
    }
    if (!host || !hostReadsExiledWith(*ctx.library, ctx.spell, host)) {
        return planMove();
    }
    const auto before = std::make_shared<QList<Server_Card *>>();
    const auto tokensBefore = std::make_shared<QList<QPointer<Server_Card>>>();
    out.effects.append(std::make_shared<ExileSnapshotEffect>(ctx.game, before, tokensBefore));
    const QString reason = planMove();
    out.effects.append(std::make_shared<ExiledWithRecordEffect>(
        ctx.game, host, effectsupport::zoneChangesAsSource(ctx.spell, host),
        serverrules::linkedCardOfAbility(*ctx.library, ctx.spell, host).value_or(QString()), ctx.caster, before,
        tokensBefore));
    return reason;
}

bool effecthandlers::hostReadsExiledWith(const rules::CardScriptLibrary &library,
                                         const Server_Card *spell,
                                         const Server_Card *host)
{
    if (!host) {
        return false;
    }
    const serverrules::FaceChoice source = linkedFaceOf(library, spell, host);
    if (readsExiledWith(source ? &source.script->faces[source.face] : serverrules::printedFaceOf(library, host))) {
        return true;
    }
    // CR 607.2a, 711.4: a double-faced card is one object, so what one face exiled is linked to the other face's
    // reader (Ludevic's transform cost and Olag). The engine does not link faces for a copy or token.
    if (!host->getTokenScript().isEmpty() || host->getDestroyOnZoneChange() ||
        (!source && !host->getCopyOf().isEmpty())) {
        return false;
    }
    const auto lookup = library.find(host->getName());
    if (!lookup || (source && source.script != lookup.script)) {
        return false; // an ability the host had as a copy of another card
    }
    return lookup.script->alternateMode == QLatin1String("DoubleFaced") &&
           std::any_of(lookup.script->faces.cbegin(), lookup.script->faces.cend(),
                       [](const rules::CardFace &face) { return readsExiledWith(&face); });
}

bool effecthandlers::faceReadsExiledWith(const rules::CardFace *face)
{
    return readsExiledWith(face);
}

int effecthandlers::addExiledWithRecord(Server_Game *game,
                                        Server_Card *host,
                                        int hostZoneChanges,
                                        const QString &exiledByCard,
                                        Server_Player *controller,
                                        Server_Card *card,
                                        bool fromCost)
{
    EffectStatic entry;
    entry.controllerId = controller->getPlayerId();
    entry.sourcePlayerId = controller->getPlayerId();
    entry.sourceCardId = host->getId();
    entry.sourceCard = host;
    entry.sourceSerial = host->getSerial();
    entry.exiledWith = true;
    entry.fromCost = fromCost;
    entry.exiledByCard = exiledByCard;
    // The object whose ability this is, not what the host is now (CR 400.7, 607.2a).
    entry.sourceZoneChanges = hostZoneChanges;
    entry.duration = serverrules::Duration::permanent();
    if (card) {
        entry.remembered.append({card, card->getId(), ZoneNames::EXILE});
    }
    return game->addEffectStatic(entry);
}

std::shared_ptr<PlannedEffect> exilelinks::makeLink(Server_Game *game, Server_Card *host, Server_Card *card)
{
    return std::make_shared<ExileLinkEffect>(game, host, card);
}
