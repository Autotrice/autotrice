// LIFE-GAIN-REPLACE: "you gain that much life plus N" / "you gain twice that much life" lines
// (rules::ReplacementSpec::LifeGainAmountLine) applied to one life gain. Header only; kept out of every CMake HEADERS
// list. The gaining player picks the order (CR 616.1) and wants the most life, so every order is tried with
// replacement_order.h and the largest total wins; each line applies once (CR 614.5).

#ifndef LIFE_REPLACE_H
#define LIFE_REPLACE_H

#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_counter.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "replacement_order.h"

#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/zone_names.h>

namespace effectsupport
{

/// Whether a replacement line's gate (@p condition) holds for @p controller now, judged from the board it sees.
/// Unconditional lines are Yes. Unknown when it can't be measured: the caller then leaves the change alone.
inline rules::Match lifeReplacementCondition(const rules::StaticCondition &condition,
                                             const rules::CardFace &face,
                                             const QList<Server_Player *> &players,
                                             const Server_Player *controller,
                                             const Server_Card *source,
                                             const rules::CardScriptLibrary &library)
{
    if (!condition.conditional) {
        return rules::Match::Yes;
    }
    Server_Game *game = controller ? controller->getGame() : nullptr;
    if (!game) {
        return rules::Match::Unknown;
    }
    rules::BoardView board = serverrules::buildBoard(players, library, controller, source,
                                                     serverrules::anyTypeChangingStatic(players, library));
    if (const Server_Counter *life = controller->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr)) {
        board.yourLife = life->getCount();
    }
    return condition.evaluate(condition.measure(board, face.svars));
}

