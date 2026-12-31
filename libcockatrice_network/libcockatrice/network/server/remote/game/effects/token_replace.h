// DOUBLE-TOKEN: the "creates twice that many of those tokens instead" replacement
// (rules::ReplacementSpec::TokenAmountLine). One entry point shared by every handler that plans tokens; the plans are
// scaled before any step is recorded, so the extra tokens are created, counted against the 100 token cap and undone
// like the ones the effect asked for.

#ifndef TOKEN_REPLACE_H
#define TOKEN_REPLACE_H

#include "../effect_support_token_planner.h"
#include "../server_prompt.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <functional>

class Server_Card;
class Server_Player;

namespace effectsupport
{

/// Asks a resolving player a question; false while it is unanswered.
using TokenAsk = std::function<bool(const PromptSpec &, QStringList &)>;

/// What @p count tokens with @p facts (what one token will be) become when created under @p owner, after every
/// TokenAmountLine (a permanent's, or an Effect's). Lines multiply, so their order never changes the result (a doubling
/// and a tripling make six whichever the owner chooses first). Returns false, with @p reason set, when a line can't be
/// judged (the selector needs types the server doesn't know), so the effect stays manual.
bool replacedTokenCount(const rules::CardScriptLibrary &library,
                        const QList<Server_Player *> &players,
                        const Server_Player *owner,
                        const rules::CardFacts &facts,
                        int count,
                        int *out,
                        QString *reason,
                        bool allowAddToken = false);

/// With @p allowAddToken false (every caller but applyTokenReplacements) a matching `Type$ AddToken` line ("those
/// tokens plus an additional Food token") can't be applied, so it refuses with a reason and the effect stays manual.

/// Applies every TokenAmountLine (a permanent's, or an Effect's) to the whole creation event of @p plan (made by
/// planTokens under @p owner). F2-1: every order of the lines is tried (replacement_order.h) and each line applies at
/// most once. A multiplier scales the matching kinds; a `Type$ AddToken` line adds one batch of its own token
/// (`Amount$`, or "that many" of the matching tokens when omitted). When one order gives at least as many of each kind
/// as every other it is used; otherwise (MTG 616.1: the creating player picks) the effect stays manual. @p plan.total
/// is kept to the whole resolve: the 100 token cap applies to the best order's amounts. Returns the reason the plan
/// can't be applied, or empty. t8-438a: a line that changes who controls the tokens (Crafty Cutpurse) is applied first
/// and the other lines are read for the new controller, who is stored in @p controllerOut; a caller that passes none
/// (every caller that can't create the tokens under someone else) is refused. A "you may" line (`Optional$`) that
/// applies is put to @p owner through @p ask; without @p ask it refuses. @p pending is set when the question is still
/// open: the caller stops there.
/// t8-438b: a "you may instead create copies of the permanent this is attached to" line (Mirrormind Crown, Moonlit
/// Meditation) that the player accepts stores the permanent to copy in @p copyOut: every token of @p plan (its counts
/// after the other lines) is then a copy of it. A caller that passes none can't make copies and is refused.
QString applyTokenReplacements(const rules::CardScriptLibrary &library,
                               const QList<Server_Player *> &players,
                               const Server_Player *owner,
                               TokenPlan &plan,
                               const TokenAsk &ask = {},
                               bool *pending = nullptr,
                               Server_Player **controllerOut = nullptr,
                               Server_Card **copyOut = nullptr);

} // namespace effectsupport

#endif
