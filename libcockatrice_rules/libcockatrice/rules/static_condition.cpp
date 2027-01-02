// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "static_condition.h"

#include "board_overlay.h"
#include "gap_report.h"
#include "script_support.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

namespace
{

bool applyCompareOperator(const QString &op, ConditionCompare &out)
{
    if (op == QLatin1String("GE")) {
        out.op = ConditionCompare::GE;
    } else if (op == QLatin1String("GT")) {
        out.op = ConditionCompare::GT;
    } else if (op == QLatin1String("LE")) {
        out.op = ConditionCompare::LE;
    } else if (op == QLatin1String("LT")) {
        out.op = ConditionCompare::LT;
    } else if (op == QLatin1String("EQ")) {
        out.op = ConditionCompare::EQ;
    } else if (op == QLatin1String("NE")) {
        out.op = ConditionCompare::NE;
    } else {
        return false;
    }
    return true;
}

bool parseCompare(const QString &text, ConditionCompare &out)
{
    const QString t = text.trimmed();
    if (t.size() < 3) {
        return false;
    }
    const QString op = t.left(2);
    if (t.size() == 3 && t.at(0) == QLatin1Char('M') && t.at(1).isDigit() && t.at(2).isDigit()) {
        // `M21`: left mod 2 == 1 (odd); `M20`: even.
        const int modulus = t.at(1).digitValue();
        const int remainder = t.at(2).digitValue();
        if (modulus < 2 || remainder >= modulus) {
            return false;
        }
        out.op = ConditionCompare::Mod;
        out.modulus = modulus;
        out.value = remainder;
        out.operandSVar.clear();
        return true;
    }
    if (!applyCompareOperator(op, out)) {
        return false;
    }
    const QString rest = t.mid(2);
    bool ok = false;
    const int n = rest.toInt(&ok);
    if (ok) {
        out.value = n;
        out.operandSVar.clear();
        return true;
    }
    // The operand may be an SVar name (`GTY`) or an inline expression Forge evaluates when the condition is
    // checked (`GECount$OppGreatestLifeTotal`, `GE Count$Valid Creature.YouCtrl`). What it means is judged with the
    // face's SVars: unmeasurable() reports the ones the evaluator cannot read.
    if (rest.isEmpty() || (!rest.at(0).isLetter() && !isKeywordSVar(rest))) {
        return false;
    }
    out.operandSVar = rest;
    return true;
}

/// Whether a comma-separated `PresentZone$` list names @p zone.
bool zoneListContains(const QString &zones, const QString &zone)
{
    for (const QString &raw : zones.split(QLatin1Char(','))) {
        if (raw.trimmed() == zone) {
            return true;
        }
    }
    return false;
}

// Parameters that gate a static in ways this type doesn't express.
bool isOtherConditionKey(const QString &key)
{
    static const QStringList keys = {"IsPresent3",       "PresentCompare3",    "PresentZone3",
                                     "ConditionDefined", "ConditionPresent",   "ConditionCompare",
                                     "ConditionZone",    "ConditionCheckSVar", "ConditionSVarCompare"};
    return keys.contains(key);
}

bool holds(const ConditionCompare &cmp,
           const std::optional<int> &left,
           const std::optional<int> &operand,
           Match &result)
{
    if (!left) {
        result = Match::Unknown;
        return false;
    }
    int right = cmp.value;
    if (!cmp.operandSVar.isEmpty()) {
        if (!operand) {
            result = Match::Unknown;
            return false;
        }
        right = *operand;
    }
    result = cmp.test(*left, right) ? Match::Yes : Match::No;
    return true;
}

/// @p name followed through plain SVar names to the expression a condition reads, without a `Count$` prefix.
QString conditionCountForm(const QString &name, const QMap<QString, QString> &svars)
{
    QString text = name.trimmed();
    for (int depth = 0; depth < 8 && !text.contains(QLatin1Char('$')) && svars.contains(text); ++depth) {
        text = svars.value(text).trimmed();
    }
    return text.startsWith(QLatin1String("Count$")) ? text.mid(6) : text;
}

/// `PlayerCountPlayers$LowestValidHand Card.YouOwn` / `...HighestValidHand...`: the smallest / biggest hand.
/// Every card in a hand is owned by the player holding it, so counting owned hand cards is the hand size.
/// Another hand selector would need the cards of every hand, which the board does not list.
bool isHandExtremeForm(const QString &form)
{
    return form == QLatin1String("PlayerCountPlayers$LowestValidHand Card.YouOwn") ||
           form == QLatin1String("PlayerCountPlayers$HighestValidHand Card.YouOwn");
}

/// The counts a few Forge conditions read that have no CountExpr node yet (that lives in another file):
/// the greatest opponent life total, max speed, the fewest permanents one opponent controls and the hand
/// extreme of a `CantAttack,CantBlock` gate.
bool localConditionCount(const QString &form)
{
    return form == QLatin1String("OppGreatestLifeTotal") || form.startsWith(QLatin1String("MaxSpeed.")) ||
           form == QLatin1String("PlayerCountPropertyYou$HasPropertyMaxSpeed") ||
           form.startsWith(QLatin1String("PlayerCountOpponents$LowestValid ")) || isHandExtremeForm(form);
}

std::optional<int> evalSVar(const QString &name, const BoardView &board, const QMap<QString, QString> &svars)
{
    // The counts above are read here, where a condition is evaluated. Everything else is the shared
    // evaluator's, including ordinary SVar names.
    const QString form = conditionCountForm(name, svars);
    if (form == QLatin1String("OppGreatestLifeTotal")) {
        if (board.playerStats.isEmpty()) {
            return std::nullopt;
        }
        std::optional<int> best;
        for (const PlayerStats &player : board.playerStats) {
            if (player.you) {
                continue;
            }
            if (!player.life) {
                return std::nullopt; // one unknown life total makes the comparison unknown
            }
            best = best ? qMax(*best, *player.life) : *player.life;
        }
        return best.value_or(0);
    }
    if (form == QLatin1String("PlayerCountPropertyYou$HasPropertyMaxSpeed")) {
        // 1 when you are at max speed, else 0 (Hazoret, Godseeker's `unless you have max speed` gate).
        if (!board.yourSpeed) {
            return std::nullopt;
        }
        return *board.yourSpeed >= 4 ? 1 : 0; // 4 duplicates Server_Player::MAX_SPEED, as below
    }
    if (form.startsWith(QLatin1String("MaxSpeed."))) {
        // `Count$MaxSpeed.<at max speed>.<below it>` (CR 702.178): speed 4 is max.
        const QStringList amounts = form.mid(9).split(QLatin1Char('.'));
        bool okFast = false;
        bool okSlow = false;
        const int fast = amounts.value(0).toInt(&okFast);
        const int slow = amounts.value(1).toInt(&okSlow);
        if (!okFast || !okSlow || !board.yourSpeed) {
            return std::nullopt;
        }
        // 4 duplicates Server_Player::MAX_SPEED (the rules library cannot see it); keep the two in step.
        return *board.yourSpeed >= 4 ? fast : slow;
    }
    static const QString lowest = QStringLiteral("PlayerCountOpponents$LowestValid ");
    if (isHandExtremeForm(form)) {
        // The smallest / biggest hand: the board lists every player's hand size (never its cards).
        if (board.playerStats.isEmpty()) {
            return std::nullopt;
        }
        const bool lowestHand = form.startsWith(QLatin1String("PlayerCountPlayers$Lowest"));
        std::optional<int> best;
        for (const PlayerStats &player : board.playerStats) {
            best = best ? (lowestHand ? qMin(*best, player.hand) : qMax(*best, player.hand)) : player.hand;
        }
        return best;
    }
    if (form.startsWith(lowest)) {
        // The fewest matching permanents any one opponent controls, "you" being that opponent.
        const ValidSelector selector = ValidSelector::parse(form.mid(lowest.size()).trimmed());
        if (!selector.isSupported() || board.allOpponentIds.isEmpty() ||
            board.battlefieldControllers.size() != board.battlefield.size()) {
            return std::nullopt;
        }
        std::optional<int> best;
        for (int opponent : board.allOpponentIds) {
            int count = 0;
            for (int i = 0; i < board.battlefield.size(); ++i) {
                CardFacts card = board.battlefield[i];
                card.youControl = board.battlefieldControllers[i] == opponent;
                const Match m = selector.matches(card);
                if (m == Match::Unknown) {
                    return std::nullopt;
                }
                count += m == Match::Yes ? 1 : 0;
            }
            best = best ? qMin(*best, count) : count;
        }
        return best;
    }
    return CountExpr::parseAmount(name, svars).evaluate(board);
}

/// Whether exactly one player has the highest @p value (life, or cards in hand): "a player has more than each other
/// player". Unset when a life total is unknown or no player is listed.
std::optional<bool> uniqueHighest(const QList<PlayerStats> &players, bool life)
{
    if (players.isEmpty()) {
        return std::nullopt;
    }
    std::optional<int> best;
    int count = 0;
    for (const PlayerStats &player : players) {
        if (life && !player.life) {
            return std::nullopt; // one unknown life total makes the comparison unknown
        }
        const int value = life ? *player.life : player.hand;
        if (!best || value > *best) {
            best = value;
            count = 1;
        } else if (value == *best) {
            ++count;
        }
    }
    return count == 1;
}

/// The game phases a `Phases$` word covers, as indices into libcockatrice_game's `Phases::phases` list
/// (0 Untap, 1 Upkeep, 2 Draw, 3 First Main, 4 Beginning of Combat, 5 Declare Attackers, 6 Declare Blockers,
/// 7 Combat Damage, 8 End of Combat, 9 Second Main, 10 End/Cleanup). Empty for a word the gate can't read.
QList<int> phaseIndices(const QString &word)
{
    static const QMap<QString, QList<int>> words = {
        {QStringLiteral("Untap"), {0}},
        {QStringLiteral("Upkeep"), {1}},
        {QStringLiteral("Draw"), {2}},
        {QStringLiteral("Main1"), {3}},
        {QStringLiteral("Begin Combat"), {4}},
        {QStringLiteral("BeginCombat"), {4}},
        {QStringLiteral("Declare Attackers"), {5}},
        {QStringLiteral("Declare Blockers"), {6}},
        {QStringLiteral("Combat Damage"), {7}},
        {QStringLiteral("End of Combat"), {8}},
        {QStringLiteral("EndCombat"), {8}},
        {QStringLiteral("Main2"), {9}},
        {QStringLiteral("End of Turn"), {10}},
        {QStringLiteral("Cleanup"), {10}},
    };
    return words.value(word);
}

/// The phase indices a `Phases$` entry covers: a word, or an `A->B` range like `ConditionPhases$` writes.
QList<int> phaseSpan(const QString &text)
{
    const QStringList ends = text.split(QLatin1String("->"));
    if (ends.size() == 1) {
        return phaseIndices(ends[0].trimmed());
    }
    if (ends.size() != 2) {
        return {};
    }
    const QList<int> from = phaseIndices(ends[0].trimmed());
    const QList<int> to = phaseIndices(ends[1].trimmed());
    if (from.isEmpty() || to.isEmpty()) {
        return {};
    }
    QList<int> span;
    for (int phase = from.first(); phase <= to.first(); ++phase) {
        span.append(phase);
    }
    return span;
}

/// The named Forge conditions, from the controller's side of the board. Unset when a needed fact is unknown.
std::optional<bool> measureNamed(const QString &name, const BoardView &board)
{
    if (const int kicks = StaticCondition::kickedCount(name); kicks > 0) {
        // A cast flag: the count the spell recorded. A manual cast leaves it unknown, never unkicked.
        return board.timesKicked ? std::optional<bool>(*board.timesKicked >= kicks) : std::nullopt;
    }
    if (name == QLatin1String("Revolt")) {
        // A permanent you controlled left the battlefield this turn: the same count as `Count$Revolt.A.B`.
        const CountExpr expr = CountExpr::parseAmount(QStringLiteral("Count$Revolt.1.0"), {});
        const std::optional<int> left = expr.evaluate(board);
        return left ? std::optional<bool>(*left != 0) : std::nullopt;
    }
    if (name == QLatin1String("Bargain")) {
        // A cast flag, whether the bargain additional cost was paid; the server records the answer.
        return board.bargained;
    }
    if (name == QLatin1String("Foretold")) {
        // A cast flag, whether the spell was cast from exile after being foretold (CR 702.143); the
        // server keeps the foretell epoch on the spell while it is cast.
        return board.foretold;
    }
    if (name == QLatin1String("Evolve")) {
        // CR 702.100b: the entering creature has greater power or greater toughness than the source.
        if (!board.triggeredCard || !board.sourcePower || !board.sourceToughness || !board.triggeredCard->powerKnown) {
            return std::nullopt;
        }
        return board.triggeredCard->power > *board.sourcePower ||
               board.triggeredCard->toughness > *board.sourceToughness;
    }
    if (name == QLatin1String("PlayerTurn") || name == QLatin1String("NotPlayerTurn")) {
        if (!board.yourTurn) {
            return std::nullopt;
        }
        return name == QLatin1String("PlayerTurn") ? *board.yourTurn : !*board.yourTurn;
    }
    if (name == QLatin1String("Threshold")) {
        return board.yourGraveyard.size() >= 7;
    }
    if (name == QLatin1String("Hellbent")) {
        return board.yourHandSize == 0;
    }
    if (name == QLatin1String("Metalcraft")) {
        const ValidSelector artifacts = ValidSelector::parse(QStringLiteral("Artifact.YouCtrl"));
        int total = 0;
        bool known = true;
        for (const CardFacts &card : board.battlefield) {
            const Match m = artifacts.matches(card);
            known = known && m != Match::Unknown;
            total += m == Match::Yes ? 1 : 0;
        }
        if (total >= 3) {
            return true; // enough already, whatever the unknown ones are
        }
        return known ? std::optional<bool>(false) : std::nullopt;
    }
    if (name == QLatin1String("Ferocious")) {
        // You control a creature with power 4 or greater.
        const ValidSelector big = ValidSelector::parse(QStringLiteral("Creature.YouCtrl+powerGE4"));
        bool known = true;
        for (const CardFacts &card : board.battlefield) {
            const Match m = big.matches(card);
            if (m == Match::Yes) {
                return true;
            }
            known = known && m != Match::Unknown;
        }
        return known ? std::optional<bool>(false) : std::nullopt;
    }
    if (name == QLatin1String("Delirium")) {
        static const QStringList cardTypes = {"Artifact", "Battle", "Creature",     "Enchantment", "Instant",
                                              "Kindred",  "Land",   "Planeswalker", "Sorcery",     "Tribal"};
        QSet<QString> seen;
        for (const CardFacts &card : board.yourGraveyard) {
            if (!card.typesKnown) {
                return std::nullopt; // an unknown card might be a new type
            }
            for (const QString &type : card.types) {
                if (cardTypes.contains(type)) {
                    seen.insert(type);
                }
            }
        }
        return seen.size() >= 4;
    }
    if (name == QLatin1String("Monarch")) {
        return board.youAreMonarch;
    }
    if (name == QLatin1String("MaxSpeed")) {
        if (!board.yourSpeed) {
            return std::nullopt;
        }
        // 4 duplicates Server_Player::MAX_SPEED (the rules library cannot see it); keep the two in step.
        return *board.yourSpeed >= 4;
    }
    if (name == QLatin1String("Blessing")) {
        return board.youHaveCitysBlessing;
    }
    if (name == QLatin1String("MostLife")) {
        return uniqueHighest(board.playerStats, true);
    }
    if (name == QLatin1String("MostCardsInHand")) {
        return uniqueHighest(board.playerStats, false);
    }
    if (name == QLatin1String("ExtraTurn")) {
        // CR 500.7: the turn was added by an effect, not taken in the normal order; the server keeps the flag.
        return board.isExtraTurn;
    }
    if (name == QLatin1String("Night")) {
        // CR 731: day and night are a game-wide state; a caller that did not fill it answers Unknown, never "day".
        return board.isNight;
    }
    if (name == QLatin1String("FatefulHour")) { // 5 or less life
        std::optional<int> life = board.yourLife;
        for (const PlayerStats &stats : board.playerStats) {
            if (!life && stats.you) {
                life = stats.life;
            }
        }
        return life ? std::optional<bool>(*life <= 5) : std::nullopt;
    }
    // Storied: three or more artifacts, legendaries and/or Sagas you control give you an enduring story for the
    // rest of the game. The board proves it holds at count >= 3; a smaller board answers from the game's latch
    // (set the first time the count reached 3), which is false only where the game tracked it and it never was
    // set. Where the game tracks no latch (a restored game) a smaller board stays Unknown.
    if (name == QLatin1String("EnduringStory")) {
        int count = 0;
        for (const CardFacts &card : board.battlefield) {
            if (!card.youControl || !card.typesKnown) {
                continue;
            }
            if (card.types.contains(QLatin1String("Artifact")) || card.types.contains(QLatin1String("Legendary")) ||
                card.types.contains(QLatin1String("Saga"))) {
                ++count;
            }
        }
        return count >= 3 ? std::optional<bool>(true) : board.enduringStoryLatched;
    }
    return std::nullopt;
}

/// True when every comma-separated alternative of @p selector carries a `YouOwn` / `YouCtrl` qualifier (a `.` or `+`
/// separated token), so the selector can only ever match the caster's own cards.
bool selectorEveryAlternativeScopedToYou(const QString &selector)
{
    const QStringList alternatives = selector.split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (alternatives.isEmpty()) {
        return false;
    }
    for (const QString &alternative : alternatives) {
        bool scoped = false;
        static const QRegularExpression selectorSep(QStringLiteral("[.+]"));
        for (const QString &token : alternative.split(selectorSep, Qt::SkipEmptyParts)) {
            const QString t = token.trimmed();
            if (t == QLatin1String("YouOwn") || t == QLatin1String("YouCtrl")) {
                scoped = true;
                break;
            }
        }
        if (!scoped) {
            return false;
        }
    }
    return true;
}

/// `PresentPlayer$` (whose zone is counted) and `PresentDefined$ Self` (only the source is looked at). A hand is only
/// known by its size, so there the selector must be one every card in the counted hands meets.
void parsePresenceScope(const ScriptAbility &ability, StaticCondition &result, bool triggerGate)
{
    if (ability.has(QStringLiteral("PresentPlayer"))) {
        const QString who = ability.param(QStringLiteral("PresentPlayer")).trimmed();
        if (who == QLatin1String("You") || who == QLatin1String("Opponent")) {
            result.presentPlayer = who;
        } else {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:PresentPlayer")));
        }
    }
    if (ability.has(QStringLiteral("PresentDefined"))) {
        const QString defined = ability.param(QStringLiteral("PresentDefined")).trimmed();
        if (defined == QLatin1String("Self") && !zoneListContains(result.presentZone, QStringLiteral("Hand"))) {
            result.presentSelfOnly = true;
            result.presentDefined = QStringLiteral("Self");
        } else if (defined == QLatin1String("Remembered") && triggerGate) {
            // The cards the source remembers: only a trigger gate's board carries them (gateConditionHolds); the
            // statics' boards don't, so a static keeps the reason.
            result.presentDefined = QStringLiteral("Remembered");
        } else {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:PresentDefined")));
        }
    }
    for (const QString &zone : {QStringLiteral("Hand"), QStringLiteral("Library")}) {
        // Both zones are hidden: only the player's own is read, and a size alone answers only a selector every
        // card in the zone meets.
        if (!zoneListContains(result.presentZone, zone)) {
            continue;
        }
        const QString selector = ability.param(QStringLiteral("IsPresent")).trimmed();
        if (selector == QLatin1String("Card.YouOwn") || selector == QLatin1String("Card.YouCtrl")) {
            if (result.presentPlayer == QLatin1String("Opponent")) {
                result.reasons.append(QStringLiteral("zone:") + zone);
            }
            result.presentPlayer = QStringLiteral("You");
        } else if (selector != QLatin1String("Card")) {
            // Accept a Hand-zone typed selector when not on trigger conditions and the selector is
            // supported. The player must be "You" either explicitly or via a .YouOwn/.YouCtrl qualifier
            // in the selector itself (e.g. `Land.YouOwn`), unless explicitly Opponent.
            const bool scopedToYou =
                result.presentPlayer == QLatin1String("You") ||
                (result.presentPlayer != QLatin1String("Opponent") && selectorEveryAlternativeScopedToYou(selector));
            if (zone == QLatin1String("Hand") && !triggerGate && result.presentSelector.unsupported.isEmpty() &&
                scopedToYou) {
                result.presentPlayer = QStringLiteral("You");
                result.presentHandNeedsFacts = true;
            } else {
                result.reasons.append(QStringLiteral("zone:") + zone);
            }
        }
    }
}

/// `IsPresent2$` with its own `PresentCompare2$` / `PresentZone2$` / `PresentPlayer2$`, ANDed with the rest.
void parseSecondPresence(const ScriptAbility &ability, StaticCondition &result, bool triggerGate)
{
    ScriptAbility second;
    second.kind = ability.kind;
    second.api = ability.api;
    QStringList written;
    for (const QString &key : {QStringLiteral("IsPresent"), QStringLiteral("PresentCompare"),
                               QStringLiteral("PresentZone"), QStringLiteral("PresentPlayer")}) {
        const QString numbered = key + QLatin1Char('2');
        if (ability.has(numbered)) {
            second.params.append({key, ability.param(numbered)});
            written.append(numbered);
        }
    }
    if (written.isEmpty()) {
        return;
    }
    result.conditional = true;
    auto parsed = std::make_shared<StaticCondition>(StaticCondition::parseParams(second, triggerGate));
    if (!parsed->hasPresence || !parsed->isSupported()) {
        for (const QString &key : written) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
        }
        result.reasons.append(parsed->reasons);
        return;
    }
    result.secondPresence = std::move(parsed);
}

} // namespace

