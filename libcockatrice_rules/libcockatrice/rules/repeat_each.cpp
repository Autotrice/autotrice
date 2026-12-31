// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// RepeatEach over players: the support side and the chain rewrite. The resolver (game/server_card_effects.cpp)
// calls RepeatEachPlan::instantiate() once per player while it expands a spell's chain.

#include "repeat_each.h"

#include "choose_spec.h"
#include "copy_spec.h"
#include "count_expr.h"
#include "effect_registry.h"
#include "flow_spec.h"
#include "link_facts.h"
#include "paused_pick.h"
#include "player_spec.h"
#include "script_support.h"
#include "target_spec.h"
#include "unless_spec.h"
#include "valid_selector.h"
#include "zone_move_spec.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace rules
{

bool isRememberedPlayer(const QString &defined)
{
    const QString who = defined.trimmed();
    return who == QLatin1String(kRememberedPlayer) ||
           who.startsWith(QLatin1String(kRememberedPlayer) + QLatin1Char(':'));
}

int rememberedPlayerId(const QString &defined)
{
    const QString who = defined.trimmed();
    const qsizetype colon = who.indexOf(QLatin1Char(':'));
    if (colon < 0 || !isRememberedPlayer(who)) {
        return -1;
    }
    bool ok = false;
    const int id = who.mid(colon + 1).toInt(&ok);
    return ok ? id : -1;
}

bool isPerPassOpponentPick(const ScriptAbility &link)
{
    if (link.api != QLatin1String("ChoosePlayer")) {
        return false;
    }
    static const QSet<QString> allowed = {"Defined", "Choices", "ChoiceTitle", "RememberChosen", "SubAbility"};
    for (const auto &pair : link.params) {
        if (!allowed.contains(pair.first)) {
            return false;
        }
    }
    const QString who = link.param(QStringLiteral("Defined")).trimmed();
    const QString choices = link.param(QStringLiteral("Choices")).trimmed();
    return (who.isEmpty() || who == QLatin1String("You")) &&
           (choices == QLatin1String("Opponent.!IsRemembered") ||
            choices == QLatin1String("Player.Opponent+!IsRemembered")) &&
           link.param(QStringLiteral("RememberChosen")).trimmed() == QLatin1String("True");
}

bool trailingSubAbilityIsLoopBody(const ScriptAbility &link)
{
    if (link.api != QLatin1String("RepeatEach")) {
        return false;
    }
    const QString trailing = link.param(QStringLiteral("SubAbility")).trimmed();
    return !trailing.isEmpty() && trailing == link.param(QStringLiteral("RepeatSubAbility")).trimmed();
}

bool chainProducesRemembered(const QString &start, const QMap<QString, QString> &svars)
{
    QSet<QString> seen;
    QStringList todo{start.trimmed()};
    while (!todo.isEmpty()) {
        const QString name = todo.takeLast();
        if (seen.contains(name) || !svars.contains(name)) {
            continue;
        }
        seen.insert(name);
        const ScriptAbility sub = ScriptAbility::parse(svars.value(name));
        if (sub.api == QLatin1String("SetRemembered")) {
            return true;
        }
        for (const auto &[key, value] : sub.params) {
            if (key.startsWith(QLatin1String("Remember")) || key.startsWith(QLatin1String("Imprint")) ||
                key == QLatin1String("SetRemembered")) {
                return true;
            }
            const QString text = value.trimmed();
            if (svars.contains(text)) {
                todo << text;
            }
        }
    }
    return false;
}

bool playerLoopClearsRemembered(const ScriptAbility &link, const QMap<QString, QString> &svars)
{
    if (link.api != QLatin1String("RepeatEach") || !link.has(QStringLiteral("RepeatPlayers"))) {
        return false;
    }
    bool cleared = false;
    QSet<QString> seen;
    for (QString key = link.param(QStringLiteral("RepeatSubAbility")).trimmed();
         !key.isEmpty() && !seen.contains(key);) {
        seen.insert(key);
        const ScriptAbility pass = ScriptAbility::parse(svars.value(key));
        if (!pass.isValid()) {
            return false;
        }
        if (pass.api == QLatin1String("Cleanup")) {
            cleared = pass.param(QStringLiteral("ClearRemembered")).trimmed() == QLatin1String("True");
        } else {
            cleared = false; // a link after the Cleanup may remember again
        }
        key = pass.param(QStringLiteral("SubAbility")).trimmed();
    }
    return cleared;
}

bool readsOnlyRememberedPlayers(const ScriptAbility &link, const QMap<QString, QString> &svars)
{
    if (link.api != QLatin1String("Draw") || link.has(QStringLiteral("ValidTgts")) ||
        link.has(QStringLiteral("Condition")) || link.has(QStringLiteral("ConditionCheckSVar")) ||
        link.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Player.IsRemembered")) {
        return false;
    }
    bool readsAmount = false;
    for (const auto &[key, value] : link.params) {
        if (isIgnoredParam(key) || key == QLatin1String("Defined") || key == QLatin1String("SubAbility")) {
            continue;
        }
        const QString text = value.trimmed();
        if (key == QLatin1String("NumCards") && svars.contains(text)) {
            const QString body = svars.value(text).trimmed();
            if (body != QLatin1String("Remembered$Amount") && body != QLatin1String("Count$RememberedSize")) {
                return false;
            }
            readsAmount = true;
        } else if (text.contains(QLatin1String("Remembered"))) {
            return false;
        }
    }
    return readsAmount;
}

QString assignGroupPassLink(const ScriptAbility &choice)
{
    if (choice.api != QLatin1String("RepeatEach") ||
        choice.param(QStringLiteral("RepeatPlayers")).trimmed() != QLatin1String("Remembered")) {
        return {};
    }
    const QString sub = choice.param(QStringLiteral("RepeatSubAbility")).trimmed();
    if (sub.isEmpty()) {
        return {};
    }
    static const QStringList noOps = {QStringLiteral("RepeatPlayers"),
                                      QStringLiteral("RepeatSubAbility"),
                                      QStringLiteral("ClearRememberedBeforeLoop"),
                                      QStringLiteral("DamageMap"),
                                      QStringLiteral("ChangeZoneTable"),
                                      QStringLiteral("StackDescription"),
                                      QStringLiteral("SpellDescription")};
    for (const auto &param : choice.params) {
        if (!noOps.contains(param.first)) {
            return {};
        }
        const bool flag = param.first == QLatin1String("ClearRememberedBeforeLoop") ||
                          param.first == QLatin1String("DamageMap") || param.first == QLatin1String("ChangeZoneTable");
        if (flag && param.second.trimmed() != QLatin1String("True")) {
            return {};
        }
    }
    return sub;
}

int RepeatEachPlan::rounded(int value, const QString &round)
{
    if (round == QLatin1String("HalfUp")) {
        return (value + 1) / 2;
    }
    if (round == QLatin1String("HalfDown")) {
        return value / 2;
    }
    if (round == QLatin1String("ThirdUp")) {
        return (value + 2) / 3;
    }
    if (round == QLatin1String("ThirdDown")) {
        return value / 3;
    }
    return value;
}

namespace
{

/// The PlayerSpec form a player-loop filter reads, or empty when it is not one the loop runs: players who lost life
/// this turn, players holding a counted hand, and `HasCardsInHand_Card_LTX` where the face's X is the highest hand
/// size (the players holding fewer cards than the most). The targeted forms (`Targeted`, `TargetedAndYou`,
/// `TargetedController`) name the earlier link's targets. `NotedFor<name>` is one: the players are noted by
/// Bookkeeping links earlier in the same chain, so the loop stays a marker until the resolver has planned them.
QString playersFilterForm(const QString &players, const QMap<QString, QString> &svars)
{
    if (players == QLatin1String("Player.HasCardsInHand_Card_LTX")) {
        return svars.value(QStringLiteral("X")).trimmed() == QLatin1String("PlayerCountPlayers$HighestCardsInHand")
                   ? QStringLiteral("Player.withFewerCardsInHandThanMost")
                   : QString();
    }
    const PlayerSpec spec = PlayerSpec::parse(players);
    switch (spec.kind) {
        case PlayerSpec::Kind::LostLifeThisTurn:
        case PlayerSpec::Kind::HandCount:
        case PlayerSpec::Kind::TargetedPlayer:
        case PlayerSpec::Kind::TargetedAndYou:
        case PlayerSpec::Kind::TargetedController:
        case PlayerSpec::Kind::NotedFor:
        case PlayerSpec::Kind::ImprintedOwner:
            return players;
        default:
            return {};
    }
}

bool isRememberedForm(const QString &value)
{
    const QString v = value.trimmed();
    return v == QLatin1String("Player.IsRemembered") || v == QLatin1String("Remembered");
}

/// A `Remembered` word naming the iteration object as a player: the player itself over players, the iteration
/// card's controller over cards (as `RememberedController` already does for Defined/UnlessPayer/TokenOwner).
bool isRememberedPlayerForm(const QString &value)
{
    const QString v = value.trimmed();
    return isRememberedForm(v) || v == QLatin1String("RememberedController") || v == QLatin1String("RememberedPlayer");
}

/// A `Remembered` word naming the iteration card itself. The resolver frames each pass with that card in the
/// remembered set while it plans the pass's links, so the handler's ordinary remembered read finds it.
bool isRememberedCardForm(const QString &value)
{
    const QString v = value.trimmed();
    return v == QLatin1String("Remembered") || v == QLatin1String("RememberedCard") ||
           v.startsWith(QLatin1String("Remembered."));
}

/// `Defined$ Imprinted & Remembered` on a Fight in a UseImprinted card pass, after an earlier link of the same pass
/// that makes exactly one token and remembers it: the pass's card fights that pass's token.
bool fightsPassTokenWithImprinted(const QString &defined, const QList<ScriptAbility> &earlier)
{
    QStringList pieces = defined.split(QStringLiteral(" & "));
    for (QString &piece : pieces) {
        piece = piece.trimmed();
    }
    pieces.sort();
    if (pieces != QStringList{QStringLiteral("Imprinted"), QStringLiteral("Remembered")}) {
        return false;
    }
    for (const ScriptAbility &link : earlier) {
        if (link.api == QLatin1String("Token") &&
            link.param(QStringLiteral("RememberTokens")).trimmed() == QLatin1String("True")) {
            const QString amount = link.param(QStringLiteral("TokenAmount")).trimmed();
            return amount.isEmpty() || amount == QLatin1String("1");
        }
    }
    return false;
}

/// True when a link of @p chain keeps the cards it moves or reveals as imprinted (a Dig with ImprintRevealed$): a
/// later link of the same pass reads them through `Imprinted$...`. Coarse on purpose: any link of the chain carrying
/// the flag counts, not only the link that exiles (a later reader of an unset Imprinted resolves to nothing).
bool imprintedByEarlierPassLink(const QList<ScriptAbility> &chain)
{
    for (const ScriptAbility &link : chain) {
        for (const char *key : {"ImprintRevealed", "Imprint", "ImprintChanged"}) {
            if (link.param(QLatin1String(key)).trimmed() == QLatin1String("True")) {
                return true;
            }
        }
    }
    return false;
}

/// An `Imprinted` word naming the iteration card under `UseImprinted$ True`: Forge imprints the iteration card, so
/// `AttachedTo$ Imprinted` / `Object$ Imprinted` find it while the pass runs, and `Remembered` keeps its real set.
bool isImprintedCardForm(const QString &value)
{
    const QString v = value.trimmed();
    return v == QLatin1String("Imprinted") || v.startsWith(QLatin1String("Imprinted."));
}

/// The `Imprinted` words a condition may use while the pass itself imprints the iteration card: the card reference
/// (`sharesNameWith Imprinted`) and the exclusion of that same card (`!IsImprinted`). A positive `IsImprinted` or a
/// stored-set suffix asks about the source's own imprinted cards, which the pass does not change.
bool readsPassImprint(const QString &value)
{
    static const QRegularExpression word(QStringLiteral("!?[A-Za-z]*Imprinted[A-Za-z.]*"));
    bool any = false;
    for (auto it = word.globalMatch(value); it.hasNext();) {
        const QString found = it.next().captured(0);
        if (found != QLatin1String("Imprinted") && found != QLatin1String("!IsImprinted")) {
            return false;
        }
        any = true;
    }
    return any;
}

/// Every `Remembered` word in @p value with its `!` and the letters around it: `RememberedPlayerCtrl`,
/// `!IsRemembered`, `Remembered` alone.
QStringList rememberedWords(const QString &value)
{
    static const QRegularExpression word(QStringLiteral("!?[A-Za-z]*Remembered[A-Za-z]*"));
    QStringList words;
    for (auto it = word.globalMatch(value); it.hasNext();) {
        words << it.next().captured(0);
    }
    return words;
}

/// The `Remembered` words a pass over players can judge: the pass frames its player as the remembered one, so
/// `RememberedPlayerCtrl` / `RememberedPlayerOwn` name that player's cards and `IsRemembered` the chain's own set.
bool playerPassWords(const QString &value)
{
    // RememberedCard only appears as a shares-with reference (`sharesCardTypeWith RememberedCard`): the pass keeps the
    // chain's remembered cards, so the reference reads them; the selector reader refuses any other use.
    static const QSet<QString> words = {"Remembered",          "IsRemembered",         "!IsRemembered",
                                        "RememberedPlayer",    "RememberedPlayerCtrl", "!RememberedPlayerCtrl",
                                        "RememberedPlayerOwn", "!RememberedPlayerOwn", "RememberedCard"};
    const QStringList found = rememberedWords(value);
    return !found.isEmpty() &&
           std::all_of(found.cbegin(), found.cend(), [](const QString &word) { return words.contains(word); });
}

/// Inner keys whose value is a card selector a player pass reads through the framed remembered player.
bool readsIterationPlayerSelector(const QString &key)
{
    // CardChoices / Choices: the picker effects (Tap any number, PutCounter, GainControl) read their pool from
    // these, and a player pass frames its player as the remembered one the selector names.
    static const QSet<QString> keys = {"ValidCards", "ChangeType", "ChangeValid", "SacValid", "CardChoices", "Choices"};
    return keys.contains(key);
}

/// The selector a player pass reads: `Player.IsRemembered` names the pass's own player, which the selector reader
/// knows as the remembered one (Forge's word for the loop's player). A form with a longer player word
/// (`TriggeredPlayer.IsRemembered`) is left alone.
QString iterationPlayerSelector(QString value)
{
    static const QRegularExpression word(QStringLiteral("(?<![A-Za-z])Player\\.IsRemembered"));
    value.replace(word, QStringLiteral("Remembered"));
    return value;
}

/// The `Remembered` words a card pass frames as the iteration card: the bare set and the combat relations that read
/// it (`blockingRemembered` is "blocks the remembered card", which the pass makes the iteration card).
bool iterationCardWords(const QString &value)
{
    static const QSet<QString> words = {"Remembered", "blockingRemembered", "blockedRemembered", "blockedByRemembered",
                                        "isBlockedByRemembered"};
    const QStringList found = rememberedWords(value);
    return !found.isEmpty() &&
           std::all_of(found.cbegin(), found.cend(), [](const QString &word) { return words.contains(word); });
}

/// The `Remembered` words a pass frames for a branch line named by a link (a FlipCoin side, an Effect static): the
/// pass's player over players, the iteration card over cards.
bool branchWordsFramed(const QString &text, bool overPlayers)
{
    return overPlayers ? playerPassWords(text) : iterationCardWords(text);
}

/// Whether the SVar `name`, or any SVar a parameter of it names (a SubAbility, Execute or StaticAbilities line, and
/// the chain each of those carries on), satisfies `matches`. Follows every named SVar once, so a nested line is read.
template <typename Matches>
bool svarChainAny(const QMap<QString, QString> &svars, const QString &name, const Matches &matches)
{
    QSet<QString> visited;
    QStringList pending{name.trimmed()};
    while (!pending.isEmpty()) {
        const QString at = pending.takeLast();
        if (at.isEmpty() || visited.contains(at) || !svars.contains(at)) {
            continue;
        }
        visited.insert(at);
        const QString text = svars.value(at);
        const ScriptAbility line = ScriptAbility::parse(text);
        if (matches(text, line)) {
            return true;
        }
        for (const auto &[key, value] : line.params) {
            pending.append(value.trimmed());
        }
    }
    return false;
}

bool svarChainMentionsRemembered(const QMap<QString, QString> &svars, const QString &name)
{
    return svarChainAny(svars, name, [](const QString &text, const ScriptAbility &) {
        return text.contains(QLatin1String("Remembered"));
    });
}

/// Selector words that read the chain's remembered set as it is (`IsRemembered` / `!IsRemembered`), without asking
/// for the iteration card. With `UseImprinted$` the pass leaves that set alone, so the read is the same in every pass.
bool readsRealRememberedSet(const QString &value)
{
    static const QSet<QString> words = {"IsRemembered", "!IsRemembered"};
    const QStringList found = rememberedWords(value);
    return !found.isEmpty() &&
           std::all_of(found.cbegin(), found.cend(), [](const QString &word) { return words.contains(word); });
}

/// How a RepeatEach pass treats a key that reads the pass's player (the iteration's player over players, the
/// iteration card's controller over cards).
enum class PassPlayerPolicy
{
    None,
    /// Rewrite a remembered-player form to the pass-player marker (`kRememberedPlayer` / `kRememberedController`);
    /// instantiate() / instantiateCard() then substitute the iteration's player.
    Rewrite,
    /// In a pass that remembers its player together with the caster (`passRemembersPlayers`), `Remembered` names
    /// both players and is kept as written: the resolver reads the whole remembered set for this link.
    KeepRemembered,
};

/// One row of the shared pass-player key table. Every place that decides whether a parameter of a RepeatEach body
/// reads the pass's player (the support check, the parse rewrite, instantiate() and instantiateCard()) goes through
/// this table, so they agree by construction.
struct PassPlayerKey
{
    const char *key;
    /// Empty: a pass-player key for every link. Otherwise only this link API's `Remembered` is kept as the pass's
    /// remembered set (KeepRemembered) instead of naming the pass's player alone.
    const char *api;
    PassPlayerPolicy policy;
};

const PassPlayerKey kPassPlayerKeys[] = {
    {"Defined", "", PassPlayerPolicy::Rewrite},
    {"Defined", "Draw", PassPlayerPolicy::KeepRemembered},
    {"UnlessPayer", "", PassPlayerPolicy::Rewrite},
    {"TokenOwner", "", PassPlayerPolicy::Rewrite},
    {"TokenOwner", "Token", PassPlayerPolicy::KeepRemembered},
    {"Chooser", "", PassPlayerPolicy::Rewrite},
    {"EffectOwner", "", PassPlayerPolicy::Rewrite},
    {"Controller", "", PassPlayerPolicy::Rewrite},
    {"Tapper", "", PassPlayerPolicy::Rewrite},
    {"Placer", "", PassPlayerPolicy::Rewrite},
    {"AlternativeDecider", "", PassPlayerPolicy::Rewrite},
    {"ValidPlayers", "", PassPlayerPolicy::Rewrite},
    {"DefinedPlayer", "", PassPlayerPolicy::Rewrite},
    {"ChoiceController", "", PassPlayerPolicy::Rewrite},
    {"ChoiceOwner", "", PassPlayerPolicy::Rewrite},
    {"Separator", "", PassPlayerPolicy::Rewrite},
};

/// The table's policy for @p key of @p sub. @p passRemembersPlayers selects the KeepRemembered allowance of a pass
/// whose remembered set holds the pass's player and the caster.
PassPlayerPolicy passPlayerPolicy(const ScriptAbility &sub, const QString &key, bool passRemembersPlayers)
{
    bool rewrite = false;
    for (const PassPlayerKey &row : kPassPlayerKeys) {
        if (key != QLatin1String(row.key) || (row.api[0] && sub.api != QLatin1String(row.api))) {
            continue;
        }
        if (row.policy == PassPlayerPolicy::KeepRemembered) {
            if (passRemembersPlayers) {
                return PassPlayerPolicy::KeepRemembered;
            }
            continue;
        }
        rewrite = true;
    }
    return rewrite ? PassPlayerPolicy::Rewrite : PassPlayerPolicy::None;
}

/// Whether @p key of @p sub reads the pass's player. This is the single predicate the support check, the parse
/// rewrite and instantiate()/instantiateCard() share; `passPlayerKeys()` lists its keys.
bool passPlayerKey(const ScriptAbility &sub, const QString &key)
{
    return passPlayerPolicy(sub, key, false) != PassPlayerPolicy::None;
}

/// A key whose value names another ability of the same link: a FlipCoin's heads/win branch, an ImmediateTrigger's
/// Execute, a Branch side, a Vote's VoteSubAbility.
bool namesSubAbility(const QString &key)
{
    return key == QLatin1String("Execute") ||
           (key.endsWith(QLatin1String("SubAbility")) && key != QLatin1String("SubAbility"));
}

/// A TwoPiles' pile branch (`ChosenPile$` / `UnchosenPile$`): the handler runs it with the pile's own cards as the
/// remembered set, so `Remembered` / `IsRemembered` in the branch name the pile, not the pass's player or card.
bool namesPileBranch(const QString &api, const QString &key)
{
    return api == QLatin1String("TwoPiles") &&
           (key == QLatin1String("ChosenPile") || key == QLatin1String("UnchosenPile"));
}

/// The `Remembered` words a pile branch may read: the pile itself (no player or controller word).
bool pileBranchWords(const QString &text)
{
    static const QSet<QString> words = {"Remembered", "IsRemembered", "!IsRemembered"};
    const QStringList found = rememberedWords(text);
    return std::all_of(found.cbegin(), found.cend(), [](const QString &word) { return words.contains(word); });
}

/// A `ChoosePlayer | Choices$` player list the pass can offer: an `OpponentOf` form whose inner player is the
/// iteration's, or an `IsRemembered` filter. Over cards the pass frames a card, which no player filter matches; over
/// players it frames its own player, which is the remembered one Forge sets for the pass.
bool choosesFromIteration(const QString &value)
{
    const PlayerSpec spec = PlayerSpec::parse(value);
    switch (spec.kind) {
        case PlayerSpec::Kind::OpponentOf:
            return isRememberedPlayerForm(spec.innerForm);
        case PlayerSpec::Kind::IsRemembered:
            return true;
        default:
            return false;
    }
}

/// Inner keys whose value is a card set the iteration supplies (the iteration card is the remembered one).
bool namesIterationCard(const QString &key)
{
    // CloneTarget$ (Clone): the server turns the one remembered / imprinted card into a copy of the `Defined$` card
    // (copy_permanent_handler.cpp planFramedBecomer), so the framed iteration card is that card.
    static const QSet<QString> keys = {"AttachedTo",    "Object",      "ConditionDefined",
                                       "ValidCard",     "CardChoices", "TokenAttacking",
                                       "TokenBlocking", "DefinedName", "CloneTarget"};
    return keys.contains(key);
}

/// Inner keys that pick cards through a Defined word or a selector and so may read the iteration card as Remembered.
bool readsIterationCard(const QString &key)
{
    static const QSet<QString> keys = {"Defined",    "DefinedCards", "ValidCards", "Choices",
                                       "ChangeType", "ChangeValid",  "SacValid"};
    return keys.contains(key);
}

/// `RepeatTypesFrom$ <pool>`: the distinct card types among the pool's cards run the chain once each, the type
/// standing in for `ChosenType` while the pass runs. The pool is `Valid<Zone> <selector>` (a bare `Valid` is the
/// battlefield) or `ThisTurnCast_Card<narrowing>`, this turn's cast cards, whose `sharesCardTypeWith Remembered`
/// reads the chain's own remembered set.
void parseTypesFrom(const QString &text, RepeatEachPlan &plan, QStringList &reasons)
{
    const QString castBase = QStringLiteral("ThisTurnCast_Card");
    QString selector;
    if (text == castBase || text.startsWith(castBase + QLatin1Char('.'))) {
        plan.typesFromCast = true;
        selector = QStringLiteral("Card") + text.mid(castBase.size());
    } else {
        const qsizetype space = text.indexOf(QLatin1Char(' '));
        const QString head = space < 0 ? text : text.left(space);
        selector = space < 0 ? QString() : text.mid(space + 1).trimmed();
        QString zone;
        if (head == QLatin1String("Valid") || head == QLatin1String("ValidBattlefield")) {
            zone = QStringLiteral("table");
        } else if (head == QLatin1String("ValidGraveyard")) {
            zone = QStringLiteral("grave");
        } else if (head == QLatin1String("ValidHand")) {
            zone = QStringLiteral("hand");
        } else if (head == QLatin1String("ValidLibrary")) {
            zone = QStringLiteral("deck");
        } else if (head == QLatin1String("ValidExile")) {
            zone = QStringLiteral("rfg");
        }
        if (zone.isEmpty()) {
            reasons << QStringLiteral("param:RepeatEach.RepeatTypesFrom:%1").arg(text);
            return;
        }
        plan.zones = QStringList{zone};
    }
    if (selector.isEmpty()) {
        reasons << QStringLiteral("param:RepeatEach.RepeatTypesFrom:%1").arg(text);
        return;
    }
    plan.typesValid = selector;
    for (const QString &part : ValidSelector::parse(selector).unsupported) {
        reasons << QStringLiteral("valid:") + part;
    }
}

bool parseAmount(const QString &text, RepeatEachPlan::Amount &out)
{
    static const QRegularExpression shape(
        QStringLiteral("^PlayerCountRemembered\\$(LifeTotal|CardsInHand|CardsInLibrary|CardsInGraveyard)"
                       "(?:/(HalfUp|HalfDown|ThirdUp|ThirdDown))?$"));
    const QRegularExpressionMatch m = shape.match(text.trimmed());
    if (!m.hasMatch()) {
        return false;
    }
    out.stat = m.captured(1);
    out.round = m.captured(2);
    return true;
}

bool parseCountAmount(const QString &text,
                      const QMap<QString, QString> &svars,
                      RepeatEachPlan::Amount &out,
                      int depth = 0);

/// An amount (`X`, or signed: `-X`) whose SVar counts the iteration player's own counters
/// (`PlayerCountRemembered$Counters.Poison`).
bool namesRememberedPlayerCounters(const QString &value, const QMap<QString, QString> &svars)
{
    QString name = value.trimmed();
    if (name.startsWith(QLatin1Char('-')) || name.startsWith(QLatin1Char('+'))) {
        name.remove(0, 1);
    }
    return svars.value(name).trimmed().startsWith(QLatin1String("PlayerCountRemembered$Counters."));
}

/// The SVars a per-iteration count may name in its math. One that reads the chain's own remembered, targeted or
/// chosen state is not the iteration's, so it is left out and CountExpr refuses the expression that names it - unless
/// it is itself a count of the iteration player's cards, which is rewritten the same way and kept.
QMap<QString, QString> iterationSvars(const QMap<QString, QString> &svars, int depth = 0)
{
    static const QRegularExpression chainState(QStringLiteral("Remember|Target|Trigger|Chosen|Imprint"));
    QMap<QString, QString> out;
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        if (!chainState.match(it.value()).hasMatch()) {
            out.insert(it.key(), it.value());
            continue;
        }
        RepeatEachPlan::Amount operand;
        if (depth < 2 && parseCountAmount(it.value(), svars, operand, depth + 1)) {
            out.insert(it.key(), operand.stat);
        }
    }
    return out;
}

/// True when a rewritten selector still names the chain's remembered, targeted, chosen or imprinted state rather than
/// the iteration's own object (the `TargetedPlayer*` forms are the rewrite of the iteration player itself).
bool namesChainState(const QString &selector)
{
    static const QRegularExpression chainState(
        QStringLiteral("Remember|Target|Trigger|Chosen|Imprint|Defend|Source|AttachedBy|EquippedBy|EnchantedBy"));
    QString rest = selector;
    // Every `TargetedPlayer*` word is the rewrite of the iteration player itself.
    static const QRegularExpression targetedPlayer(QStringLiteral("!?TargetedPlayer[A-Za-z]*"));
    rest.remove(targetedPlayer);
    return chainState.match(rest).hasMatch();
}

/// A math suffix CountExpr can read: the literal ops, and the ones whose operand is an integer or an SVar name.
const QRegularExpression &mathSuffix()
{
    static const QRegularExpression shape(QStringLiteral(
        "^(?:/(?:Twice|Thrice|HalfUp|HalfDown|ThirdUp|ThirdDown|(?:Plus|Minus|Times|LimitMax|LimitMin|DivideEvenlyUp|"
        "DivideEvenlyDown)"
        "\\.(?:\\d+|[A-Za-z_][A-Za-z0-9_]*)))*$"));
    return shape;
}

/// REPEAT-COUNTS: a count read once per iteration, of the cards of the player the iteration is on. `Remembered`
/// player words are rewritten to the targeted-player forms the resolver hands the count: `RememberedPlayerCtrl` (and
/// the bare `RememberedPlayer`/`Player.IsRemembered`) become `TargetedPlayerCtrl`/`TargetedPlayer`, a graveyard is
/// read from its owner's side (`TargetedPlayer$ValidGraveyard <sel>.YouOwn`), and a hand only exposes its size
/// (`ValidHand Card.TargetedPlayerOwn`). @p text is the SVar's text. The words left over must be ones CountExpr can
/// judge: none may name another player or card of the chain. Named math operands are read from @p svars when that SVar
/// itself reads no chain state.
bool parseCountAmount(const QString &text, const QMap<QString, QString> &svars, RepeatEachPlan::Amount &out, int depth)
{
    const QString all = text.trimmed();
    // REPEAT-HISTORY: the iteration player's own turn history ("loses life equal to the life they lost this turn").
    static const QRegularExpression history(QStringLiteral(
        "^PlayerCountRemembered\\$(LifeLostThisTurn|CardsDrawn)((?:/(?:Twice|Thrice|HalfUp|HalfDown))*)$"));
    if (const QRegularExpressionMatch h = history.match(all); h.hasMatch()) {
        out.stat = QStringLiteral("TargetedPlayer$") + h.captured(1) + h.captured(2);
        out.count = true;
        return CountExpr::parse(out.stat, {}).isSupported();
    }
    // REPEAT-IMPRINTED-OWNER: a card stat summed over the source's imprinted cards the iteration player owns (Kefka,
    // Dancing Mad's `Card.IsImprinted+OwnedBy Remembered$CardManaCost`). The iteration player stands in for the
    // targeted one, so the sum reads `OwnedBy Targeted` over the imprinted list.
    static const QRegularExpression imprintedOwned(
        QStringLiteral("^Count\\$ValidAll Card\\.IsImprinted\\+OwnedBy (?:Remembered|Player\\.IsRemembered)\\$"
                       "(CardManaCost|CardPower|CardToughness)$"));
    if (const QRegularExpressionMatch m = imprintedOwned.match(all); m.hasMatch()) {
        out.stat = QStringLiteral("Imprinted$Valid Card.OwnedBy Targeted$") + m.captured(1);
        out.count = true;
        return CountExpr::parse(out.stat, {}).isSupported();
    }
    const qsizetype space = all.indexOf(QLatin1Char(' '));
    if (space <= 0) {
        return false;
    }
    const QString head = all.left(space);
    QString selector = all.mid(space + 1);
    QString math;
    if (const qsizetype slash = selector.indexOf(QLatin1Char('/')); slash >= 0) {
        math = selector.mid(slash);
        selector = selector.left(slash);
    }
    // A `$` past the head names a card property summed over the count (`...$CardPower`): not a plain count.
    if (selector.contains(QLatin1Char('$')) || !mathSuffix().match(math).hasMatch()) {
        return false;
    }
    if (head != QLatin1String("Count$Valid") && head != QLatin1String("Count$ValidGraveyard") &&
        head != QLatin1String("Count$ValidHand") && head != QLatin1String("Count$ValidLibrary") &&
        head != QLatin1String("PlayerCountRemembered$Valid")) {
        return false;
    }
    const bool graveyard = head == QLatin1String("Count$ValidGraveyard");
    const bool hand = head == QLatin1String("Count$ValidHand");
    const bool library = head == QLatin1String("Count$ValidLibrary");
    const bool playerCount = head == QLatin1String("PlayerCountRemembered$Valid");
    // A graveyard is read from its owner's side, with no source card among its cards.
    static const QRegularExpression viewpoint(QStringLiteral("You|Opp|Self|Other"));
    QStringList counted;
    for (const QString &alternative : selector.split(QLatin1Char(','))) {
        QString part = alternative.trimmed();
        if (!playerCount && !part.contains(QLatin1String("RememberedPlayer"))) {
            return false;
        }
        part.replace(QLatin1String("RememberedPlayer"), QLatin1String("TargetedPlayer"));
        part.replace(QLatin1String("Player.IsRemembered"), QLatin1String("TargetedPlayer"));
        if (playerCount) {
            // "the remembered player's cards": the iteration player stands in for "you" in the selector.
            part.replace(QLatin1String("YouCtrl"), QLatin1String("TargetedPlayerCtrl"));
        }
        if (hand) {
            // Only the size of a hand is public: a plain card selector reads it as that player's own cards.
            if (part != QLatin1String("Card.TargetedPlayerCtrl")) {
                return false;
            }
            counted << QStringLiteral("Card.TargetedPlayerOwn");
            continue;
        }
        if (library) {
            // A library is all its owner's, so its size is read as that player's own cards (the CountExpr's
            // TargetedPlayer library form). `Card.TargetedPlayerOwn` is the same read already written that way.
            if (part != QLatin1String("Card.TargetedPlayerCtrl") && part != QLatin1String("Card.TargetedPlayerOwn")) {
                return false;
            }
            counted << QStringLiteral("Card.TargetedPlayerOwn");
            continue;
        }
        QString base = part.section(QLatin1Char('.'), 0, 0);
        QStringList props = part.section(QLatin1Char('.'), 1).split(QLatin1Char('+'));
        if (graveyard) {
            // Read as the targeted player's graveyard, whose cards are all theirs.
            props.removeAll(QStringLiteral("TargetedPlayerCtrl"));
            const QString rest = base + QLatin1Char('.') + props.join(QLatin1Char('+'));
            if (namesChainState(rest) || viewpoint.match(rest).hasMatch()) {
                return false;
            }
            props << QStringLiteral("YouOwn");
        } else if (namesChainState(part)) {
            return false;
        }
        counted << (props.isEmpty() ? base : base + QLatin1Char('.') + props.join(QLatin1Char('+')));
    }
    if (counted.isEmpty()) {
        return false;
    }
    out.stat = (graveyard ? QStringLiteral("TargetedPlayer$ValidGraveyard ")
                : hand    ? QStringLiteral("Count$ValidHand ")
                : library ? QStringLiteral("Count$ValidLibrary ")
                          : QStringLiteral("Count$Valid ")) +
               counted.join(QLatin1Char(',')) + math;
    out.count = true;
    return CountExpr::parse(out.stat, iterationSvars(svars, depth)).isSupported();
}

/// The per-iteration amount a link's value names: a whole count expression first (the iteration player standing in
/// for the remembered one), then a plain player stat (`PlayerCountRemembered$LifeTotal/ThirdUp`). A failed count read
/// leaves nothing behind in @p out.
bool parseIterationAmount(const QString &text, const QMap<QString, QString> &svars, RepeatEachPlan::Amount &out)
{
    {
        RepeatEachPlan::Amount counted;
        if (parseCountAmount(text, svars, counted)) {
            out = counted;
            return true;
        }
    }
    RepeatEachPlan::Amount stat;
    if (parseAmount(text, stat)) {
        out = stat;
        return true;
    }
    return false;
}

/// Whether a link after @p loop (its `SubAbility$` chain) reads `Remembered`, which holds what the passes remembered.
bool readsRememberedAfter(const ScriptAbility &loop, const QMap<QString, QString> &svars)
{
    QSet<QString> seen;
    QString next = loop.param(QStringLiteral("SubAbility")).trimmed();
    while (!next.isEmpty() && !seen.contains(next)) {
        seen.insert(next);
        const ScriptAbility after = ScriptAbility::parse(svars.value(next));
        if (!after.isValid()) {
            return false; // the chain stays unsupported there
        }
        if (after.api != QLatin1String("Cleanup")) {
            for (const auto &param : after.params) {
                if (param.second.contains(QLatin1String("Remembered"))) {
                    return true;
                }
            }
        }
        next = after.param(QStringLiteral("SubAbility")).trimmed();
    }
    return false;
}

bool takesCountAmount(const QString &api, const QString &key)
{
    return (api == QLatin1String("LoseLife") && key == QLatin1String("LifeAmount")) ||
           (api == QLatin1String("GainLife") && key == QLatin1String("LifeAmount")) ||
           (api == QLatin1String("SetLife") && key == QLatin1String("LifeAmount")) ||
           (api == QLatin1String("DealDamage") && key == QLatin1String("NumDmg")) ||
           (api == QLatin1String("Sacrifice") && key == QLatin1String("Amount")) ||
           (api == QLatin1String("Token") && key == QLatin1String("TokenAmount")) ||
           // T5A-REPEATEACH-AMOUNTS: the same per-iteration count, read as a plain whole number by these links too
           (api == QLatin1String("Draw") && key == QLatin1String("NumCards")) ||
           (api == QLatin1String("Mill") && key == QLatin1String("NumCards")) ||
           (api == QLatin1String("Discard") && key == QLatin1String("NumCards")) ||
           (api == QLatin1String("DamageAll") && key == QLatin1String("NumDmg")) ||
           (api == QLatin1String("PutCounter") && key == QLatin1String("CounterNum")) ||
           (api == QLatin1String("Dig") && key == QLatin1String("DigNum")) ||
           (api == QLatin1String("Mana") && key == QLatin1String("Amount")) ||
           (api == QLatin1String("PeekAndReveal") && key == QLatin1String("PeekAmount")) ||
           (api == QLatin1String("ChooseCard") && key == QLatin1String("Amount")) ||
           (api == QLatin1String("ChangeZone") && key == QLatin1String("ChangeNum")) ||
           // T8-264: a ChooseNumber bound is the pass player's count, read when the pass is planned.
           (api == QLatin1String("ChooseNumber") && key == QLatin1String("Max")) ||
           // T8-355: the tap-any-number pool size, read per pass like the other counts.
           (api == QLatin1String("Tap") && key == QLatin1String("ChoiceAmount"));
}

/// T8-599 SELF-COUNT-CAP: `ChangeNum$ X` where X counts exactly the cards the link itself picks from: the count's
/// zone is the link's `Origin$`, every type word is one of its `ChangeType$` alternatives, and the counted player is
/// the link's `DefinedPlayer$ Remembered` (the pass player). The number is only a cap ("any number" is the rule
/// text), and the chooser sees their own hand or graveyard, so the link is planned with no cap (`ChangeNum$ All`)
/// instead of baking a count that would need a hidden zone.
bool countsOwnCandidates(const ScriptAbility &sub,
                         const QString &key,
                         const QString &value,
                         const QMap<QString, QString> &svars)
{
    if (sub.api != QLatin1String("ChangeZone") || key != QLatin1String("ChangeNum") ||
        !isRememberedPlayerForm(sub.param(QStringLiteral("DefinedPlayer")))) {
        return false;
    }
    const QString origin = sub.param(QStringLiteral("Origin")).trimmed();
    const QString text = svars.value(value.trimmed(), value).trimmed();
    const qsizetype space = text.indexOf(QLatin1Char(' '));
    if (space <= 0 || origin.isEmpty() || origin.contains(QLatin1Char(','))) {
        return false;
    }
    static const QMap<QString, QString> zoneOf = {{QStringLiteral("Count$ValidHand"), QStringLiteral("Hand")},
                                                  {QStringLiteral("Count$ValidGraveyard"), QStringLiteral("Graveyard")},
                                                  {QStringLiteral("Count$Valid"), QStringLiteral("Battlefield")},
                                                  {QStringLiteral("Count$ValidLibrary"), QStringLiteral("Library")},
                                                  {QStringLiteral("Count$ValidExile"), QStringLiteral("Exile")}};
    const QString zone = zoneOf.value(text.left(space));
    const QString selector = text.mid(space + 1).trimmed();
    if (zone.isEmpty() || zone != origin || selector.isEmpty() || selector.contains(QLatin1Char('$')) ||
        selector.contains(QLatin1Char('/'))) {
        return false;
    }
    // The type words of one alternative, without the player word: `Card.RememberedPlayerCtrl+ChosenType` is
    // `Card+ChosenType`.
    const auto words = [](const QString &alternative) {
        QString all = alternative;
        all.replace(QLatin1Char('+'), QLatin1Char('.'));
        QStringList parts = all.split(QLatin1Char('.'), Qt::SkipEmptyParts);
        parts.removeAll(QStringLiteral("RememberedPlayerCtrl"));
        parts.removeAll(QStringLiteral("RememberedPlayerOwn"));
        parts.sort();
        return parts.join(QLatin1Char('.'));
    };
    QStringList counted;
    for (const QString &alternative : selector.split(QLatin1Char(','))) {
        const QString trimmed = alternative.trimmed();
        if (trimmed.contains(QLatin1Char('!')) || (!trimmed.contains(QLatin1String("RememberedPlayerCtrl")) &&
                                                   !trimmed.contains(QLatin1String("RememberedPlayerOwn")))) {
            return false;
        }
        counted << words(trimmed);
    }
    QStringList picked;
    for (const QString &alternative : sub.param(QStringLiteral("ChangeType")).split(QLatin1Char(','))) {
        if (!alternative.trimmed().isEmpty()) {
            picked << words(alternative);
        }
    }
    if (picked.isEmpty()) {
        picked << QStringLiteral("Card");
    }
    counted.sort();
    picked.sort();
    return counted == picked;
}

/// REPEAT-REMEMBERED-AMOUNT: an amount that the resolver works out from the remembered set while it plans the link
/// (`Remembered$Amount`, `Count$RememberedSize`, optionally with literal math). The chain's own earlier links fill that
/// set, so the amount is left as written instead of being read when the iteration is set up.
bool rememberedAmountText(const QString &text)
{
    static const QRegularExpression shape(QStringLiteral(
        "^(?:Remembered\\$(?:Amount|Number)|Count\\$RememberedSize)"
        "((?:/(?:Twice|Thrice|HalfUp|HalfDown|(?:Plus|Minus|Times|LimitMax|LimitMin|DivideEvenlyUp|DivideEvenlyDown)"
        "\\.\\d+))*)$"));
    return shape.match(text.trimmed()).hasMatch();
}

/// A numeric parameter a link works out from its amount text when the link is planned, so a remembered amount may be
/// left to it.
bool takesDeferredAmount(const QString &api, const QString &key)
{
    static const QHash<QString, QStringList> keys = {
        {"Draw", {"NumCards"}},       {"Mill", {"NumCards"}},     {"LoseLife", {"LifeAmount"}},
        {"GainLife", {"LifeAmount"}}, {"DealDamage", {"NumDmg"}}, {"Discard", {"NumCards"}},
        {"Sacrifice", {"Amount"}},    {"Token", {"TokenAmount"}}, {"Repeat", {"MaxRepeat"}},
        {"Mana", {"Amount"}},
    };
    return keys.value(api).contains(key);
}

/// True when a link of the flattened chain leaves an amount to the remembered set (see rememberedAmountText()).
bool chainReadsRemembered(const QString &head, const QMap<QString, QString> &svars)
{
    QSet<QString> seen;
    for (QString name = head; !name.isEmpty() && !seen.contains(name);) {
        seen.insert(name);
        const ScriptAbility sub = ScriptAbility::parse(svars.value(name));
        if (!sub.isValid()) {
            return false;
        }
        for (const auto &[key, value] : sub.params) {
            if (key == QLatin1String("SubAbility")) {
                continue;
            }
            const QString text = value.trimmed();
            if (rememberedAmountText(text) || rememberedAmountText(svars.value(text))) {
                return true;
            }
        }
        name = sub.param(QStringLiteral("SubAbility")).trimmed();
    }
    return false;
}

/// The selector of a count parseCountAmount() wrote.
QString countedSelector(const RepeatEachPlan::Amount &amount)
{
    return amount.stat.section(QLatin1Char(' '), 1).section(QLatin1Char('/'), 0, 0);
}

/// A token enters the battlefield only, and a ChooseCard pick only remembers the cards it picked (it moves none): a
/// count of graveyard cards doesn't read anything either writes.
bool leavesGraveyardAlone(const RepeatEachPlan::Amount &amount, const ScriptAbility &sub)
{
    return (sub.api == QLatin1String("Token") || sub.api == QLatin1String("ChooseCard")) &&
           amount.stat.startsWith(QLatin1String("TargetedPlayer$ValidGraveyard "));
}

/// t8-980: a count that reads only the battlefield and the command zone (Imposing Grandeur's greatest commander mana
/// value) is not changed by a discard, which moves hand cards to the graveyard, so reading it before the pass's
/// Discard gives the same answer as reading it after.
bool leavesBoardAndCommandAlone(const RepeatEachPlan::Amount &amount, const ScriptAbility &sub)
{
    return sub.api == QLatin1String("Discard") &&
           (amount.stat.startsWith(QLatin1String("Count$ValidBattlefield,Command ")) ||
            amount.stat.startsWith(QLatin1String("Count$ValidCommand ")));
}

/// A count of the iteration player's own cards on the battlefield: the plan reads `RememberedPlayerCtrl` as
/// `TargetedPlayerCtrl`, and the resolver hands the count that pass's player. Each pass is planned before it runs,
/// so a link of the same pass that changes only that player's cards runs after the read.
bool iterationScopedCount(const RepeatEachPlan::Amount &amount)
{
    return amount.count && amount.stat.startsWith(QLatin1String("Count$Valid ")) &&
           amount.stat.contains(QLatin1String("TargetedPlayerCtrl"));
}

/// True when @p sub acts on the iteration player alone: Defined$/UnlessPayer$ (or a key the iteration supplies the
/// player for) names that player, which the parser wrote as the remembered player, or the cards it picks are all that
/// player's (`CardChoices$ ...RememberedPlayerCtrl`).
bool actsOnIterationPlayer(const ScriptAbility &sub)
{
    for (const auto &[key, value] : sub.params) {
        if (passPlayerKey(sub, key) && value.trimmed() == QLatin1String(kRememberedPlayer)) {
            return true;
        }
        if (readsIterationPlayerSelector(key) && value.contains(QLatin1String("RememberedPlayerCtrl")) &&
            !value.contains(QLatin1String("!RememberedPlayerCtrl"))) {
            return true;
        }
    }
    return false;
}

/// #2451: the link that keeps the server from asking the Discard or Sacrifice at @p index of a pass over players, by
/// its API name in lower case; empty when the pick can be asked. A pass is planned before any of its links run and a
/// loop never pauses, so the server refuses a Discard once that player's hand has changed and a Sacrifice once their
/// board has (`prompt:after-*`, server_card_effects.cpp; keep the two in step). It keeps the changes per player for a
/// Discard or Sacrifice only: every other link counts for all players, so it also stops the pick of the next pass.
/// A link with a condition of its own may do nothing and then stops no pick, so it is passed over (Natural Balance:
/// a player searches only when they control too few lands).
QString pickBlockedBy(const QList<ScriptAbility> &chain, int index)
{
    const ScriptAbility &pick = chain.at(index);
    const bool discard = pick.api == QLatin1String("Discard");
    if ((!discard && pick.api != QLatin1String("Sacrifice")) || unpromptedPick(LinkGate::without(pick))) {
        return {};
    }
    static const QSet<QString> boardChangers = {"ChangeZone", "Destroy",   "DestroyAll", "Token",
                                                "DealDamage", "DamageAll", "Sacrifice"};
    for (int i = 0; i < chain.size(); ++i) {
        const ScriptAbility &other = chain.at(i);
        if (LinkGate::parse(other).present || other.has(QStringLiteral("ConditionCheckSVar"))) {
            continue;
        }
        if (!discard && linkfacts::selectorSkipsBasicLands(pick.param(QStringLiteral("SacValid")),
                                                           linkfacts::basicLandsMoved(other))) {
            continue; // T8-816: it returns basic lands this pick can't choose (the server checks the cards moved)
        }
        const EffectCheck *registered = EffectRegistry::instance().find(other.api);
        const bool changes = discard
                                 ? other.api == QLatin1String("ChangeZone") || other.api == QLatin1String("Discard") ||
                                       (registered && registered->changesHand)
                                 : boardChangers.contains(other.api) || (registered && registered->changesBoard);
        const bool passPlayerOnly = other.api == pick.api && other.param(QStringLiteral("Defined")).trimmed() ==
                                                                 QLatin1String(kRememberedPlayer);
        if (changes && i != index && (i < index || !passPlayerOnly)) {
            return other.api.toLower();
        }
    }
    return {};
}

/// The turn-history facts a count reads: a LoseLife changes the life lost, a Draw the cards drawn.
linkfacts::Facts historyFacts(const RepeatEachPlan::Amount &amount)
{
    linkfacts::Facts facts;
    if (amount.stat.startsWith(QLatin1String("TargetedPlayer$LifeLostThisTurn"))) {
        facts.bits |= linkfacts::Life;
    } else if (amount.stat.startsWith(QLatin1String("TargetedPlayer$CardsDrawn"))) {
        facts.bits |= linkfacts::Hand | linkfacts::Library;
    }
    return facts;
}

/// T8-991: a Draw of the iteration player's own with a count the plan knows (a number, or the remembered amount) is
/// a draw the resolver adds to the turn history it reads for that player (`drawnThisTurnDelta`), so it does not make a
/// `CardsDrawn` count stale (Molten Psyche's damage after each player's draw).
bool drawKeepsHistoryCount(const ScriptAbility &sub, const QMap<QString, QString> &svars)
{
    if (sub.api != QLatin1String("Draw") ||
        sub.param(QStringLiteral("Defined")).trimmed() != QLatin1String(kRememberedPlayer)) {
        return false;
    }
    bool counted = false;
    for (const auto &[key, value] : sub.params) {
        if (isIgnoredParam(key) || key == QLatin1String("Defined") || key == QLatin1String("SubAbility")) {
            continue;
        }
        if (key != QLatin1String("NumCards")) {
            return false;
        }
        bool number = false;
        const QString text = value.trimmed();
        text.toInt(&number);
        counted = number || (svars.contains(text) && svars.value(text).trimmed() == QLatin1String("Remembered$Amount"));
        if (!counted) {
            return false;
        }
    }
    return counted;
}

linkfacts::Reads countReads(const RepeatEachPlan::Amount &amount, bool earlierLinks = false)
{
    linkfacts::Reads reads;
    reads.facts = linkfacts::selectorFacts(countedSelector(amount));
    reads.facts.bits |=
        amount.stat.startsWith(QLatin1String("Count$")) ? linkfacts::Members | linkfacts::Control : linkfacts::Other;
    // The turn history changes with life and draws: a LoseLife or Draw before the count disturbs it.
    if (earlierLinks) {
        reads.facts.add(historyFacts(amount));
    }
    return reads;
}

/// What a player-stat amount (`PlayerCountRemembered$LifeTotal | CardsInHand | CardsInLibrary | CardsInGraveyard`)
/// reads. Such an amount is worked out when the pass is planned, before the pass runs, so only a link ahead of it
/// in the same pass can make it stale.
linkfacts::Facts playerStatFacts(const QString &stat)
{
    linkfacts::Facts facts;
    if (stat == QLatin1String("LifeTotal")) {
        facts.bits = linkfacts::Life;
    } else if (stat == QLatin1String("CardsInHand")) {
        facts.bits = linkfacts::Hand;
    } else if (stat == QLatin1String("CardsInLibrary")) {
        facts.bits = linkfacts::Library;
    } else {
        facts.bits = linkfacts::Other; // a graveyard's contents
    }
    return facts;
}

/// +1 when the link runs only if its spell was kicked (`Condition$ Kicked`), -1 when only if it was not (a
/// `ConditionCheckSVar$` on `Count$TimesKicked` compared `EQ0`), 0 otherwise. Opposite gates exclude each other.
int kickGate(const ScriptAbility &link, const QMap<QString, QString> &svars)
{
    if (link.param(QStringLiteral("Condition")).trimmed() == QLatin1String("Kicked") &&
        !link.has(QStringLiteral("ConditionCheckSVar"))) {
        return 1;
    }
    const QString check = link.param(QStringLiteral("ConditionCheckSVar")).trimmed();
    if (!check.isEmpty() && !link.has(QStringLiteral("Condition")) &&
        svars.value(check).trimmed() == QLatin1String("Count$TimesKicked") &&
        link.param(QStringLiteral("ConditionSVarCompare")).trimmed() == QLatin1String("EQ0")) {
        return -1;
    }
    return 0;
}

/// True when a link before @p index of the pass writes what the player-stat amount at @p index reads (Pox: the
/// discard after the life loss is fine, the life loss writes only life).
bool earlierLinkDisturbsStat(int index,
                             const QString &stat,
                             const QList<ScriptAbility> &chain,
                             const ScriptAbility &self,
                             const QMap<QString, QString> &svars)
{
    linkfacts::Reads reads;
    reads.facts = playerStatFacts(stat);
    linkfacts::Writes before;
    for (int i = 0; i < index && i < chain.size(); ++i) {
        // AFTER-EFFECT: a link gated on "not kicked" never runs when this one (gated on "kicked") does, so its
        // writes cannot make a stat read for the kicked case stale (Maddening Cacophony's two mills).
        if (kickGate(chain.at(i), svars) * kickGate(self, svars) < 0) {
            continue;
        }
        before.add(chain.at(i));
    }
    return linkfacts::conflicts(reads, before);
}

/// What a count left to the resolver (T8-439) reads. Its text is kept as written, so a count of another zone
/// (`Count$ValidGraveyard ...`) is that zone's contents too, which countReads() only sees in the rewritten forms.
linkfacts::Reads deferredCountReads(const RepeatEachPlan::Amount &amount)
{
    linkfacts::Reads reads = countReads(amount);
    // A remembered LKI list holds last-known values: a link that changes the cards (counters, pump, a move) does
    // not change what the list records, so only a write to the remembered set itself disturbs it.
    if (amount.stat.startsWith(QLatin1String("RememberedLKI$"))) {
        reads.facts = linkfacts::Facts();
        reads.facts.bits = linkfacts::Other;
        return reads;
    }
    const QString head = amount.stat.section(QLatin1Char(' '), 0, 0);
    // T8-610: the revealed cards the pass player holds (Kamahl's Summons) are in a hand: only a write to a hand
    // changes them, not a token entering the battlefield.
    if (amount.stat == QLatin1String("Count$ValidHand Card.IsRemembered+RememberedPlayerCtrl")) {
        reads.facts = linkfacts::Facts();
        reads.facts.bits = linkfacts::Hand;
        return reads;
    }
    if (head == QLatin1String("Count$ValidHand")) {
        reads.facts.bits |= linkfacts::Hand;
    } else if (head == QLatin1String("Count$ValidLibrary")) {
        reads.facts.bits |= linkfacts::Library;
    } else if (head.startsWith(QLatin1String("Count$Valid")) && head != QLatin1String("Count$Valid") &&
               head != QLatin1String("Count$ValidBattlefield")) {
        reads.facts.bits |= linkfacts::Other;
    }
    // A card's own stat (`Remembered$CardPower/Plus.1`, a sum or greatest power or toughness) reads its power,
    // toughness and the counters that change them: a Pump or PutCounter before it in the pass makes it stale too.
    static const QRegularExpression ptStat(
        QStringLiteral("CardPower|CardToughness|CardSumPT|CardCounters|SumPower|SumToughness|"
                       "GreatestPower|GreatestToughness"));
    if (!amount.stat.startsWith(QLatin1String("Count$")) && ptStat.match(amount.stat).hasMatch()) {
        reads.facts.bits |= linkfacts::Power | linkfacts::Counters;
    }
    return reads;
}

/// A count left to the resolver that reads only the pass player's own permanents: every alternative of a plain
/// `Count$Valid` names `RememberedPlayerCtrl` (not its negation), as iterationScopedCount() asks of a baked count.
bool deferredScopedCount(const RepeatEachPlan::Amount &amount)
{
    if (!amount.stat.startsWith(QLatin1String("Count$Valid "))) {
        return false;
    }
    for (const QString &alternative : countedSelector(amount).split(QLatin1Char(','))) {
        if (!alternative.contains(QLatin1String("RememberedPlayerCtrl")) ||
            alternative.contains(QLatin1String("!RememberedPlayerCtrl"))) {
            return false;
        }
    }
    return true;
}

/// The links that run before @p link in the same chain, as far as the SVars tell: whatever reaches it through
/// `SubAbility$`. (The face's own ability line is not among the SVars; the resolver checks the links it really ran.)
QList<ScriptAbility> linksBefore(const ScriptAbility &link, const QMap<QString, QString> &svars)
{
    const QString key = QStringLiteral("RepeatSubAbility");
    QMap<QString, ScriptAbility> links;
    QStringList pending;
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        const ScriptAbility parsed = ScriptAbility::parse(it.value());
        if (!parsed.isValid()) {
            continue;
        }
        links.insert(it.key(), parsed);
        if (parsed.api == link.api && parsed.param(key).trimmed() == link.param(key).trimmed()) {
            pending << it.key();
        }
    }
    QList<ScriptAbility> before;
    QSet<QString> seen(pending.cbegin(), pending.cend());
    while (!pending.isEmpty()) {
        const QString name = pending.takeFirst();
        for (auto it = links.cbegin(); it != links.cend(); ++it) {
            if (it->param(QStringLiteral("SubAbility")).trimmed() == name && !seen.contains(it.key())) {
                seen.insert(it.key());
                pending << it.key();
                before << it.value();
            }
        }
    }
    return before;
}