/// The life @p gainer really gains when @p amount is gained: every face-up, phased-in battlefield permanent's
/// LifeGainAmountLine about its holder gaining life applies (CR 616.1). A negative result means a line replaced the
/// gain with a loss of that much life (Plague Drone, Tainted Remedy); the caller applies the loss's own replacements.
/// When a line the server can't apply (an unreadable GainLife replacement, or any such line held by an Effect) could
/// apply, or the order can't be settled, @p amount is returned unchanged and @p unknownReplacer names the card, so the
/// caller can say so. A "draw that many cards instead" line makes the result 0 and sets @p drawInstead to the cards.
inline int replacedLifeGain(const rules::CardScriptLibrary &library,
                            const QList<Server_Player *> &players,
                            int amount,
                            const Server_Player *gainer,
                            const Server_Card **unknownReplacer,
                            int causeController = -1,
                            int *drawInstead = nullptr)
{
    struct Line
    {
        int add = 0;
        int multiplier = 1;
        int rankClass = 0;
        QString kind;
        const Server_Card *holder = nullptr;
        bool lose = false; ///< "that player loses that much life instead": the gain becomes a loss
    };
    const auto couldNameGainer = [&](const rules::ScriptAbility &line, const Server_Player *holder) {
        const QString valid = line.param(QStringLiteral("ValidPlayer")).trimmed();
        if (valid == QLatin1String("You")) {
            return holder == gainer;
        }
        if (valid == QLatin1String("Opponent")) {
            return holder != gainer;
        }
        return true;
    };
    QList<Line> lines;
    const Server_Card *unknown = nullptr;
    bool prevented = false;
    const Server_Card *drawLine = nullptr; ///< a line that draws that many cards instead (Nefarious Lich)
    for (Server_Player *holder : players) {
        const Server_CardZone *table = holder->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
            if (permanent->getFaceDown() || permanent->getPhasedOut()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, permanent);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (!(spec.events & rules::ReplacementSpec::LifeGainEvent)) {
                    continue;
                }
                if (spec.kind == rules::ReplacementSpec::LifeGainAmountLine) {
                    const rules::ReplacementSpec::LifeGainAmount &gain = spec.lifeGain;
                    // A `You` line is about its holder's gain, an `Opponent` line about anyone else's, and a line
                    // with no player filter about every gain.
                    if ((gain.you && holder != gainer) || (gain.opponent && holder == gainer)) {
                        continue;
                    }
                    // `ValidSource$ SpellAbility`: a spell or ability causes its controller to gain life. With no
                    // cause named the server can't tell, which is said like any line it can't apply.
                    if (gain.spellAbilityCause) {
                        if (causeController < 0) {
                            unknown = unknown ? unknown : permanent;
                            continue;
                        }
                        if (!gainer || causeController != gainer->getPlayerId()) {
                            continue;
                        }
                    }
                    const rules::Match condition =
                        lifeReplacementCondition(gain.condition, *face, players, holder, permanent, library);
                    if (condition == rules::Match::Unknown) {
                        unknown = unknown ? unknown : permanent;
                    } else if (condition == rules::Match::Yes) {
                        if (gain.prevent) {
                            prevented = true;
                        } else if (gain.drawInstead) {
                            drawLine = drawLine ? drawLine : permanent;
                        } else {
                            lines.append({gain.add, gain.multiplier, 0,
                                          QStringLiteral("%1%2x%3+%4")
                                              .arg(gain.loseInstead ? QStringLiteral("lose:") : QString())
                                              .arg(gain.multiplier)
                                              .arg(gain.add),
                                          permanent, gain.loseInstead});
                        }
                    }
                } else if (spec.kind == rules::ReplacementSpec::Unsupported && couldNameGainer(r, holder)) {
                    unknown = unknown ? unknown : permanent;
                }
            }
        }
    }
    if (!players.isEmpty() && players.first()->getGame()) {
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(players.first()->getGame(), library)) {
            for (int lineIndex = 0; lineIndex < source.lines.size(); ++lineIndex) {
                const rules::ScriptAbility &r = source.lines[lineIndex];
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
                // "That player gains no life instead" over the players the Effect remembered (Flames of the Blood
                // Hand): it stops exactly their gain, and says nothing about anyone else's.
                if (lineIndex < source.needsRememberedPlayer.size() && source.needsRememberedPlayer[lineIndex] &&
                    spec.kind == rules::ReplacementSpec::LifeGainAmountLine && spec.lifeGain.prevent) {
                    if (gainer && source.rememberedPlayers.contains(gainer->getPlayerId())) {
                        prevented = true;
                    }
                    continue;
                }
                if ((spec.events & rules::ReplacementSpec::LifeGainEvent) &&
                    spec.kind != rules::ReplacementSpec::Inert && couldNameGainer(r, source.controller)) {
                    unknown = unknown ? unknown : source.card; // an Effect's line is never applied
                }
            }
        }
    }
    if (unknown) {
        if (unknownReplacer) {
            *unknownReplacer = unknown;
        }
        return amount;
    }
    if (prevented) {
        return 0; // "that player gains no life instead"
    }
    if (drawLine) {
        // CR 614.1a: the life is not gained and that many cards are drawn. Another line changing the amount would need
        // the player's order choice, and a caller that can't draw leaves the gain: both are said like an unread line.
        if (!lines.isEmpty() || !drawInstead) {
            if (unknownReplacer) {
                *unknownReplacer = drawLine;
            }
            return amount;
        }
        *drawInstead = amount;
        return 0;
    }
    if (lines.isEmpty()) {
        return amount;
    }
    static constexpr qint64 kCap = 1000000000;
    const auto applies = [](const int &, const Line &) { return Applicability::Yes; };
    const auto apply = [](const int &life, const Line &line) {
        const int next = int(std::min<qint64>(qint64(life) * line.multiplier + line.add, kCap));
        return line.lose ? -next : next;
    };
    const auto better = [](const int &a, const int &b) { return a >= b; };
    const auto stateKey = [](const int &life) { return QString::number(life); };
    const auto lineKind = [](const Line &line) { return line.kind; };
    const OrderResult<int> result = orderReplacements(amount, lines, applies, apply, better, stateKey, lineKind);
    if (result.kind != OrderResult<int>::Kind::Unique) {
        if (unknownReplacer) {
            *unknownReplacer = lines.first().holder;
        }
        return amount;
    }
    return result.state;
}