bool ConditionCompare::parse(const QString &text, ConditionCompare &out)
{
    return parseCompare(text, out);
}

bool parseLiteralCompare(const QString &text, ConditionCompare &out)
{
    static const QRegularExpression form(QStringLiteral("^(GE|GT|LE|LT|EQ|NE)(\\d+)$"));
    const QRegularExpressionMatch match = form.match(text.trimmed());
    if (!match.hasMatch()) {
        return false;
    }
    applyCompareOperator(match.captured(1), out);
    bool ok = false;
    out.value = match.captured(2).toInt(&ok);
    out.operandSVar.clear();
    return ok;
}

bool ConditionCompare::test(int left, int right) const
{
    switch (op) {
        case GE:
            return left >= right;
        case GT:
            return left > right;
        case LE:
            return left <= right;
        case LT:
            return left < right;
        case EQ:
            return left == right;
        case NE:
            return left != right;
        case Mod:
            return modulus > 0 && left % modulus == right;
    }
    return false;
}

int StaticCondition::kickedCount(const QString &name)
{
    const QString text = name.trimmed();
    if (!text.startsWith(QLatin1String("Kicked "))) {
        return 0;
    }
    bool ok = false;
    const int count = text.mid(7).toInt(&ok);
    return ok && count >= 1 ? count : 0;
}

