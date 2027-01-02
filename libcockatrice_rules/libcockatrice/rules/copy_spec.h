// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COPY_SPEC_H
#define COCKATRICE_RULES_COPY_SPEC_H

#include "card_script.h"
#include "count_expr.h"
#include "target_spec.h"
#include "token_effect.h"
#include "valid_selector.h"

#include <QMap>
#include <QString>
#include <QStringList>

namespace rules
{

/// The parameter RepeatEachPlan adds to a pass's CopyPermanent whose tokens a link after the loop reads.
inline constexpr const char *kTokensReadAfterLoop = "__TokensReadAfterLoop";

/**
 * What a Forge copy effect asks for. Parsing only: nothing here makes a token or changes a
 * card. It reads the `CopyPermanent` (create tokens that are copies), `Clone` (a card becomes a copy)
 * and `CopySpellAbility` (copy a spell or ability on the stack) APIs, as `SP$`, `AB$` or `DB$`.
 *
 * Every parameter outside the captured set adds a reason to `unsupported` (`param:<Api>.<Key>`), and so
 * does a captured parameter whose value the server could not act on (`defined:...`, `expr:...`,
 * `duration:...`). A spec with any reason is not supported and the ability stays manual.
 */
struct CopySpec
{
    enum class Api
    {
        CopyPermanent,
        Clone,
        CopySpellAbility,
    };

    /// How long a `Duration$` / `PumpDuration$` lasts.
    enum class Duration
    {
        Permanent, ///< absent, `Permanent`
        EndOfTurn, ///< `UntilEndOfTurn`, `EOT`
        /// Clone `UntilYourNextTurn`: the copy ends as its controller's next turn begins (restored at the turn-start
        /// sweep through the card's temp-copy record).
        UntilYourNextTurn,
        /// Clone `UntilFacedown`: the copy ends when the permanent is turned face down (Vesuvan
        /// Shapeshifter's turn-up copy). Only the turn-up path applies it.
        UntilFaceDown,
        /// Clone `UntilUnattached`: the copy lasts while the ability's source (an Aura or Equipment) stays attached to
        /// the permanent that became the copy; the server's sweep ends it (Server_Game::endSourceTempCopies).
        UntilUnattached,
        /// Clone `UntilHostLeavesPlay`: the copy lasts while the ability's source stays on the battlefield.
        UntilHostLeavesPlay,
        Other, ///< anything that needs tracking past this turn (`UntilHostLeavesPlay`, ...); `durationText` has it
    };

    Api api = Api::CopyPermanent;
    QString kind; ///< `SP`, `AB` or `DB`

    /// What is copied (CopyPermanent, Clone) or which stack object is copied (CopySpellAbility).
    QString defined;   ///< `Defined$`: `Self`, `Targeted`, `TriggeredCard`, `TriggeredCards` (one copy per
                       ///< ChangesZoneAll batch card), ... as written
    QString validTgts; ///< `ValidTgts$` as written, empty when the ability does not target
    ValidSelector tgts;
    int targetMin = -1; ///< `TargetMin$`, -1 when absent or an expression (see targetMinIsExpr)
    int targetMax = -1; ///< `TargetMax$`, -1 when absent or an expression (see targetMaxIsExpr)
    /// A `TargetMin$` / `TargetMax$` written as an amount expression (`X`, `Count$...`): the resolver evaluates it when
    /// the spell resolves and checks the arrows against it, so the handler only needs the link's actual targets.
    bool targetMinIsExpr = false;
    bool targetMaxIsExpr = false;
    CountExpr targetMinExpr;
    CountExpr targetMaxExpr;

    /// How many copies. Fixed integer unless `numCopiesExpr` is set. CopySpellAbility spells it `Amount$`.
    int numCopies = 1;
    bool numCopiesIsExpr = false; ///< numCopiesText is an SVar name (or number) that CountExpr parsed
    QString numCopiesText;        ///< the value as written, empty when absent
    CountExpr numCopiesExpr;      ///< set only when numCopiesIsExpr
    /// true when the server can work out a `NumCopies$` that isn't an integer. A value of the trigger's
    /// event or of an earlier link's target is refused: the support check doesn't see the trigger or the rest of the
    /// chain. A value of the target needs this link to target a permanent.
    [[nodiscard]] bool numCopiesComputable() const;