/// @p before with the body chain of every earlier player loop (`RepeatEach | RepeatPlayers$`) added: the server expands
/// those bodies into the resolve's links before the loop marker, so a dig in such a body imprints before the marker
/// (Guff Rewrites History). A loop over cards or types is not expanded that way and adds nothing.
QList<ScriptAbility> withPlayerLoopBodies(const QList<ScriptAbility> &before, const QMap<QString, QString> &svars)
{
    QList<ScriptAbility> all = before;
    for (const ScriptAbility &link : before) {
        if (link.api != QLatin1String("RepeatEach") || !link.has(QStringLiteral("RepeatPlayers"))) {
            continue;
        }
        QString name = link.param(QStringLiteral("RepeatSubAbility")).trimmed();
        QSet<QString> seen;
        while (!name.isEmpty() && !seen.contains(name) && svars.contains(name)) {
            seen.insert(name);
            const ScriptAbility body = ScriptAbility::parse(svars.value(name));
            if (!body.isValid()) {
                break;
            }
            all << body;
            name = body.param(QStringLiteral("SubAbility")).trimmed();
        }
    }
    return all;
}

/// How a `RepeatCards$` selector uses the resolve's memory.
enum class PoolMemory
{
    None,       ///< judged from the board when the chain is expanded
    Remembered, ///< every alternative asks for a remembered card (`IsRemembered`, `greatestRememberedCMC`)
    Imprinted,  ///< every alternative asks for an imprinted card (`Card.IsImprinted`): this resolve's dig finds
    Unreadable, ///< asks about the memory in another way: nothing answers it for this loop
};