bool StaticCondition::isCastFlag(const QString &name)
{
    const QString text = name.trimmed();
    return kickedCount(text) > 0 || text == QLatin1String("Bargain") || text == QLatin1String("Foretold");
}

NameStatic NameStatic::parse(const ScriptAbility &ability)
{
    NameStatic result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        !ability.has(QStringLiteral("SetName"))) {
        return result;
    }
    result.present = true;
    result.name = ability.param(QStringLiteral("SetName")).trimmed();
    result.affectedDefined = ability.param(QStringLiteral("AffectedDefined")).trimmed();
    result.hasAffected = ability.has(QStringLiteral("Affected"));
    if (result.hasAffected) {
        result.affected = ValidSelector::parse(ability.param(QStringLiteral("Affected")).trimmed());
    }
    const auto onBattlefield = [&ability](const char *key) {
        const QString zone = ability.param(QLatin1String(key)).trimmed();
        return zone.isEmpty() || zone == QLatin1String("Battlefield");
    };
    static const QStringList defined = {QStringLiteral("Self"), QStringLiteral("Enchanted"),
                                        QStringLiteral("Equipped")};
    // Exactly `ChosenName` is read from the source's choice; other `Chosen*` forms stay manual. Every script that
    // renames an enchanted or equipped permanent also says what it must be (`Affected$`); a line without one stays
    // manual.
    result.chosenName = result.name == QLatin1String("ChosenName");
    result.supported = !result.name.isEmpty() &&
                       (result.chosenName || !result.name.startsWith(QLatin1String("Chosen"))) &&
                       !result.name.contains(QLatin1Char('$')) && defined.contains(result.affectedDefined) &&
                       (result.affectedDefined == QLatin1String("Self") || result.hasAffected) &&
                       (!result.hasAffected || result.affected.isSupported()) && onBattlefield("AffectedZone") &&
                       onBattlefield("EffectZone") && !ability.has(QStringLiteral("CharacteristicDefining")) &&
                       !StaticCondition::parse(ability).conditional;
    return result;
}

