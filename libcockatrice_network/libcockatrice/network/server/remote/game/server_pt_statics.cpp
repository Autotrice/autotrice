#include "server_pt_statics.h"

#include "server_card.h"
#include "server_cardzone.h"
#include "server_control_statics.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_granted_abilities.h"
#include "server_lost_abilities.h"
#include "server_player.h"
#include "server_rules_support.h"
#include "server_top_card_statics.h"

#include <QList>
#include <QPair>
#include <algorithm>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

namespace
{

/// A static with its amounts worked out. An amount that can't be known right now leaves known false.
struct Resolved
{
    rules::PtStatic ptStatic;
    bool known = true;
    int power = 0;
    int toughness = 0;
};

/// A face-up permanent with at least one static that touches other cards' P/T.
struct Source
{
    const Server_Card *card;
    const Server_Player *controller;
    QList<Resolved> statics;
    const serverrules::EffectStaticSource *effect = nullptr; ///< FX-S4: set for an Effect's static
    quint64 timestamp = 0;
    bool hasSet = false;
    bool hasNonSet = false;
    bool readsKeywords = false;
};

struct Update
{
    Server_Player *controller;
    Server_Card *card;
    QString value;
};

bool usesCount(const rules::PtStatic &ptStatic)
{
    return ptStatic.power.expr || ptStatic.toughness.expr;
}

/// A count read once from the static's source (not the per-affected-card kind, which waits for the affected card).
bool usesSourceCount(const rules::PtStatic &ptStatic)
{
    return (ptStatic.power.expr && !ptStatic.power.perAffected) ||
           (ptStatic.toughness.expr && !ptStatic.toughness.perAffected);
}

/// A count over the cards of the controller's own library: the board lists that library for it.
bool usesLibraryCount(const rules::PtStatic &ptStatic)
{
    return (ptStatic.power.expr && ptStatic.power.expr->usesLibraryCards()) ||
           (ptStatic.toughness.expr && ptStatic.toughness.expr->usesLibraryCards());
}

bool usesAffectedCount(const rules::PtStatic &ptStatic)
{
    return ptStatic.power.perAffected || ptStatic.toughness.perAffected;
}

/// The printed P/T of a card whose characteristic-defining static the server can't evaluate (`*/*`).
/// Empty when it is already showing that or nothing was ever computed, so nothing needs sending.
QString printedPtToRestore(const Server_Card *card, const rules::CardFace &face)
{
    return (card->getPT().isEmpty() || card->getPT() == face.pt) ? QString() : face.pt;
}

/// Marks which cards of @p board's graveyards belong to the chosen player (`ChosenCtrl`): a card there is its owner's.
void markChosenGraveyard(rules::BoardView &board, int chosenPlayerId)
{
    for (auto *graveyard : {&board.yourGraveyard, &board.oppGraveyards}) {
        for (rules::CardFacts &facts : *graveyard) {
            facts.chosenPlayerKnown = facts.ownerId >= 0;
            facts.controlledByChosenPlayer = facts.ownerId == chosenPlayerId;
        }
    }
}

void populateSourceBoard(rules::BoardView &board,
                         const QList<Server_Player *> &players,
                         const rules::CardScriptLibrary &library,
                         const Server_Player *player,
                         const Server_Card *card,
                         bool includeSourceFacts,
                         std::optional<int> chosenPlayerId = std::nullopt,
                         bool listLibrary = false)
{
    // t8-638: a characteristic-defining amount may be the number the permanent keeps (the life paid as it entered).
    if (card && !card->getFaceDown() && card->getChosenNumber()) {
        board.chosenNumber = card->getChosenNumber();
    }
    if (listLibrary) {
        QList<rules::CardFacts> libraryFacts;
        if (const Server_CardZone *deck = player->getZones().value(ZoneNames::DECK)) {
            for (const Server_Card *each : deck->getCards()) {
                rules::CardFacts facts = serverrules::factsOf(library, each, true);
                facts.ownerKnown = true;
                facts.youOwn = true;
                libraryFacts.append(facts);
            }
        }
        board.yourLibrary = libraryFacts;
    }
    if (chosenPlayerId) {
        board.chosenPlayerId = chosenPlayerId;
        board.chosenPlayerLeft =
            std::none_of(players.cbegin(), players.cend(), [&chosenPlayerId](const Server_Player *other) {
                return other->getPlayerId() == *chosenPlayerId;
            });
        markChosenGraveyard(board, *chosenPlayerId);
    }
    if (const Server_Counter *life = player->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
        board.yourLife = life->getCount();
    }
    board.playerCount = static_cast<int>(players.size());
    board.opponentCount =
        static_cast<int>(players.size()) - (players.contains(const_cast<Server_Player *>(player)) ? 1 : 0);
    if (card && card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
        board.sourceKey = qMakePair(quintptr(card), card->getZoneChanges());
    }
    if (card && !card->getFaceDown()) {
        if (!card->getChosenColor().trimmed().isEmpty()) {
            const QString c = card->getChosenColor().trimmed().toLower();
            board.chosenColor = c == QLatin1String("white")   ? QStringLiteral("W")
                                : c == QLatin1String("blue")  ? QStringLiteral("U")
                                : c == QLatin1String("black") ? QStringLiteral("B")
                                : c == QLatin1String("red")   ? QStringLiteral("R")
                                : c == QLatin1String("green") ? QStringLiteral("G")
                                                              : QString();
        }
        bool countersKnown = true;
        QMap<QString, int> counters;
        for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
            const QString type = card->getCounterType(it.key());
            if (it.value() > 0 && type.isEmpty()) {
                countersKnown = false;
                break;
            }
            if (!type.isEmpty() && it.value() > 0) {
                const QString forge = type == QLatin1String("+1/+1")   ? QStringLiteral("P1P1")
                                      : type == QLatin1String("-1/-1") ? QStringLiteral("M1M1")
                                                                       : type.toUpper();
                counters[forge] += it.value();
            }
        }
        if (countersKnown) {
            board.sourceCounters = std::move(counters);
        }
        board.sourceStoredRolls = card->getStoredDice(); // Count$MaxSameStoredRolls
        if (includeSourceFacts) {
            const rules::CardFacts own = serverrules::factsOf(library, card, true, true);
            board.sourceCard = own;
            if (own.powerKnown) {
                board.sourcePower = own.power;
                board.sourceToughness = own.toughness;
            }
        }
    }
    // The cards this permanent remembers, for a count over them (`Remembered$CardCounters.<KIND>`, a token made by
    // RememberSource$ reading its maker). Only a known memory fills the list: unknown stays unread, never zero.
    if (card && card->isRememberedKnown()) {
        QList<rules::CardFacts> remembered;
        for (const Server_Card *each : card->getRememberedCards()) {
            if (!each) {
                continue;
            }
            const Server_AbstractPlayer *cardController = each->getZone() ? each->getZone()->getPlayer() : nullptr;
            remembered.append(serverrules::factsOf(
                library, each, cardController && cardController->getPlayerId() == player->getPlayerId(), each == card));
        }
        board.remembered = remembered;
        board.rememberedPlayerCount = static_cast<int>(card->getRememberedPlayers().size());
    }
}

} // namespace