    /// CopyPermanent `Controller$`: who creates the tokens; empty = the caster. `You`, `Opponent` (each of them),
    /// `TriggeredCardController`, or `Targeted` / `TargetedPlayer` (the player the ability targets).
    QString controller;
    /// CopyPermanent `ValidSupportedCopy$ <selector>` + `RandomCopied$ True`: the token copies a card picked at random
    /// from the card scripts whose front face passes the selector (`Creature.cmcEQX`; a mana value test reads its
    /// SVar).
    QString validSupportedCopy;
    bool randomCopied = false;
    QString definedName; ///< CopyPermanent `DefinedName$ <card name>`: a token copy of that card (no permanent copied)
    /// True when `Controller$` is the targeted player: `ValidTgts$` then names a player, not what is copied.
    [[nodiscard]] bool targetsController() const
    {
        return controller == QLatin1String("Targeted") || controller == QLatin1String("TargetedPlayer");
    }
    /// True when `ValidTgts$` names only a player and `Defined$` names that player's cards
    /// (`Valid Creature.TargetedPlayerCtrl`): the arrow is a player, not the card the copy acts on.
    [[nodiscard]] bool targetsPlayerOfDefined() const;

    // CopyPermanent token flags.
    bool tapped = false;    ///< `TokenTapped$ True`
    bool attacking = false; ///< `TokenAttacking$ True`
    /// `TokenAttacking$ TriggeredAttackedTarget`: the tokens attack the player the trigger saw attacked (Echoing
    /// Assault), read from the event record instead of asking or using the source's own attack.
    bool attackingTriggeredTarget = false;
    /// `TokenBlocking$ <card set>`: the new tokens enter blocking that card (Mirror Match's
    /// `TokenBlocking$ Imprinted`, the pass's attacker). The value is the card reference as written; the handler
    /// resolves it like a `Defined$` word.
    bool blocking = false;
    QString blockingDefined;
    /// `TokenAttacking$ Remembered`: the tokens attack the player the RepeatEach pass is on (Myriad). The pass
    /// rewrites the value to `RepeatEachPlayer` and instantiate() writes the player's id, read here; -1 when the id
    /// isn't known (the support check) or the link isn't inside a pass.
    int attackingRememberedPlayerId = -1;
    /// `MustAttackPlayer$ Remembered` (Encore): each new token attacks the player the RepeatEach pass is on this turn
    /// if able. Same pass rewrite as @ref attackingRememberedPlayerId; the id is -1 when it isn't known (the support
    /// check) or the link isn't inside a pass.
    bool mustAttackPlayer = false;
    int mustAttackPlayerId = -1;
    bool populate = false;      ///< `Populate$ True`: copy a creature token the caster controls, chosen on resolution
    QStringList pumpKeywords;   ///< `PumpKeywords$ Haste & Flying`, in order
    QStringList addTypes;       ///< `AddTypes$ Artifact & Legendary`, in order
    QStringList addKeywords;    ///< `AddKeywords$ Haste & Dethrone`, in order (any plain keyword, no parameters)
    QStringList removeKeywords; ///< `RemoveKeywords$ Soulbond & Flying`: the copy loses these keywords
    /// Clone `NewName$ <name>`: "except its name is X" (CR 707.9b). The copy keeps that name, and a copy of the copy
    /// has it too.
    QString newName;
    /// CopyPermanent `RememberTokens$ True`. Accepted when no later link of the chain reads the tokens, or when the
    /// only links that do put counters on them (`tokensReadLater`; the server files the new tokens under a token
    /// group those links find). Any other reader stays manual (`param:CopyPermanent.RememberTokens`).
    bool rememberTokens = false;
    /// CopyPermanent `ImprintTokens$ True` (Shredder, Shadow Master): the new tokens are imprinted on the source
    /// permanent, as a Token link's are. The server adds them to the source's imprinted set when they are made.
    bool imprintTokens = false;
    bool tokensReadAfterLoop = false; ///< set by RepeatEach: a link after the loop reads the tokens
    bool tokensReadLater = false; ///< `rememberTokens` and a later `PutCounter | Defined$ Remembered` reads the tokens
    /// `rememberTokens` and a later link only gates on the tokens (`ConditionDefined$ Remembered |
    /// ConditionPresent$ Card.<Type>`). The server reads the gate from the copied card's types (the tokens copy them),
    /// so only a plain targeted copy with no type exception is accepted.
    bool tokensGatedLater = false;
    bool nonLegendary = false; ///< CopyPermanent / CopySpellAbility `NonLegendary$ True`: "except it isn't legendary"
    /// CopyPermanent `WithCountersType$ P1P1` / `WithCountersAmount$ 2`: the new tokens enter with that many counters
    /// of that type (1 when only the type is written). The amount is a fixed integer.
    QString withCountersType;
    int withCountersAmount = 0;
    /// CopyPermanent `AtEOT$`: what the next end step does to the new tokens (`SacrificeCtrl` reads as Sacrifice).
    TokenEffect::EndStep atEot = TokenEffect::EndStep::None;
    /// CopyPermanent `AtEOTCondition$`: the end-step action is done only while this holds (see TokenEffect).
    TokenEffect::EndStepCondition atEotCondition = TokenEffect::EndStepCondition::None;
    /// CopyPermanent `AtEOTTrig$ Sacrifice|Exile`: the token itself has "At the beginning of the end step,
    /// sacrifice/exile this". Unlike `atEot` (a one-shot duty bound to the creator) it repeats and follows the
    /// token's controller. The value as written; `grantedAbility` carries the trigger and the SVar it runs.
    QString atEotTrig;
    bool removeCardTypes = false; ///< CopyPermanent `RemoveCardTypes$ True`: the copy has none of the copied card types
    bool removeSubTypes = false;  ///< CopyPermanent `RemoveSubTypes$ True`: the copy has none of the copied subtypes
    bool setsCreatureTypes = false; ///< CopyPermanent `SetCreatureTypes$ Zombie`: "except it's a Zombie" (CR 707.9b)
    QStringList setCreatureTypes;   ///< the new creature types, in order; replace the copied creature subtypes
    bool setsColor = false; ///< CopyPermanent `SetColor$ Red[ & Blue]` or `Black,Green`: "except it's red" (CR 707.9b)
    bool setsNoManaCost =
        false;             ///< CopyPermanent `SetManaCost$ None`: "the token has no mana cost" (CR 707.9b, 702.128a)
    QStringList setColors; ///< the colour names, in order; valid when setsColor (`Colorless` reads as empty)
    QStringList addColors; ///< CopyPermanent `AddColors$ Black & Red`: "in addition to its other colors"
    bool setsPower = false;
    bool setsToughness = false;
    int setPower = 0;     ///< `SetPower$`, valid when setsPower
    int setToughness = 0; ///< `SetToughness$`, valid when setsToughness