bool StaticCondition::isGateKey(const QString &key)
{
    static const QSet<QString> keys = {"Condition",         "CheckSVar",       "SVarCompare",      "CheckSecondSVar",
                                       "SecondSVarCompare", "CheckThirdSVar",  "ThirdSVarCompare", "IsPresent",
                                       "PresentCompare",    "PresentZone",     "PresentPlayer",    "PresentDefined",
                                       "IsPresent2",        "PresentCompare2", "PresentZone2",     "PresentPlayer2",
                                       "CheckDefinedPlayer"};
    return keys.contains(key);
}

namespace
{
bool isContinuousLine(const ScriptAbility &ability)
{
    return ability.kind == QLatin1String("Mode") &&
           ability.api.split(QLatin1Char(','), Qt::SkipEmptyParts).contains(QLatin1String("Continuous"));
}

bool isCostLine(const ScriptAbility &ability)
{
    return ability.kind == QLatin1String("Mode") &&
           (ability.api == QLatin1String("ReduceCost") || ability.api == QLatin1String("RaiseCost") ||
            ability.api == QLatin1String("SetCost"));
}
} // namespace

bool StaticCondition::isGateKey(const QString &key, const ScriptAbility &ability)
{
    return isGateKey(key) || (key == QLatin1String("Phases") && (isContinuousLine(ability) || isCostLine(ability))) ||
           (key == QLatin1String("PlayerTurn") && isCostLine(ability));
}

