// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TOKEN_EFFECT_H
#define COCKATRICE_RULES_TOKEN_EFFECT_H

#include "alt_cast_spec.h"
#include "card_script.h"
#include "player_spec.h"

#include <QMap>
#include <QString>
#include <QStringList>

namespace rules
{

/// One battlefield `Exile<1/CARDNAME>` (pick.self) or `Exile<1/Valid>` part of an activated ability's cost into
/// @p pick (its kind is ReturnToHand, the battlefield move it shares, sent to exile instead). False otherwise.
bool readCostExilePart(const CostPart &part, AltCostPick &pick);

/**
 * The part of a Forge `Token` effect the server can run (docs/forge-rules.md, build order 7b):
 * integer `TokenAmount$` of each named `TokenScript$` for the caster, optionally tapped.
 * Anything else is listed in `unsupported` as a short reason for the coverage report.
 */
struct TokenEffect
{
    QStringList scripts; ///< Token script names (file base names), trimmed.
    int amount = 1;      ///< How many of each script.
    bool tapped = false;
    /// `AtEOT$`: what happens to the tokens, and when. Exile, Sacrifice and Destroy are at the beginning of the next
    /// end step (any player's). ExileCombat and SacrificeCombat are at the beginning of the next end of combat step.
    /// ReturnToHand is at the beginning of the next end step too (the permanent goes to its owner's hand).
    /// The Your* forms are the token owner's own: YourSacrifice and YourExile at the beginning of that player's next
    /// end step, YourSacrificeUpkeep at the beginning of that player's next upkeep (accepted only for `TokenOwner$
    /// You`). SacrificeUpkeep is at the beginning of the next upkeep, whoever's it is.
    enum class EndStep
    {
        None,
        Exile,
        Sacrifice,
        Destroy,
        ExileCombat,
        SacrificeCombat,
        YourSacrifice,
        YourExile,
        YourSacrificeUpkeep,
        YourExileUpkeep,
        ReturnToHand,    ///< `Hand`: the permanent goes to its owner's hand at the beginning of the next end step.
        SacrificeUpkeep, ///< `SacrificeUpkeep`: sacrificed at the beginning of the next upkeep (any player's).
        /// `PutCounter` with `RemovePhase$ End of Turn`: at the beginning of the next end step the permanent loses as
        /// many counters of that kind as the put gave it (at most what it has). The count rides in the duty's
        /// conditionSourceZoneChanges. Never named by an `AtEOT$` value, so endStepFromName does not return them.
        RemoveP1P1Counters,
        RemoveM1M1Counters,
        /// Sacrificed at the beginning of the cleanup step (the turn ending), not the end step (K:MayFlashSac). Never
        /// named by an `AtEOT$` value.
        SacrificeCleanup
    } atEot = EndStep::None;
    /// The action an `AtEOT$` value names (`SacrificeCtrl` reads as Sacrifice), or None for one no part of the
    /// server runs (Hand, Library, ...). Shared by every parser that reads the key.
    static EndStep endStepFromName(const QString &name);
    /// `AtEOTCondition$ <SVar>`: the end-step action is done only while this holds when the step begins (the card
    /// text's "unless ..."). Only the two SVar shapes below are read; any other stays manual.
    enum class EndStepCondition
    {
        None,
        NoCitysBlessing,     ///< `Count$Blessing.0.1`: only if the duty's player lacks the city's blessing
        SourceNotRingBearer, ///< `Count$Compare X EQ0.1.0` with `X=Count$Valid Card.Self+IsRingbearer`
        Unsupported
    } endStepCondition = EndStepCondition::None;
    /// Reads the condition SVar @p name from @p svars (Unsupported when @p svars is null or the text is not one of
    /// the shapes above). Shared by every parser that reads the key.
    static EndStepCondition endStepConditionFromSVar(const QString &name, const QMap<QString, QString> *svars);
    /// `RememberTokens$ True` (or `RememberOriginalTokens$ True`: this server applies no token-substitution
    /// replacement, so the original token is the token made): later links of the chain read the new tokens as
    /// `Defined$ Remembered`. Parsing accepts it only when every later link that reads them is one the server can run
    /// against the tokens once they exist (the resolve pauses and plans them on the real board).
    bool rememberTokens = false;
    /// `ImprintTokens$ True`: the new tokens are imprinted on the source permanent, where later links read them as
    /// `Defined$ Imprinted` (the resolve pauses and plans those on the real board).
    bool imprintTokens = false;
    /// `TokenRemembered$ ExiledCards`: each new token remembers the cards the ability's own cost exiled earlier in
    /// the same resolve (a trigger's `Cost$ ... ExileAnyGrave<..>`). The memory sits on the token (as
    /// RememberSource does), not in the resolve's remembered set; it goes with the token when it leaves play.
    bool rememberExiled = false;
    /// `AddTriggersFrom$ ExiledCards`: each new token also has the triggered abilities of the cards the ability's
    /// cost exiled. Read only on an activated ability whose cost parts are all `Exile<1/..>` (readCostExilePart),
    /// so the server pays it and knows which cards they are.
    bool addTriggersFromExiled = false;
    /// `RememberSource$ True`: each new token remembers the permanent that made it, so the token's own static can
    /// read that card (`Remembered$CardCounters.<KIND>`). The memory is written on the token when it enters, not
    /// merged into the resolve's remembered set; the server supports a source permanent on the battlefield.
    bool rememberSource = false;
    /// `TokenTypes$ ChosenType` / `TokenColors$ ChosenColor`: each new token is the creature type / colour the source
    /// permanent chose (ChooseType / ChooseColor as it entered). The server reads the choice when the token is made.
    bool chosenType = false;
    bool chosenColor = false;
    /// TOKEN-TAIL: a later link attaches the remembered token (Equipment/Aura to it, or it to this permanent).
    bool attachesRemembered = false;
    /// `TokenAttacking$`: the tokens enter attacking (rule 508.4) when made during combat.
    enum class Attacking
    {
        None,
        Source, ///< `True`: whoever the source attacks, else the only opponent, else asked
        Player, ///< `Remembered` / `RememberedPlayer` inside a RepeatEach: attackPlayerId (or its planeswalkers)
        TriggeredTarget,  ///< `TriggeredAttackedTarget`: what the triggering attacker attacks
        TriggeredDefender ///< `TriggeredDefender`: the player the triggering attacker attacks
    } attacking = Attacking::None;
    /// `TokenBlocking$ TriggeredAttacker`: the tokens enter blocking the attacker of the trigger's event (Brimaz).
    bool blockingTriggeredAttacker = false;
    int attackPlayerId = -1;          ///< Attacking::Player: the remembered player (-1 until a RepeatEach fills it in)
    bool attackPlaneswalkers = false; ///< "...that player or a planeswalker they control"
    PlayerSpec owner{PlayerSpec::Kind::You, QStringLiteral("You"), -1}; ///< `TokenOwner$` player specification.
    /// Non-empty when `TokenAmount$` is an expression the server computes at resolve time (the text as written);
    /// `amount` is then unused.
    QString amountExpr;
    /// EXPR-COUNT-2: `TokenPower$` / `TokenToughness$` set the tokens' power and toughness (an X/X token script): an
    /// integer or an amount CountExpr can read, worked out at resolve. Empty when the script's own P/T stands. Both are
    /// given together or the effect stays manual.
    QString powerExpr;
    QString toughnessExpr;
    /// TOKEN-COUNTERS: `WithCountersType$` / `WithCountersAmount$`: the counters the tokens enter with, in Forge's
    /// naming uppercased (`P1P1`, `CHARGE`). Without an amount the token gets one counter. `counterAmountExpr` is a
    /// `Count$...` or SVar amount the server works out at resolve; `counterAmount` is then unused.
    QString counterType;
    int counterAmount = 0;
    QString counterAmountExpr;
    /// W11-TOKEN-PUMP: `PumpKeywords$` the new tokens gain, normalised as `pumpKeywords` names them. Without a
    /// `PumpDuration$` (or with `Permanent`) they keep them; `EOT` / `EndOfTurn` ends them with the turn.
    QStringList pumpKeywords;
    bool pumpUntilEndOfTurn = false;
    /// TOKEN-ATTACHED: `AttachedTo$` as DefinedSpec reads it (`Self`, `Targeted`, `TriggeredCard...`, `ChosenCard`; the
    /// `ThisTargetedCard` spelling is stored as `Targeted`). Empty when the token is not made attached.
    QString attachedTo;
    /// t8-683: `attachedTo` names one player (a Curse enters enchanting that player), not a permanent.
    bool attachedToPlayer = false;
    QStringList unsupported;