    Duration duration = Duration::Permanent; ///< `Duration$` (Clone) or `PumpDuration$` (CopyPermanent)
    QString durationText;                    ///< as written, empty when absent

    // CopySpellAbility.
    /// `CopyForEachCanTarget$ <selector>`: one copy of the spell per battlefield object the selector names that the
    /// spell could target, each copy aimed at that one object. Empty when absent.
    QString copyForEachCanTarget;
    ValidSelector copyForEachSelector;
    bool definedTargetSelf = false;  ///< `DefinedTarget$ Self` (CopySpellAbility): every copy is aimed at the source
    bool mayChooseTarget = false;    ///< `MayChooseTarget$ True`: the copy's controller may choose new targets
    QString targetType;              ///< `TargetType$` (`Spell`, `Activated.YouCtrl,Triggered.YouCtrl`)
    StackTargetKinds targetTypeSpec; ///< the same value read by the shared stack-target reader
    /// `TargetValidTargeting$`: what the targeted stack object must itself target (a player word or a card
    /// selector). Empty when absent; the shared reader judges the value in effects/copy_spell.cpp.
    QString targetValidTargeting;
    /// `RememberNewCard$ True` / `RememberCopies$ True`: the copies this link makes join the resolve's remembered
    /// set, so a later link names them (`Defined$ Remembered`). The server files them under one token group, the
    /// way a Token link's tokens are filed, and the chain pauses before the first link that reads them.
    bool rememberNewCard = false;
    bool rememberCopies = false;