StaticCondition StaticCondition::parse(const ScriptAbility &ability)
{
    // A `Continuous`-led combined line (`Continuous,CantAttack,CantBlock`) is still a Continuous
    // static, so its gate is read the same way.
    const QStringList modes = ability.api.split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || !modes.contains(QLatin1String("Continuous"))) {
        return {};
    }
    StaticCondition result = parseParams(ability);
    // `Station$ N` (CR 702.184c) holds while the source has N or more charge counters, the same gate as
    // `IsPresent$ Card.Self+counters_GEN_CHARGE`. Only Continuous statics carry it, so parseParams doesn't read it.
    if (ability.has(QStringLiteral("Station"))) {
        result.conditional = true;
        bool ok = false;
        const int threshold = ability.param(QStringLiteral("Station")).trimmed().toInt(&ok);
        if (!ok || threshold < 1 || result.hasPresence) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:Station")));
        } else {
            result.hasPresence = true;
            result.presentSelector =
                ValidSelector::parse(QStringLiteral("Card.Self+counters_GE%1_CHARGE").arg(threshold));
            result.presentCompare = ConditionCompare{}; // GE1: the source itself is there
            result.presentZone = QStringLiteral("Battlefield");
            for (const QString &part : result.presentSelector.unsupported) {
                result.reasons.append(QStringLiteral("selector:") + part);
            }
        }
    }
    return result;
}