PoolMemory poolMemoryOf(const QString &valid)
{
    static const QSet<QString> member = {"Remembered", "IsRemembered", "greatestRememberedCMC"};
    static const QSet<QString> other = {"!Remembered",  "!IsRemembered",     "!greatestRememberedCMC",
                                        "!IsImprinted", "ChosenCard",        "ChosenCardStrict",
                                        "!ChosenCard",  "!ChosenCardStrict", "nonChosenCard"};
    bool everyMember = true;
    bool anyMember = false;
    bool anyImprinted = false;
    bool everyImprinted = true;
    for (const QString &alternative : valid.split(QLatin1Char(','))) {
        bool isMember = false;
        bool isImprinted = false;
        for (const QString &prop : alternative.section(QLatin1Char('.'), 1).split(QLatin1Char('+'))) {
            // Where the card is (`inZoneGraveyard`) is asked before the planned discard moves it.
            if (other.contains(prop.trimmed()) || prop.contains(QLatin1String("inZone"))) {
                return PoolMemory::Unreadable;
            }
            isMember = isMember || member.contains(prop.trimmed());
            isImprinted = isImprinted || prop.trimmed() == QLatin1String("IsImprinted");
        }
        anyImprinted = anyImprinted || isImprinted;
        everyImprinted = everyImprinted && isImprinted;
        everyMember = everyMember && isMember;
        anyMember = anyMember || isMember;
    }
    if (anyImprinted) {
        // Only a pool that is imprinted cards alone; mixing it with a remembered word stays unreadable.
        return everyImprinted && !anyMember ? PoolMemory::Imprinted : PoolMemory::Unreadable;
    }
    return !anyMember ? PoolMemory::None : everyMember ? PoolMemory::Remembered : PoolMemory::Unreadable;
}