    // Clone.
    /// A Clone whose `Defined$` names the card to copy (`Self`, `Remembered`, `Imprinted`, `ChosenCard`,
    /// `TriggeredCard[LKICopy]`), with no target and no `Choices$` pick. The ability's own permanent becomes the
    /// copy; `CloneTarget$ Self` says the same.
    [[nodiscard]] bool clonesDefinedCard() const
    {
        return api == Api::Clone && !defined.isEmpty() && defined != QLatin1String("Targeted") && validTgts.isEmpty() &&
               choices.isEmpty() && (cloneTarget.isEmpty() || cloneTarget == QLatin1String("Self"));
    }

    QString choices; ///< `Choices$`: the card to copy is chosen, not targeted (`Creature.Other`)
    ValidSelector choicesSelector;
    /// `CloneTarget$`: which card becomes the copy; empty = the source card. `Targeted`: this link's own target becomes
    /// a copy of what `Choices$` picks.
    QString cloneTarget;
    /// `CloneTarget$ Valid <selector>`: every battlefield permanent the selector names becomes the copy. The
    /// selector is kept without a `NotDefinedTargeted` property, which is `cloneExcludesTarget` ("each other ...").
    ValidSelector cloneTargetSelector;
    bool cloneTargetIsValid = false;
    bool cloneExcludesTarget = false;
    /// `ChoiceOptional$ True` (Clone): the `Choices$` pick may be declined, and then nothing changes.
    bool choiceOptional = false;
    /// `ExcludeChosen$ True` (Clone): the `Choices$` pick is not itself one of the permanents that become copies.
    bool excludeChosen = false;
    /// `Choices$` picks the card and `CloneTarget$ Valid <selector>` names every permanent that becomes a copy of
    /// it (no target of its own, no `Defined$`): "choose a token; each other token becomes a copy of it".
    bool clonesChosenOntoAll() const
    {
        return api == Api::Clone && cloneTargetIsValid && !choices.isEmpty() && defined.isEmpty() &&
               validTgts.isEmpty() && choicesSelector.isSupported() && cloneTargetSelector.isSupported();
    }
    /// `TargetUnique$ True`: this link's target can't be a target of an earlier link ("another target").
    bool targetUnique = false;
    /// Clone `ChoiceZone$ Graveyard`: the copied card is chosen from graveyards, not the battlefield (empty =
    /// battlefield)
    QString choiceZone;
    /// Clone `ChoiceZone$ Exile` with `Choices$`, no target, no `Defined$` and no other becomer: the ability's own
    /// permanent becomes a copy of a card in exile (the one form the server runs out of exile).
    [[nodiscard]] bool picksCopiedCardFromExile() const
    {
        return api == Api::Clone && choiceZone == QLatin1String("Exile") && !choices.isEmpty() &&
               choicesSelector.isSupported() && validTgts.isEmpty() && defined.isEmpty() && cloneTarget.isEmpty();
    }
    /// Clone `CloneZone$ Battlefield`: only a permanent still on the battlefield becomes the copy; one that has left
    /// is skipped and nothing is left to do by hand. Other zones stay manual.
    bool cloneZoneBattlefield = false;
    /// The `CloneZone$` form the server runs: `Defined$ Self` names the card copied and `CloneTarget$` names the
    /// permanent that becomes it (`ParentTarget`, or the permanent a DamageDone trigger's damage went to), with no
    /// target or `Choices$` pick of this link's own.
    [[nodiscard]] bool clonesOntoNamedCard() const;
    bool intoPlayTapped = false; ///< Clone `IntoPlayTapped$ True`: "enters tapped as a copy"
    bool optional = false;       ///< `Optional$ True`: "you may"
    /// Clone `ImprintRememberedNoCleanup$ True`: the card this copy was made from stays imprinted on the source, and
    /// the remembered set it came from is not cleaned up after the resolve (Dermotaxi keeps its exiled card).
    bool imprintRememberedNoCleanup = false;
    /// Clone `GainThisAbility$ True` on an activated (`AB$`) line: "except it has this ability". Only the activated
    /// form is read; `grantedAbility` is that line as written, which the copy keeps (CopyMods::grantedAbility).
    bool gainThisAbility = false;
    QString grantedAbility;
    /// The triggered form (a `DB$` line with `AddSVars$` naming itself): that SVar's name. `grantedAbility` then holds
    /// the `SVar:<name>:<text>` lines of every `AddSVars$` name; the server adds the host's triggers that execute
    /// @ref grantedSelfSvar as `T:<text>` lines when it resolves (a host with none refuses).
    QString grantedSelfSvar;
    /// CopyPermanent `DoesntHaveThisAbility$ True`: "except it doesn't have this ability". The SVar the line is stored
    /// under; the server drops the host's trigger(s) and sub-ability links that run it from the copy's face.
    QString withoutSelfSvar;
    /// CopyPermanent `SetLoyalty$ N`: "its starting loyalty is N" (a planeswalker copy enters with N loyalty counters).
    bool setsLoyalty = false;
    int setLoyalty = 0;
    /// ETB Clone `AddSVars$ A,B`: the cloner's SVars the copy keeps so abilities it is given resolve. Only the
    /// ETBReplacement:Copy form fills it (EtbCopySpec::parse); a Clone ability line refuses AddSVars$.
    QStringList addSVars;

