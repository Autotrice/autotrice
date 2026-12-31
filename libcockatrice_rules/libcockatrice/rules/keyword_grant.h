// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_KEYWORD_GRANT_H
#define COCKATRICE_RULES_KEYWORD_GRANT_H

#include "card_script.h"
#include "pt_static.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QMap>
#include <QStringList>
#include <optional>

namespace rules
{

/**
 * SHARED-KEYWORDS: `SharedKeywordsZone$ <zones> | SharedRestrictions$ <selector>` on a Continuous grant or a Pump /
 * PumpAll: a keyword is given only while some card in those zones matching the restriction has it. The library is
 * hidden and stays unsupported. Shared by KeywordGrant::parse and the Pump / PumpAll reader.
 */
struct SharedKeywordSpec
{
    bool present = false;
    QStringList zones;          ///< the zones named (All expanded), canonical capitalisation
    ValidSelector restrictions; ///< which cards in those zones share their keywords
    QStringList unsupported;    ///< `param:<Api>.SharedKeywordsZone` / `param:<Api>.SharedRestrictions`

    static SharedKeywordSpec parse(const ScriptAbility &ability);
};

/**
 * What one `S:Mode$ Continuous | AddKeyword$ ...` line grants, as far as the server understands it.
 *
 * `Affected$ <selector>` names the cards, `AffectedDefined$ Self` the card itself, and
 * `AffectedDefined$ Enchanted|Equipped` the card the source is attached to (parsed as `.EnchantedBy` or
 * `.EquippedBy` on the `Affected$` base). Only plain keywords are supported (`Flying`, `First Strike`,
 * `Flying & Haste`); a `CheckSVar$` / `IsPresent$` gate is allowed when the server can measure it.
 * `EffectZone$ Graveyard|Exile` hosts the line there. Parameterised keywords (`Protection from black`), other
 * conditions, other zones and side effects (`AddTrigger$`, `AddAbility$`, ...) put the line in `unsupported`.
 * `AddPower$` / `AddToughness$` are allowed alongside: PtStatic reads those.
 */
struct KeywordGrant
{
    bool present = false; ///< a Continuous static with AddKeyword$
    /// `AffectedZone$`: the zones the line applies in (Battlefield by default).
    AffectedZones zones;
    ValidSelector affected;
    QStringList keywords; ///< each keyword as written, e.g. "First Strike"
    /// The `CheckSVar$` / `IsPresent$` gate; not conditional for a plain grant. Evaluate it with measure().
    StaticCondition condition;
    /// TOP-CARD-GATE: `TopCardOfLibraryIs$ <selector>`: the grant applies only while the top card of the controller's
    /// library matches (Vampire Nocturnus). The server matches it against the live library on every call.
    bool hasTopCard = false;
    ValidSelector topCard;
    /// SHARED-KEYWORDS: `SharedKeywordsZone$ <zones> | SharedRestrictions$ <selector>`: each AddKeyword$ is granted
    /// only while some card in those zones matching the restriction has it (Cairn Wanderer, Soulflayer).
    bool shared = false;
    QStringList sharedZones;          ///< the zones named by SharedKeywordsZone$
    ValidSelector sharedRestrictions; ///< SharedRestrictions$: which cards in those zones share their keywords
    QStringList unsupported;          ///< stable reasons (`keyword:...`, `valid:...`, `param:...`, `affected:...`)
    /// GRANTED-KW-MANUAL: support-only reasons (`granted-kw-manual:<family>`) for keywords that are granted and shown
    /// on the permanent, but whose trigger, permission or cost the server does not run from the granted copy. They do
    /// not block the grant: the other keywords of the line (and any combat keyword it grants) still apply.
    QStringList manualReasons;

    [[nodiscard]] bool supported() const
    {
        return present && unsupported.isEmpty() && !keywords.isEmpty();
    }