/// True when the links before a loop remember cards by one of @p producers (`Api.Key`) and touch the remembered set in
/// no other way.
bool remembersOnlyBy(const QList<ScriptAbility> &earlier, const QSet<QString> &producers)
{
    bool produced = false;
    for (const ScriptAbility &link : earlier) {
        for (const auto &[key, value] : link.params) {
            if ((!key.startsWith(QLatin1String("Remember")) && !key.startsWith(QLatin1String("Forget")) &&
                 !key.startsWith(QLatin1String("ClearRemembered"))) ||
                value.trimmed().compare(QLatin1String("False"), Qt::CaseInsensitive) == 0) {
                continue;
            }
            // Forgetting the imprinted cards only narrows the set (Creeping Dread drops its controller's discard).
            if (link.api == QLatin1String("Bookkeeping") && key == QLatin1String("ForgetObjects") &&
                value.trimmed() == QLatin1String("Imprinted")) {
                continue;
            }
            if (!producers.contains(link.api + QLatin1Char('.') + key)) {
                return false;
            }
            produced = true;
        }
    }
    return produced;
}

/// Only a planned discard leaves its cards where the resolver can tell whose they will be (their owner's hand).
const QSet<QString> &discardProducers()
{
    static const QSet<QString> producers = {"Discard.RememberDiscarded"};
    return producers;
}

/// Taps leave the permanents on the battlefield under the same controller (T8-789).
const QSet<QString> &tappedProducers()
{
    static const QSet<QString> producers = {"TapAll.RememberTapped"};
    return producers;
}

/// The links whose remembered cards the resolver can loop over (its `rememberedRepeatBlocker` refuses any other).
/// The resolver also accepts votes, taps and tokens, which this check reads through other lists (tappedProducers,
/// the token and vote forms), so it differs on purpose; Destroy.RememberTargets is in both (Soul of Emancipation).
const QSet<QString> &loopProducers()
{
    static const QSet<QString> producers = {"Discard.RememberDiscarded", "Sacrifice.RememberSacrificed",
                                            "Destroy.RememberDestroyed", "DestroyAll.RememberDestroyed",
                                            "Destroy.RememberTargets"};
    return producers;
}

/// True when @p zones (server names) holds every zone a card an earlier link discarded may be in by the time the loop
/// runs: its graveyard, or wherever a replacement put it.
bool namesEveryLandingZone(const QStringList &zones)
{
    for (const char *zone : {"Battlefield", "Graveyard", "Exile", "Library", "Hand"}) {
        if (!zones.contains(ZoneMoveSpec::serverZoneName(QLatin1String(zone)))) {
            return false;
        }
    }
    return true;
}

/// `Remembered$CardPower | CardToughness | CardManaCost` (optionally `Count$` first): the card a RepeatEach over cards
/// is on, read when its iteration is planned.
bool parseCardAmount(const QString &text, RepeatEachPlan::Amount &out, bool imprinted)
{
    // Under `UseImprinted$ True` the pass imprints the iteration card, so `Imprinted$CardPower` reads that same card.
    static const QRegularExpression remembered(
        QStringLiteral("^(?:Count\\$)?Remembered\\$(CardPower|CardToughness|CardManaCost)$"));
    static const QRegularExpression imprint(
        QStringLiteral("^(?:Count\\$)?Imprinted\\$(CardPower|CardToughness|CardManaCost)$"));
    const QRegularExpressionMatch m = (imprinted ? imprint : remembered).match(text.trimmed());
    if (!m.hasMatch()) {
        return false;
    }
    out.stat = m.captured(1);
    out.card = true;
    return true;
}

/// `ChooseCard | Choices$` picking among the iteration player's cards: every alternative says whose
/// (`RememberedPlayerCtrl`, `ControlledBy Remembered`, or a `greatest...ControlledByRemembered` form, or `cmcEQX` with
/// X the greatest mana value among those same cards). Those words leave @p choices; @p greatest is `Power`, `CMC` or
/// empty. False when any alternative is another shape.
bool rememberedChoices(QString &choices, const QMap<QString, QString> &svars, QString &greatest)
{
    QStringList kept;
    QStringList measured; // the alternatives without cmcEQX, to compare with what X measures
    int index = 0;
    for (const QString &alternative : choices.split(QLatin1Char(','))) {
        const QString base = alternative.trimmed().section(QLatin1Char('.'), 0, 0);
        QStringList props;
        QStringList unmeasured;
        bool controlled = false;
        bool chained = false; // reads only the chain's own remembered cards (`IsRemembered`)
        QString most;
        for (const QString &prop :
             alternative.trimmed().section(QLatin1Char('.'), 1).split(QLatin1Char('+'), Qt::SkipEmptyParts)) {
            if (prop != QLatin1String("cmcEQX")) {
                unmeasured << prop;
            }
            if (prop == QLatin1String("RememberedPlayerCtrl") || prop == QLatin1String("ControlledBy Remembered") ||
                prop == QLatin1String("RememberedPlayerOwn") || prop == QLatin1String("!RememberedPlayerCtrl") ||
                prop == QLatin1String("!ControlledBy Remembered") || prop == QLatin1String("!RememberedPlayerOwn")) {
                controlled = true;
                props << prop;
            } else if (prop == QLatin1String("IsRemembered") || prop == QLatin1String("!IsRemembered")) {
                chained = true;
                props << prop;
            } else if (prop == QLatin1String("greatestPowerControlledByRemembered") &&
                       base == QLatin1String("Creature")) {
                controlled = true;
                most = QStringLiteral("Power");
            } else if (prop == QLatin1String("greatestCMC_CreatureControlledByRemembered") &&
                       base == QLatin1String("Creature")) {
                controlled = true;
                most = QStringLiteral("CMC");
            } else if (prop == QLatin1String("greatestCMC_NonLandPermanentControlledByRemembered") &&
                       base == QLatin1String("Permanent")) {
                controlled = true;
                most = QStringLiteral("CMC");
                props << QStringLiteral("nonLand");
            } else if (prop == QLatin1String("cmcEQX")) {
                most = QStringLiteral("CMC");
            } else if (prop.contains(QLatin1String("Remembered"))) {
                return false;
            } else {
                props << prop;
            }
        }
        if (!(controlled || chained) || (index++ > 0 && most != greatest)) {
            return false;
        }
        greatest = most;
        kept << (props.isEmpty() ? base : base + QLatin1Char('.') + props.join(QLatin1Char('+')));
        measured << base + QLatin1Char('.') + unmeasured.join(QLatin1Char('+'));
    }
    if (choices.contains(QLatin1String("cmcEQX"))) {
        static const QRegularExpression shape(QStringLiteral("^Count\\$Valid (.+)\\$GreatestCardManaCost$"));
        const QRegularExpressionMatch m = shape.match(svars.value(QStringLiteral("X")).trimmed());
        QStringList counted = m.captured(1).split(QLatin1Char(','));
        counted.sort();
        measured.sort();
        if (!m.hasMatch() || counted != measured) {
            return false;
        }
    }
    choices = kept.join(QLatin1Char(','));
    return true;
}

} // namespace

namespace
{

/// A GainControl whose `Choices$` names the iteration player's cards (`Creature.RememberedPlayerCtrl`, Seize the
/// Spotlight) is "the caster chooses one of that player's permanents, then takes it". The take has no pool of its own,
/// so the SVar is split into the pick the ChooseCard link already makes for the iteration player's cards (mandatory,
/// asked of the caster, nothing when the player has none) and a GainControl of the card it chose.
QMap<QString, QString> withGainControlPicksSplit(const QMap<QString, QString> &svars)
{
    QMap<QString, QString> out = svars;
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        const ScriptAbility sub = ScriptAbility::parse(it.value());
        if (!sub.isValid() || sub.api != QLatin1String("GainControl") || !sub.has(QStringLiteral("Choices")) ||
            sub.has(QStringLiteral("ValidTgts")) || sub.has(QStringLiteral("Defined")) ||
            !sub.param(QStringLiteral("Choices")).contains(QLatin1String("RememberedPlayerCtrl"))) {
            continue;
        }
        const QString pickName = it.key() + QStringLiteral("__Pick");
        QString take = QStringLiteral("DB$ GainControl | Defined$ ChosenCard");
        for (const auto &[key, value] : sub.params) {
            if (key != QLatin1String("Choices")) {
                take += QStringLiteral(" | %1$ %2").arg(key, value);
            }
        }
        out.insert(pickName, take);
        QString pick = QStringLiteral("DB$ ChooseCard | Defined$ You | Choices$ %1 | Mandatory$ True | SubAbility$ %2")
                           .arg(sub.param(QStringLiteral("Choices")).trimmed(), pickName);
        out.insert(it.key(), pick);
    }
    return out;
}

} // namespace

