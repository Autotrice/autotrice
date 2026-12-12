#include "server_pt_statics.h"

#include "server_card.h"
#include "server_cardzone.h"
#include "server_control_statics.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_game.h"
#include "server_granted_abilities.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <QList>
#include <QPair>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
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

} // namespace

void recomputePtStatics(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        GameEventStorage &ges,
                        QSet<const Server_Card *> *uncertain)
{
    if (uncertain) {
        uncertain->clear();
    }
    syncControlStatics(game, library, ges); // layer 2 (control) before layer 7 (P/T)
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    const bool typesMutable = serverrules::anyTypeChangingStatic(players, library);

    // The statics of every face-up permanent, then those of each Effect that lasts until end of turn (FX-S1).
    struct Holder
    {
        Server_Player *player;
        const Server_Card *card;
        const rules::CardFace *face;
        QList<rules::ScriptAbility> statics;
        const serverrules::EffectStaticSource *effect = nullptr; ///< FX-S4: what `IsRemembered` reads
        bool uncertain = false; ///< GRANT-STATIC: the grantor's gate or selector can't be decided
    };
    QList<Holder> holders;
    for (Server_Player *player : players) {
        const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        if (!table) {
            continue;
        }
        for (const Server_Card *card : table->getCards()) {
            const rules::CardFace *face =
                (card->getFaceDown() || !serverrules::exists(card)) ? nullptr : serverrules::faceOf(library, card);
            if (face) {
                holders.append({player, card, face, liveStaticsOf(card, *face)});
            }
        }
    }
    // GRANT-STATIC: a static another permanent grants is the receiver's own (its "Self" and "You" are the receiver's);
    // the grantor's face holds the SVars the line names.
    if (const StaticGrants grants(game, library); !grants.empty()) {
        for (Server_Player *player : players) {
            const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
            if (!table) {
                continue;
            }
            for (const Server_Card *card : table->getCards()) {
                for (const GrantedStatic &entry : grants.of(card)) {
                    holders.append({player, card, entry.face, {entry.ability}, nullptr, entry.uncertain});
                }
            }
        }
    }
    const QList<serverrules::EffectStaticSource> effectSources = serverrules::effectStaticSources(game, library);
    for (const serverrules::EffectStaticSource &effect : effectSources) {
        holders.append({effect.controller, effect.card, effect.face, {effect.ability}, &effect});
    }

    QList<Source> sources;
    {
        for (const Holder &holder : holders) {
            Server_Player *player = holder.player;
            const Server_Card *card = holder.card;
            const rules::CardFace *face = holder.face;
            Source source{card, player, {}, holder.effect};
            std::optional<rules::BoardView> board;
            for (const rules::ScriptAbility &ability : holder.statics) {
                Resolved resolved{rules::PtStatic::parse(ability, face->svars)};
                resolved.known = !holder.uncertain;
                if (resolved.ptStatic.kind == rules::PtStatic::None ||
                    resolved.ptStatic.kind == rules::PtStatic::Cda) { // those define their own card, below
                    continue;
                }
                // SET-PT-STATION: a static that sets base P/T (Set) is gated and counted like one that adds.
                const bool onOthers = resolved.ptStatic.kind == rules::PtStatic::Additive ||
                                      resolved.ptStatic.kind == rules::PtStatic::Set;
                const bool gated = onOthers && resolved.ptStatic.condition.conditional;
                if (gated || (onOthers && usesSourceCount(resolved.ptStatic))) {
                    if (!board) {
                        board = serverrules::buildBoard(players, library, player, card, typesMutable);
                        // SET-PT-STATION: `Count$YourLifeTotal` (Aettir and Priwen) reads the source controller's life.
                        if (const Server_Counter *life =
                                player->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
                            board->yourLife = life->getCount();
                        }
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
                if (onOthers && usesSourceCount(resolved.ptStatic)) {
                    // A per-affected-card amount is worked out below, with each affected card as its own source.
                    const auto power = resolved.ptStatic.power.perAffected ? std::optional<int>(0)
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
                source.statics.append(resolved);
            }
            if (!source.statics.isEmpty()) {
                sources.append(source);
            }
        }
    }

    // Work everything out before sending anything, so the events can't change what is being read.
    QList<Update> updates;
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
            const rules::CardFace *face = faceDown ? nullptr : serverrules::faceOf(library, card);
            bool hasCda = false;
            if (face) {
                // Layer 7a: a characteristic-defining static sets the card's own base P/T.
                QList<rules::PtStatic> cdas;
                bool manualCda = false;
                for (const rules::ScriptAbility &ability : face->statics) {
                    const rules::PtStatic ptStatic = rules::PtStatic::parse(ability, face->svars);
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
                            if (const Server_Counter *life =
                                    player->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
                                board->yourLife = life->getCount();
                            }
                        }
                        const rules::BoardView empty;
                        const rules::BoardView &view = board ? *board : empty;
                        if (cda.condition.conditional) {
                            const rules::Match gate = cda.condition.evaluate(cda.condition.measure(view, face->svars));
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
                        // Don't leave a stale number on a card the server can no longer work out.
                        const QString printed = printedPtToRestore(card, *face);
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
                                         source.card->getParentCard() == card, source.card);
                if (source.effect) {
                    serverrules::markRemembered(facts, *source.effect, card);
                }
                facts.typesMutable = typesMutable;
                return facts;
            };
            // The base before layer 7b: characteristic-defining, the face-down 2/2 (KW-MORPH, CR 708.2a) or printed.
            bool haveBase = hasCda;
            if (faceDown) {
                power = 2;
                toughness = 2;
                haveBase = true;
            } else if (!hasCda) {
                haveBase = serverrules::basePtOf(library, card, power, toughness);
            }
            // Layer 7b (SET-PT-STATION): a static that sets base P/T (Equipment, level up, Station). Two that set the
            // same side to different numbers depend on timestamps the server doesn't keep, so the card stays manual.
            std::optional<int> staticPower;
            std::optional<int> staticToughness;
            bool setManual = false;
            for (const Source &source : sources) {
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
                    if (resolved.ptStatic.setsPower) {
                        setManual = setManual || (staticPower && *staticPower != resolved.power);
                        staticPower = resolved.power;
                    }
                    if (resolved.ptStatic.setsToughness) {
                        setManual = setManual || (staticToughness && *staticToughness != resolved.toughness);
                        staticToughness = resolved.toughness;
                    }
                }
            }
            power = staticPower.value_or(power);
            toughness = staticToughness.value_or(toughness);
            haveBase = haveBase || (staticPower && staticToughness);
            // Layer 7b: an Animate until end of turn sets the base power and toughness, over a printed,
            // characteristic-defining or static-set one and for a permanent that has none (ANIM-S1b). It is taken as
            // the later timestamp: it was made after the static's source entered.
            bool animatedBoth = false;
            game->eotSetPtOf(player->getPlayerId(), card->getId(), power, toughness, &animatedBoth);
            if (!animatedBoth && !haveBase) {
                if (face && face->pt.isEmpty() && !card->getPT().isEmpty()) {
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
            // A per-affected-card amount reads this card's own counters, colours and mana symbols, and "Other" / "Self"
            // from it, while "You" / "YouCtrl" / "OppCtrl" still mean the static holder's controller (CR 109.5).
            QHash<const Server_Player *, rules::BoardView> affectedBoards;
            for (const Source &source : sources) {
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
                            const std::optional<int> perPower = resolved.ptStatic.power.perAffected
                                                                    ? resolved.ptStatic.power.evaluate(*boardIt)
                                                                    : std::optional<int>(addPower);
                            const std::optional<int> perToughness =
                                resolved.ptStatic.toughness.perAffected
                                    ? resolved.ptStatic.toughness.evaluate(*boardIt)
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
            if (manual) {
                if (uncertain) {
                    uncertain->insert(card);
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

    for (const Update &update : updates) {
        update.controller->setCardAttrHelper(ges, update.controller->getPlayerId(), ZoneNames::TABLE,
                                             update.card->getId(), AttrPT, update.value);
    }
}