StaticCondition StaticCondition::parseParams(const ScriptAbility &ability, bool triggerGate)
{
    StaticCondition result;
    if (!ability.isValid()) {
        return result;
    }
    for (const auto &param : ability.params) {
        if (isGateKey(param.first) || param.first.startsWith(QLatin1String("Condition")) ||
            param.first == QLatin1String("PlayerTurn") || param.first == QLatin1String("OpponentTurn") ||
            param.first == QLatin1String("Activation") || param.first == QLatin1String("Phases")) {
            result.written.append(param);
        }
    }

    if (ability.has(QStringLiteral("Condition"))) {
        const QString name = ability.param(QStringLiteral("Condition")).trimmed();
        static const QStringList known = {"PlayerTurn",      "NotPlayerTurn", "Threshold",     "Hellbent",
                                          "Metalcraft",      "Delirium",      "Monarch",       "FatefulHour",
                                          "Blessing",        "MaxSpeed",      "EnduringStory", "MostLife",
                                          "MostCardsInHand", "Night",         "Ferocious",     "ExtraTurn"};
        result.conditional = true;
        if (known.contains(name) || name == QLatin1String("Revolt") || name == QLatin1String("Bargain") ||
            name == QLatin1String("Evolve") || name == QLatin1String("Foretold") || kickedCount(name) > 0) {
            result.named = name;
        } else {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:Condition")));
            result.reasons.append(QStringLiteral("condition:") + name);
        }
    }
    // `PlayerTurn$ You` on a cost line ("costs {1} less to cast during your turn"): the turn of the line's controller.
    if (isCostLine(ability) && ability.has(QStringLiteral("PlayerTurn"))) {
        const QString yourTurn = QStringLiteral("PlayerTurn");
        result.conditional = true;
        if (ability.param(yourTurn).trimmed() == QLatin1String("You") &&
            (result.named.isEmpty() || result.named == yourTurn)) {
            result.named = yourTurn;
        } else {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:PlayerTurn")));
        }
    }
    // `Phases$ <name>[,<name>...]` on a Continuous static or a cost line holds only while the game is in
    // one of those phases ("End of Turn" for Zurgo's token-sacrifice static). Other readers own the same key on their
    // own lines (CastRestrictionStatic reads the `BeginCombat->EndCombat` combat window), so only those modes read it
    // here; a word the gate can't place in the game's phase list keeps the line manual.
    if ((isContinuousLine(ability) || isCostLine(ability)) && ability.has(QStringLiteral("Phases"))) {
        result.conditional = true;
        for (const QString &raw : ability.param(QStringLiteral("Phases")).split(QLatin1Char(','))) {
            const QString word = raw.trimmed();
            if (word.isEmpty()) {
                continue;
            }
            if (phaseSpan(word).isEmpty()) {
                if (!result.reasons.contains(QStringLiteral("phase:") + word)) {
                    result.reasons.append(QStringLiteral("phase:") + word);
                }
            } else if (!result.phases.contains(word)) {
                result.phases.append(word);
            }
        }
        if (result.phases.isEmpty()) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:Phases")));
        }
    }
    // CheckDefinedPlayer$ You.isMonarch: the designation the source's controller holds, read like
    // `Condition$ Monarch` (the server fills the board's monarch fact). Any other player designation is manual.
    if (ability.has(QStringLiteral("CheckDefinedPlayer"))) {
        result.conditional = true;
        const QString who = ability.param(QStringLiteral("CheckDefinedPlayer")).trimmed();
        if (who == QLatin1String("You.isMonarch") &&
            (result.named.isEmpty() || result.named == QLatin1String("Monarch"))) {
            result.named = QStringLiteral("Monarch");
        } else {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:CheckDefinedPlayer")));
        }
    }
    if (ability.kind == QLatin1String("AB")) {
        // An activated ability's `PlayerTurn$ True`, `OpponentTurn$ True` and `Activation$ <word>`
        // name the same conditions as `Condition$`. Only `AB$` lines read them (the server judges the gate when the
        // ability is activated); a spell, trigger or static carrying them keeps them unread. One named condition fits
        // a line, so a second, different one makes the gate unsupported.
        const auto name = [&](const QString &key, const QString &condition) {
            result.conditional = true;
            if (result.named.isEmpty() || result.named == condition) {
                result.named = condition;
            } else {
                result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        };
        const auto isTrue = [&](const QString &key) {
            return ability.param(key).trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
        };
        for (const QString &key : {QStringLiteral("PlayerTurn"), QStringLiteral("OpponentTurn")}) {
            if (!ability.has(key)) {
                continue;
            }
            if (isTrue(key)) {
                name(key, key == QLatin1String("PlayerTurn") ? QStringLiteral("PlayerTurn")
                                                             : QStringLiteral("NotPlayerTurn"));
            } else {
                result.conditional = true;
                result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        }
        if (ability.has(QStringLiteral("Activation"))) {
            const QString word = ability.param(QStringLiteral("Activation")).trimmed();
            if (word == QLatin1String("Threshold") || word == QLatin1String("Delirium") ||
                word == QLatin1String("Hellbent") || word == QLatin1String("Metalcraft")) {
                name(QStringLiteral("Activation"), word);
            } else if (word == QLatin1String("Solved")) {
                // A Case's solved designation, read as the source itself matching
                // `Card.Self+IsSolved` (the server keeps it on the permanent). One presence count fits a line.
                result.conditional = true;
                if (result.hasPresence) {
                    result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:Activation")));
                } else {
                    result.hasPresence = true;
                    result.presentSelfOnly = true;
                    result.presentSelector = ValidSelector::parse(QStringLiteral("Card.Self+IsSolved"));
                    for (const QString &part : result.presentSelector.unsupported) {
                        result.reasons.append(QStringLiteral("selector:") + part);
                    }
                }
            } else if (word != QLatin1String("Blessing")) { // Blessing is judged by ActivationRestriction
                result.conditional = true;
                result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:Activation")));
            }
        }
    }
    // `ConditionDefined$ Self | ConditionPresent$ <selector>` counts the objects the selector names
    // for the source, like `IsPresent$`: the activation gate of a granted ability reads the permanent that received
    // it, so `Self` is that permanent. Without `ConditionDefined$` the battlefield is counted, as Forge does. The
    // zone has to be the battlefield (the default): the other forms need a zone walk this gate doesn't carry. A line
    // that also carries `IsPresent$` keeps both keys for their own readers: one count can't stand for two gates.
    const bool hasConditionPresent = ability.has(QStringLiteral("ConditionPresent"));
    const bool hasConditionDefined = ability.has(QStringLiteral("ConditionDefined"));
    const bool hasConditionCompare = ability.has(QStringLiteral("ConditionCompare"));
    const bool hasConditionZone = ability.has(QStringLiteral("ConditionZone"));
    bool conditionGateRead = false;
    if (hasConditionPresent && !ability.has(QStringLiteral("IsPresent")) &&
        (!hasConditionZone ||
         ability.param(QStringLiteral("ConditionZone")).trimmed() == QLatin1String("Battlefield"))) {
        const QString defined =
            hasConditionDefined ? ability.param(QStringLiteral("ConditionDefined")).trimmed() : QString();
        if (defined.isEmpty() || defined == QLatin1String("Self") || defined == QLatin1String("EffectSource")) {
            conditionGateRead = true;
            result.conditional = true;
            result.hasPresence = true;
            result.presentSelfOnly = !defined.isEmpty();
            result.presentSelector =
                ValidSelector::parse(ability.param(QStringLiteral("ConditionPresent")), {.allowCombatRefs = true});
            for (const QString &part : result.presentSelector.unsupported) {
                result.reasons.append(QStringLiteral("selector:") + part);
            }
            if (hasConditionCompare &&
                !parseCompare(ability.param(QStringLiteral("ConditionCompare")), result.presentCompare)) {
                result.reasons.append(QStringLiteral("compare:") +
                                      ability.param(QStringLiteral("ConditionCompare")).trimmed());
            }
        }
    }
    for (const auto &param : ability.params) {
        const QString &key = param.first;
        if (isOtherConditionKey(key)) {
            const bool read = conditionGateRead &&
                              (key == QLatin1String("ConditionDefined") || key == QLatin1String("ConditionPresent") ||
                               key == QLatin1String("ConditionCompare") || key == QLatin1String("ConditionZone"));
            if (read) {
                continue;
            }
            result.conditional = true;
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
        }
    }

    if (ability.has(QStringLiteral("CheckSVar"))) {
        result.conditional = true;
        result.hasSVarCheck = true;
        result.svarName = ability.param(QStringLiteral("CheckSVar")).trimmed();
        if (result.svarName.isEmpty()) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:CheckSVar")));
        }
        if (ability.has(QStringLiteral("SVarCompare"))) {
            const QString text = ability.param(QStringLiteral("SVarCompare"));
            if (!parseCompare(text, result.svarCompare)) {
                result.reasons.append(QStringLiteral("compare:") + text.trimmed());
            }
        }
    } else if (ability.has(QStringLiteral("SVarCompare"))) {
        result.conditional = true;
        result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:SVarCompare")));
    }

    // CheckSecondSVar$ / SecondSVarCompare$: a second count expression, ANDed with the first.
    if (ability.has(QStringLiteral("CheckSecondSVar"))) {
        result.conditional = true;
        result.hasSecondSVarCheck = true;
        result.secondSvarName = ability.param(QStringLiteral("CheckSecondSVar")).trimmed();
        if (result.secondSvarName.isEmpty()) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:CheckSecondSVar")));
        }
        if (ability.has(QStringLiteral("SecondSVarCompare"))) {
            const QString text = ability.param(QStringLiteral("SecondSVarCompare"));
            if (!parseCompare(text, result.secondSvarCompare)) {
                result.reasons.append(QStringLiteral("compare:") + text.trimmed());
            }
        }
    } else if (ability.has(QStringLiteral("SecondSVarCompare"))) {
        result.conditional = true;
        result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:SecondSVarCompare")));
    }

    // CheckThirdSVar$ / ThirdSVarCompare$: a third count expression, ANDed with the others.
    if (ability.has(QStringLiteral("CheckThirdSVar"))) {
        result.conditional = true;
        result.hasThirdSVarCheck = true;
        result.thirdSvarName = ability.param(QStringLiteral("CheckThirdSVar")).trimmed();
        if (result.thirdSvarName.isEmpty()) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:CheckThirdSVar")));
        }
        if (ability.has(QStringLiteral("ThirdSVarCompare"))) {
            const QString text = ability.param(QStringLiteral("ThirdSVarCompare"));
            if (!parseCompare(text, result.thirdSvarCompare)) {
                result.reasons.append(QStringLiteral("compare:") + text.trimmed());
            }
        }
    } else if (ability.has(QStringLiteral("ThirdSVarCompare"))) {
        result.conditional = true;
        result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ThirdSVarCompare")));
    }

    if (ability.has(QStringLiteral("IsPresent"))) {
        result.conditional = true;
        result.hasPresence = true;
        QString selector = ability.param(QStringLiteral("IsPresent")).trimmed();
        // The source as the same object: the board only holds the current one, so it reads as Self.
        if (selector == QLatin1String("Card.StrictlySelf")) {
            selector = QStringLiteral("Card.Self");
        }
        // The X of `counters_GEX_CHARGE` reads the face's own SVar, which measure() binds from svars. A named SVar
        // (`powerGTTrainingX`) is the same value under another name (a keyword's X, e.g. Training's power check).
        result.presentSelector =
            ValidSelector::parse(selector, {.allowX = true, .allowCombatRefs = true, .allowNamedVar = true});
        for (const QString &part : result.presentSelector.unsupported) {
            result.reasons.append(QStringLiteral("selector:") + part);
        }
        if (ability.has(QStringLiteral("PresentCompare"))) {
            const QString text = ability.param(QStringLiteral("PresentCompare"));
            if (!parseCompare(text, result.presentCompare)) {
                result.reasons.append(QStringLiteral("compare:") + text.trimmed());
            }
        }
        if (ability.has(QStringLiteral("PresentZone"))) {
            // A zone list: "as long as you control a Desert or there is one in your graveyard" is
            // `PresentZone$ Battlefield,Graveyard`. Every listed zone must be one the board can see.
            static const QSet<QString> known = {QStringLiteral("Battlefield"), QStringLiteral("Graveyard"),
                                                QStringLiteral("Hand"), QStringLiteral("Library"),
                                                QStringLiteral("Exile")};
            QStringList zones;
            for (const QString &raw : ability.param(QStringLiteral("PresentZone")).split(QLatin1Char(','))) {
                const QString zone = raw.trimmed();
                if (!known.contains(zone)) {
                    result.reasons.append(QStringLiteral("zone:") + zone);
                } else if (!zones.contains(zone)) {
                    zones.append(zone);
                }
            }
            if (!zones.isEmpty()) {
                result.presentZone = zones.join(QLatin1Char(','));
            }
        }
        parsePresenceScope(ability, result, triggerGate);
    } else {
        for (const QString &key : {QStringLiteral("PresentCompare"), QStringLiteral("PresentZone"),
                                   QStringLiteral("PresentPlayer"), QStringLiteral("PresentDefined")}) {
            if (ability.has(key)) {
                result.conditional = true;
                result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        }
    }
    parseSecondPresence(ability, result, triggerGate);
    return result;
}