RepeatEachPlan RepeatEachPlan::parse(const ScriptAbility &link, const QMap<QString, QString> &originalSvars)
{
    const QMap<QString, QString> svars = withGainControlPicksSplit(originalSvars);
    RepeatEachPlan plan;
    QStringList &r = plan.reasons;
    if (!link.isValid() || link.api != QLatin1String("RepeatEach")) {
        r << QStringLiteral("api:RepeatEach");
        return plan;
    }
    static const QSet<QString> allowed = {
        "RepeatPlayers", "RepeatSubAbility", "SubAbility", "DamageMap", "ChangeZoneTable", "Cost", "RepeatCards",
        "RepeatTypesFrom", "DefinedCards", "Zone", "ChooseOrder", "Planeswalker", "Ultimate", "StartingWith",
        "UseImprinted", "ClearRemembered", "RepeatOptionalForEachPlayer", "AmountFromVotes",
        // `ClearRememberedBeforeLoop$ True`: read only over named players (checked below).
        "ClearRememberedBeforeLoop",
        // `NextTurnForEachPlayer$ True`: each pass's Effect starts on that player's next turn (checked below).
        "NextTurnForEachPlayer",
        // M374: `Optional$ True` is the caster's one "may" before the passes (the resolver's generic prompt).
        "Optional",
        // Forge's RepeatEachEffect reads neither: IsCurse is a marker on the card, PrecostDesc the cost's display text.
        "IsCurse", "PrecostDesc",
        // When the spell may be cast (Mirror Match), enforced where it is cast, not by the loop.
        "ActivationPhases",
        // Encore: where and how fast the keyword's ability is activated, read by the activation command.
        "ActivationZone", "SorcerySpeed"};
    for (const auto &[key, value] : link.params) {
        if (key.endsWith(QLatin1String("Description")) || key.startsWith(QLatin1String("AI"))) {
            continue;
        }
        if (key == QLatin1String("RepeatOptionalMessage")) {
            continue; // the text of the per-player question; the question itself is RepeatOptionalForEachPlayer
        }
        if (key == QLatin1String("OptionPrompt")) {
            continue; // the text of the optional question; the question itself is Optional/RepeatOptionalForEachPlayer
        }
        // PER-API routing: the link's own target is picked in the zones the shared reader routes for RepeatEach.
        if (key == QLatin1String("TgtZone") && targetZonesSupported(link)) {
            continue;
        }
        if (key == QLatin1String(kCharmModeFirst)) {
            continue;
        }
        if (!allowed.contains(key)) {
            r << QStringLiteral("param:RepeatEach.%1").arg(key);
        }
    }
    if (link.has(QStringLiteral("Optional")) &&
        (link.param(QStringLiteral("Optional")).trimmed() != QLatin1String("True") ||
         link.has(QStringLiteral("RepeatOptionalForEachPlayer")))) {
        r << QStringLiteral("param:RepeatEach.Optional");
    }
    const QString players = link.param(QStringLiteral("RepeatPlayers")).trimmed();
    const QString cards = link.param(QStringLiteral("RepeatCards")).trimmed();
    QString defined = link.param(QStringLiteral("DefinedCards")).trimmed();
    const QString typesFrom = link.param(QStringLiteral("RepeatTypesFrom")).trimmed();
    if (int(!players.isEmpty()) + int(!cards.isEmpty()) + int(!defined.isEmpty()) + int(!typesFrom.isEmpty()) > 1) {
        r << QStringLiteral("param:RepeatEach.what:ambiguous");
    } else if (!typesFrom.isEmpty()) {
        // REPEAT-TYPES: one pass per distinct card type among the pool.
        plan.over = Over::Types;
        plan.typesFrom = typesFrom;
        parseTypesFrom(typesFrom, plan, r);
        if (plan.typesValid == QLatin1String("Card.IsImprinted") && !plan.typesFromCast &&
            plan.zones == QStringList{QStringLiteral("deck")}) {
            // The pool is the cards this resolve's PeekAndReveal imprinted (`ImprintRevealed$`), still in the library.
            // The server pauses before the marker and plans one pass per distinct type of those cards. The producer
            // must be visible among the SVars: the face's own ability line is not, so a loop reached from it (Portent
            // of Calamity) stays manual here rather than show as automated while the resolver may refuse it.
            const QList<ScriptAbility> before = withPlayerLoopBodies(linksBefore(link, svars), svars);
            if (!before.isEmpty() && imprintedPoolSplicable(before, int(before.size()), plan.zones, true)) {
                plan.deferred = true;
                plan.fromImprinted = true;
            }
        }
    } else if (cards == QLatin1String("Card.ChosenCard")) {
        // Sylvan Library: a pool of exactly the chosen cards is the `DefinedCards$ ChosenCard` loop written as a
        // selector. Zone$ only says where they are (for the order prompt), as on that form.
        plan.over = Over::DefinedCards;
        plan.deferred = true;
        plan.fromChosen = true;
        const QString zone = link.param(QStringLiteral("Zone"), QStringLiteral("Battlefield")).trimmed();
        if (!ZoneMoveSpec::serverZoneNames(zone, plan.zones)) {
            r << QStringLiteral("param:RepeatEach.Zone:%1").arg(zone);
        }
    } else if (!cards.isEmpty()) {
        plan.over = Over::Cards;
        plan.cardsValid = cards;
        // COMBAT-REFS: the pool is the battlefield, where the resolver fills the combat facts of every card (its
        // attack's recorded defender, who it is attacking) and refuses an Unknown answer, so combat words are accepted
        // here (Holga, Mirror Match, `attacking <player>`).
        const ValidSelector selector = ValidSelector::parse(cards, false, false, true);
        for (const QString &part : selector.unsupported) {
            r << QStringLiteral("valid:") + part;
        }
        const QString zone = link.param(QStringLiteral("Zone"), QStringLiteral("Battlefield")).trimmed();
        if (!ZoneMoveSpec::serverZoneNames(zone, plan.zones)) {
            r << QStringLiteral("param:RepeatEach.Zone:%1").arg(zone);
        } else if (const PoolMemory memory = poolMemoryOf(cards); memory != PoolMemory::None) {
            // #2586: the memory is filled by the links before the loop, after this expansion, so the cards are picked
            // out of the remembered set where the resolver reaches the link (as `DefinedCards$ Remembered`). They
            // haven't moved yet there, so a loop that looks in some zones only can't be answered.
            if (memory == PoolMemory::Remembered && namesEveryLandingZone(plan.zones) &&
                remembersOnlyBy(linksBefore(link, svars), discardProducers())) {
                plan.deferred = true;
                plan.fromRemembered = true;
            } else if (memory == PoolMemory::Remembered &&
                       plan.zones == QStringList{ZoneMoveSpec::serverZoneName(QStringLiteral("Battlefield"))} &&
                       remembersOnlyBy(linksBefore(link, svars), tappedProducers())) {
                // T8-789: the permanents an earlier TapAll tapped stay on the battlefield, so the resolver reads each
                // one's live controller and stats where it reaches the marker (Master of the Wild Hunt).
                plan.deferred = true;
                plan.fromRemembered = true;
                plan.cardStats = true;
            } else if (const QList<ScriptAbility> before = withPlayerLoopBodies(linksBefore(link, svars), svars);
                       memory == PoolMemory::Imprinted &&
                       imprintedPoolSplicable(before, int(before.size()), plan.zones)) {
                // The server pauses before the marker and splices one pass per card the dig imprinted
                // (imprintedPoolSplicable is the check it shares).
                plan.deferred = true;
                plan.fromImprinted = true;
            } else {
                r << QStringLiteral("param:RepeatEach.RepeatCards:memory");
            }
        }
    } else if (!defined.isEmpty()) {
        plan.over = Over::DefinedCards;
        if (link.has(QStringLiteral("Zone"))) {
            // Zone$ says where the remembered cards are. The loop runs on the remembered set itself, so the word is
            // read for the order prompt and checked like the RepeatCards pool.
            const QString zone = link.param(QStringLiteral("Zone")).trimmed();
            if (!ZoneMoveSpec::serverZoneNames(zone, plan.zones)) {
                r << QStringLiteral("param:RepeatEach.Zone:%1").arg(zone);
            }
        }
        // `Remembered.<selector>`: the remembered cards the selector matches (Desolation: `Remembered.Plains`).
        // `RememberedLKI`: the remembered cards as they were before the earlier link moved them; the planner reads
        // them before that link runs, so the board it sees is the last-known one.
        if (defined.startsWith(QLatin1String("Remembered."))) {
            const QString valid = QStringLiteral("Card.") + defined.mid(int(QLatin1String("Remembered.").size()));
            const ValidSelector selector = ValidSelector::parse(valid);
            if (selector.unsupported.isEmpty()) {
                plan.definedValid = valid;
                defined = QStringLiteral("Remembered");
            }
        } else if (defined == QLatin1String("RememberedLKI")) {
            defined = QStringLiteral("Remembered");
        }
        if (defined == QLatin1String("Targeted") || defined == QLatin1String("DirectRemembered") ||
            defined == QLatin1String("Remembered")) {
            // The legal targets of the earlier targeted link, or the cards earlier links remembered: read once the
            // resolver has the arrows or has planned the earlier links (see deferred).
            plan.deferred = true;
            plan.directRemembered = defined == QLatin1String("DirectRemembered");
            plan.fromRemembered = defined != QLatin1String("Targeted");
        } else if (defined == QLatin1String("ChosenCard")) {
            // The cards an earlier ChooseCard of the same chain chose: planned by the time the resolver reaches this
            // link, so it is spliced there like the remembered set (see fromChosen).
            plan.deferred = true;
            plan.fromChosen = true;
        } else if (defined != QLatin1String("Self")) {
            // RememberedLKI and the like read state the planner holds only after the chain is expanded.
            r << QStringLiteral("param:RepeatEach.DefinedCards:%1").arg(defined);
        }
    } else if (players == QLatin1String("Player")) {
        plan.who = Who::Players;
    } else if (PlayerSpec::parse(players).isOpponentsOnly()) {
        plan.who = Who::Opponents;
    } else if (players == QLatin1String("You") || players == QLatin1String("Player.YourTeam") ||
               players == QLatin1String("NonOpponent")) {
        // The engine has no teams, so the caster's team is the caster alone (Azra Bladeseeker); the players who are
        // not opponents (Organ Harvest) are the caster alone too.
        plan.who = Who::You;
    } else if (players == QLatin1String("OppNonDefendingPlayer")) {
        // Myriad: every opponent but the one the attacker is attacking. The resolver reads that player from the
        // trigger event (server_card_effects.cpp); the support check only has to know the form.
        plan.who = Who::OpponentsExceptDefender;
    } else if (players == QLatin1String("OppNonTriggeredDefender")) {
        // Kharasha Foothills, Shredder: the same loop as Myriad's `OppNonDefendingPlayer` (the attack's defender).
        plan.who = Who::OpponentsExceptDefender;
    } else if (players == QLatin1String("Player.Allies")) {
        plan.who = Who::Allies;
    } else if (const QString form = playersFilterForm(players, svars); !form.isEmpty()) {
        plan.who = Who::Spec;
        plan.playersForm = form;
        switch (PlayerSpec::parse(form).kind) {
            case PlayerSpec::Kind::TargetedPlayer:
            case PlayerSpec::Kind::TargetedAndYou:
            case PlayerSpec::Kind::TargetedController:
                // The players are the earlier link's targets, read after the chain is expanded: the loop stays a
                // marker and is spliced once the arrows are read (as a loop over the targeted cards).
                plan.deferred = true;
                break;
            case PlayerSpec::Kind::NotedFor:
                // The players are the ones earlier links of this chain noted: spliced once those are planned.
                plan.deferred = true;
                plan.fromNoted = true;
                break;
            case PlayerSpec::Kind::ImprintedOwner:
                // The owners of the cards earlier links of this chain imprint: spliced once those are planned.
                plan.deferred = true;
                plan.fromImprintedOwners = true;
                break;
            default:
                break;
        }
    } else {
        r << QStringLiteral("param:RepeatEach.RepeatPlayers:%1")
                 .arg(players.isEmpty() ? QStringLiteral("missing") : players);
    }
    // The one read of the raw `ClearRememberedBeforeLoop` string: the checks below and the resolver use the field.
    plan.clearRememberedBeforeLoop =
        link.param(QStringLiteral("ClearRememberedBeforeLoop")).trimmed() == QLatin1String("True");
    if (link.has(QStringLiteral("ClearRememberedBeforeLoop")) &&
        (!plan.clearRememberedBeforeLoop || plan.over != Over::Players ||
         (link.kind == QLatin1String("DB") && !plan.fromNoted && !plan.fromImprintedOwners) ||
         (!plan.fromNoted && !plan.fromImprintedOwners && players != QLatin1String("Player") &&
          !PlayerSpec::parse(players).isOpponentsOnly() && players != QLatin1String("OppNonDefendingPlayer")))) {
        // A pass over players frames its own player as the remembered one, so clearing the set first changes
        // nothing the body reads; over cards or a remembered group the set is the loop's input. The server does not
        // clear the set, so only the head of a chain (SP/AB: nothing remembered yet) may carry it.
        r << QStringLiteral("param:RepeatEach.ClearRememberedBeforeLoop");
    }
    if (link.has(QStringLiteral("ClearRemembered"))) {
        const QString clear = link.param(QStringLiteral("ClearRemembered")).trimmed();
        // #2586: only a loop deferred to where the remembered cards are known, after links the resolver can loop over
        // (Creeping Dread forgets a card first). With `UseImprinted$ True` the pass leaves the remembered set alone, so
        // nothing would clear it.
        const bool overMemory = plan.deferred && plan.fromRemembered && !plan.directRemembered &&
                                link.param(QStringLiteral("UseImprinted")).trimmed() != QLatin1String("True") &&
                                remembersOnlyBy(linksBefore(link, svars), loopProducers());
        if (clear == QLatin1String("False")) {
            // Forge's default: the remembered set stays.
        } else if (clear != QLatin1String("True")) {
            r << QStringLiteral("param:RepeatEach.ClearRemembered:%1").arg(clear);
        } else if (!overMemory) {
            // A loop that is not over the remembered set: Forge clears the set once before the passes, so the
            // chain's own Remember writes accumulate across them (Starlight Spectacular). Only a plain card loop:
            // a deferred one takes its subject list from memory the clear would wipe, and any other pool on the memory
            // can't be read at all (#2586: Mohiam, The Parting of the Ways).
            if (plan.over == Over::Cards && !plan.deferred && poolMemoryOf(cards) == PoolMemory::None) {
                plan.clearRememberedBeforePasses = true;
            } else {
                r << QStringLiteral("param:RepeatEach.ClearRemembered");
            }
        } else {
            plan.clearRemembered = true;
        }
    }
    if (link.has(QStringLiteral("UseImprinted"))) {
        const QString use = link.param(QStringLiteral("UseImprinted")).trimmed();
        if (use == QLatin1String("True") && plan.over != Over::Players && plan.over != Over::Types) {
            plan.useImprinted = true;
        } else if (use != QLatin1String("False")) {
            r << QStringLiteral("param:RepeatEach.UseImprinted%1")
                     .arg(use == QLatin1String("True") ? QString() : ":" + use);
        }
    }
    if (link.has(QStringLiteral("AmountFromVotes"))) {
        // VOTE-COUNTS: the count a card got is only kept for the cards a card vote remembered, which the loop reads
        // as `DefinedCards$ Remembered` with each pass's card imprinted.
        if (link.param(QStringLiteral("AmountFromVotes")).trimmed() == QLatin1String("True") &&
            plan.over == Over::DefinedCards && plan.fromRemembered && !plan.directRemembered && plan.useImprinted) {
            plan.amountFromVotes = true;
        } else if (link.param(QStringLiteral("AmountFromVotes")).trimmed() == QLatin1String("True") &&
                   plan.over == Over::Players) {
            // VOTE-PLAYER: a loop over players reads how many votes each player got from an earlier vote over players.
            plan.amountFromVotes = true;
        } else {
            r << QStringLiteral("param:RepeatEach.AmountFromVotes");
        }
    }
    if (link.has(QStringLiteral("ChooseOrder"))) {
        const QString order = link.param(QStringLiteral("ChooseOrder")).trimmed();
        if (plan.over == Over::Players || plan.over == Over::Types) {
            r << QStringLiteral("param:RepeatEach.ChooseOrder");
        } else if (order == QLatin1String("True")) {
            if (plan.zones.size() > 1) {
                r << QStringLiteral("param:RepeatEach.ChooseOrder:zones"); // the prompt shows one zone per card
            } else if (plan.deferred && !plan.fromChosen && defined != QLatin1String("Targeted") &&
                       defined != QLatin1String("DirectRemembered")) {
                // The targeted, direct-remembered and chosen-card splices order once the cards are read (the
                // chosen loop's marker is expanded in the planning loop, which asks the OrderCards prompt); the
                // plain remembered loop is not ordered.
                r << QStringLiteral("param:RepeatEach.ChooseOrder:targeted");
            } else {
                plan.chooseOrder = true;
            }
        } else if (order != QLatin1String("False")) {
            r << QStringLiteral("param:RepeatEach.ChooseOrder:%1").arg(order);
        }
    }
    if (link.has(QStringLiteral("RepeatOptionalForEachPlayer"))) {
        const QString optional = link.param(QStringLiteral("RepeatOptionalForEachPlayer")).trimmed();
        if (optional == QLatin1String("False")) {
            // Forge's default: every pass runs.
        } else if (optional != QLatin1String("True")) {
            r << QStringLiteral("param:RepeatEach.RepeatOptionalForEachPlayer:%1").arg(optional);
        } else if (plan.over != Over::Players) {
            // Only a loop over players asks each of them: a card loop has no per-player pass.
            r << QStringLiteral("param:RepeatEach.RepeatOptionalForEachPlayer");
        } else {
            plan.optionalForEachPlayer = true;
        }
    }
    if (link.has(QStringLiteral("StartingWith"))) {
        const QString first = link.param(QStringLiteral("StartingWith")).trimmed();
        if (plan.over != Over::Players) {
            r << QStringLiteral("param:RepeatEach.StartingWith");
        } else if (first == QLatin1String("You") || first == QLatin1String("Opponent")) {
            plan.startingWith = first;
        } else {
            r << QStringLiteral("param:RepeatEach.StartingWith:%1").arg(first);
        }
    }
    const bool overTypes = plan.over == Over::Types;
    const bool overCards = plan.over == Over::Cards || plan.over == Over::DefinedCards;
    QString name = link.param(QStringLiteral("RepeatSubAbility")).trimmed();
    if (name.isEmpty()) {
        r << QStringLiteral("param:RepeatEach.RepeatSubAbility:missing");
        return plan;
    }
    // REPEAT-REMEMBERED-AMOUNT: the chain reads the set its own links remember, so those links and the Cleanup that
    // clears it are part of the plan.
    const bool rememberedReads = plan.over == Over::Players && chainReadsRemembered(name, svars);
    // #2303: over cards, the links that read the framed set as the iteration card, and whether any link writes the
    // remembered set. Forge keeps what one pass remembered for the next pass's `Remembered` read, while the resolver
    // frames each pass with its own card alone, so a chain that does both stays manual.
    QStringList framedCardReads;
    bool cardPassWritesSet = false;
    // T8-439: the counts left to the resolver. Nothing is baked from them, but the resolver reads each one while it
    // plans its pass, before any pass runs, so they get the same .after-iteration check as a baked count (below).
    QList<Amount> deferredCounts;
    const auto deferCount = [&deferredCounts](int linkIndex, const QString &key, const QString &text) {
        Amount amount;
        amount.link = linkIndex;
        amount.key = key;
        amount.stat = text.trimmed();
        amount.count = true;
        amount.lastKnownList = amount.stat.startsWith(QLatin1String("RememberedLKI$"));
        deferredCounts.append(amount);
    };
    // t8-978: a player pass whose body remembers the caster beside the pass player (`Bookkeeping | RememberObjects$
    // You`) under `ClearRememberedBeforeLoop$ True`: each pass starts with the pass player alone remembered and forgets
    // what it remembered at its end, so `Remembered` in the body names every player the pass holds (pass player and
    // caster) rather than the pass player alone.
    bool passRemembersPlayers = false;
    // Only the noted splice clears the set around each pass, so any other player pass stays as it was.
    if (plan.over == Over::Players && plan.clearRememberedBeforeLoop) {
        QSet<QString> walked;
        for (QString at = name; !at.isEmpty() && !walked.contains(at) && svars.contains(at);) {
            walked.insert(at);
            const ScriptAbility step = ScriptAbility::parse(svars.value(at));
            if (step.api == QLatin1String("Bookkeeping") &&
                step.param(QStringLiteral("RememberObjects")).trimmed() == QLatin1String("You")) {
                if (plan.fromNoted) {
                    passRemembersPlayers = true;
                } else {
                    r << QStringLiteral("repeat:Bookkeeping.RememberObjects"); // nothing would forget the caster
                }
            }
            // The caster joins the pass only from a link of the chain itself. One nested under another line (an
            // Execute, StaticAbilities or Branch side, or the chain such a line carries on) is not run as part of the
            // pass's chain, so the pass would not remember the caster there: refuse it like any unsupported form.
            for (const auto &[key, value] : step.params) {
                if (key != QLatin1String("SubAbility") &&
                    svarChainAny(svars, value, [](const QString &, const ScriptAbility &line) {
                        return line.api == QLatin1String("Bookkeeping") &&
                               line.param(QStringLiteral("RememberObjects")).trimmed() == QLatin1String("You");
                    })) {
                    r << QStringLiteral("repeat:Bookkeeping.RememberObjects");
                }
            }
            at = step.param(QStringLiteral("SubAbility")).trimmed();
        }
    }
    QSet<QString> seen;
    while (!name.isEmpty()) {
        if (seen.contains(name) || plan.chain.size() >= 8) {
            r << QStringLiteral("chain:too-deep");
            break;
        }
        seen.insert(name);
        if (!svars.contains(name)) {
            r << QStringLiteral("svar-missing:") + name;
            break;
        }
        ScriptAbility sub = ScriptAbility::parse(svars.value(name));
        if (!sub.isValid()) {
            r << QStringLiteral("unparsed");
            break;
        }
        if (sub.api == QLatin1String("RepeatEach")) {
            r << QStringLiteral("param:RepeatEach.nested");
            break;
        }
        const int linkIndex = plan.chain.size();
        name = sub.param(QStringLiteral("SubAbility")).trimmed();
        QList<QPair<QString, QString>> params;
        for (auto [key, value] : sub.params) {
            if (key == QLatin1String("SubAbility")) {
                continue; // the chain is flattened here
            }
            if (isIgnoredParam(key)) {
                params.append({key, value}); // prompt/title text: the resolver never reads it
                continue;
            }
            if (overTypes) {
                // A type pass frames a type, not a card or a player: `Remembered` stays the chain's own set and
                // `ChosenType` is the pass's type, so every link is left as written for the ordinary check.
                params.append({key, value});
                continue;
            }
            const PassPlayerPolicy passPolicy = passPlayerPolicy(sub, key, passRemembersPlayers);
            const bool keepsRemembered =
                passPolicy == PassPlayerPolicy::KeepRemembered && value.trimmed() == QLatin1String("Remembered");
            const bool remembersCaster = passRemembersPlayers && sub.api == QLatin1String("Bookkeeping") &&
                                         key == QLatin1String("RememberObjects") &&
                                         value.trimmed() == QLatin1String("You");
            const bool supportedPassRemembersRead = passRemembersPlayers && (keepsRemembered || remembersCaster);
            if (passRemembersPlayers && !supportedPassRemembersRead &&
                (value.contains(QLatin1String("Remembered")) || svarChainMentionsRemembered(svars, value))) {
                // t8-978: one chokepoint. Remembered names {pass player, caster} here; only the supported shapes
                // above read it that way, so every other read (a key, or the SVar it names: a Branch condition, an
                // Execute/SubAbility/StaticAbilities line, or any line that chain carries on to) stays manual. This
                // sits ahead of every branch that would otherwise accept a Remembered word.
                r << QStringLiteral("repeat:%1.%2").arg(sub.api, key);
            } else if (sub.api == QLatin1String("Branch") && key == QLatin1String("BranchConditionSVar")) {
                // BranchConditionSVar names an SVar the Branch evaluates when it runs, with the pass frame in
                // place; branch_spec checks the expression itself. The name may say Remembered (NumRememberedCard)
                // without being a value of the iteration.
            } else if (namesPileBranch(sub.api, key) && svars.contains(value.trimmed()) &&
                       pileBranchWords(svars.value(value.trimmed()))) {
                // T8-266: the pile's branch reads the pile as its remembered set (the server writes it the same
                // way), which is not the pass's subject, so the parameter stays as written and is not an amount.
            } else if ((namesSubAbility(key) || key == QLatin1String("StaticAbilities")) &&
                       svars.value(value.trimmed()).contains(QLatin1String("Remembered")) &&
                       (key == QLatin1String("Execute") ||
                        branchWordsFramed(svars.value(value.trimmed()), plan.over == Over::Players))) {
                // T8-265: a key naming another ability line (a FlipCoin's heads/win side, an ImmediateTrigger's
                // Execute, an Effect's StaticAbilities) is not an amount. The named line is read while the pass runs
                // (a static through the Effect's own memory), so a Remembered word the pass frames is the pass's
                // subject and the parameter stays as written. A trigger's Execute runs later with its own memory:
                // the trigger family check reads the objects it carries. Any other remembered word keeps the old
                // refusal below.
            } else if (keepsRemembered) {
                // t8-978: this and the passRemembersPlayers rules below sit ahead of every branch after them that
                // accepts a `Remembered` read (the card and chooser branches), so none of them can plan a read of the
                // pass player-plus-caster set. t8-978: left as written: the resolver reads every player the pass
                // remembered (see above).
            } else if (remembersCaster) {
                // t8-978: the caster joins the pass's remembered players; the pass forgets them at its end.
            } else if (overCards) {
                // The remembered thing is a card: only its controller and "it deals the damage" are read.
                // L1a: `UnlessPayer$ RememberedController` is the same player: the card's controller pays.
                const QString trimmed = value.trimmed();
                const bool controllerForm = trimmed == QLatin1String("RememberedController") ||
                                            (plan.useImprinted && trimmed == QLatin1String("ImprintedController"));
                if (plan.useImprinted && sub.api == QLatin1String("Fight") && key == QLatin1String("Defined") &&
                    fightsPassTokenWithImprinted(trimmed, plan.chain)) {
                    // Ezuri's Predation: the pass's creature fights the one token this pass's Token link made. The
                    // token does not exist while the chain is planned, so the Fight handler plans the card's side
                    // and binds the token when the step runs. The link stays as written for it.
                } else if (passPlayerKey(sub, key) && controllerForm) {
                    value = QString::fromLatin1(kRememberedController);
                } else if (passPlayerKey(sub, key) && key != QLatin1String("Defined") &&
                           (isRememberedPlayerForm(trimmed) ||
                            (plan.useImprinted && trimmed == QLatin1String("ImprintedController")))) {
                    // The iteration card's controller stands in for the remembered player (as Defined above); with
                    // UseImprinted$ the iteration card is the imprinted one, so its controller is that player.
                    // `Defined$ Remembered` over cards is the iteration card itself (handled by readsIterationCard
                    // below), not its controller.
                    value = QString::fromLatin1(kRememberedController);
                } else if (key == QLatin1String("AlternativeDecider") &&
                           (trimmed == QLatin1String("RememberedOwner") ||
                            (plan.useImprinted && trimmed == QLatin1String("ImprintedOwner")))) {
                    // The iteration card is what the body acts on: its owner decides where it goes, which the
                    // zone handler reads as the owner of the moved card (TargetedOwner).
                    value = QStringLiteral("TargetedOwner");
                } else if (namesIterationCard(key) &&
                           (isRememberedCardForm(trimmed) || (plan.useImprinted && isImprintedCardForm(trimmed)))) {
                    // The iteration card is the remembered one (or, with UseImprinted$, the imprinted one); the
                    // resolver frames the pass with it.
                    if (!plan.useImprinted) {
                        framedCardReads << QStringLiteral("repeat:%1.%2").arg(sub.api, key);
                    }
                } else if (plan.useImprinted && readsIterationCard(key) &&
                           trimmed.contains(QLatin1String("IsImprinted"))) {
                    // The handlers match IsImprinted against the cards stored on the source, not the pass's own card.
                    r << QStringLiteral("repeat:%1.%2").arg(sub.api, key);
                } else if (sub.api == QLatin1String("ChoosePlayer") && key == QLatin1String("Choices") &&
                           PlayerSpec::parse(trimmed).kind == PlayerSpec::Kind::IsRemembered) {
                    // CHOICES-PLAYER: a player filter over the chain's remembered players. The pass frames its
                    // iteration card, which no player filter matches, so the read is the real set (the opponents
                    // an earlier ChoosePlayer remembered stay excluded across passes).
                } else if (readsIterationCard(key) &&
                           (isRememberedCardForm(trimmed) ||
                            (plan.useImprinted &&
                             (key == QLatin1String("Defined") || key == QLatin1String("DefinedCards")) &&
                             isImprintedCardForm(trimmed)) ||
                            (plan.useImprinted && key != QLatin1String("Defined") &&
                             trimmed.contains(QLatin1String("Imprinted"))) ||
                            readsRealRememberedSet(trimmed) ||
                            (key != QLatin1String("Defined") && key != QLatin1String("DefinedCards") &&
                             iterationCardWords(trimmed) &&
                             ValidSelector::parse(trimmed, false, false, true).isSupported()))) {
                    // Defined/ValidCards/Choices/ChangeType... read Remembered: the pass is framed with the iteration
                    // card as the remembered one, so the handler's ordinary read finds it. With UseImprinted the
                    // iteration card is the imprinted one instead, so a Defined$ Imprinted names it the same way
                    // (the real remembered set is left alone).
                    if (!plan.useImprinted) {
                        framedCardReads << QStringLiteral("repeat:%1.%2").arg(sub.api, key);
                    }
                } else if (sub.api == QLatin1String("DealDamage") && key == QLatin1String("DamageSource") &&
                           (trimmed == QLatin1String("Remembered") ||
                            (plan.useImprinted && trimmed == QLatin1String("Imprinted")))) {
                    // The pass frames its card as the remembered/imprinted one, so the server reads the pass's card
                    // as the damage source (its keywords, controller and damage replacement apply).
                    plan.damageFromCard = true;
                } else if (plan.useImprinted && key == QLatin1String("ConditionPresent") && readsPassImprint(value)) {
                    // CONDITION-GATE: the gate is measured while the pass runs, and the pass imprints the
                    // iteration card, so `sharesNameWith Imprinted` / `!IsImprinted` read that card. The link's
                    // own check judges the selector.
                } else if (plan.useImprinted && value.contains(QLatin1String("Imprinted"))) {
                    r << QStringLiteral("repeat:%1.%2").arg(sub.api, key); // the source's own imprinted cards, not ours
                } else if (sub.api == QLatin1String("Bookkeeping") && key == QLatin1String("ImprintCards") &&
                           !plan.useImprinted && trimmed.startsWith(QLatin1String("Valid ")) &&
                           ValidSelector::parse(trimmed.mid(6), false, false, true).isSupported()) {
                    // T8-820: a pass imprints the cards a selector reading the framed iteration card (`sharesNameWith
                    // Remembered`, `!IsRemembered`) names. The planned imprint set grows pass by pass and the
                    // links after the loop read all of it; the pass frame is only the selector's reference.
                } else if (key.startsWith(QLatin1String("Remember")) || key.startsWith(QLatin1String("Forget"))) {
                    // REPEAT-MEMORY-FRAME: as over players, the write is planned; the iteration card is the only
                    // remembered card this chain reads (RememberedController), so nothing here reads the set back.
                    // A write that copies the set (RememberObjects$ Remembered) or any other read stays refused.
                    if (value.trimmed() != QLatin1String("False") &&
                        (value.contains(QLatin1String("Remembered")) ||
                         svars.value(value.trimmed()).contains(QLatin1String("Remembered")))) {
                        r << QStringLiteral("repeat:%1.%2").arg(sub.api, key);
                    } else if (value.trimmed() != QLatin1String("False") &&
                               !(sub.api == QLatin1String("ChoosePlayer") && key == QLatin1String("RememberChosen"))) {
                        // A ChoosePlayer's RememberChosen writes the chosen player, not a card: a framed card read
                        // of a later pass misses nothing.
                        cardPassWritesSet = true; // a planned write a later pass's framed read would miss
                    }
                } else if (passPlayerKey(sub, key) &&
                           PlayerSpec::parse(value).kind == PlayerSpec::Kind::RememberedOwner) {
                    // The owner of the iteration card: the pass frames the card as the remembered one, so the
                    // resolver's RememberedOwner read names its owner. Left as written: the controller is not it.
                } else if (key == QLatin1String("ConditionCheckSVar") &&
                           CountExpr::parseAmount(trimmed, svars).isSupported()) {
                    // The gate is measured when the link runs, with the pass frame in place (Corrosion reads the
                    // iteration card's counters), and the link's own check reads the expression.
                } else if (value.contains(QLatin1String("Remembered"))) {
                    r << QStringLiteral("repeat:%1.%2").arg(sub.api, key);
                } else if (svars.contains(value.trimmed()) &&
                           svars.value(value.trimmed()).contains(QLatin1String("Imprinted")) &&
                           !svars.value(value.trimmed()).contains(QLatin1String("Remembered"))) {
                    // An SVar reading the imprinted card: only the pass's own imprint (UseImprinted$ True) is the
                    // iteration card; otherwise it is the source's own imprinted cards, which the plan cannot bake.
                    Amount amount;
                    if (plan.useImprinted && plan.deferred && !plan.cardStats) {
                        // A deferred pass without per-card stats reads the amount while it runs (the pass imprints the
                        // iteration card), as it always has.
                    } else if (plan.useImprinted && takesCountAmount(sub.api, key) &&
                               parseCardAmount(svars.value(value.trimmed()), amount, true)) {
                        amount.link = linkIndex;
                        amount.key = key;
                        plan.amounts.append(amount);
                    } else if (!plan.useImprinted && takesCountAmount(sub.api, key) &&
                               imprintedByEarlierPassLink(plan.chain) &&
                               CountExpr::parseAmount(value, svars).isSupported()) {
                        // IMPRINT-IN-PASS: an earlier link of this same pass imprinted the card the amount reads (a
                        // Dig with ImprintRevealed$), so the resolver measures the count when the link runs, after
                        // that link; the Cleanup that clears the imprint ends the pass.
                    } else {
                        r << QStringLiteral("repeat:%1.%2.expr").arg(sub.api, key);
                    }
                } else if (svars.contains(value.trimmed()) &&
                           svars.value(value.trimmed()).contains(QLatin1String("Remembered"))) {
                    Amount amount;
                    // T8-011: the shared amount table decides which keys read a per-iteration amount, so every API
                    // takesCountAmount() lists is measured the same way instead of a local two-entry list.
                    // T8-439: a count the plan cannot bake is left to the resolver when the ordinary amount reader
                    // can work it out while the pass runs (the pass frame supplies the remembered subject):
                    // RememberedLKI, TriggeredCard totals, a colour chosen earlier in the chain. A plain
                    // Remembered$Amount stays with the remembered-set machinery below.
                    const QString amountText = svars.value(value.trimmed());
                    const bool deferred = takesCountAmount(sub.api, key) && !rememberedAmountText(amountText) &&
                                          CountExpr::parseAmount(value, svars).isSupported();
                    if (!takesCountAmount(sub.api, key) || !parseCardAmount(amountText, amount, false)) {
                        if (!deferred) {
                            r << QStringLiteral("repeat:%1.%2.expr").arg(sub.api, key);
                        } else {
                            deferCount(linkIndex, key, amountText);
                        }
                    } else {
                        amount.link = linkIndex;
                        amount.key = key;
                        plan.amounts.append(amount);
                    }
                }
            } else if (sub.api == QLatin1String("ChoosePlayer") && key == QLatin1String("Choices") &&
                       choosesFromIteration(value)) {
                // CHOICES-PLAYER: the prompt is asked while the pass runs, so `Player.OpponentOf Remembered` is an
                // opponent of the iteration player and `IsRemembered` reads the set the chain keeps.
            } else if (sub.api == QLatin1String("ChooseCard") && key == QLatin1String("ControlledByPlayer") &&
                       isRememberedForm(value)) {
                // "choose ... that player controls": the same restriction the Choices$ words below state.
                key = QStringLiteral("ChoiceController");
                value = QString::fromLatin1(kRememberedPlayer);
            } else if (sub.api == QLatin1String("ChooseCard") && key == QLatin1String("ControlledByPlayer") &&
                       value.trimmed() == QLatin1String("Chooser") &&
                       (isRememberedPlayerForm(sub.param(QStringLiteral("Defined"))) ||
                        isRememberedPlayerForm(sub.param(QStringLiteral("Chooser"))))) {
                // CHOOSER-CARDS: `Chooser` is the player answering the pick, and this link asks the iteration player
                // (its Defined$ or Chooser$ is that player), so the pool is that player's cards.
            } else if (sub.api == QLatin1String("ChooseCard") && key == QLatin1String("ControlledByPlayer")) {
                // Left, Right and You name a player the iteration doesn't track: the chooser's own cards or a
                // neighbour's, read by the plain (non-repeated) ChooseCard instead.
                r << QStringLiteral("repeat:ChooseCard.ControlledByPlayer");
            } else if (sub.api == QLatin1String("ChooseCard") && key == QLatin1String("Choices") &&
                       value.contains(QLatin1String("Remembered"))) {
                QString greatest;
                const QString zone = sub.param(QStringLiteral("ChoiceZone")).trimmed();
                if (value.contains(QLatin1String("RememberedPlayerOwn")) &&
                    (zone.isEmpty() || zone == QLatin1String("Battlefield"))) {
                    // "a permanent that player owns" (Expropriate, #2255): the pool is every battlefield and the
                    // owner recorded on each permanent decides, so it is not narrowed to one player's zone.
                    QString checked = value;
                    if (!rememberedChoices(checked, svars, greatest)) {
                        r << QStringLiteral("repeat:ChooseCard.Choices");
                    } else {
                        params.append({QStringLiteral("ChoiceOwner"), QString::fromLatin1(kRememberedPlayer)});
                        if (!greatest.isEmpty()) {
                            params.append({QStringLiteral("ChoiceGreatest"), greatest});
                        }
                    }
                } else if (!rememberedChoices(value, svars, greatest)) {
                    r << QStringLiteral("repeat:ChooseCard.Choices");
                } else {
                    params.append({QStringLiteral("ChoiceController"), QString::fromLatin1(kRememberedPlayer)});
                    if (!greatest.isEmpty()) {
                        params.append({QStringLiteral("ChoiceGreatest"), greatest});
                    }
                }
            } else if (sub.api == QLatin1String("ChooseCard") && key == QLatin1String("RememberChosen")) {
                // the chosen cards collect across the iterations for the links after the RepeatEach
            } else if (key == QLatin1String("ConditionDefined") &&
                       (isRememberedCardForm(value) || readsRealRememberedSet(value))) {
                // CONDITION-GATE: a player pass frames a player, not a card set, so `ConditionDefined$ Remembered`
                // counts the chain's own remembered cards (Rootweaver Druid gates its pick on the search's cards).
            } else if (passPlayerKey(sub, key) && isRememberedPlayerForm(value)) {
                // J4c: a ChangeZone's `DefinedPlayer$ Remembered` / `Chooser$ Player.IsRemembered` is the iteration's
                // player too: that player's zone, picked by them
                // (a Token's TokenOwner$ is the iteration's player: the tokens are owned by that player)
                // Q8a: and a body's `UnlessPayer$ Remembered` is the iteration's player: they pay or decline.
                // T6u: `ChooseCard | Defined$ RememberedPlayer` is the iteration's player choosing (Noble Heritage).
                value = QString::fromLatin1(kRememberedPlayer);
            } else if (passPlayerKey(sub, key) && PlayerSpec::parse(value).kind == PlayerSpec::Kind::IsRemembered) {
                // A remembered player kept to a base (`Player.Opponent+IsRemembered`): the pass frames its player
                // as a remembered one, so the resolver's IsRemembered read names them, filtered by the base.
            } else if ((sub.api == QLatin1String("Token") || sub.api == QLatin1String("CopyPermanent")) &&
                       (key == QLatin1String("TokenAttacking") || key == QLatin1String("MustAttackPlayer")) &&
                       (value.trimmed() == QLatin1String("Remembered") ||
                        value.trimmed().startsWith(QLatin1String("RememberedPlayer")))) {
                // Tokens (or token copies, Myriad) that enter attacking the player this iteration is on (and, when
                // written so, their planeswalkers).
                value = QString::fromLatin1(kRememberedPlayer) +
                        (value.contains(QLatin1String("Planeswalker")) ? QStringLiteral("&PW") : QString());
            } else if (rememberedReads && value.trimmed() == QLatin1String("True") &&
                       (key == QLatin1String("RememberDiscarded") || key == QLatin1String("RememberChanged") ||
                        key == QLatin1String("RememberSacrificed") || key == QLatin1String("RememberDestroyed") ||
                        key == QLatin1String("RememberTargets") || key == QLatin1String("ForgetOtherRemembered"))) {
                // REPEAT-REMEMBERED-AMOUNT: the resolver fills the planned remembered set with these cards; the chain
                // check below makes sure a read comes after a producer and a Cleanup clears the set after the read.
            } else if (rememberedReads && sub.api == QLatin1String("Cleanup") &&
                       key == QLatin1String("ClearRemembered") && value.trimmed() == QLatin1String("True")) {
                // The set is read during this iteration only: clearing it keeps the next iteration's read the same.
            } else if (rememberedReads && takesDeferredAmount(sub.api, key) &&
                       (rememberedAmountText(value) || rememberedAmountText(svars.value(value.trimmed())))) {
                // Left as written: the resolver works the amount out from the remembered set when it plans this link,
                // after the links that fill it.
            } else if (key.startsWith(QLatin1String("Remember")) || key.startsWith(QLatin1String("Forget"))) {
                // REPEAT-MEMORY-FRAME: the resolve keeps one remembered set across the iterations, as Forge does
                // (RepeatEachEffect adds and removes only the iteration's own subject). A Remember*/Forget* write is
                // planned: on its own it feeds the links after the RepeatEach, and a read of it inside the iteration
                // is guarded by the Cleanup the chain writes (checked below). When a remembered amount is read, only
                // a producer whose cards that amount can count stays allowed.
                // T8-265: a reflexive trigger carries its own memory into the trigger it makes, separate from the
                // loop's set, so RememberObjects$ naming the pass subject is a planned carry the trigger family
                // check reads (it judges the Execute chain against the carried objects).
                const bool carried =
                    (sub.api == QLatin1String("ImmediateTrigger") || sub.api == QLatin1String("DelayedTrigger")) &&
                    key == QLatin1String("RememberObjects") && branchWordsFramed(value, plan.over == Over::Players);
                if (!carried && value.trimmed() != QLatin1String("False") &&
                    (rememberedReads || value.contains(QLatin1String("Remembered")) ||
                     svars.value(value.trimmed()).contains(QLatin1String("Remembered")))) {
                    r << QStringLiteral("repeat:%1.%2").arg(sub.api, key);
                }
            } else if (namesRememberedPlayerCounters(value, svars)) {
                // Phyresis Outbreak: `-X` from the pass player's counters. It is worked out when the resolve is
                // planned, before an earlier link (`Poison`) gives them, and no check here sees that link.
                r << QStringLiteral("repeat:%1.%2.expr").arg(sub.api, key);
            } else if (countsOwnCandidates(sub, key, value, svars)) {
                // T8-599 SELF-COUNT-CAP: the count is the size of this link's own candidate pool, so it only caps
                // the pick. The chooser sees their own zone: plan the link with no cap instead of baking a count of
                // a hidden hand or graveyard.
                value = QStringLiteral("All");
            } else if (Amount amount; takesCountAmount(sub.api, key) && parseIterationAmount(value, svars, amount)) {
                // A count written out on the link itself (not an SVar name), measured per pass: the iteration player
                // stands in for the remembered one and the number is baked like every other amount
                // (Killing Wave's ChooseCard | Amount$ Count$Valid Creature.RememberedPlayerCtrl). A plain player
                // stat (`PlayerCountRemembered$LifeTotal/HalfUp`) is baked the same way, and is stale if a link
                // before it in the pass writes what it reads.
                if (!amount.count && earlierLinkDisturbsStat(linkIndex, amount.stat, plan.chain, sub, svars)) {
                    r << QStringLiteral("repeat:%1.%2.after-effect").arg(sub.api, key);
                } else {
                    amount.link = linkIndex;
                    amount.key = key;
                    plan.amounts.append(amount);
                }
            } else if ((key == QLatin1String("DefinedCards") ||
                        (readsIterationPlayerSelector(key) &&
                         ValidSelector::parse(iterationPlayerSelector(value)).isSupported())) &&
                       playerPassWords(value)) {
                // A card set picked from the iteration player's cards (`ValidCards$ Creature.RememberedPlayerCtrl` /
                // `ChangeType$ ...Player.IsRemembered`): the pass frames its player as the remembered one, and the
                // handler's selector reads it while the pass runs. A selector the shared reader cannot judge keeps the
                // link manual here, so its reason is not renamed into a valid: one.
                if (readsIterationPlayerSelector(key)) {
                    value = iterationPlayerSelector(value);
                }
            } else if (value.contains(QLatin1String("Remembered"))) {
                r << QStringLiteral("repeat:%1.%2").arg(sub.api, key);
            } else if (svars.contains(value.trimmed()) &&
                       svars.value(value.trimmed()).contains(QLatin1String("Remembered"))) {
                Amount amount;
                // The gate is an amount too: measured from the iteration's own count, it is written into the link
                // per iteration instead of being read from the SVar's text.
                const bool condition = key == QLatin1String("ConditionCheckSVar");
                const QString amountText = svars.value(value.trimmed());
                if (!parseAmount(amountText, amount) &&
                    !((takesCountAmount(sub.api, key) || condition) && parseCountAmount(amountText, svars, amount))) {
                    if (condition && CountExpr::parseAmount(value, svars).isSupported()) {
                        // The gate is measured when the link runs, with the pass frame in place (the iteration
                        // player is the remembered one and the chain's cards are its memory), and the link's own
                        // check reads the expression (Kroxa's discarded nonland cards).
                    } else {
                        // T8-439: a count the plan cannot bake is left to the resolver when the ordinary amount
                        // reader can work it out while the pass runs (the pass frame supplies the remembered player
                        // or card): RememberedLKI, TriggeredCard totals, a colour chosen earlier in the chain. A
                        // plain Remembered$Amount stays with the remembered-set machinery above.
                        const bool deferred = takesCountAmount(sub.api, key) && !rememberedAmountText(amountText) &&
                                              CountExpr::parseAmount(value, svars).isSupported();
                        if (!deferred) {
                            r << QStringLiteral("repeat:%1.%2.expr").arg(sub.api, key);
                        } else {
                            deferCount(linkIndex, key, amountText);
                        }
                    }
                } else if (linkIndex != 0 && !amount.count &&
                           earlierLinkDisturbsStat(linkIndex, amount.stat, plan.chain, sub, svars)) {
                    // A count is checked against every link of the iteration below (.after-iteration), so it may sit
                    // on any link; a player stat (life, hand size) is read when the pass is planned, so an earlier
                    // link that writes it makes it stale (Pox's discard after the life loss is fine).
                    r << QStringLiteral("repeat:%1.%2.after-effect").arg(sub.api, key);
                } else {
                    amount.link = linkIndex;
                    amount.key = key;
                    amount.condition = condition;
                    if (amount.count && !condition && amount.round.isEmpty() && amount.key == QLatin1String("NumDmg") &&
                        sub.api == QLatin1String("DealDamage") &&
                        amount.stat == QLatin1String("TargetedPlayer$CardsDrawn")) {
                        for (const ScriptAbility &earlier : std::as_const(plan.chain)) {
                            amount.afterPassDraw = amount.afterPassDraw || drawKeepsHistoryCount(earlier, svars);
                        }
                    }
                    if (amount.count) {
                        // The resolver evaluates this count with the same rewritten operands the check above
                        // used (countSvars), not the card's original chain state.
                        plan.countSvars = iterationSvars(svars);
                    }
                    plan.amounts.append(amount);
                }
            }
            params.append({key, value});
        }
        sub.params = params;
        if (sub.api == QLatin1String("CopyPermanent") &&
            sub.param(QStringLiteral("RememberTokens")).trimmed() == QLatin1String("True") &&
            readsRememberedAfter(link, svars)) {
            sub.params.append({QString::fromLatin1(kTokensReadAfterLoop), QStringLiteral("True")});
        }
        plan.chain.append(sub);
    }
    if (plan.fromImprinted) {
        // A ChoosePlayer is asked while the chain is expanded, before the passes of a pool read after a pause exist.
        // Only the opponent pick of Dack Fayden, Helping Hand is asked once per card from the pass loop; any other
        // shape keeps the loop manual.
        for (const ScriptAbility &sub : std::as_const(plan.chain)) {
            if (sub.api == QLatin1String("ChoosePlayer") && !isPerPassOpponentPick(sub)) {
                r << QStringLiteral("param:RepeatEach.RepeatCards:imprinted-choose-player");
                plan.fromImprinted = false;
                plan.deferred = false;
                break;
            }
        }
    }
    if (overCards && cardPassWritesSet) {
        r << framedCardReads;
    }
    if (rememberedReads) {
        // Every iteration must see only its own cards: a producer before the read, and a Cleanup after it so the
        // next iteration starts empty. The first iteration starts empty only when the RepeatEach is the resolve's
        // first link or an earlier link cleared the set.
        int producer = -1;
        int lastClear = -1;
        int lastRead = -1;
        bool clearBeforeFirstRead = false;
        for (int i = 0; i < plan.chain.size(); ++i) {
            const ScriptAbility &sub = plan.chain.at(i);
            for (const auto &[key, value] : sub.params) {
                const QString text = value.trimmed();
                const bool on = text.compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
                if (on && (key == QLatin1String("RememberDiscarded") || key == QLatin1String("RememberChanged") ||
                           key == QLatin1String("RememberSacrificed") || key == QLatin1String("RememberDestroyed") ||
                           key == QLatin1String("RememberTargets"))) {
                    producer = i;
                } else if (on && key == QLatin1String("ForgetOtherRemembered")) {
                    producer = -1;
                    lastClear = i;
                } else if (on && sub.api == QLatin1String("Cleanup") && key == QLatin1String("ClearRemembered")) {
                    producer = -1;
                    lastClear = i;
                } else if (takesDeferredAmount(sub.api, key) &&
                           (rememberedAmountText(value) || rememberedAmountText(svars.value(text)))) {
                    if (lastRead < 0) {
                        clearBeforeFirstRead = lastClear >= 0;
                    }
                    lastRead = i;
                    if (producer < 0) {
                        r << QStringLiteral("repeat:Remembered.no-producer");
                    }
                }
            }
        }
        if (lastRead >= 0) {
            // t8-990: a Charm mode starts with nothing remembered when no sibling mode remembers anything.
            if (!clearBeforeFirstRead && link.kind != QLatin1String("SP") && link.kind != QLatin1String("AB") &&
                !link.has(QString::fromLatin1(kCharmModeFirst))) {
                r << QStringLiteral("repeat:Remembered.stale");
            }
            if (lastClear <= lastRead) {
                r << QStringLiteral("repeat:Remembered.no-cleanup");
            }
        }
    }
    // An imprinted-owner loop reads each count for its pass player where the resolver splices the passes (the cards
    // are imprinted by then), so its amounts are not the targeted-stat form refused here.
    if (plan.deferred && !plan.cardStats && !plan.fromImprintedOwners &&
        (!plan.amounts.isEmpty() || plan.damageFromCard)) {
        // Reads the card itself (cards) or a count planned before the targets are known (players): separate
        r << (plan.over == RepeatEachPlan::Over::Players
                  ? QStringLiteral("param:RepeatEach.RepeatPlayers:targeted-stat")
                  : QStringLiteral("param:RepeatEach.DefinedCards:targeted-card-stat"));
    }
    // REPEAT-COUNTS: every iteration's count is read before the first iteration runs, so none may write what it reads.
    // (A Sacrifice writes the board, so its own Amount$ is refused here unless it counts the iteration player's cards
    // and acts on that player: the resolver scopes changes per player.)
    const bool damageTogether = link.param(QStringLiteral("DamageMap")).trimmed() == QLatin1String("True");
    // T8-439: a count left to the resolver is read when its pass is planned, before any pass runs. The planner places
    // the cards earlier links move (#1909) but not their counters, taps, pumps or control, and plans no Sacrifice
    // after another link changed the board, so a link of the chain that changes what the count reads (an earlier
    // pass's, or one ahead of it in its own pass) keeps it manual, as for a baked count. Only the pass player's own
    // permanents may be exempt, and only over players.
    QList<std::pair<Amount, bool>> counted;
    for (const Amount &amount : plan.amounts) {
        counted.append({amount, false});
    }
    for (const Amount &amount : deferredCounts) {
        counted.append({amount, true});
    }
    for (const auto &[amount, deferredRead] : counted) {
        if (!amount.count) {
            continue;
        }
        const linkfacts::Reads reads = deferredRead ? deferredCountReads(amount) : countReads(amount);
        linkfacts::Writes iteration;
        linkfacts::Writes beforeAmount;
        // T8-991: every link that could write the draw history other than the pass's own draw (any position).
        linkfacts::Writes drawHistoryWriters;
        // REPEAT-SCOPED: a count of the iteration player's own board survives the pass's own writes when every
        // writing link acts on that same player (each pass is planned before it runs, and another pass touches only
        // the other players' cards). Only links at or after the count's own link qualify: the count is read before
        // the pass runs, so a link ahead of it that writes that player's board leaves it stale.
        bool scopedWrites =
            deferredRead ? plan.over == Over::Players && deferredScopedCount(amount) : iterationScopedCount(amount);
        for (int i = 0; i < plan.chain.size(); ++i) {
            const ScriptAbility &sub = plan.chain.at(i);
            // #2916: every pass is counted before the first one runs, so the amount's own link can make the next
            // pass's count stale and is checked like the others. A ChooseNumber bound is the exception: picking a
            // number changes no card. (A count left to the resolver may read the chosen number, so it stays checked.)
            if (i == amount.link && !deferredRead && sub.api == QLatin1String("ChooseNumber")) {
                continue;
            }
            // `DamageMap$ True` deals all the damage at once, after the last iteration.
            if ((!damageTogether || sub.api != QLatin1String("DealDamage")) && !leavesGraveyardAlone(amount, sub) &&
                !leavesBoardAndCommandAlone(amount, sub)) {
                iteration.add(sub);
                if (scopedWrites) {
                    linkfacts::Writes one;
                    one.add(sub);
                    // #2451, T8-513: a Sacrifice is exempt only when the amount counts the iteration player's own
                    // cards and the resolver can ask it: it scopes prompt changes per player, so another pass's
                    // sacrifice doesn't block this one, but an earlier change of the same player's board does.
                    const bool sacrificeNeverScoped =
                        sub.api == QLatin1String("Sacrifice") &&
                        (!iterationScopedCount(amount) || !pickBlockedBy(plan.chain, i).isEmpty());
                    if (linkfacts::conflicts(reads, one) &&
                        (i < amount.link || !actsOnIterationPlayer(sub) || sacrificeNeverScoped)) {
                        scopedWrites = false;
                    }
                }
                // Only a draw writes the draws counted this turn: the pass's own Draw is read by the resolver, and a
                // plain move between hand and library (the shuffle that gives the draw its count) writes nothing of it.
                const bool noDrawHistory = amount.afterPassDraw && (drawKeepsHistoryCount(sub, svars) ||
                                                                    sub.api == QLatin1String("ChangeZoneAll"));
                if (i < amount.link && !noDrawHistory) {
                    beforeAmount.add(sub);
                }
                if (!noDrawHistory) {
                    drawHistoryWriters.add(sub);
                }
            }
        }
        const QString where = QStringLiteral("repeat:%1.%2").arg(plan.chain[amount.link].api, amount.key);
        // A remembered last-known list is materialized when the pass is planned: a link that changes the cards does
        // not change what it records, so only the turn-history check below applies to it.
        // T8-991: a draw count read when its link is planned sees the pass's own draw, so only the history check
        // below judges it.
        // Any other writer of the draw history (a Draw of another player, a replacement) is still judged.
        if (!amount.lastKnownList &&
            linkfacts::conflicts(reads, amount.afterPassDraw ? drawHistoryWriters : iteration) && !scopedWrites) {
            r << where + QStringLiteral(".after-iteration");
        }
        // A turn-history count is read before the pass runs, so a link before it in this iteration that changes
        // the counted history makes it stale as well (countReads leaves those facts out of the check above).
        linkfacts::Reads history;
        history.facts = historyFacts(amount);
        if (linkfacts::conflicts(history, amount.afterPassDraw ? drawHistoryWriters : beforeAmount)) {
            r << where + QStringLiteral(".after-iteration");
        }
        // The links before the loop: a count left to the resolver is read after they are planned, as any later
        // link's amount is, and the resolver's own countsDisturbedBy() check covers baked counts alone, so this
        // support check does too (refusing it here alone would list as manual what the resolver automates).
        if (!deferredRead && plan.countsDisturbedBy(linksBefore(link, svars))) {
            r << where + QStringLiteral(".after-effect");
        }
    }
    if (link.has(QStringLiteral("NextTurnForEachPlayer"))) {
        // "During that player's next turn": each pass's Effect waits for its player's next turn and ends with it. Only
        // a loop over players whose body is Effect links with no duration of their own can say that.
        bool effectsOnly = !plan.chain.isEmpty();
        for (const ScriptAbility &sub : std::as_const(plan.chain)) {
            effectsOnly = effectsOnly && sub.api == QLatin1String("Effect") && !sub.has(QStringLiteral("Duration")) &&
                          sub.has(QStringLiteral("EffectOwner")) &&
                          sub.param(QStringLiteral("EffectOwner")).trimmed() == QLatin1String(kRememberedPlayer);
        }
        if (link.param(QStringLiteral("NextTurnForEachPlayer")).trimmed() != QLatin1String("True") ||
            plan.over != Over::Players || !effectsOnly) {
            r << QStringLiteral("param:RepeatEach.NextTurnForEachPlayer");
        } else {
            plan.nextTurnForEachPlayer = true;
        }
    }
    r.removeDuplicates();
    return plan;
}

