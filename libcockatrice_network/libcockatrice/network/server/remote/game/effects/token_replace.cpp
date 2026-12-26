#include "token_replace.h"

#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"
#include "replacement_order.h"

#include <QMap>
#include <QSet>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/zone_names.h>

namespace effectsupport
{

namespace
{

/// TOKEN-UNREAD: whether a `Event$ CreateToken` line the server can't read may apply to tokens made under another
/// player. False only when it certainly doesn't: `ValidPlayer$ You` held for someone else, or a `ValidToken$` that
/// parses and answers No for every token of @p tokens. Anything unreadable counts as applying.
bool unreadTokenLineMayApply(const rules::ScriptAbility &r, bool holderIsOwner, const QList<rules::CardFacts> &tokens)
{
    if (r.has(QStringLiteral("ValidPlayer"))) {
        const QString who = r.param(QStringLiteral("ValidPlayer")).trimmed();
        if (who == QLatin1String("You") && !holderIsOwner) {
            return false;
        }
        if (who == QLatin1String("Opponent") && holderIsOwner) {
            return false;
        }
        if (who != QLatin1String("You") && who != QLatin1String("Opponent")) {
            return true;
        }
    }
    const QString subject =
        r.has(QStringLiteral("ValidToken")) ? r.param(QStringLiteral("ValidToken")).trimmed() : QStringLiteral("Card");
    if (subject.isEmpty() || subject.contains(QLatin1String("Remembered")) ||
        subject.contains(QLatin1String("Chosen"))) {
        return true;
    }
    const rules::ValidSelector selector = rules::ValidSelector::parse(subject);
    if (!selector.isSupported()) {
        return true;
    }
    for (rules::CardFacts seen : tokens) {
        seen.youControl = holderIsOwner;
        if (selector.matches(seen) != rules::Match::No) {
            return true;
        }
    }
    return false;
}

/// The holder of a token line the server can't read that may apply to @p tokens made under @p owner, or null. Reads
/// face-up permanents and effects' replacement lines (replacedTokenCount applies neither).
const Server_Card *unreadTokenHolder(const rules::CardScriptLibrary &library,
                                     const QList<Server_Player *> &players,
                                     const Server_Player *owner,
                                     const QList<rules::CardFacts> &tokens)
{
    for (Server_Player *p : players) {
        Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *holder : table ? table->getCards() : QList<Server_Card *>()) {
            const rules::CardFace *face = holder->getFaceDown() ? nullptr : serverrules::faceOf(library, holder);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (spec.kind == rules::ReplacementSpec::Unsupported &&
                    (spec.events & rules::ReplacementSpec::CreateTokenEvent) &&
                    unreadTokenLineMayApply(r, owner == p, tokens)) {
                    return holder;
                }
            }
        }
    }
    if (!players.isEmpty() && players.first()->getGame()) {
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(players.first()->getGame(), library)) {
            for (const rules::ScriptAbility &r : source.lines) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
                // An effect's token line the server can't read is a reason to refuse; a readable TokenAmountLine is
                // applied by replacedTokenCount / applyTokenReplacements, which read the same sources.
                if (spec.kind != rules::ReplacementSpec::TokenAmountLine &&
                    (spec.events & rules::ReplacementSpec::CreateTokenEvent) &&
                    unreadTokenLineMayApply(r, owner == source.controller, tokens)) {
                    return source.card;
                }
            }
        }
    }
    return nullptr;
}

} // namespace