QStringList StaticCondition::unmeasurable(const QMap<QString, QString> &svars, bool triggeredPlayerKnown) const
{
    QStringList missing;
    const auto check = [&](const QString &name) {
        if (localConditionCount(conditionCountForm(name, svars))) {
            return; // measured from the board by measure()
        }
        const CountExpr expr = CountExpr::parseAmount(name, svars);
        if (!expr.isSupported()) {
            missing.append(expr.unsupported.isEmpty() ? QStringList{QStringLiteral("count:?")} : expr.unsupported);
        } else if (expr.usesLibraryCards()) {
            // The board statics are measured on never lists the library (it would leak through public prices).
            missing.append(QStringLiteral("count:ValidLibrary"));
        } else if (!triggeredPlayerKnown && expr.usesTriggeredPlayer()) {
            // TriggeredPlayer$ hand/life is only filled in for a Phase trigger gate; anywhere else it reads unknown.
            missing.append(QStringLiteral("count:TriggeredPlayer"));
        }
    };
    if (hasSVarCheck && !svarName.isEmpty()) {
        check(svarName);
        if (!svarCompare.operandSVar.isEmpty()) {
            check(svarCompare.operandSVar);
        }
    }
    if (hasSecondSVarCheck && !secondSvarName.isEmpty()) {
        check(secondSvarName);
        if (!secondSvarCompare.operandSVar.isEmpty()) {
            check(secondSvarCompare.operandSVar);
        }
    }
    if (hasThirdSVarCheck && !thirdSvarName.isEmpty()) {
        check(thirdSvarName);
        if (!thirdSvarCompare.operandSVar.isEmpty()) {
            check(thirdSvarCompare.operandSVar);
        }
    }
    if (hasPresence && presentSelector.usesX()) {
        check(presentSelector.xVar); // `counters_GEX_CHARGE`: the value must be computable from svars
    }
    if (hasPresence && !presentCompare.operandSVar.isEmpty()) {
        check(presentCompare.operandSVar);
    }
    if (secondPresence) {
        missing.append(secondPresence->unmeasurable(svars, triggeredPlayerKnown));
    }
    return missing;
}