bool RepeatEachPlan::asksForPick(const QString &api) const
{
    return over == Over::Players && std::any_of(chain.cbegin(), chain.cend(), [&api](const ScriptAbility &sub) {
               return sub.api == api && !unpromptedPick(LinkGate::without(sub));
           });
}

bool RepeatEachPlan::countsDisturbedBy(const QList<ScriptAbility> &earlier) const
{
    for (const Amount &amount : amounts) {
        linkfacts::Writes mine;
        for (const ScriptAbility &link : earlier) {
            if (!leavesGraveyardAlone(amount, link) &&
                !(amount.count &&
                  linkfacts::selectorSkipsBasicLands(countedSelector(amount), linkfacts::basicLandsMoved(link)))) {
                mine.add(link);
            }
        }
        if (amount.count && linkfacts::conflicts(countReads(amount, true), mine)) {
            return true;
        }
    }
    return false;
}

QList<ScriptAbility> RepeatEachPlan::instantiateCard(int controllerId,
                                                     const std::function<int(const QString &)> &cardStat) const
{
    QList<ScriptAbility> out = chain;
    for (ScriptAbility &sub : out) {
        for (auto &pair : sub.params) {
            if (passPlayerKey(sub, pair.first) && pair.second == QLatin1String(kRememberedController)) {
                pair.second = controllerId >= 0
                                  ? QStringLiteral("%1:%2").arg(QLatin1String(kRememberedPlayer)).arg(controllerId)
                                  : QString::fromLatin1(kRememberedPlayer);
            }
        }
    }
    for (const Amount &amount : amounts) {
        if (!amount.card) {
            continue;
        }
        const int value = qMax(0, cardStat ? cardStat(amount.stat) : 1); // -1 (the support check) reads as 1
        for (auto &pair : out[amount.link].params) {
            if (pair.first == amount.key) {
                pair.second = QString::number(value);
            }
        }
    }
    return out;
}