    /// @p svars lets `TokenAmount$` name an SVar or `Count$...` expression CountExpr can read; without it only
    /// integers parse.
    static TokenEffect parse(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr);
};

/// Whether @p text (a `TokenAmount$`, `TokenPower$` or `TokenToughness$` value, with a bare SVar name looked up in
/// @p svars) counts the link's target: `Count$Valid Creature.ControlledBy TargetedPlayer`, `Targeted$CardPower`, ...
/// The Token reader and the server's target gate share it, so what parses is what resolves.
bool tokenParamReadsTarget(const QString &text, const QMap<QString, QString> *svars = nullptr);

/// Whether @p key is a parameter the generic link reader (checkParams) judges for every API: the gate keys
/// (`Condition$`, `IsPresent$`, `CheckSVar$`, ...), the activation keys (`ActivationZone$`, `Activator$`, ...), the
/// target keys (`ValidTgts$`, `TargetMin$`, `TargetMax$`) and the X bounds (`XMin$`, `XMax$`). TokenEffect::parse
/// leaves them to it, so a Token is judged like any other link instead of refusing them first.
bool tokenSharesParam(const QString &key);

/// How a token made from a token script looks on the table.
struct TokenAppearance
{
    QString name;
    QString color; ///< w/u/b/r/g, `m` for two or more colours, empty for colourless.
    QString pt;
    QString annotation; ///< Keywords, then the oracle text.
    QString types;      ///< The face's type line as one string, the format parseTypeLine reads.
    int row = 1;        ///< Table grid row (the y the client uses): 0 creatures, 2 lands, 1 everything else.
};

TokenAppearance tokenAppearance(const CardFace &face);

/// The battlefield grid row (the y of Command_MoveCard / Command_CreateToken) a permanent with @p types sits in, the
/// same one the client picks (TableZoneLogic::tableRowToGridY of the card's table row): 0 creatures, 1 noncreature
/// non-land permanents, 2 lands. A land creature goes with the creatures.
int tableGridRow(const QStringList &types);

} // namespace rules

#endif