/// S5c: the life @p loser really loses when @p amount is lost (damage when @p isDamage): each face-up battlefield
/// permanent's or resolved Effect's `LifeReducedLine` about that player applies once (CR 614.5), limiting the loss so
/// the total does not drop below the highest floor (`Worship`, `Ali from Cairo`, `Elderscale Wurm`, `Angel of Grace`).
/// When a line the server can't apply could apply, @p amount is returned unchanged and @p unknownReplacer names the
/// card, so the caller can say so.
inline int replacedLifeLoss(const rules::CardScriptLibrary &library,
                            const QList<Server_Player *> &players,
                            int amount,
                            const Server_Player *loser,
                            bool isDamage,
                            const Server_Card **unknownReplacer)
{
    if (amount <= 0 || !loser) {
        return amount;
    }
    int floor = 0;
    int doublers = 0;
    bool any = false;
    bool prevented = false;
    const Server_Card *unknown = nullptr;
    // Each line applies once and all of them limit the same loss, so the highest floor is the result (the order the
    // player picks cannot change it). A doubling line multiplies the loss; the affected player picks the order of the
    // replacements (CR 616.1), and the one that keeps the most life is every doubling before the floor.
    const auto consider = [&](const rules::CardFace &face, const rules::ScriptAbility &r, const Server_Player *holder,
                              const Server_Card *card) {
        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(face, r);
        if (!(spec.events & rules::ReplacementSpec::LifeLossEvent) || spec.isInert()) {
            return;
        }
        if (spec.kind == rules::ReplacementSpec::LifeReducedLine && spec.lifeReduced.preventAll) {
            const Server_Game *game = loser->getGame();
            if (holder != loser || (spec.lifeReduced.damageOnly && !isDamage) ||
                (spec.lifeReduced.monarchOnly &&
                 (!game || game->getDesignationHolder(Command_SetDesignation::MONARCH) != holder->getPlayerId()))) {
                return;
            }
            // #1976: a gated line (IsPresent$, CheckSVar$ ...) applies only while its gate holds.
            const rules::Match condition =
                lifeReplacementCondition(spec.lifeReduced.condition, face, players, holder, card, library);
            if (condition == rules::Match::Unknown) {
                unknown = unknown ? unknown : card;
                return;
            }
            if (condition != rules::Match::Yes) {
                return;
            }
            prevented = true;
            return;
        }
        if (spec.kind == rules::ReplacementSpec::LifeReducedLine && spec.lifeReduced.doubles) {
            // "If an opponent would lose life during your turn": the holder is not the loser and it is their turn.
            const Server_Game *game = loser->getGame();
            if (holder == loser ||
                (spec.lifeReduced.yourTurn && (!game || game->getActivePlayer() != holder->getPlayerId()))) {
                return;
            }
            const rules::Match condition =
                lifeReplacementCondition(spec.lifeReduced.condition, face, players, holder, card, library);
            if (condition == rules::Match::Unknown) {
                unknown = unknown ? unknown : card;
                return;
            }
            if (condition != rules::Match::Yes) {
                return;
            }
            ++doublers;
            return;
        }
        if (spec.kind == rules::ReplacementSpec::LifeReducedLine) {
            if (holder != loser || (spec.lifeReduced.damageOnly && !isDamage) ||
                loser->getLifeTotal() < spec.lifeReduced.minLife) {
                return;
            }
            // IsPresent$ and the like: judged from the line holder's side of the board.
            const rules::Match condition =
                lifeReplacementCondition(spec.lifeReduced.condition, face, players, holder, card, library);
            if (condition == rules::Match::Unknown) {
                unknown = unknown ? unknown : card;
                return;
            }
            if (condition != rules::Match::Yes) {
                return;
            }
            any = true;
            floor = qMax(floor, spec.lifeReduced.floor);
            return;
        }
        unknown = unknown ? unknown : card;
    };
    for (Server_Player *holder : players) {
        const Server_CardZone *table = holder->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
            if (permanent->getFaceDown() || permanent->getPhasedOut()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, permanent);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                consider(*face, r, holder, permanent);
            }
        }
    }
    if (!players.isEmpty() && players.first()->getGame()) {
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(players.first()->getGame(), library)) {
            for (const rules::ScriptAbility &r : source.lines) {
                consider(*source.face, r, source.controller, source.card);
            }
        }
    }
    if (unknown) {
        if (unknownReplacer) {
            *unknownReplacer = unknown;
        }
        return amount;
    }
    if (prevented) {
        return 0; // "damage doesn't cause you to lose life"
    }
    qint64 total = amount;
    for (int i = 0; i < doublers; ++i) {
        total = qMin<qint64>(total * 2, 1000000000);
    }
    if (!any) {
        return int(total);
    }
    return int(qMin<qint64>(total, qMax(0, loser->getLifeTotal() - floor)));
}

} // namespace effectsupport

#endif