StaticConditionCounts StaticCondition::measure(const BoardView &board, const QMap<QString, QString> &svars) const
{
    StaticConditionCounts counts;
    if (!named.isEmpty()) {
        counts.named = measureNamed(named, board);
    }
    if (!phases.isEmpty() && board.currentPhase) {
        bool holds = false;
        for (const QString &word : phases) {
            holds = holds || phaseSpan(word).contains(*board.currentPhase);
        }
        counts.phase = holds;
    }
    if (hasSVarCheck) {
        counts.svar = evalSVar(svarName, board, svars);
        if (!svarCompare.operandSVar.isEmpty()) {
            counts.svarOperand = evalSVar(svarCompare.operandSVar, board, svars);
        }
    }
    if (hasSecondSVarCheck) {
        counts.secondSvar = evalSVar(secondSvarName, board, svars);
        if (!secondSvarCompare.operandSVar.isEmpty()) {
            counts.secondSvarOperand = evalSVar(secondSvarCompare.operandSVar, board, svars);
        }
    }
    if (hasThirdSVarCheck) {
        counts.thirdSvar = evalSVar(thirdSvarName, board, svars);
        if (!thirdSvarCompare.operandSVar.isEmpty()) {
            counts.thirdSvarOperand = evalSVar(thirdSvarCompare.operandSVar, board, svars);
        }
    }
    if (hasPresence) {
        int total = 0;
        bool known = true;
        // `counters_GEX_CHARGE`: the selector's X is the face's SVar, evaluated on this board like CheckSVar$.
        ValidSelector selector = presentSelector;
        if (selector.usesX()) {
            const std::optional<int> x = evalSVar(selector.xVar, board, svars);
            if (x) {
                selector.bindX(*x);
            }
        }
        const auto scanOne = [&](const CardFacts &card, qsizetype battlefieldIndex = -1, bool isGraveyard = false) {
            CardFacts seen = card;
            if (battlefieldIndex >= 0) {
                const bool hasCtrl = battlefieldIndex < board.battlefieldControllers.size();
                if (board.defenderPlayerId) {
                    seen.defenderKnown = hasCtrl;
                    seen.defenderCtrl =
                        hasCtrl && board.battlefieldControllers[battlefieldIndex] == *board.defenderPlayerId;
                }
                if (board.triggeredAttackerControllerId && hasCtrl) {
                    // "Attacks you" at a declaration is the player, not their planeswalkers or battles (CR 508.5).
                    seen.attackingYouIsDirect = true;
                    seen.triggeredAttackerKnown = true;
                    seen.controlledByTriggeredAttacker =
                        board.battlefieldControllers[battlefieldIndex] == *board.triggeredAttackerControllerId;
                }
                if (board.chosenPlayerId && hasCtrl && !seen.chosenPlayerKnown) {
                    seen.chosenPlayerKnown = true;
                    seen.controlledByChosenPlayer =
                        board.battlefieldControllers[battlefieldIndex] == *board.chosenPlayerId;
                }
            } else if (isGraveyard && board.chosenPlayerMarksGraveyards && board.chosenPlayerId &&
                       !seen.chosenPlayerKnown) {
                seen.chosenPlayerKnown = seen.ownerId >= 0;
                seen.controlledByChosenPlayer = seen.ownerId == *board.chosenPlayerId;
            }
            const Match m = selector.matches(seen);
            if (m == Match::Unknown) {
                known = false;
            } else if (m == Match::Yes) {
                ++total;
            }
        };
        const auto scan = [&](const QList<CardFacts> &cards, bool isBattlefield = false, bool isGraveyard = false) {
            for (qsizetype i = 0; i < cards.size(); ++i) {
                scanOne(cards[i], isBattlefield ? i : -1, isGraveyard);
            }
        };
        const bool yours = presentPlayer != QLatin1String("Opponent");
        const bool theirs = presentPlayer != QLatin1String("You");
        if (presentDefined == QLatin1String("Remembered")) {
            // PresentDefined$ Remembered: the cards the source remembers, in whatever zone they are now.
            if (board.remembered) {
                scan(*board.remembered);
            } else {
                known = false; // the caller does not know the remembered set
            }
        } else if (presentSelfOnly) {
            // The source wherever the board can see it, whatever PresentZone$ says by default.
            for (const QList<CardFacts> *cards : {&board.battlefield, &board.yourGraveyard, &board.oppGraveyards}) {
                for (const CardFacts &card : *cards) {
                    if (card.isSource) {
                        scan({card});
                    }
                }
            }
            if (board.exileKnown) {
                for (const QList<CardFacts> *cards : {&board.yourExile, &board.oppExiles}) {
                    for (const CardFacts &card : *cards) {
                        if (card.isSource) {
                            scan({card});
                        }
                    }
                }
            }
        } else {
            // PresentZone$ may list several zones (a Desert on the battlefield or in the graveyard); every
            // matching card in any of them counts.
            for (const QString &raw : presentZone.split(QLatin1Char(','))) {
                const QString zone = raw.trimmed();
                if (zone == QLatin1String("Hand")) {
                    if (yours) {
                        if (board.yourHand) {
                            scan(*board.yourHand); // the caster's own cards, when the caller listed them
                        } else if (presentHandNeedsFacts) {
                            known = false; // a size alone can't answer a typed selector
                        } else {
                            total += board.yourHandSize;
                        }
                    }
                    for (const int size : board.oppHandSizes) {
                        total += theirs ? size : 0;
                    }
                } else if (zone == QLatin1String("Library")) {
                    // A library is hidden: only its size is known, which is all a count of cards needs.
                    bool seenYours = !yours;
                    for (const PlayerStats &stats : board.playerStats) {
                        if (stats.you) {
                            total += yours ? stats.library : 0;
                            seenYours = true;
                        } else {
                            total += theirs ? stats.library : 0;
                        }
                    }
                    if (!seenYours) {
                        known = false; // the server did not list the controller
                    }
                } else if (zone == QLatin1String("Graveyard")) {
                    if (yours) {
                        scan(board.yourGraveyard, false, true);
                    }
                    if (theirs) {
                        scan(board.oppGraveyards, false, true);
                    }
                } else if (zone == QLatin1String("Exile")) {
                    if (!board.exileKnown) {
                        known = false; // the server did not list the exile
                    } else {
                        if (yours) {
                            scan(board.yourExile);
                        }
                        if (theirs) {
                            scan(board.oppExiles);
                        }
                    }
                } else if (presentPlayer.isEmpty()) {
                    scan(board.battlefield, true);
                } else {
                    for (qsizetype i = 0; i < board.battlefield.size(); ++i) {
                        if (board.battlefield[i].youControl == yours) {
                            scanOne(board.battlefield[i], i);
                        }
                    }
                }
            }
        }
        if (known) {
            counts.present = total;
        }
        if (!presentCompare.operandSVar.isEmpty()) {
            counts.presentOperand = evalSVar(presentCompare.operandSVar, board, svars);
        }
    }
    if (secondPresence) {
        counts.secondPresence = secondPresence->evaluate(secondPresence->measure(board, svars));
    }
    return counts;
}

StaticConditionCounts StaticCondition::measure(const BoardOverlay &board, const QMap<QString, QString> &svars) const
{
    if (!board.hasOverrides() && board.base()) {
        return measure(*board.base(), svars);
    }
    const BoardView effective = board.materialize();
    return measure(effective, svars);
}

Match StaticCondition::evaluate(const StaticConditionCounts &counts) const
{
    if (!isSupported()) {
        {
            reportGap(QStringLiteral("static:unknown"), QString());
            return Match::Unknown;
        }
    }
    Match result = Match::Yes;
    if (!named.isEmpty()) {
        if (!counts.named) {
            {
                reportGap(QStringLiteral("static:unknown"), QString());
                return Match::Unknown;
            }
        }
        if (!*counts.named) {
            return Match::No;
        }
    }
    if (!phases.isEmpty()) {
        if (!counts.phase) {
            {
                reportGap(QStringLiteral("static:unknown"), QString());
                return Match::Unknown;
            }
        }
        if (!*counts.phase) {
            return Match::No;
        }
    }
    if (hasSVarCheck) {
        Match m;
        if (!holds(svarCompare, counts.svar, counts.svarOperand, m)) {
            {
                reportGap(QStringLiteral("static:unknown"), QString());
                return Match::Unknown;
            }
        }
        if (m == Match::No) {
            return Match::No;
        }
    }
    if (hasSecondSVarCheck) {
        Match m;
        if (!holds(secondSvarCompare, counts.secondSvar, counts.secondSvarOperand, m)) {
            {
                reportGap(QStringLiteral("static:unknown"), QString());
                return Match::Unknown;
            }
        }
        if (m == Match::No) {
            return Match::No;
        }
    }
    if (hasThirdSVarCheck) {
        Match m;
        if (!holds(thirdSvarCompare, counts.thirdSvar, counts.thirdSvarOperand, m)) {
            {
                reportGap(QStringLiteral("static:unknown"), QString());
                return Match::Unknown;
            }
        }
        if (m == Match::No) {
            return Match::No;
        }
    }
    if (hasPresence) {
        Match m;
        if (!holds(presentCompare, counts.present, counts.presentOperand, m)) {
            {
                reportGap(QStringLiteral("static:unknown"), QString());
                return Match::Unknown;
            }
        }
        if (m == Match::No) {
            return Match::No;
        }
    }
    if (secondPresence) {
        if (!counts.secondPresence || *counts.secondPresence == Match::Unknown) {
            {
                reportGap(QStringLiteral("static:unknown"), QString());
                return Match::Unknown;
            }
        }
        if (*counts.secondPresence == Match::No) {
            return Match::No;
        }
    }
    return result;
}

} // namespace rules