QList<ScriptAbility> RepeatEachPlan::instantiate(int playerId, const std::function<int(const QString &)> &stat) const
{
    QList<ScriptAbility> out = chain;
    if (playerId >= 0 && nextTurnForEachPlayer) {
        for (ScriptAbility &sub : out) {
            sub.params.append({QString::fromLatin1(kStartsOnTurnOf), QString::number(playerId)});
        }
    }
    if (playerId >= 0) {
        for (ScriptAbility &sub : out) {
            for (auto &pair : sub.params) {
                if (passPlayerKey(sub, pair.first) && pair.second == QLatin1String(kRememberedPlayer)) {
                    pair.second = QStringLiteral("%1:%2").arg(QLatin1String(kRememberedPlayer)).arg(playerId);
                } else if ((pair.first == QLatin1String("TokenAttacking") ||
                            pair.first == QLatin1String("MustAttackPlayer")) &&
                           pair.second.startsWith(QLatin1String(kRememberedPlayer)) &&
                           !pair.second.contains(QLatin1Char(':'))) {
                    // "RepeatEachPlayer" or "RepeatEachPlayer&PW" -> "RepeatEachPlayer:<id>[&PW]"
                    pair.second.insert(QByteArray(kRememberedPlayer).size(), QStringLiteral(":%1").arg(playerId));
                }
            }
        }
    }
    for (const Amount &amount : amounts) {
        if (amount.card) {
            continue;
        }
        ScriptAbility &sub = out[amount.link];
        for (auto &pair : sub.params) {
            if (pair.first == amount.key) {
                if (amount.afterPassDraw && playerId >= 0) {
                    pair.second = amount.stat; // read when the link is planned, after this pass's draw
                    continue;
                }
                const QString value = QString::number(rounded(playerId >= 0 ? stat(amount.stat) : 1, amount.round));
                // A gate's SVar is read by the link's own check as an amount: write the number as one.
                pair.second = amount.condition ? QStringLiteral("Number$%1").arg(value) : value;
            }
        }
    }
    return out;
}