void recomputePtStatics(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        GameEventStorage &ges,
                        QSet<const Server_Card *> *uncertain,
                        bool controlSynced)
{
    if (uncertain) {
        uncertain->clear();
    }
    if (!controlSynced) {
        syncControlStatics(game, library, ges); // layer 2 (control) before layer 7 (P/T)
    }

    QList<Update> updates;
    {
        serverrules::BoardEvalScope evalScope(game, library);
        serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library);
        const QList<Server_Player *> players = serverrules::livePlayers(game);
        const bool typesMutable = serverrules::anyTypeChangingStatic(players, library);
        // TOP-CARD-GATE: "as long as the top card of your library is a creature card" is read from the live library.
        const auto topCardOf = [&](const rules::PtStatic &ptStatic, const Server_Player *who) {
            return ptStatic.hasTopCard ? serverrules::topCardOfLibraryMatches(library, who, ptStatic.topCard)
                                       : rules::Match::Yes;
        };

        // The statics of every face-up permanent, then those of each Effect that lasts until end of turn (FX-S1).
        struct Holder
        {
            Server_Player *player;
            const Server_Card *card;
            const rules::CardFace *face;
            QList<rules::ScriptAbility> statics;
            const serverrules::EffectStaticSource *effect = nullptr; ///< FX-S4: what `IsRemembered` reads
            bool uncertain = false; ///< GRANT-STATIC: the grantor's gate or selector can't be decided
            quint64 timestamp = 0;  ///< CR 613.7: permanent, max(receiver, grantor) for granted, or effect stamp
            std::optional<int> chosenPlayerId; ///< the player a ChoosePlayer link picked, read as ChosenCtrl
        };
        struct Grantor
        {
            const Server_Player *player;
            const Server_Card *source;
            const rules::CardFace *face;
            const rules::ScriptAbility *line;
            rules::AbilityGrant grant;
            bool uncertain = false;
        };
        QList<Holder> holders;
        QList<Grantor> grantors;
        auto visitStaticCard = [&](Server_Player *player, const Server_Card *card, const rules::CardFace *face) {
            const bool lossUnknown = abilityLossOf(game, library, card).kind == AbilityLossKind::Unknown;
            const int chosen = card->getChosenPlayerId();
            holders.append({player, card, face, liveStaticsOf(card, *face), nullptr, lossUnknown, card->getTimestamp(),
                            chosen >= 0 ? std::optional<int>(chosen) : std::nullopt});
            for (const rules::ScriptAbility &line : face->statics) {
                if (!line.has(QStringLiteral("AddStaticAbility")) || line.has(QStringLiteral("Station"))) {
                    continue;
                }
                rules::AbilityGrant grant = rules::AbilityGrant::parse(line, *face);
                if (grant.otherStatics) {
                    grantors.append({player, card, face, &line, std::move(grant), lossUnknown});
                }
            }
        };
        if (cache) {
            serverrules::ensureStaticIndex(*cache);
            for (const serverrules::BoardEvalCache::StaticCardRef &ref : cache->cardsWithStatics) {
                const rules::CardFace *face = serverrules::faceOf(library, ref.card);
                if (face && !face->statics.isEmpty()) {
                    visitStaticCard(ref.player, const_cast<Server_Card *>(ref.card), face);
                }
            }
        } else {
            for (Server_Player *player : players) {
                const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
                if (!table) {
                    continue;
                }
                for (const Server_Card *card : table->getCards()) {
                    const rules::CardFace *face = (card->getFaceDown() || !serverrules::exists(card))
                                                      ? nullptr
                                                      : serverrules::faceOf(library, card);
                    if (face) {
                        visitStaticCard(player, card, face);
                    }
                }
            }
        }
        // EffectZone$ Command: a vanguard, plane or commander static hosted in the command zone. Only the lines that
        // name it are read there; each is a source of its own (its "You" is the card's controller).
        for (Server_Player *player : players) {
            const Server_CardZone *command = player->getZones().value(ZoneNames::COMMAND);
            if (!command) {
                continue;
            }
            for (const Server_Card *card : command->getCards()) {
                if (card->getFaceDown() || !serverrules::exists(card)) {
                    continue;
                }
                const rules::CardFace *face = serverrules::faceOf(library, card);
                if (!face || face->statics.isEmpty()) {
                    continue;
                }
                const bool lossUnknown = abilityLossOf(game, library, card).kind == AbilityLossKind::Unknown;
                for (const rules::ScriptAbility &line : liveStaticsOf(card, *face)) {
                    if (line.has(QStringLiteral("EffectZone")) &&
                        rules::effectZoneNames(line, QStringLiteral("Command"))) {
                        const int cmdChosen = card->getChosenPlayerId();
                        holders.append({player,
                                        card,
                                        face,
                                        {line},
                                        nullptr,
                                        lossUnknown,
                                        card->getTimestamp(),
                                        cmdChosen >= 0 ? std::optional<int>(cmdChosen) : std::nullopt});
                    }
                }
            }
        }
        // GRANT-STATIC: a static another permanent grants is the receiver's own (its "Self" and "You" are the
        // receiver's); the grantor's face holds the SVars the line names, and its timestamp is max(receiver, grantor)
        // (CR 613.7a).
        if (!grantors.isEmpty()) {
            for (Server_Player *player : players) {
                const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
                if (!table) {
                    continue;
                }
                for (const Server_Card *card : table->getCards()) {
                    if (card->getFaceDown() || !serverrules::exists(card)) {
                        continue;
                    }
                    const AbilityLoss receiverLoss = abilityLossOf(game, library, card);
                    ContinuousWalk walk(game, library, card);
                    for (const Grantor &grantor : grantors) {
                        const quint64 stamp = (card->getTimestamp() && grantor.source->getTimestamp())
                                                  ? qMax(card->getTimestamp(), grantor.source->getTimestamp())
                                                  : 0;
                        const GrantedSurvival survival = grantedSurvives(receiverLoss, stamp);
                        if (survival == GrantedSurvival::Lost) {
                            continue;
                        }
                        const ContinuousStatic outer{grantor.player, grantor.source, grantor.face, grantor.line,
                                                     nullptr};
                        bool uncertainGrant = grantor.uncertain || survival == GrantedSurvival::Unknown;
                        if (grantor.grant.condition.conditional) {
                            const rules::Match gate = walk.gate(outer, grantor.grant.condition);
                            if (gate == rules::Match::No) {
                                continue;
                            }
                            uncertainGrant = uncertainGrant || gate == rules::Match::Unknown;
                        }
                        const rules::Match match = walk.affects(outer, grantor.grant.affected);
                        if (match == rules::Match::No) {
                            continue;
                        }
                        uncertainGrant = uncertainGrant || match == rules::Match::Unknown;
                        const int grantChosen = grantor.source->getChosenPlayerId();
                        for (const QString &name : grantor.grant.statics) {
                            holders.append({player,
                                            card,
                                            grantor.face,
                                            {rules::grantedAbilityLine(*grantor.face, name)},
                                            nullptr,
                                            uncertainGrant,
                                            stamp,
                                            grantChosen >= 0 ? std::optional<int>(grantChosen) : std::nullopt});
                        }
                    }
                }
            }
        }
        // 959: an Animate's `staticAbilities$` line that pumps the creature its holder is attached to (The Irencrag:
        // "Equipped creature gets +3/+3"). The buff is the grant, so the line is the holder's own static, read from the
        // buff list on every call (nothing stored, so nothing to undo). A `Self` bonus is the buff's own addPower.
        // Duration and source are not checked here: a permanent buff's lifetime is its holder's, and the buff is
        // dropped when the holder changes zone (CR 400.7), so a holder found on the table is still the same object.
        // The pump then reaches the creature through the Equipped line's getParentCard() == holder match below.
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff.addStatics.isEmpty() || buff.sourceName.isEmpty()) {
                continue;
            }
            const auto lookup = library.find(buff.sourceName);
            if (!lookup) {
                continue;
            }
            const int faceIndex = lookup.script->faceIndex(buff.sourceName);
            const rules::CardFace &buffFace = lookup.script->faces[faceIndex >= 0 ? faceIndex : lookup.face];
            for (const QString &name : buff.addStatics) {
                const rules::ScriptAbility line = rules::grantedAbilityLine(buffFace, name);
                if (line.param(QStringLiteral("AffectedDefined")).trimmed() != QLatin1String("Equipped") ||
                    !(line.has(QStringLiteral("AddPower")) || line.has(QStringLiteral("AddToughness")))) {
                    continue;
                }
                for (Server_Player *player : players) {
                    if (player->getPlayerId() != buff.targetPlayerId) {
                        continue;
                    }
                    const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
                    const Server_Card *holderCard = nullptr;
                    for (const Server_Card *candidate : table ? table->getCards() : QList<Server_Card *>()) {
                        if (candidate->getId() == buff.targetCardId) {
                            holderCard = candidate;
                            break;
                        }
                    }
                    if (!holderCard || !serverrules::exists(holderCard) || holderCard->getFaceDown()) {
                        continue;
                    }
                    const GrantedSurvival survival = grantedSurvives(abilityLossOf(game, library, holderCard),
                                                                     buff.timestamp, buff.removeAllAbilities);
                    if (survival == GrantedSurvival::Lost) {
                        continue;
                    }
                    // Lost was skipped above; Unknown (not Survives) marks the holder's grant as uncertain.
                    holders.append({player,
                                    holderCard,
                                    &buffFace,
                                    {line},
                                    nullptr,
                                    survival != GrantedSurvival::Survives,
                                    buff.timestamp,
                                    std::nullopt});
                }
            }
        }
        const QList<serverrules::EffectStaticSource> effectSources = serverrules::effectStaticSources(game, library);
        for (const serverrules::EffectStaticSource &effect : effectSources) {
            holders.append({effect.controller,
                            effect.card,
                            effect.face,
                            {effect.ability},
                            &effect,
                            false,
                            effect.timestamp,
                            effect.chosenPlayerId});
        }

        QList<Source> sources;
        {
            for (const Holder &holder : holders) {
                Server_Player *player = holder.player;
                const Server_Card *card = holder.card;
                const rules::CardFace *face = holder.face;
                Source source{card, player, {}, holder.effect, holder.timestamp};
                std::optional<rules::BoardView> board;
                for (const rules::ScriptAbility &ability : holder.statics) {
                    Resolved resolved{rules::cachedPtStatic(*face, ability)};
                    resolved.known = !holder.uncertain;
                    if (resolved.ptStatic.kind == rules::PtStatic::None ||
                        resolved.ptStatic.kind == rules::PtStatic::Cda) { // those define their own card, below
                        continue;
                    }
                    // SET-PT-STATION: a static that sets base P/T (Set) is gated and counted like one that adds.
                    const bool onOthers = resolved.ptStatic.kind == rules::PtStatic::Additive ||
                                          resolved.ptStatic.kind == rules::PtStatic::Set;
                    // TOP-CARD-GATE is read whether or not the line also has a StaticCondition gate.
                    if (onOthers && resolved.ptStatic.hasTopCard) {
                        const rules::Match top = topCardOf(resolved.ptStatic, player);
                        if (top == rules::Match::No) {
                            continue;
                        }
                        if (top == rules::Match::Unknown) {
                            resolved.known = false;
                        }
                    }
                    const bool gated = onOthers && resolved.ptStatic.condition.conditional;
                    const bool needsSourceCount = onOthers && usesSourceCount(resolved.ptStatic);
                    if (gated && !needsSourceCount &&
                        !serverrules::conditionNeedsSource(resolved.ptStatic.condition, face->svars)) {
                        const rules::StaticCondition &condition = resolved.ptStatic.condition;
                        const std::shared_ptr<const rules::BoardView> sharedBoard =
                            serverrules::buildBoardShared(players, library, player, nullptr, typesMutable,
                                                          serverrules::conditionReadsKeywords(condition, face->svars));
                        const rules::Match gate = condition.evaluate(condition.measure(*sharedBoard, face->svars));
                        if (gate == rules::Match::No) {
                            continue;
                        }
                        if (gate == rules::Match::Unknown) {
                            resolved.known = false;
                        }
                    } else {
                        if (gated || needsSourceCount) {
                            if (!board) {
                                board = serverrules::buildBoard(players, library, player, card, typesMutable);
                                populateSourceBoard(*board, players, library, player, card, true, holder.chosenPlayerId,
                                                    usesLibraryCount(resolved.ptStatic));
                            }
                        }
                        if (gated) {
                            // The gate is read from the board every call. No: the static does nothing. Unknown: the
                            // cards it might touch stay manual.
                            const rules::StaticCondition &condition = resolved.ptStatic.condition;
                            const rules::Match gate = condition.evaluate(condition.measure(*board, face->svars));
                            if (gate == rules::Match::No) {
                                continue;
                            }
                            if (gate == rules::Match::Unknown) {
                                resolved.known = false;
                            }
                        }
                    }
                    if (onOthers && usesSourceCount(resolved.ptStatic)) {
                        // A per-affected-card amount is worked out below, with each affected card as its own source.
                        const auto power = resolved.ptStatic.power.perAffected
                                               ? std::optional<int>(0)
                                               : resolved.ptStatic.power.evaluate(*board);
                        const auto toughness = resolved.ptStatic.toughness.perAffected
                                                   ? std::optional<int>(0)
                                                   : resolved.ptStatic.toughness.evaluate(*board);
                        resolved.known = resolved.known && power && toughness;
                        resolved.power = power.value_or(0);
                        resolved.toughness = toughness.value_or(0);
                    } else {
                        resolved.power = resolved.ptStatic.power.constant;
                        resolved.toughness = resolved.ptStatic.toughness.constant;
                    }
                    source.hasSet = source.hasSet || (resolved.ptStatic.kind == rules::PtStatic::Set);
                    source.hasNonSet = source.hasNonSet || (resolved.ptStatic.kind != rules::PtStatic::Set);
                    source.readsKeywords = source.readsKeywords || !resolved.ptStatic.affected.keywordsRead().isEmpty();
                    source.statics.append(resolved);
                }
                if (!source.statics.isEmpty()) {
                    sources.append(source);
                }
            }
        }

        // Work everything out before sending anything, so the events can't change what is being read.
        for (Server_Player *player : players) {
            const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
            if (!table) {
                continue;
            }
            for (Server_Card *card : table->getCards()) {
                if (card->getPtOverride() || !serverrules::exists(card)) {
                    continue; // PHASING: a phased-out permanent's P/T is left as it was
                }
                int power = 0;
                int toughness = 0;
                // KW-MORPH (CR 708.2a): a face-down permanent is a 2/2 with no text, whatever its front says; statics,
                // counters and buffs still apply on top of that base. Its face is not read.
                const bool faceDown = card->getFaceDown();
                const rules::CardFace *printed = faceDown ? nullptr : serverrules::printedFaceOf(library, card);
                const rules::CardFace *face = faceDown ? nullptr : serverrules::faceOf(library, card);
                const AbilityLoss loss = faceDown ? AbilityLoss{} : abilityLossOf(game, library, card);
                bool unknownCdaRemoval = false;
                if (loss.kind == AbilityLossKind::Unknown && printed) {
                    for (const rules::ScriptAbility &ability : printed->statics) {
                        const rules::PtStatic ptStatic = rules::cachedPtStatic(*printed, ability);
                        if (ptStatic.defining || ptStatic.kind == rules::PtStatic::Cda) {
                            unknownCdaRemoval = true;
                            break;
                        }
                    }
                }
                if (unknownCdaRemoval) {
                    if (uncertain) {
                        uncertain->insert(card);
                    }
                    const QString restore = card->hasManualPtDelta() ? QString() : printedPtToRestore(card, *printed);
                    if (!restore.isEmpty()) { // #1212: an adjusted card keeps the player's number
                        updates.append({player, card, restore});
                    }
                    continue;
                }
                bool hasCda = false;
                if (face) {
                    // Layer 7a: a characteristic-defining static sets the card's own base P/T.
                    QList<rules::PtStatic> cdas;
                    bool manualCda = false;
                    for (const rules::ScriptAbility &ability : face->statics) {
                        const rules::PtStatic ptStatic = rules::cachedPtStatic(*face, ability);
                        if (ptStatic.kind == rules::PtStatic::Cda) {
                            cdas.append(ptStatic);
                        } else if (ptStatic.kind != rules::PtStatic::None && ptStatic.defining) {
                            manualCda = true;
                        }
                    }
                    hasCda = !cdas.isEmpty() || manualCda;
                    if (hasCda) {
                        std::optional<int> setPower;
                        std::optional<int> setToughness;
                        bool setsPower = false;
                        bool setsToughness = false;
                        bool unknown = false;
                        std::optional<rules::BoardView> board;
                        for (const rules::PtStatic &cda : cdas) {
                            // CDA-CONDITION: a gated line (`Condition$ PlayerTurn | SetPower$ X ...`) sets nothing
                            // while its gate fails, so two mutually exclusive lines don't look like a double-set.
                            if (!board && (usesCount(cda) || cda.condition.conditional)) {
                                board = serverrules::buildBoard(players, library, player, card, typesMutable);
                                const int cdaChosen = card->getChosenPlayerId();
                                bool listLibrary = false;
                                for (const rules::PtStatic &each : cdas) {
                                    listLibrary = listLibrary || usesLibraryCount(each);
                                }
                                populateSourceBoard(*board, players, library, player, card, false,
                                                    cdaChosen >= 0 ? std::optional<int>(cdaChosen) : std::nullopt,
                                                    listLibrary);
                            }
                            const rules::BoardView empty;
                            const rules::BoardView &view = board ? *board : empty;
                            const rules::Match top = topCardOf(cda, player);
                            if (top == rules::Match::No) {
                                continue; // the top card doesn't match: this line sets nothing
                            }
                            if (top == rules::Match::Unknown) {
                                unknown = true;
                                continue;
                            }
                            if (cda.condition.conditional) {
                                const rules::Match gate =
                                    cda.condition.evaluate(cda.condition.measure(view, face->svars));
                                if (gate == rules::Match::No) {
                                    continue; // this line's gate failed: it sets nothing
                                }
                                if (gate == rules::Match::Unknown) {
                                    unknown = true;
                                    continue;
                                }
                            }
                            if (cda.setsPower) {
                                manualCda = manualCda || setsPower; // the same side set twice
                                setsPower = true;
                                setPower = cda.power.evaluate(view);
                                unknown = unknown || !setPower;
                            }
                            if (cda.setsToughness) {
                                manualCda = manualCda || setsToughness;
                                setsToughness = true;
                                setToughness = cda.toughness.evaluate(view);
                                unknown = unknown || !setToughness;
                            }
                        }
                        // The side no static sets is the printed one, which has to be a plain number.
                        QString powerSide;
                        QString toughnessSide;
                        const bool split = rules::splitPT(face->pt, powerSide, toughnessSide);
                        if (!setsPower) {
                            manualCda = manualCda || !split || !rules::parsePTSide(powerSide, power);
                        }
                        if (!setsToughness) {
                            manualCda = manualCda || !split || !rules::parsePTSide(toughnessSide, toughness);
                        }
                        if (manualCda || unknown) {
                            if (uncertain) {
                                uncertain->insert(card);
                            }
                            // Don't leave a stale number on a card the server can no longer work out, unless the player
                            // adjusted it by hand (#1212): then their number stands.
                            const QString printed =
                                card->hasManualPtDelta() ? QString() : printedPtToRestore(card, *face);
                            if (!printed.isEmpty()) {
                                updates.append({player, card, printed});
                            }
                            continue;
                        }
                        power = setsPower ? *setPower : power;
                        toughness = setsToughness ? *setToughness : toughness;
                    }
                }
                const auto factsFor = [&](const Source &source) {
                    rules::CardFacts facts =
                        serverrules::factsOf(library, card, source.controller == player, source.card == card,
                                             source.card->getParentCard() == card, source.card, source.readsKeywords);
                    if (source.effect) {
                        serverrules::markRemembered(facts, *source.effect, card);
                    }
                    facts.typesMutable = typesMutable;
                    // The player the static's source card kept (ChoosePlayer on the permanent): `attacking
                    // ChosenPlayer`.
                    if (source.card->getChosenPlayerId() >= 0) {
                        facts.ownedBy.chosen = source.card->getChosenPlayerId();
                    }
                    return facts;
                };
                // The base before layer 7b: characteristic-defining, the face-down 2/2 (KW-MORPH, CR 708.2a) or
                // printed.
                bool haveBase = hasCda;
                if (faceDown) {
                    power = 2;
                    toughness = 2;
                    haveBase = true;
                } else if (!hasCda) {
                    // A script token created with its own size (`TokenPower$ X`) was given that size as its base, which
                    // differs from the token script's printed P/T. Use it only then; any other card or token keeps the
                    // script's base.
                    haveBase = serverrules::basePtOf(library, card, power, toughness);
                    int createdPower = 0;
                    int createdToughness = 0;
                    if (haveBase && !card->getTokenScript().isEmpty() && card->getDestroyOnZoneChange() &&
                        rules::parsePT(card->getBasePT(), createdPower, createdToughness) &&
                        (createdPower != power || createdToughness != toughness)) {
                        power = createdPower;
                        toughness = createdToughness;
                    }
                }
                // Layer 7b (CR 613.7): base P/T setters (statics and until-end-of-turn Animate buffs) are ordered by
                // timestamp; ties or missing stamps stay manual when the result would differ.
                struct Layer7bSetter
                {
                    quint64 timestamp = 0;
                    bool setsPower = false;
                    int power = 0;
                    bool setsToughness = false;
                    int toughness = 0;
                };
                QList<Layer7bSetter> setters;
                bool setManual = false;
                bool manualCdaClash = false;
                // A per-affected amount (`AddPower$ AffectedX`, `SetPower$ AffectedX`) reads this card's own counters,
                // colours, mana value and mana symbols, and "Other" / "Self" from it, while "You" / "YouCtrl" /
                // "OppCtrl" still mean the static holder's controller (CR 109.5).
                QHash<const Server_Player *, rules::BoardView> affectedBoards;
                const auto affectedBoardFor = [&](const Source &source) -> const rules::BoardView & {
                    auto boardIt = affectedBoards.find(source.controller);
                    if (boardIt == affectedBoards.end()) {
                        rules::BoardView board =
                            serverrules::buildBoard(players, library, source.controller, card, typesMutable);
                        const rules::CardFacts own =
                            serverrules::factsOf(library, card, source.controller == player, true);
                        board.sourceCard = own;
                        if (own.countersKnown) {
                            board.sourceCounters = own.counters;
                        }
                        boardIt = affectedBoards.insert(source.controller, std::move(board));
                    }
                    return *boardIt;
                };
                for (const Source &source : sources) {
                    if (!source.hasSet) {
                        continue;
                    }
                    const rules::CardFacts facts = factsFor(source);
                    for (const Resolved &resolved : source.statics) {
                        if (resolved.ptStatic.kind != rules::PtStatic::Set) {
                            continue;
                        }
                        const rules::Match match = resolved.ptStatic.affected.matches(facts);
                        if (match == rules::Match::No) {
                            continue;
                        }
                        if (match != rules::Match::Yes || !resolved.known) {
                            setManual = true;
                            continue;
                        }
                        int setPower = resolved.power;
                        int setToughness = resolved.toughness;
                        if (usesAffectedCount(resolved.ptStatic)) {
                            const rules::BoardView &board = affectedBoardFor(source);
                            if (resolved.ptStatic.power.perAffected) {
                                const std::optional<int> value = resolved.ptStatic.power.evaluate(board);
                                if (!value) {
                                    setManual = true;
                                    continue;
                                }
                                setPower = *value;
                            }
                            if (resolved.ptStatic.toughness.perAffected) {
                                const std::optional<int> value = resolved.ptStatic.toughness.evaluate(board);
                                if (!value) {
                                    setManual = true;
                                    continue;
                                }
                                setToughness = *value;
                            }
                        }
                        setters.append({source.timestamp, resolved.ptStatic.setsPower, setPower,
                                        resolved.ptStatic.setsToughness, setToughness});
                    }
                }
                // A6: a live count (an Animate's `staticAbilities$` SetPower$ X) is read off the board, with this card
                // as its source, on every pass. A characteristic-defining one is layer 7a and applied under the setters
                // below.
                std::optional<int> ctrlPower;
                std::optional<int> ctrlToughness;
                bool liveCdaSet = false;
                std::optional<rules::BoardView> liveBoard;
                for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                    if (buff.setsPT && buff.targetPlayerId == player->getPlayerId() &&
                        buff.targetCardId == card->getId()) {
                        int buffPower = buff.setPower;
                        int buffToughness = buff.setToughness;
                        if (buff.livePower || buff.liveToughness) {
                            if (!liveBoard) {
                                liveBoard = serverrules::buildBoard(players, library, player, card, typesMutable);
                                const int liveChosen = card->getChosenPlayerId();
                                populateSourceBoard(*liveBoard, players, library, player, card, true,
                                                    liveChosen >= 0 ? std::optional<int>(liveChosen) : std::nullopt);
                            }
                            const std::optional<int> livePower = buff.livePower && buff.livePowerExpr
                                                                     ? buff.livePowerExpr->evaluate(*liveBoard)
                                                                     : std::nullopt;
                            const std::optional<int> liveToughness = buff.liveToughness && buff.liveToughnessExpr
                                                                         ? buff.liveToughnessExpr->evaluate(*liveBoard)
                                                                         : std::nullopt;
                            if ((buff.livePower && !livePower) || (buff.liveToughness && !liveToughness)) {
                                setManual = true; // a count the server can't work out leaves the card to the players
                                continue;
                            }
                            buffPower = livePower.value_or(buffPower);
                            buffToughness = liveToughness.value_or(buffToughness);
                        }
                        if (buff.liveCda) {
                            manualCdaClash = manualCdaClash || liveCdaSet;
                            liveCdaSet = true;
                            ctrlPower = buffPower;
                            ctrlToughness = buffToughness;
                            continue;
                        }
                        setters.append({buff.timestamp, buff.setsPower, buffPower, buff.setsToughness, buffToughness});
                    }
                }
                if (manualCdaClash || (liveCdaSet && hasCda)) {
                    setManual = true; // two characteristic-defining lines: which one wins is not decided here
                } else if (liveCdaSet && !faceDown) {
                    power = *ctrlPower;
                    toughness = *ctrlToughness;
                    haveBase = true;
                }
                auto resolveSetSide = [&](bool isPower, int &out) -> bool {
                    bool any = false;
                    bool allEqual = true;
                    bool missingStamp = false;
                    int firstVal = 0;
                    quint64 maxTs = 0;
                    std::optional<int> bestVal;
                    bool tiedAtMax = false;
                    for (const Layer7bSetter &s : setters) {
                        const bool sets = isPower ? s.setsPower : s.setsToughness;
                        if (!sets) {
                            continue;
                        }
                        const int val = isPower ? s.power : s.toughness;
                        if (!any) {
                            any = true;
                            firstVal = val;
                        } else if (val != firstVal) {
                            allEqual = false;
                        }
                        if (s.timestamp == 0) {
                            missingStamp = true;
                            continue;
                        }
                        if (s.timestamp > maxTs) {
                            maxTs = s.timestamp;
                            bestVal = val;
                            tiedAtMax = false;
                        } else if (s.timestamp == maxTs && bestVal && *bestVal != val) {
                            tiedAtMax = true;
                        }
                    }
                    if (!any) {
                        return false;
                    }
                    if (allEqual) {
                        out = firstVal;
                        return true;
                    }
                    if (missingStamp || tiedAtMax || !bestVal) {
                        setManual = true;
                        return false;
                    }
                    out = *bestVal;
                    return true;
                };
                const bool setPower = resolveSetSide(true, power);
                const bool setToughness = resolveSetSide(false, toughness);
                haveBase = haveBase || (setPower && setToughness);
                if (!haveBase) {
                    if (!setManual && face && face->pt.isEmpty() && !card->getPT().isEmpty()) {
                        // The animation ended: the permanent has no P/T of its own again.
                        updates.append({player, card, QString()});
                        continue;
                    }
                    if (uncertain) {
                        uncertain->insert(card);
                    }
                    continue;
                }
                const QString base = QStringLiteral("%1/%2").arg(power).arg(toughness);
                bool manual = setManual;
                for (const Source &source : sources) {
                    if (!source.hasNonSet) {
                        continue;
                    }
                    const rules::CardFacts facts = factsFor(source);
                    for (const Resolved &resolved : source.statics) {
                        if (resolved.ptStatic.kind == rules::PtStatic::Set) {
                            continue; // applied above
                        }
                        const rules::Match match = resolved.ptStatic.affected.matches(facts);
                        if (match == rules::Match::No) {
                            continue;
                        }
                        if (resolved.ptStatic.kind == rules::PtStatic::Additive && resolved.known &&
                            match == rules::Match::Yes) {
                            int addPower = resolved.power;
                            int addToughness = resolved.toughness;
                            if (usesAffectedCount(resolved.ptStatic)) {
                                if (faceDown) {
                                    manual = true; // a face-down card's counters/colours/mana cost can't be counted
                                    continue;
                                }
                                const rules::BoardView &board = affectedBoardFor(source);
                                const std::optional<int> perPower = resolved.ptStatic.power.perAffected
                                                                        ? resolved.ptStatic.power.evaluate(board)
                                                                        : std::optional<int>(addPower);
                                const std::optional<int> perToughness =
                                    resolved.ptStatic.toughness.perAffected
                                        ? resolved.ptStatic.toughness.evaluate(board)
                                        : std::optional<int>(addToughness);
                                if (!perPower || !perToughness) {
                                    manual = true; // this card's own count can't be known
                                    continue;
                                }
                                addPower = *perPower;
                                addToughness = *perToughness;
                            }
                            power += addPower;
                            toughness += addToughness;
                        } else {
                            manual = true; // a static the server can't evaluate, or can't tell applies
                        }
                    }
                }
                // A live `AddPower$ X` / `AddToughness$ X` of an Animate's `staticAbilities$` (layer 7c): read off
                // the board with this card as its source on every pass.
                for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                    if ((!buff.liveAddPowerExpr && !buff.liveAddToughnessExpr) ||
                        buff.targetPlayerId != player->getPlayerId() || buff.targetCardId != card->getId()) {
                        continue;
                    }
                    // The bonus is a granted static ability (CR 613.1f): a later ability-removing effect takes it away.
                    const GrantedSurvival survival = grantedSurvives(loss, buff.timestamp);
                    if (survival == GrantedSurvival::Lost) {
                        continue;
                    }
                    if (survival == GrantedSurvival::Unknown) {
                        manual = true;
                        continue;
                    }
                    if (!liveBoard) {
                        liveBoard = serverrules::buildBoard(players, library, player, card, typesMutable);
                        const int liveChosen = card->getChosenPlayerId();
                        populateSourceBoard(*liveBoard, players, library, player, card, true,
                                            liveChosen >= 0 ? std::optional<int>(liveChosen) : std::nullopt);
                    }
                    const std::optional<int> addP =
                        buff.liveAddPowerExpr ? buff.liveAddPowerExpr->evaluate(*liveBoard) : std::optional<int>(0);
                    const std::optional<int> addT = buff.liveAddToughnessExpr
                                                        ? buff.liveAddToughnessExpr->evaluate(*liveBoard)
                                                        : std::optional<int>(0);
                    if (!addP || !addT) {
                        manual = true; // a count the server can't work out leaves the card to the players
                        continue;
                    }
                    power += *addP;
                    toughness += *addT;
                }
                if (manual) {
                    if (uncertain) {
                        uncertain->insert(card);
                    }
                    if (card->hasManualPtDelta()) {
                        continue; // #1212: the player's number stands while the server can't work the card out
                    }
                    if (hasCda) {
                        // Don't leave a stale number on a card the server can no longer work out.
                        const QString printed = printedPtToRestore(card, *face);
                        if (!printed.isEmpty()) {
                            updates.append({player, card, printed});
                        }
                        continue;
                    }
                    // Never computed: show the base rather than a blank. Otherwise keep the last number.
                    if (card->getPT().isEmpty()) {
                        updates.append({player, card, base});
                    }
                    continue;
                }
                // Layer 7c: +1/+1 and -1/-1 counters.
                // Only counters registered by name count; an old client's plain ids 100/101 never did.
                int counterDelta = 0;
                for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
                    const QString type = card->getCounterType(it.key());
                    if (type == QLatin1String("+1/+1")) {
                        counterDelta += it.value();
                    } else if (type == QLatin1String("-1/-1")) {
                        counterDelta -= it.value();
                    }
                }
                power += counterDelta;
                toughness += counterDelta;
                // Layer 7c: until-end-of-turn buffs from Pump and PumpAll come after every static.
                int eotPower = 0;
                int eotToughness = 0;
                game->eotDeltaOf(player->getPlayerId(), card->getId(), eotPower, eotToughness);
                power += eotPower;
                toughness += eotToughness;
                // #1212: the player's own P/T edits, kept as a change on top of everything automated, so an anthem
                // that arrives or leaves later still counts.
                power += card->getManualPowerDelta();
                toughness += card->getManualToughnessDelta();
                // Layer 7d: switching power and toughness comes after every other change (PUMP-HIDDEN-KW); two switches
                // cancel.
                if (game->eotPtSwitchesOf(player->getPlayerId(), card->getId()) % 2 == 1) {
                    qSwap(power, toughness);
                }
                const QString value = QStringLiteral("%1/%2").arg(power).arg(toughness);
                if (value != card->getPT()) {
                    updates.append({player, card, value});
                }
            }
        }
    } // end read-only BoardEvalScope before applying updates

    if (!updates.isEmpty()) {
        for (const Update &update : updates) {
            update.controller->setCardAttrHelper(ges, update.controller->getPlayerId(), ZoneNames::TABLE,
                                                 update.card->getId(), AttrPT, update.value);
        }
        serverrules::invalidateActiveEvalCache(game);
    }
}
