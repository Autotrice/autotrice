#ifndef SERVER_EFFECT_SUPPORT_TOKEN_PLANNER_H
#define SERVER_EFFECT_SUPPORT_TOKEN_PLANNER_H

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/valid_selector.h>

struct EffectPlanContext;

namespace rules
{
class CardScriptLibrary;
struct ScriptAbility;
} // namespace rules

/**
 * Token planning: what a Token link would create (planTokens) and what the tokens will be (plannedTokenFacts).
 * Part of effect_support.h (#4657); include this header for these helpers alone.
 */
namespace effectsupport
{

/// Most tokens one resolve may create; a typo'd amount must not flood the table.
constexpr int MAX_TOKENS_PER_RESOLVE = 100;

/// What a Token link would create. @p total counts the tokens of the whole resolve so far (input and output), so
/// the cap holds across links.
struct TokenPlan
{
    QList<QPair<QString, int>> tokens; ///< token script names and how many of each
    bool tapped = false;               ///< they enter tapped
    rules::PlayerSpec owner{rules::PlayerSpec::Kind::You, QStringLiteral("You"), -1}; ///< `TokenOwner$` player spec
    rules::TokenEffect::Attacking attacking = rules::TokenEffect::Attacking::None;    ///< TokenAttacking$
    int attackPlayerId = -1;
    bool blockingTriggeredAttacker = false; ///< TokenBlocking$ TriggeredAttacker
    bool attackPlaneswalkers = false;
    rules::TokenEffect::EndStep atEot = rules::TokenEffect::EndStep::None; ///< AtEOT$
    rules::TokenEffect::EndStepCondition atEotCondition =
        rules::TokenEffect::EndStepCondition::None; ///< AtEOTCondition$
    bool rememberTokens = false;                    ///< RememberTokens$ True
    bool chosenType = false;                        ///< TokenTypes$ ChosenType: the source's chosen creature type
    bool chosenColor = false;                       ///< TokenColors$ ChosenColor: the source's chosen colour
    bool rememberSource = false;        ///< RememberSource$: each token remembers the resolving source permanent
    bool addTriggersFromExiled = false; ///< AddTriggersFrom$ ExiledCards
    bool rememberExiled = false;        ///< TokenRemembered$ ExiledCards
    QString pt; ///< EXPR-COUNT-2: `TokenPower$`/`TokenToughness$` as "P/T"; empty keeps the token script's own
    /// TOKEN-COUNTERS: `WithCountersType$` / `WithCountersAmount$`: counters each new token enters with.
    QString counterType;
    int counterAmount = 0;
    QStringList pumpKeywords;        ///< W11-TOKEN-PUMP: `PumpKeywords$` each new token gains
    bool pumpUntilEndOfTurn = false; ///< `PumpDuration$ EOT`; otherwise the tokens keep them
    int total = 0;
};

/// Reads a Token link. Returns the reason the server can't create these tokens, or an empty string. With @p ctx a
/// computed `TokenAmount$` (SVar or `Count$...`) is worked out through amountOf; without it only integers are read.
QString planTokens(const rules::CardScriptLibrary &library,
                   const rules::ScriptAbility &link,
                   TokenPlan &plan,
                   const EffectPlanContext *ctx = nullptr,
                   bool countersHandled = false);

/// What one token of @p script will be once it is on the battlefield, for counts later in the same resolve.
rules::CardFacts
plannedTokenFacts(const rules::CardScriptLibrary &library,
                  const QString &script,
                  bool youControl,
                  bool tapped,
                  const QString &pt = {},           ///< EXPR-COUNT-2: a TokenPower$/TokenToughness$ "P/T" override
                  const QString &chosenType = {},   ///< `TokenTypes$ ChosenType`: the creature type the token gets
                  const QString &chosenColor = {}); ///< `TokenColors$ ChosenColor`: the colour letter it gets

} // namespace effectsupport

#endif // SERVER_EFFECT_SUPPORT_TOKEN_PLANNER_H