bool replacedTokenCount(const rules::CardScriptLibrary &library,
                        const QList<Server_Player *> &players,
                        const Server_Player *owner,
                        const rules::CardFacts &facts,
                        int count,
                        int *out,
                        QString *reason,
                        bool allowAddToken)
{
    *out = count;
    if (count <= 0) {
        return true;
    }
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (!players.isEmpty() && players.first()->getGame()) {
        evalScope.emplace(players.first()->getGame(), library);
    }
    if (const Server_Card *unread = unreadTokenHolder(library, players, owner, {facts})) {
        if (reason) {
            *reason =
                QStringLiteral("%1 may change how many tokens are created; create them by hand").arg(unread->getName());
        }
        return false;
    }
    // One token-amount line: scales @p out for the tokens @p name holds. False: the line can't be applied, @p reason
    // is set. @p holderIsOwner: the tokens are created under the line holder's controller (`YouCtrl`).
    auto applyLine = [&](const rules::ReplacementSpec &spec, const QString &name, bool holderIsOwner) {
        if (spec.kind != rules::ReplacementSpec::TokenAmountLine) {
            return true;
        }
        rules::CardFacts seen = facts;
        seen.youControl = holderIsOwner;
        if ((spec.tokenAmount.playerYou && !holderIsOwner) || (spec.tokenAmount.playerOpponent && holderIsOwner)) {
            return true;
        }
        switch (spec.tokenAmount.validToken.matches(seen)) {
            case rules::Match::Yes:
                if (spec.tokenAmount.controllerYou) {
                    if (reason) {
                        *reason = QStringLiteral("%1 changes who controls these tokens; create them by hand").arg(name);
                    }
                    return false;
                }
                if (spec.tokenAmount.optional) {
                    if (reason) {
                        *reason = QStringLiteral("%1 may replace these tokens; create them by hand").arg(name);
                    }
                    return false;
                }
                if (!spec.tokenAmount.addScript.isEmpty() && !allowAddToken) {
                    if (reason) {
                        *reason = QStringLiteral("%1 adds a token to this one; create them by hand").arg(name);
                    }
                    return false;
                }
                if (!spec.tokenAmount.replaceScripts.isEmpty()) {
                    // The count alone can't say which token kinds result: the full plan does it.
                    if (reason) {
                        *reason = QStringLiteral("%1 changes the tokens themselves; create them by hand").arg(name);
                    }
                    return false;
                }
                *out = spec.tokenAmount.apply(*out);
                break;
            case rules::Match::Unknown:
                if (reason) {
                    *reason =
                        QStringLiteral("%1 may change how many tokens are created; create them by hand").arg(name);
                }
                return false;
            case rules::Match::No:
                break;
        }
        return true;
    };
    for (Server_Player *p : players) {
        Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *holder : table ? table->getCards() : QList<Server_Card *>()) {
            const rules::CardFace *face = holder->getFaceDown() ? nullptr : serverrules::faceOf(library, holder);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (spec.kind == rules::ReplacementSpec::TokenAmountLine && spec.tokenAmount.holderSolved &&
                    !holder->isSolved()) {
                    continue;
                }
                // The line's `YouCtrl` is its holder's controller: the token is read as that player sees it.
                if (!applyLine(spec, holder->getName(), owner == p)) {
                    return false;
                }
            }
        }
    }
    // The same lines held by an Effect (Kaya, Geist Hunter's -2): its controller is the holder.
    if (!players.isEmpty() && players.first()->getGame()) {
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(players.first()->getGame(), library)) {
            for (const rules::ScriptAbility &r : source.lines) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
                if (!applyLine(spec, source.card->getName(), owner == source.controller)) {
                    return false;
                }
            }
        }
    }
    return true;
}

namespace
{

/// Counts stop at a fixed maximum far above the 100 token cap, so many multipliers can't overflow an int and wrap
/// to a small number: a capped result is still refused by the cap check.
constexpr qint64 MAX_TOKEN_COUNT = 1000000;

int clampCount(qint64 n)
{
    return int(qMin(n, MAX_TOKEN_COUNT));
}

/// The tokens of one creation event: how many of each token script (the whole event, every batch).
struct TokenEvent
{
    QMap<QString, int> counts;
    bool adderUsed = false; ///< an `AddToken` line has applied
};

/// One face-up permanent's token line, with who holds it.
struct TokenLine
{
    const Server_Card *holder = nullptr;
    bool holderIsOwner = false; ///< the line's `YouCtrl`: the tokens are created under the holder's controller
    rules::ReplacementSpec spec;
    int rankClass = 5; ///< CR 616.1: every line is "everything else" (class 5)
    QString kind;      ///< lines of one kind do the same thing
};

} // namespace