    /// CopyPermanent `PumpKeywords$ Haste` with `PumpDuration$ EOT`: haste only matters on the turn the token arrives,
    /// so "gains haste until end of turn" is the same as the token having haste (the other keywords are not).
    [[nodiscard]] bool pumpIsHasteUntilEot() const
    {
        return api == Api::CopyPermanent && pumpKeywords == QStringList{QStringLiteral("Haste")} &&
               duration == Duration::EndOfTurn && !populate;
    }

    /// CopyPermanent `PumpKeywords$ Haste` with `PumpDuration$ UntilYourNextTurn`: the token stays permanent, only
    /// its haste lasts longer than the turn, so it is the same keyword applied as a buff (not a copy exception).
    [[nodiscard]] bool pumpIsHasteUntilNextTurn() const
    {
        return api == Api::CopyPermanent && pumpKeywords == QStringList{QStringLiteral("Haste")} &&
               duration == Duration::UntilYourNextTurn && !populate;
    }

    /// `Populate$ True` whose only pump is `Haste` and which also leaves the new token at the
    /// next end step (`AtEOT$`). The Haste is not a copy exception there: it is applied as a buff on the token
    /// (copy_permanent_handler.cpp armHaste) instead of a copy mod, so the populate stays automated. Any other
    /// pump keyword, or a populate with no end-step duty, is still a copy exception (the token would keep the
    /// keyword past the turn the pump covers).
    [[nodiscard]] bool populatePumpsHasteAtEot() const
    {
        return api == Api::CopyPermanent && populate && pumpKeywords == QStringList{QStringLiteral("Haste")} &&
               atEot != TokenEffect::EndStep::None;
    }

    /// Short reasons for the coverage report, deduplicated, in the order met.
    QStringList unsupported;

    [[nodiscard]] bool isSupported() const
    {
        return unsupported.isEmpty();
    }