    /// @p svars resolves `CheckSVar$ X` (the face's SVars); without them a gated grant is unsupported.
    /// @p battlefieldStatic: the grant lands on a battlefield permanent (a permanent's own `S:` line, or the buff
    /// Animate's `Keywords$` applies), so the parameterised keywords the server reads live from the board
    /// (isGrantableParamKeyword) are accepted. An Effect's statics keep the plain-keyword rule.
    /// @p anyZone: read the line even when its `AffectedZone$` names no battlefield (the server's cross-zone reader).
    /// @p buffGrant: the grant is an Animate/Pump buff's `Keywords$`, whose granted Equip the server runs.
    static KeywordGrant parse(const ScriptAbility &ability,
                              const QMap<QString, QString> &svars = {},
                              bool battlefieldStatic = false,
                              bool anyZone = false,
                              bool buffGrant = false);
};

/**
 * What one `S:Mode$ Continuous | Affected$ <selector> | RemoveKeyword$ A & B` line takes away: the affected battlefield
 * permanents lose the named plain keywords while the static applies (Archetype of Aggression / Courage). The server
 * reads it in combatKeywordsOf.
 *
 * CANT-HAVE-KEYWORD: `CantHaveKeyword$ A & B` is the stronger half of the same line ("lose trample and can't have or
 * gain trample"): the affected permanents lose the keyword and no grant can give it back while the line applies. The
 * keywords are kept apart (`cantHave`) because the keyword walk applies them after every grant, so a later AddKeyword$
 * loses to them whatever its timestamp. Gates, selectors that test keywords (the walk would loop), parameterised
 * keywords and any other parameter than the affected set, the zone and descriptive text leave the line unsupported.
 */
struct KeywordRemoval
{
    bool present = false; ///< a Continuous static with RemoveKeyword$ or CantHaveKeyword$
    ValidSelector affected;
    QStringList keywords;    ///< each RemoveKeyword$ keyword as written, e.g. "First Strike"
    QStringList cantHave;    ///< each CantHaveKeyword$ keyword as written
    QStringList unsupported; ///< stable reasons (`keyword:...`, `valid:...`, `param:...`, `affected:...`)

    [[nodiscard]] bool supported() const
    {
        return present && unsupported.isEmpty() && (!keywords.isEmpty() || !cantHave.isEmpty());
    }
    static KeywordRemoval parse(const ScriptAbility &ability);
};

/// CONT-REMOVE-KEYWORD: whether a `RemoveKeywords$` / Debuff entry @p lost takes @p keyword away. An exact name does;
/// a bare `Protection` or `Ward` also takes every parameterised form (`Protection from black`, `Ward:2`), because
/// Forge writes the family name when the whole family goes. `AllSuffixKeywords:<suffix>` takes every keyword ending
/// with the suffix (`AllSuffixKeywords:walk` takes `Forestwalk` and `Landwalk:Forest`).
bool keywordRemovalMatches(const QString &lost, const QString &keyword);

/**
 * ZONE-KEYWORDS: what one `S:Mode$ Continuous | AffectedZone$ Hand|Stack|Graveyard | AddKeyword$ ...` line grants.
 * Every zone reader is strict: a keyword is supported only when the server actually reads the granted copy in that
 * zone; anything else is refused with `zone-keyword:<family>` (a `param:<key>` / `valid:` reason for a bad shape) so
 * the support badge tells the player to apply it by hand instead of silently doing nothing.
 *
 * Hand: `Cycling:<cost>`, `TypeCycling:<type>:<cost>`, `Miracle:<cost>` (the hand reader carries an unreadable
 * Miracle cost and tells the drawer to pay it by hand) and `Foretell` are read, computed from the board on every call.
 * `EffectZone$` may only be Battlefield (the default).
 *
 * Stack: `Convoke`, `Improvise` and `Delve` are read by the cast payment; `Affinity:<Valid>` and `Undaunted` by the
 * cast cost (each grantor counts, CR 702.41b); `Lifelink` and `Deathtouch` by the damage planner (which leaves a
 * damaging spell to the players); a plain `Cascade` or `Storm` is offered as the spell's cast trigger; the damage
 * prevention sentences (#3058) by the damage planner; `Blitz` is left to the player with a notice at cast.
 *
 * Graveyard: `Flashback` (bare or plain mana, PlayPermissionStatic), `Unearth:<cost>`,
 * `Escape:<cost|CardManaCost> ExileFromGrave<N/valid/..>`, `Harmonize`, bare `Jump-start`, `Retrace` and
 * `Beam me up` are read through grantedGraveyardKeywordsOf while the grantor is on the battlefield. A hidden keyword
 * adds text to the card facts only (GRAVE-HIDDEN-KW).
 *
 * STACK-GATE: a stack or graveyard grant may carry the `CheckSVar$` / `SVarCompare$` / `Condition$` gate
 * StaticCondition reads; the server measures it on every call (ContinuousWalk::gate), and a gate that fails grants
 * nothing.
 *
 * STACK-CASCADE / STACK-STORM: a plain `Cascade` or `Storm` grant gives the spell the cast trigger (CR 702.85 /
 * 702.40a) in the grantor's name: when the spell is cast, the grantor's face offers the trigger (CardScript::parse
 * adds the SVars). Each grantor is one trigger.
 */
struct ZoneKeywordGrant
{
    bool present = false;   ///< a Continuous static with AddKeyword$ and AffectedZone$ Hand, Stack or Graveyard
    bool stack = false;     ///< AffectedZone$ Stack (spells on the stack); false for Hand
    bool graveyard = false; ///< AffectedZone$ Graveyard (cards in a graveyard): the hand reader skips these
    ValidSelector affected; ///< the cards in hand it names (`YouOwn`: their owner is the source's controller)
    QStringList keywords;   ///< each keyword as written, e.g. "Cycling:2 W"
    /// GRAVE-HIDDEN-KW: the hidden keywords a graveyard grant adds as text (`AddHiddenKeyword$ CARDNAME count as
    /// Flame Burst.`). No keyword reader names them: the card-facts keyword list carries them so a selector's
    /// `hasKeyword<text>` can match, and nothing else runs them.
    QStringList hiddenKeywords;
    /// STACK-GATE: the `CheckSVar$` / `Condition$` / `IsPresent$` gate of a stack or graveyard grant; not conditional
    /// for a plain one.
    StaticCondition condition;
    QStringList unsupported; ///< stable reasons (`zone-keyword:...`, `param:...`, `valid:...`, `affected:...`)