namespace
{

QStringList
checkRepeatEach(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars, bool hasTarget)
{
    if (!svars) {
        return {QStringLiteral("param:RepeatEach.svars")};
    }
    const RepeatEachPlan plan = RepeatEachPlan::parse(ability, *svars);
    QStringList reasons = plan.reasons;
    // AmountFromVotes$: the body's `Votes` is a number once the resolver has inlined the pass card's count.
    QMap<QString, QString> votesSvars;
    if (plan.amountFromVotes) {
        votesSvars = *svars;
        votesSvars.insert(QStringLiteral("Votes"), QStringLiteral("Number$0"));
        svars = &votesSvars;
    }
    // The loop's own gate and target keys are judged by the shared pass after this check, which may clear them: the
    // body still has to be read then, or a gated loop with an unreadable body would count as supported.
    const auto judgedLater = [](const QString &reason) {
        static const QString prefix = QStringLiteral("param:RepeatEach.");
        static const QSet<QString> gates = {"CheckSVar", "SVarCompare", "ConditionCheckSVar", "ConditionSVarCompare"};
        const QString key = reason.startsWith(prefix) ? reason.mid(prefix.size()) : QString();
        return gates.contains(key) || key.startsWith(QLatin1String("Target"));
    };
    if (!std::all_of(reasons.cbegin(), reasons.cend(), judgedLater)) {
        reasons.removeDuplicates();
        return reasons;
    }
    const QList<ScriptAbility> chain = plan.over == RepeatEachPlan::Over::Players
                                           ? plan.instantiate(-1, [](const QString &) { return 1; })
                                       : plan.over == RepeatEachPlan::Over::Types ? plan.chain
                                                                                  : plan.instantiateCard(-1);
    // A pass over players frames its player as the remembered one, so `IsRemembered` reads it.
    TriggerScope scope;
    scope.hasRememberedPlayer = plan.over == RepeatEachPlan::Over::Players;
    // t8-796c: who picked the number an earlier ChooseNumber link of the pass body took (the pass player), so an
    // UnlessCost$ that reads `Count$ChosenNumber` and is paid by that same player is asked when the plan reaches it.
    QString pickedBy;
    for (const ScriptAbility &sub : chain) {
        if (sub.has(QStringLiteral("ValidTgts"))) {
            reasons << QStringLiteral("repeat:%1.ValidTgts").arg(sub.api); // one arrow set per link, not per player
            continue;
        }
        if (sub.api == QLatin1String("ChooseNumber")) {
            const ChooseNumberSpec number = ChooseNumberSpec::parse(sub, svars);
            pickedBy = number.reasons.isEmpty() && !number.group && !number.random && number.chooserRemembered
                           ? sub.param(QStringLiteral("Defined")).trimmed()
                           : QString();
        }
        const LateUnless late = plan.over == RepeatEachPlan::Over::Players && !pickedBy.isEmpty() &&
                                        sub.has(QStringLiteral("UnlessCost")) &&
                                        sub.param(QStringLiteral("UnlessPayer")).trimmed() == pickedBy &&
                                        UnlessSpec::parse(sub, svars).readsChosenNumber
                                    ? LateUnless::LateStore
                                    : LateUnless::No;
        // @p hasTarget: the chain's latest target, which the resolver keeps as the parent target of a body link
        // with no target of its own (`UnlessPayer$ Targeted`, Sirocco).
        reasons.append(checkAbilityLink(sub, playerChosen, svars, scope, hasTarget, late));
        if (sub.api == QLatin1String("GenericChoice")) {
            // The link check above reads only the choice itself: every Choices$ branch (and the SubAbility$ chain
            // under it) is judged link by link here, as a chain walk would.
            for (const QString &name : sub.param(QStringLiteral("Choices")).split(',', Qt::SkipEmptyParts)) {
                QString branch = name.trimmed();
                QSet<QString> walked;
                while (!branch.isEmpty() && !walked.contains(branch)) {
                    walked.insert(branch);
                    if (!svars->contains(branch)) {
                        reasons << QStringLiteral("svar-missing:") + branch;
                        break;
                    }
                    const ScriptAbility link = ScriptAbility::parse(svars->value(branch));
                    if (!link.isValid()) {
                        reasons << QStringLiteral("unparsed");
                        break;
                    }
                    reasons.append(checkAbilityLink(link, playerChosen, svars, scope, false));
                    branch = link.param(QStringLiteral("SubAbility")).trimmed();
                }
            }
        }
        if (plan.deferred && plan.over == RepeatEachPlan::Over::Players) {
            // The links of a pass over the earlier link's targeted players are spliced once the arrows are read,
            // after the chain was expanded, so a link the expansion itself resolves has no handler left to run it.
            static const QSet<QString> expanded = {"GenericChoice", "Charm",    "RepeatEach", "Repeat",
                                                   "RollDice",      "FlipCoin", "Clash",      "VillainousChoice"};
            if (expanded.contains(sub.api)) {
                reasons << QStringLiteral("repeat:RepeatEach.targeted-players-%1").arg(sub.api);
            }
        }
        if (sub.api == QLatin1String("TwoPiles")) {
            // The pile branches are not read by the link check above (the plan leaves them as written), so each
            // branch and the SubAbility$ chain under it is judged link by link here.
            for (const QString &key : {QStringLiteral("ChosenPile"), QStringLiteral("UnchosenPile")}) {
                QString branch = sub.param(key).trimmed();
                QSet<QString> walked;
                while (!branch.isEmpty() && !walked.contains(branch)) {
                    walked.insert(branch);
                    if (!svars->contains(branch)) {
                        reasons << QStringLiteral("svar-missing:") + branch;
                        break;
                    }
                    const ScriptAbility link = ScriptAbility::parse(svars->value(branch));
                    if (!link.isValid()) {
                        reasons << QStringLiteral("unparsed");
                        break;
                    }
                    if (link.has(QStringLiteral("ValidTgts"))) {
                        reasons << QStringLiteral("param:TwoPiles.targetedSub");
                    }
                    reasons.append(checkAbilityLink(link, playerChosen, svars, TriggerScope(), false));
                    branch = link.param(QStringLiteral("SubAbility")).trimmed();
                }
            }
        }
    }
    if (plan.over == RepeatEachPlan::Over::Players) {
        for (int i = 0; i < chain.size(); ++i) {
            if (const QString blocker = pickBlockedBy(chain, i); !blocker.isEmpty()) {
                reasons << QStringLiteral("prompt:after-") + blocker;
            }
        }
    }
    if (plan.over == RepeatEachPlan::Over::Types && !plan.fromImprinted) {
        // #2523: the plan reads the pool and the body, but the resolver has no per-type pass list yet and refuses
        // every such link with this same gap key (server_card_effects.cpp), so the loop stays manual until it can.
        reasons << QStringLiteral("repeat:RepeatEach.types");
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

QStringList passPlayerKeys()
{
    QStringList keys;
    for (const PassPlayerKey &row : kPassPlayerKeys) {
        const QString key = QLatin1String(row.key);
        if (!keys.contains(key)) {
            keys << key;
        }
    }
    return keys;
}

void registerRepeatEachChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        Q_UNUSED(ability)
        Q_UNUSED(playerChosen)
        return QStringList{QStringLiteral("param:RepeatEach.svars")};
    };
    check.checkWithSvars = [](const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars) {
        return checkRepeatEach(ability, playerChosen, svars, false);
    };
    check.checkWithTargets = [](const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars,
                                bool hasTarget, bool loneParentTarget) {
        return checkRepeatEach(ability, playerChosen, svars, hasTarget && loneParentTarget);
    };
    registry.add(QStringLiteral("RepeatEach"), check);
}

} // namespace rules