QString applyTokenReplacements(const rules::CardScriptLibrary &library,
                               const QList<Server_Player *> &players,
                               const Server_Player *owner,
                               TokenPlan &plan,
                               const TokenAsk &ask,
                               bool *pending,
                               Server_Player **controllerOut,
                               Server_Card **copyOut)
{
    if (controllerOut) {
        *controllerOut = nullptr;
    }
    if (copyOut) {
        *copyOut = nullptr;
    }
    int before = plan.total;
    for (const auto &batch : plan.tokens) {
        before -= batch.second;
    }
    {
        QList<rules::CardFacts> planned;
        for (const auto &batch : plan.tokens) {
            if (batch.second > 0) {
                planned.append(plannedTokenFacts(library, batch.first, true, plan.tapped));
            }
        }
        if (const Server_Card *unread = unreadTokenHolder(library, players, owner, planned)) {
            return QStringLiteral("%1 may change how many tokens are created; create them by hand")
                .arg(unread->getName());
        }
    }
    // t8-438a (Crafty Cutpurse): a controller line moves the whole creation event to another player. It is applied
    // first, and every other line is then read as that player's tokens (the new controller is known).
    const Server_Player *requestedOwner = owner;
    {
        QList<QString> scripts;
        for (const auto &batch : plan.tokens) {
            if (batch.second > 0) {
                scripts.append(batch.first);
            }
        }
        Server_Player *newController = nullptr;
        auto considerController = [&](const rules::ReplacementSpec &spec, const QString &name, Server_Player *holder,
                                      bool holderIsOwner) -> QString {
            if (spec.kind != rules::ReplacementSpec::TokenAmountLine || !spec.tokenAmount.controllerYou) {
                return {};
            }
            int yes = 0;
            for (const QString &script : scripts) {
                rules::CardFacts seen = plannedTokenFacts(library, script, true, plan.tapped);
                seen.youControl = holderIsOwner;
                switch (spec.tokenAmount.validToken.matches(seen)) {
                    case rules::Match::Yes:
                        ++yes;
                        break;
                    case rules::Match::Unknown:
                        return QStringLiteral("%1 may change who controls these tokens; create them by hand").arg(name);
                    case rules::Match::No:
                        break;
                }
            }
            if (yes == 0 || holder == requestedOwner) {
                return {};
            }
            if (yes != scripts.size()) {
                return QStringLiteral("%1 changes who controls only some of these tokens; create them by hand")
                    .arg(name);
            }
            if (!controllerOut) {
                return QStringLiteral("%1 changes who controls these tokens; create them by hand").arg(name);
            }
            if (newController && newController != holder) {
                // MTG 616.1: the order of two such lines is the affected player's choice.
                return QStringLiteral("%1 and another effect change who controls these tokens; choose their order and "
                                      "create the tokens by hand")
                    .arg(name);
            }
            newController = holder;
            return {};
        };
        for (Server_Player *p : players) {
            Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
            for (const Server_Card *holder : table ? table->getCards() : QList<Server_Card *>()) {
                const rules::CardFace *face = holder->getFaceDown() ? nullptr : serverrules::faceOf(library, holder);
                for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                    if (const QString why = considerController(rules::cachedReplacementSpec(*face, r),
                                                               holder->getName(), p, requestedOwner == p);
                        !why.isEmpty()) {
                        return why;
                    }
                }
            }
        }
        if (!players.isEmpty() && players.first()->getGame()) {
            for (const serverrules::EffectReplacementSource &source :
                 serverrules::effectReplacementSources(players.first()->getGame(), library)) {
                for (const rules::ScriptAbility &r : source.lines) {
                    if (const QString why =
                            considerController(rules::cachedReplacementSpec(*source.face, r), source.card->getName(),
                                               source.controller, requestedOwner == source.controller);
                        !why.isEmpty()) {
                        return why;
                    }
                }
            }
        }
        if (newController) {
            // MTG 616.1: a line that applies to the tokens as the creating player's, but not as the new controller's
            // (Doubling Season, Chatterfang), competes with the controller change: the creating player picks the
            // order, so the effect stays manual instead of silently dropping it.
            auto appliesTo = [&](const rules::ReplacementSpec &spec, const Server_Player *holder, bool solvedOk,
                                 const Server_Player *who) {
                if (spec.kind != rules::ReplacementSpec::TokenAmountLine || spec.tokenAmount.controllerYou ||
                    !solvedOk || (spec.tokenAmount.playerYou && who != holder) ||
                    (spec.tokenAmount.playerOpponent && who == holder)) {
                    return false;
                }
                for (const QString &script : scripts) {
                    rules::CardFacts seen = plannedTokenFacts(library, script, true, plan.tapped);
                    seen.youControl = who == holder;
                    if (spec.tokenAmount.validToken.matches(seen) != rules::Match::No) {
                        return true;
                    }
                }
                return false;
            };
            auto competes = [&](const rules::ReplacementSpec &spec, const Server_Player *holder, bool solvedOk) {
                return appliesTo(spec, holder, solvedOk, requestedOwner) &&
                       !appliesTo(spec, holder, solvedOk, newController);
            };
            for (Server_Player *p : players) {
                Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
                for (const Server_Card *holder : table ? table->getCards() : QList<Server_Card *>()) {
                    const rules::CardFace *face =
                        holder->getFaceDown() ? nullptr : serverrules::faceOf(library, holder);
                    for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                        if (competes(spec, p, !spec.tokenAmount.holderSolved || holder->isSolved())) {
                            return QStringLiteral("%1 and another effect change these tokens; choose their order and "
                                                  "create the tokens by hand")
                                .arg(holder->getName());
                        }
                    }
                }
            }
            if (!players.isEmpty() && players.first()->getGame()) {
                for (const serverrules::EffectReplacementSource &source :
                     serverrules::effectReplacementSources(players.first()->getGame(), library)) {
                    for (const rules::ScriptAbility &r : source.lines) {
                        if (competes(rules::cachedReplacementSpec(*source.face, r), source.controller, true)) {
                            return QStringLiteral("%1 and another effect change these tokens; choose their order and "
                                                  "create the tokens by hand")
                                .arg(source.card->getName());
                        }
                    }
                }
            }
            // The new controller's own lines the server can't read are judged as the tokens' owner now.
            QList<rules::CardFacts> planned;
            for (const QString &script : scripts) {
                planned.append(plannedTokenFacts(library, script, true, plan.tapped));
            }
            if (const Server_Card *unread = unreadTokenHolder(library, players, newController, planned)) {
                return QStringLiteral("%1 may change how many tokens are created; create them by hand")
                    .arg(unread->getName());
            }
            owner = newController;
            *controllerOut = newController;
        }
    }
    TokenEvent start;
    QStringList scriptOrder;
    for (const auto &batch : plan.tokens) {
        start.counts[batch.first] += batch.second;
        if (!scriptOrder.contains(batch.first)) {
            scriptOrder.append(batch.first);
        }
    }

    // t8-438b: whether @p holder's "first time each turn" gate holds: the tokens its controller created this turn.
    QString gateFailure;
    auto firstTokensThisTurn = [&](Server_Player *p, const Server_Card *holder, const rules::CardFace &face) {
        Server_Game *game = p->getGame();
        if (!game) {
            gateFailure = QStringLiteral("%1 can't tell if this is the first time tokens are created this turn")
                              .arg(holder->getName());
            return false;
        }
        const QList<Server_Player *> live = serverrules::livePlayers(game);
        rules::BoardView board =
            serverrules::buildBoard(live, library, p, holder, serverrules::anyTypeChangingStatic(live, library));
        board.yourTurn = game->getActivePlayer() == p->getPlayerId();
        board.turnHistory = serverrules::turnHistoryFor(game);
        board.viewerId = p->getPlayerId();
        for (const Server_Player *other : live) {
            if (other != p) {
                board.opponentIds.append(other->getPlayerId());
            }
        }
        const std::optional<int> made =
            rules::CountExpr::parse(QStringLiteral("Count$ThisTurnEntered_Battlefield_Card.tokenCreated+YouOwn"),
                                    face.svars)
                .evaluate(board);
        if (!made) {
            gateFailure = QStringLiteral("%1 can't tell if this is the first time tokens are created this turn")
                              .arg(holder->getName());
            return false;
        }
        return *made == 0;
    };

    QList<TokenLine> lines;
    for (Server_Player *p : players) {
        Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *holder : table ? table->getCards() : QList<Server_Card *>()) {
            const rules::CardFace *face = holder->getFaceDown() ? nullptr : serverrules::faceOf(library, holder);
            int index = 0;
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                ++index;
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (spec.kind != rules::ReplacementSpec::TokenAmountLine || spec.tokenAmount.controllerYou ||
                    (spec.tokenAmount.playerYou && owner != p) || (spec.tokenAmount.playerOpponent && owner == p) ||
                    (spec.tokenAmount.holderSolved && !holder->isSolved()) ||
                    (spec.tokenAmount.playerTurn && p->getGame()->getActivePlayer() != p->getPlayerId())) {
                    continue;
                }
                const auto &gated = spec.tokenAmount;
                if ((gated.holderAttached || (gated.copyOfAttached && !gated.copyPicked)) && !holder->getParentCard()) {
                    continue;
                }
                if (gated.holderAttached && holder->getParentCard()) {
                    // "attached to a creature": an Equipment stays attached to a permanent that stopped being one
                    // (no CR 704.5n unattach here), so the host's current types are read.
                    const rules::CardFacts host = serverrules::factsOf(library, holder->getParentCard(), p == owner);
                    if (!host.typesKnown) {
                        return QStringLiteral(
                                   "%1 can't tell if it is attached to a creature; create the tokens by hand")
                            .arg(holder->getName());
                    }
                    if (!host.types.contains(QStringLiteral("Creature"))) {
                        continue;
                    }
                }
                if (gated.oncePerTurn && before > 0) {
                    // Tokens an earlier link of this resolve makes aren't in the turn history yet.
                    return QStringLiteral("%1 can't tell if this is the first time tokens are created this turn; "
                                          "create the tokens by hand")
                        .arg(holder->getName());
                }
                if (gated.oncePerTurn && !firstTokensThisTurn(p, holder, *face)) {
                    if (!gateFailure.isEmpty()) {
                        return gateFailure;
                    }
                    continue;
                }
                TokenLine line;
                line.holder = holder;
                line.holderIsOwner = owner == p;
                line.spec = spec;
                line.kind = QStringLiteral("%1|%2|%3").arg(holder->getName()).arg(index).arg(line.holderIsOwner);
                lines.append(line);
            }
        }
    }
    // The same lines held by an Effect (Kaya, Geist Hunter's -2): its controller is the holder.
    if (!players.isEmpty() && players.first()->getGame()) {
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(players.first()->getGame(), library)) {
            int index = 0;
            for (const rules::ScriptAbility &r : source.lines) {
                ++index;
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
                if (spec.kind != rules::ReplacementSpec::TokenAmountLine || spec.tokenAmount.controllerYou ||
                    (spec.tokenAmount.playerYou && owner != source.controller) ||
                    (spec.tokenAmount.playerOpponent && owner == source.controller)) {
                    continue;
                }
                TokenLine line;
                line.holder = source.card;
                line.holderIsOwner = owner == source.controller;
                line.spec = spec;
                line.kind = QStringLiteral("effect|%1|%2|%3").arg(source.effectId).arg(index).arg(line.holderIsOwner);
                lines.append(line);
            }
        }
    }
    if (lines.isEmpty()) {
        return {};
    }

    QHash<QString, rules::CardFacts> factsOf;
    auto factsFor = [&](const QString &script) -> const rules::CardFacts & {
        auto it = factsOf.find(script);
        if (it == factsOf.end()) {
            it = factsOf.insert(script, plannedTokenFacts(library, script, true, plan.tapped));
        }
        return *it;
    };
    auto matchOf = [&](const TokenLine &line, const QString &script) {
        rules::CardFacts seen = factsFor(script);
        seen.youControl = line.holderIsOwner;
        return line.spec.tokenAmount.validToken.matches(seen);
    };

    // "You may instead": the creating player answers once per creation event, before the lines are ordered.
    bool copyChosen = false;
    Server_Card *copiedHost = nullptr;
    {
        // CR 616.1: with two copy replacements the player picks which applies; that choice stays manual.
        const TokenLine *firstCopy = nullptr;
        for (const TokenLine &line : lines) {
            if (!line.spec.tokenAmount.copyOfAttached) {
                continue;
            }
            if (firstCopy) {
                return QStringLiteral("%1 and %2 both copy these tokens; choose which applies and create the "
                                      "tokens by hand")
                    .arg(firstCopy->holder->getName(), line.holder->getName());
            }
            firstCopy = &line;
        }
    }
    for (int i = 0; i < lines.size(); ++i) {
        if (!lines[i].spec.tokenAmount.optional) {
            continue;
        }
        const QString name = lines[i].holder->getName();
        if (lines[i].spec.tokenAmount.copyOfAttached) {
            if (!copyOut) {
                return QStringLiteral("%1 may replace these tokens with copies; create them by hand").arg(name);
            }
        }
        bool yes = false;
        for (auto it = start.counts.begin(); it != start.counts.end(); ++it) {
            const rules::Match m = it.value() > 0 ? matchOf(lines[i], it.key()) : rules::Match::No;
            if (m == rules::Match::Unknown) {
                return QStringLiteral("%1 may replace these tokens; create them by hand").arg(name);
            }
            yes = yes || m == rules::Match::Yes;
        }
        if (!yes) {
            // Another line may turn the tokens into ones this line takes; that order isn't asked about.
            for (int other = 0; other < lines.size(); ++other) {
                const auto &changes = lines[other].spec.tokenAmount;
                if (other != i &&
                    (!changes.replaceScripts.isEmpty() || !changes.addScript.isEmpty() || !changes.choices.isEmpty())) {
                    return QStringLiteral("%1 may replace these tokens; create them by hand").arg(name);
                }
            }
            lines.removeAt(i--);
            continue;
        }
        const auto choices = lines[i].spec.tokenAmount.choices;
        QStringList scripts = lines[i].spec.tokenAmount.replaceScripts;
        for (const auto &choice : choices) {
            scripts += choice.second;
        }
        for (const QString &script : scripts) {
            if (!library.findToken(script)) {
                return QStringLiteral("%1 makes a token the server has no script for; create them by hand").arg(name);
            }
        }
        if (!ask) {
            return QStringLiteral("%1 may replace these tokens; create them by hand").arg(name);
        }
        const bool copyLine = lines[i].spec.tokenAmount.copyOfAttached;
        Server_Card *copyTarget = copyLine ? const_cast<Server_Card *>(lines[i].holder->getParentCard()) : nullptr;
        auto pickKey = [](const Server_Card *card) {
            return QStringLiteral("c%1:%2").arg(card->getZone()->getPlayer()->getPlayerId()).arg(card->getId());
        };
        // A face-down permanent's real name is hidden from the other players.
        auto shownName = [](const Server_Card *card) {
            return card->getFaceDown() ? QStringLiteral("a face-down card") : card->getName();
        };
        QList<Server_Card *> pickable;
        if (lines[i].spec.tokenAmount.copyPicked) {
            // t8-438c: the permanents the selector allows; none means nothing to copy (the line doesn't apply).
            for (Server_Player *p : players) {
                Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
                for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
                    if (card->isOfferedTrigger() || card->getPhasedOut()) {
                        continue; // a phased-out permanent is treated as though it doesn't exist (CR 702.26b)
                    }
                    const rules::Match m = lines[i].spec.tokenAmount.copyPick.matches(
                        serverrules::factsOf(library, card, p == owner, card == lines[i].holder));
                    if (m == rules::Match::Unknown) {
                        return QStringLiteral("%1 can't tell whether %2 can be copied; create the tokens by hand")
                            .arg(name, shownName(card));
                    }
                    if (m == rules::Match::Yes) {
                        pickable.append(card);
                    }
                }
            }
            if (pickable.isEmpty()) {
                lines.removeAt(i--);
                continue;
            }
            copyTarget = nullptr;
        }
        PromptSpec prompt;
        prompt.responderId = owner->getPlayerId();
        prompt.text = QStringLiteral("%1: replace the tokens being created?").arg(name);
        if (choices.isEmpty()) {
            prompt.kind = PromptSpec::Confirm;
            prompt.options = {{QStringLiteral("yes"), QStringLiteral("Yes")},
                              {QStringLiteral("no"), QStringLiteral("No")}};
        } else {
            prompt.kind = PromptSpec::PickMode;
            prompt.options = {{QStringLiteral("no"), QStringLiteral("Don't replace them")}};
            for (int n = 0; n < choices.size(); ++n) {
                prompt.options.append({QString::number(n), choices[n].first});
            }
        }
        QStringList keys;
        if (!ask(prompt, keys)) {
            if (pending) {
                *pending = true;
            }
            return QStringLiteral("%1 may replace these tokens; create them by hand").arg(name);
        }
        if (keys.value(0) == QLatin1String("no")) {
            lines.removeAt(i--);
            continue;
        }
        if (!pickable.isEmpty()) {
            copyTarget = pickable.first();
            if (pickable.size() > 1) {
                PromptSpec pick;
                pick.kind = PromptSpec::PickCards;
                pick.responderId = owner->getPlayerId();
                pick.min = 1;
                pick.max = 1;
                pick.text = QStringLiteral("%1: choose a creature to copy").arg(name);
                for (const Server_Card *card : pickable) {
                    PromptOption o;
                    o.key = pickKey(card);
                    o.label = shownName(card);
                    o.playerId = card->getZone()->getPlayer()->getPlayerId();
                    o.zoneName = ZoneNames::TABLE;
                    o.cardId = card->getId();
                    pick.options.append(o);
                }
                QStringList picked;
                if (!ask(pick, picked)) {
                    if (pending) {
                        *pending = true;
                    }
                    return QStringLiteral("%1 may replace these tokens; create them by hand").arg(name);
                }
                copyTarget = nullptr;
                for (Server_Card *card : pickable) {
                    if (pickKey(card) == picked.value(0)) {
                        copyTarget = card;
                    }
                }
                if (!copyTarget) {
                    return QStringLiteral("%1: that permanent can't be copied; create the tokens by hand").arg(name);
                }
            }
        }
        // The replacement tokens take their own script's power, type and colour.
        if (!plan.pt.isEmpty() || plan.chosenType || plan.chosenColor || !plan.counterType.isEmpty()) {
            return QStringLiteral("%1 replaces tokens that enter with special instructions; create them by hand")
                .arg(name);
        }
        if (!choices.isEmpty()) {
            lines[i].spec.tokenAmount.replaceScripts = choices.value(keys.value(0).toInt()).second;
            lines[i].kind += QLatin1Char('|') + keys.value(0);
        }
        if (copyLine) {
            *copyOut = copyTarget;
            copiedHost = copyTarget;
            copyChosen = true;
            lines.removeAt(i--);
        }
    }
    if (copyChosen) {
        // The other lines read the copies' types (CR 616.1: replacements apply to the event as it now stands), not the
        // planned token scripts: a line the copy would answer differently, or can't be answered for, stays manual.
        const rules::CardFacts copyFacts = serverrules::factsOf(library, copiedHost, true);
        for (const TokenLine &line : lines) {
            rules::CardFacts copy = copyFacts;
            copy.youControl = line.holderIsOwner;
            copy.isToken = true;
            copy.tokenKnown = true;
            const rules::Match asCopy = line.spec.tokenAmount.validToken.matches(copy);
            for (auto it = start.counts.begin(); it != start.counts.end(); ++it) {
                if (it.value() > 0 && (asCopy == rules::Match::Unknown || asCopy != matchOf(line, it.key()))) {
                    return QStringLiteral("%1 and a copy replacement apply to these tokens; choose their order and "
                                          "create them by hand")
                        .arg(line.holder->getName());
                }
            }
        }
        // The copies take their own values; a line that adds or swaps token kinds can't be told apart from them.
        for (const TokenLine &line : lines) {
            const auto &changes = line.spec.tokenAmount;
            if (!changes.replaceScripts.isEmpty() || !changes.addScript.isEmpty() || !changes.choices.isEmpty()) {
                return QStringLiteral("%1 and a copy replacement apply to these tokens; create them by hand")
                    .arg(line.holder->getName());
            }
        }
    }
    if (lines.isEmpty()) {
        return {};
    }

    QString reason;
    auto applies = [&](const TokenEvent &event, const TokenLine &line) {
        bool any = false;
        for (auto it = event.counts.begin(); it != event.counts.end(); ++it) {
            if (it.value() <= 0) {
                continue;
            }
            const rules::Match m = matchOf(line, it.key());
            if (m == rules::Match::Unknown) {
                reason = QStringLiteral("%1 may change how many tokens are created; create them by hand")
                             .arg(line.holder->getName());
                return Applicability::Unknown;
            }
            any = any || m == rules::Match::Yes;
        }
        if (any && !line.spec.tokenAmount.addScript.isEmpty() && !library.findToken(line.spec.tokenAmount.addScript)) {
            reason = QStringLiteral("%1 adds a token the server has no script for; create them by hand")
                         .arg(line.holder->getName());
            return Applicability::Unknown;
        }
        if (any) {
            for (const QString &script : line.spec.tokenAmount.replaceScripts) {
                if (!library.findToken(script)) {
                    reason = QStringLiteral("%1 makes a token the server has no script for; create them by hand")
                                 .arg(line.holder->getName());
                    return Applicability::Unknown;
                }
            }
        }
        return any ? Applicability::Yes : Applicability::No;
    };
    auto apply = [&](const TokenEvent &event, const TokenLine &line) {
        TokenEvent next = event;
        const auto &amount = line.spec.tokenAmount;
        qint64 matching = 0;
        QMap<QString, int> replaced;
        for (auto it = next.counts.begin(); it != next.counts.end(); ++it) {
            if (it.value() > 0 && matchOf(line, it.key()) == rules::Match::Yes) {
                matching += it.value();
                if (!amount.replaceScripts.isEmpty()) {
                    replaced.insert(it.key(), it.value());
                } else if (amount.addScript.isEmpty()) {
                    it.value() = clampCount(amount.apply(it.value()));
                }
            }
        }
        if (!amount.replaceScripts.isEmpty()) {
            // "instead create one of each": the matching tokens are taken away, then each replacement script gets them.
            for (auto it = replaced.begin(); it != replaced.end(); ++it) {
                next.counts[it.key()] = 0;
            }
            for (auto it = replaced.begin(); it != replaced.end(); ++it) {
                for (const QString &script : amount.replaceScripts) {
                    next.counts[script] = clampCount(qint64(next.counts.value(script)) + it.value());
                }
            }
        }
        if (!amount.addScript.isEmpty()) {
            int &added = next.counts[amount.addScript];
            added = clampCount(qint64(added) + (amount.addAmount > 0 ? qint64(amount.addAmount) : matching));
            next.adderUsed = true;
        }
        return next;
    };
    auto better = [](const TokenEvent &a, const TokenEvent &b) {
        for (auto it = b.counts.begin(); it != b.counts.end(); ++it) {
            if (a.counts.value(it.key()) < it.value()) {
                return false;
            }
        }
        return true;
    };
    auto stateKey = [](const TokenEvent &event) {
        QString key = event.adderUsed ? QStringLiteral("+") : QStringLiteral("-");
        for (auto it = event.counts.begin(); it != event.counts.end(); ++it) {
            key += QStringLiteral("%1=%2;").arg(it.key()).arg(it.value());
        }
        return key;
    };
    auto lineKind = [](const TokenLine &line) { return line.kind; };

    const OrderResult<TokenEvent> result = orderReplacements(start, lines, applies, apply, better, stateKey, lineKind);
    // The line to blame for a refusal: the first that applies to the tokens as they start.
    const QString searchReason = reason;
    QString firstHolder = lines.first().holder->getName();
    for (const TokenLine &line : lines) {
        if (applies(start, line) == Applicability::Yes) {
            firstHolder = line.holder->getName();
            break;
        }
    }
    switch (result.kind) {
        case OrderResult<TokenEvent>::Kind::Unknown:
            return searchReason.isEmpty()
                       ? QStringLiteral("%1 may change how many tokens are created; create them by hand")
                             .arg(lines.value(result.unknownLine).holder->getName())
                       : searchReason;
        case OrderResult<TokenEvent>::Kind::TooMany:
            return QStringLiteral("%1 and too many other token replacements apply; create the tokens by hand")
                .arg(firstHolder);
        case OrderResult<TokenEvent>::Kind::Choice:
            // MTG 616.1: the creating player picks the order and no order is at least as good as every other.
            return QStringLiteral("%1 and another token replacement apply; choose their order and create the "
                                  "tokens by hand")
                .arg(firstHolder);
        case OrderResult<TokenEvent>::Kind::Unique:
            break;
    }
    const TokenEvent &chosen = result.state;
    // AddTriggersFrom: only the tokens this ability itself creates carry the exiled cards' triggers (CR 111.3). A
    // token another effect adds or swaps in is not one of them, and the plan holds no per-token marking, so a changed
    // set of scripts stays manual.
    if (plan.addTriggersFromExiled) {
        QSet<QString> asPlanned;
        QSet<QString> asChosen;
        for (auto it = start.counts.begin(); it != start.counts.end(); ++it) {
            if (it.value() > 0) {
                asPlanned.insert(it.key());
            }
        }
        for (auto it = chosen.counts.begin(); it != chosen.counts.end(); ++it) {
            if (it.value() > 0) {
                asChosen.insert(it.key());
            }
        }
        if (chosen.adderUsed || asPlanned != asChosen) {
            return QStringLiteral("%1 adds or replaces tokens made with another card's triggers; create them by hand")
                .arg(firstHolder);
        }
    }
    // The added token takes none of this link's options (enters tapped, attacking, at end of turn, remembered, P/T).
    if (chosen.adderUsed &&
        (plan.tapped || plan.attacking != rules::TokenEffect::Attacking::None ||
         plan.atEot != rules::TokenEffect::EndStep::None || plan.rememberTokens || !plan.pt.isEmpty())) {
        return QStringLiteral("%1 adds a token to tokens that enter with special instructions; create them by hand")
            .arg(firstHolder);
    }
    qint64 total = before;
    for (int n : chosen.counts) {
        total += n;
    }
    if (total > MAX_TOKENS_PER_RESOLVE) {
        if (total < MAX_TOKEN_COUNT) {
            return QStringLiteral(
                       "this action would create %1 tokens, which exceeds the %2-token cap and must be resolved "
                       "manually")
                .arg(total)
                .arg(MAX_TOKENS_PER_RESOLVE);
        }
        return QStringLiteral(
                   "this action would create more than %1 tokens, which exceeds the %1-token cap and must be resolved "
                   "manually")
            .arg(MAX_TOKENS_PER_RESOLVE);
    }
    QList<QPair<QString, int>> tokens;
    for (const QString &script : scriptOrder) {
        tokens.append({script, chosen.counts.value(script)});
    }
    for (auto it = chosen.counts.begin(); it != chosen.counts.end(); ++it) {
        if (!scriptOrder.contains(it.key())) {
            tokens.append({it.key(), it.value()});
        }
    }
    plan.tokens = tokens;
    plan.total = int(total);
    return {};
}

} // namespace effectsupport