    [[nodiscard]] bool supported() const
    {
        return present && unsupported.isEmpty() && (!keywords.isEmpty() || !hiddenKeywords.isEmpty());
    }
    /// @p svars resolves a gate's `CheckSVar$ X` (the grantor's SVars); a gate on a Hand grant stays refused.
    static ZoneKeywordGrant parse(const ScriptAbility &ability, const QMap<QString, QString> &svars = {});
};

/// STACK-CASCADE: the SVars CardScript::parse adds to a face that grants Cascade to spells on the stack.
inline constexpr const char *kStackCascadeTrigger = "__kw_StackCascadeTrig";
inline constexpr const char *kStackCascadeRun = "__kw_StackCascadeRun";

/// STACK-STORM: the SVars CardScript::parse adds to a face that grants Storm to spells on the stack
/// (`AffectedZone$ Stack | AddKeyword$ Storm`). The server offers this trigger for the spell when it is cast.
inline constexpr const char *kStackStormTrigger = "__kw_StackStormTrig";
inline constexpr const char *kStackStormRun = "__kw_StackStormRun";
inline constexpr const char *kStackStormCount = "__kw_StackStormCount";

/// The selector a Continuous static's `Affected$` / `AffectedDefined$` (Self, Enchanted, Equipped) names; empty
/// with a reason appended to @p unsupported when the form is not readable.
QString continuousAffectedSelector(const ScriptAbility &ability, QStringList &unsupported);

/// Whether the line's `EffectZone$` (default Battlefield; a comma list, or All) names @p zoneWord.
bool effectZoneNames(const ScriptAbility &ability, const QString &zoneWord);

/// Whether every zone `EffectZone$` names is one the server reads keyword and ability grant hosts from:
/// Battlefield, Graveyard, Exile, Command.
bool effectZonesWalked(const ScriptAbility &ability);

/**
 * GRANT-PARAM-KEYWORDS: the parameterised keywords a permanent's `AddKeyword$` may grant, because the server reads the
 * granted keyword exactly as the printed one (combatKeywordsOf): `Protection from <colour|everything|each color>`,
 * `Protection:<ValidCard>[:<text>]` (no trailing exception: a fourth section stays manual),
 * `Protection:Card.ChosenColor` (the grantor's chosen colour, resolved by grantedKeywordsOf),
 * `Protection:<selector with ChosenType>[:<text>]` (the grantor's chosen type),
 * `Hexproof:<ValidCard>[:<text>]`, `Toxic:<N>`, `Landwalk:<ValidLand>[:<text>]`, `MustBeBlockedBy <ValidCard>`,
 * the numbered families shown on the card (`Annihilator`, `Bushido`, `Bloodthirst`, `Firebending`, `Fabricate`, ...),
 * `Ward:PayLife<N>`, and `Ward:<SVar>` (resolved from the permanent's SVars). Fixed-mana Ward is isFixedWard's.
 * @p svars resolves an `X` amount (`Annihilator:X`, `Bushido:X`): without the SVar the amount is unreadable.
 */
bool isGrantableParamKeyword(const QString &keyword, const QMap<QString, QString> &svars = {});

/// `Protection:Card.ChosenColor[:text]`: grantedKeywordsOf turns it into `Protection from <colour>` for each grantor.
bool isChosenColorProtection(const QString &keyword);

/// `Protection:ChosenType[:text]` or `Protection:<ValidCard>.ChosenType[:text]`: resolved from the grantor's chosen
/// type.
bool isChosenTypeProtection(const QString &keyword);

/// `Protection:Player.PlayerUID_ChosenPlayerUID[:text]` (True-Name Nemesis): only a permanent's own static may grant
/// it, as grantedKeywordsOf names the grantor's chosen player in its place (playerProtectionKeyword).
bool isChosenPlayerProtection(const QString &keyword);

/// `Affected$ You | AddKeyword$ Protection:ChosenName` (Runed Halo): PlayerKeywordStatic reads the host's chosen name
/// for its controller. The same keyword on a permanent has no reader.
bool isYourChosenNameProtection(const ScriptAbility &ability, const QString &keyword);

/// `Protection:Card.cmcChosenEvenOdd,...[:text]` or `Protection:Card.cmcNEChosenNumber,...[:text]` on a permanent's own
/// static, whose script makes that choice as it enters: grantedKeywordsOf puts the stored choice into the selector.
bool isOwnChosenValueProtection(const ScriptAbility &ability,
                                const QString &keyword,
                                const QMap<QString, QString> &svars);

/// @p keyword (see isOwnChosenValueProtection) with the permanent's choices put in: @p parity is "Odd", "Even" or
/// empty. Empty when the choice it needs hasn't been made.
QString resolveChosenValueProtection(const QString &keyword, const QString &parity, std::optional<int> number);

/// Protection from the player with id @p playerId, as ProtectionSpec reads it.
QString playerProtectionKeyword(int playerId);

/// Substitutes @p chosenType into a `isChosenTypeProtection` keyword and returns `Protection:<resolved>` if valid, else
/// empty.
QString resolveChosenTypeProtection(const QString &keyword, const QString &chosenType);

/// `Landwalk:ChosenType`: resolved to `Landwalk:<chosenType>` from the grantor's chosen type.
bool isChosenTypeLandwalk(const QString &keyword);

/// `Landwalk:YourBasic`: resolved to `Landwalk:<basic>` for each basic land type the grantor's controller controls.
bool isYourBasicLandwalk(const QString &keyword);

/// KEYWORD-DEFINED: whether @p keyword is `Protection from EachCMCAmongDefined` on a line whose `KeywordDefined$`
/// selector is readable (Rebbec): the server grants protection from each mana value among the permanents it names.
bool isDefinedManaValueProtection(const ScriptAbility &ability, const QString &keyword);

/// `Ward:<SVar>` where @p svars defines `<SVar>` as a measurable CountExpr.
bool isVariableWard(const QString &keyword, const QMap<QString, QString> &svars, QString *varName = nullptr);

/// What grantedKeywordsOf lists when protection can't be decided (colour not chosen yet, a lose-all-abilities effect
/// that may apply): a bare `Protection`, which ProtectionSpec::allIn reads as an unreadable line, so the server answers
/// Unknown and leaves it to the players.
inline constexpr const char *kProtectionUnknownKeyword = "Protection";

/// `Ward:2` or `Ward:{1}{U}`: a ward with a fixed mana cost (shown, not enforced by the server).
bool isFixedWard(const QString &keyword);

/// The cost of a `Ward:<cost>` keyword (any cost text, e.g. `2`, `{1}{U}`, `PayLife<2>`); false for other keywords.
bool wardCostOf(const QString &keyword, QString &cost);

/// The index an offered token carries when it stands for a Ward trigger: `kWardOfferBase + n` for the n-th (0-based)
/// `Ward:` keyword of the permanent, printed or granted. Above every Saga chapter and TypeCycling offer, below the
/// offers of a resolved Effect, so the resolver tests it before the Saga offers.
constexpr int kWardOfferBase = 91000;
constexpr int kWardOfferLimit = 91032; ///< at most this many Ward keywords on one permanent
[[nodiscard]] inline bool isWardOffer(int offeredIndex)
{
    return offeredIndex >= kWardOfferBase && offeredIndex < kWardOfferLimit;
}

} // namespace rules

#endif