    /// Parses one ability line. @p svars resolves `NumCopies$ X`. When @p allowController is true, the caller has
    /// already validated `Controller$` and Parser::controller() is skipped while keeping @ref controller intact for
    /// targetsController() and ValidTgts$ checks. When @p allowBareAddSVars is true, a bare `AddSVars$` list without
    /// granted lines is left for the caller to validate. Returns false when the ability's API is not one of the three;
    /// the spec is then untouched.
    static bool parse(const ScriptAbility &line,
                      const QMap<QString, QString> &svars,
                      CopySpec &out,
                      bool allowController = false,
                      bool allowBareAddSVars = false);
    /// Parses every copy ability of the face: `A:` lines and ability SVars (`DB$ ...`).
    static QList<CopySpec> parseFace(const CardFace &face);

    /// True for the three API names.
    static bool isCopyApi(const QString &api);

    /// True for a `Defined$` / `CloneTarget$` value that names the copy's
    /// subject with a form the shared DefinedSpec reader knows and a copy can act on: the host of the source's
    /// attachment (`Enchanted`, `Equipped`), the cards it exiled (`Exiled` / `ExiledWith`), a card an earlier link
    /// chose, imprinted, remembered or sacrificed (`ChosenCard`, `Imprinted`, `Remembered[.<filter>]`,
    /// `RememberedLKI`, `Sacrificed`), this link's own or the previous link's target (`ThisTargetedCard`,
    /// `ParentTarget`), the cards a selector names (`Valid <selector>`, `ValidExile` / `ValidHand` /
    /// `ValidLibrary`, `ValidGraveyard`), the trigger's event object (`Triggered*LKICopy`; `CloneTarget$` also
    /// reads the live forms) or the triggering spell's targets (`TriggeredSpellAbilityTargets`). `Exiled` is
    /// Forge's other spelling of `ExiledWith`. CopySpec::parse reads it for every copy API;
    /// effects/copy_permanent.cpp's support check narrows it for CopyPermanent to the subjects that handler plans
    /// and keeps the whole list for Clone, so a form read here but not copied there stays manual with a defined
    /// reason.
    static bool isSubjectForm(const QString &value);
};

/// The trigger `AtEOTTrig$ Sacrifice|Exile` gives a token copy: "At the beginning of the end step, sacrifice (exile)
/// this". The names are ours, so no script defines them. CardScript::parse puts both SVars on a face that has such a
/// line: the server names the offered trigger after that card and reads its chain there.
struct CopyEndStepTrigger
{
    QString svar;    ///< the SVar that holds the trigger line; empty for another value
    QString line;    ///< `Mode$ Phase | ...`
    QString execute; ///< the SVar it runs
    QString chain;   ///< what that SVar holds

    static CopyEndStepTrigger of(const QString &value);
};

/**
 * A card's own "enters as a copy" replacement: `K:ETBReplacement:Copy:<SVar>[:Optional]` where the SVar is a
 * plain `DB$ Clone | Choices$ <selector>` plus the exceptions AddTypes$, AddKeywords$, SetPower$/SetToughness$
 *. Only that shape is readable: a mandatory variant with a zone or a condition
 * (`Mandatory:Battlefield:...`), a Clone with Defined$, Duration$, a name or ability change and the like, or an SVar
 * that is not a Clone leaves a reason in `unsupported` and the copy stays manual.
 */
struct EtbCopySpec
{
    bool present = false;  ///< the face has a `K:ETBReplacement:Copy` keyword or an R: Moved Clone line
    bool optional = false; ///< "you may"
    QString svar;          ///< the SVar the keyword or line names
    CopySpec clone;        ///< the parsed Clone; valid when `unsupported` is empty. Its addTypes, addKeywords and
                           ///< setPower/setToughness are the copy exceptions (CR 707.9) the server applies
    /// R: Moved `CheckSVar$`: the CountExpr gate the line names (empty when none). The copy is offered only while it
    /// is at least 1 (Protean Raider's raid).
    QString checkSvar;
    QStringList unsupported;

    [[nodiscard]] bool isReadable() const
    {
        return present && unsupported.isEmpty();
    }
    static EtbCopySpec parse(const CardFace &face);
};

} // namespace rules

#endif
