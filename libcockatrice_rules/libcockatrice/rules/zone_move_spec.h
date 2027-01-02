// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ZONE_MOVE_SPEC_H
#define COCKATRICE_RULES_ZONE_MOVE_SPEC_H

#include "animate_spec.h"
#include "card_script.h"
#include "static_condition.h"

#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <optional>

namespace rules
{

/**
 * The parameters of a Forge `ChangeZone` or `ChangeZoneAll` effect, parsed and nothing more:
 * no resolver reads this yet. Anything the spec cannot represent is listed in `unsupported` as a
 * short `zone-param:` / `zone-zone:` / `expr:` reason for the coverage report.
 */
struct ZoneMoveSpec
{
    enum class Zone
    {
        Battlefield,
        Hand,
        Graveyard,
        Library,
        Exile,
        Stack,
        Command,
        Ante,
        Sideboard,
        Any ///< `Any` / `All`, origin only.
    };

    bool all = false;    ///< ChangeZoneAll: every matching card, no choice.
    QList<Zone> origins; ///< `Origin$ Graveyard,Hand`; empty when the script gives none.
    Zone destination = Zone::Battlefield;
    bool hasDestination = false;
    bool attacking = false; ///< `Attacking$ True`: enters attacking the defender the returned attacker had.
    /// `Blocking$ <attacker>` (ChangeZone only): the entered creature blocks this object. Only `TriggeredAttacker`
    /// is read (the ChangeZone shape reader judges it); empty when not given.
    QString blocking;
    bool tapped = false;  ///< `Tapped$ True`: enters tapped.
    bool reorder = false; ///< `Reorder$ True`: the chooser orders the cards put into the library.
    bool shuffle = false; ///< `Shuffle$ True`: the owner shuffles their library afterwards.
    /// `ShuffleNonMandatory$ True`: Forge's mark that the shuffle is conditional (an optional
    /// search's "if you do, shuffle"), not a player choice: a search that was declined doesn't shuffle.
    bool shuffleNonMandatory = false;
    bool gainControl = false; ///< `GainControl$ True` / `You`: the caster controls it on the battlefield.
    /// `GainControl$ <player>` as written (a player word such as `ChosenPlayer` or `DelayTriggerRemembered` too).
    /// The shared gainControlReasons() judges which forms a shape's server path reads. Empty when not given.
    QString gainControlWho;
    /// `AttachedTo$ <host>` (ChangeZone only): the Aura or Equipment enters the battlefield attached to this permanent;
    /// unparsed (`ParentTarget`, `TriggeredCardLKICopy`...). Empty when not given.
    QString attachedTo;
    /// `AttachAfter$ <selector>` (ChangeZone from a library onto the battlefield only): the found card enters, then
    /// the searcher chooses a host matching the selector and it is attached there. Empty when not given.
    QString attachAfter;
    /// `AttachedToPlayer$ <player>` (ChangeZone only): the Curse enters attached to this player; unparsed. Empty
    /// when not given.
    QString attachedToPlayer;
    QString changeType; ///< `ChangeType$` selector, unparsed (see valid_selector.h).
    QString chooser;    ///< `Chooser$` (ChangeZone only): who picks; empty is the zone's own player.
    int changeNum = 1;  ///< `ChangeNum$` when an integer, else 1.
    bool hasChangeNum = false;
    QString defined;          ///< `Defined$` reference (`Self`, `Enchanted`, `Targeted`...), unparsed.
    bool transformed = false; ///< `Transformed$ True`: enters the battlefield with its back face up (ChangeZone only).
    /// FACEDOWN: `FaceDown$ True` (ChangeZone only): the card enters the battlefield face down (CR 708.2a), a 2/2
    /// with no text or types unless `FaceDownPower$` / `FaceDownToughness$` / `FaceDownSetType$` say otherwise.
    bool faceDown = false;
    bool hasFaceDownPower = false; ///< `FaceDownPower$` given (an integer); 2 is Forge's default when it is absent.
    int faceDownPower = 0;
    bool hasFaceDownToughness = false; ///< `FaceDownToughness$` given; always with `FaceDownPower$` (both or neither).
    int faceDownToughness = 0;
    /// `FaceDownSetType$ Artifact & Creature & Cyberman`: the types of the face-down permanent. Includes
    /// `Creature`, or `Land` for a face-down land that is no creature (Yedora's `Land & Forest`).
    QStringList faceDownSetType;
    /// `ExileFaceDown$ True`: the cards are exiled face down, known to their owner alone. Shared by
    /// every variant that can exile (ChangeZone, ChangeZoneAll, Dig); only a move into exile reads it.
    bool exileFaceDown = false;
    /// `Foretold$ True` (a hand pick exiled face down): the exiled card becomes foretold (CR 702.143). The server
    /// reads it for that one shape; any other move stays manual.
    bool foretold = false;
    /// `ForetoldCost$ True` beside `Foretold$`: its foretell cost is its mana cost reduced by {2} (Ethereal Valkyrie).
    bool foretoldCost = false;
    /// `DifferentNames$ True` (ChangeZone out of a library only): the cards taken must all have different names.
    bool differentNames = false;
    bool exactly = false; ///< `Exactly$ True`: the pick takes exactly ChangeNum$ cards, or none (a sideboard reveal)
    /// `SameNameAsEach$ ChosenCard | Valid <selector>` (library search): one card per referenced permanent, each with
    /// that permanent's name. Holds the value as written.
    QString sameNameAsEach;
    bool shareLandType = false;   ///< `ShareLandType$ True` (library search): the lands taken share a land type
    bool differentPowers = false; ///< `DifferentPower$ True` (library search): the cards taken differ in power
    /// `NoShuffle$ True` (ChangeZone out of a library only): the search doesn't shuffle (a later link does).
    bool noShuffle = false;
    bool rememberChanged = false; ///< `RememberChanged$ True`: later links of the resolve read the moved cards.
    /// `ForgetChanged$ True` (ChangeZone only): the moved cards are dropped from the remembered set.
    bool forgetChanged = false;
    /// `ChooseFromDefined$ <defined>` (ChangeZone only): the cards to pick among are these (a Defined$ value such as
    /// `TriggeredCards` or `Remembered`) instead of the whole origin zone; unparsed. Empty when not given.
    QString chooseFromDefined;
    /// `ForgetOtherRemembered$ True` (ChangeZone only): earlier remembered cards are dropped before the moved ones are
    /// remembered.
    bool forgetOtherRemembered = false;
    bool rememberTargets =
        false; ///< `RememberTargets$ True` (ChangeZone only): the targeted cards are remembered, as `RememberChanged$`.
    /// `RememberLKI$ True` (ChangeZone, ChangeZoneAll): the cards the move really happened to are remembered, by the
    /// values they had before it (`RememberedLKI`). Kept apart from rememberTargets: a RememberLKI move need not be
    /// targeted, while RememberTargets only makes sense on one.
    bool rememberLki = false;
    bool imprint = false; ///< `Imprint$ True` (ChangeZone only): the moved cards are imprinted on the source.
    /// `ImprintLast$ True` (ChangeZone, with Imprint$): only the last moved card is imprinted (Duplicant imprints
    /// the creature it exiled and reads it back as the "last creature card exiled with CARDNAME").
    bool imprintLast = false;
    /// `Unimprint$ True` (ChangeZone): the cards imprinted before this move are forgotten once it is planned.
    bool unimprint = false;
    bool untilHostLeaves = false; ///< `Duration$ UntilHostLeavesPlay` (ChangeZone, ChangeZoneAll): exiled until the
                                  ///< source leaves the battlefield.
    /// `ReturnAbility$` / `ReturnValid$` (ChangeZone, with untilHostLeaves): the SVar run as a trigger for each
    /// returning card the selector names (empty: every returning card).
    QString returnAbility;
    QString returnValid;
    /// `Haunting$ True` (ChangeZone only): the card `Defined$` names is exiled and linked to the creatures
    /// this link targets, which it haunts. See ZoneHandler's haunting plan.
    bool haunting = false;
    /// `LeaveBattlefield$ Exile` (ChangeZone): "if it would leave the battlefield, exile it instead" on the cards
    /// this move puts onto the battlefield.
    bool leaveExile = false;
    /// `AtEOT$` (ChangeZoneAll): the end-step action left on each moved permanent (a rules::TokenEffect::EndStep the
    /// duty runner knows). None when absent or unread.
    TokenEffect::EndStep atEot = TokenEffect::EndStep::None;
    /// `TargetsWithDefinedController$` (ChangeZone only): the named player(s) must control (own, for a
    /// card outside the battlefield) every target; a PlayerSpec form or `ParentTarget`. Empty when not given.
    QString targetsController;
    /// `MaxTotalTargetCMC$` (targeted ChangeZone only): the targets' total mana value may not exceed this; an integer
    /// or an expression (`X`, `Count$...`) the server works out when the move is planned. Empty when not given.
    QString maxTotalTargetCmc;
    /// `MaxTotalTargetPower$` (targeted ChangeZone only): the targets' total power may not exceed this; an integer
    /// or an expression (`X`, `Count$...`) the server works out when the move is planned. Empty when not given.
    QString maxTotalTargetPower;
    /// `TargetsWithDifferentCMC$ True` (targeted ChangeZone only): the targets must all have different mana values.
    bool targetsWithDifferentCmc = false;
    /// `TargetsWithSameCreatureType$ True` (targeted ChangeZone only): every target must share a creature type.
    bool targetsWithSameCreatureType = false;
    /// `TargetsWithDifferentNames$ True` (targeted ChangeZone only): the targets must all have different names.
    bool targetsWithDifferentNames = false;
    QString withCountersType; ///< `WithCountersType$` (Forge counter name, upper-cased): counters the moved card lands
                              ///< with.
    int withCountersAmount =
        0; ///< `WithCountersAmount$` (an integer >= 1); 1 when only the type is given (Forge's default).
    /// A `WithCountersAmount$` that is an expression (`X`, `Count$...`) rather than an integer; the
    /// server evaluates it when the move is planned. Empty when the amount is an integer or left out.
    QString withCountersAmountExpr;
    /// `AlternativeDecider$ TargetedOwner | DestinationAlternative$ Library |
    /// LibraryPositionAlternative$ n`: the target's owner picks between the two library positions ("on the top or
    /// bottom of their library").
    QString alternativeDecider;
    bool hasAlternative =
        false; ///< `DestinationAlternative$ Library` (with `LibraryPositionAlternative$`) or `Graveyard`.
    /// `DestinationAlternative$ Graveyard` (with `Destination$ Hand`): the card goes to the hand or the graveyard.
    bool alternativeGraveyard = false;
    int libraryPositionAlternative = 0;
    /// `DestinationAlternative$ <zone>`: the second destination (set for the legacy Library/Graveyard forms
    /// too). Unset when not given or not a zone word.
    std::optional<Zone> alternativeDestination;
    /// `DestAltSVar$ [MANDATORY] <count expression>`: the alternative destination is taken when the
    /// expression passes destAltSVarCompare (default: not zero). `MANDATORY` means nobody is asked; otherwise the
    /// player making the move chooses. Empty when not given.
    QString destAltSVar;
    bool destAltSVarMandatory = false;
    ConditionCompare destAltSVarCompare;
    /// `AtRandom$ True` (ChangeZone only): the cards are picked at random from the origin zone instead of by a player.
    bool atRandom = false;
    bool hidden = false;     ///< `Hidden$ True`: moved without targeting, chosen by a player.
    int libraryPosition = 0; ///< `LibraryPosition$`: 0 top, -1 bottom, n from the top.
    bool hasLibraryPosition = false;
    /// A `LibraryPosition$` given as an amount (`X`, `Count$...`) rather than a number; the server
    /// works it out when the move is planned. Empty when the position is a number or left out.
    QString libraryPositionExpr;
    /// `StaticEffect$ <SVar>`: the continuous effect the moved cards get for as long as they stay
    /// on the battlefield (the Enduring cycle's "it's an enchantment").
    QString staticEffect;
    /// `StaticEffectCheckSVar$ <SVar> | StaticEffectSVarCompare$ <GEn...>`: the moved cards get `staticEffect` only
    /// when the SVar passes the test as the link resolves ("if X is 6 or more, those permanents are 4/4 creatures").
    QString staticEffectCheck;
    ConditionCompare staticEffectCompare;
    /// `OriginAlternative$` (`Graveyard`, `Hand`, `Sideboard`): zones a library search also looks in
    /// ("search your library and/or graveyard").
    QStringList originAlternatives;
    /// `ThisDefinedAndTgts$ Self` (a targeted ChangeZone only): the source of the ability moves together with the
    /// targets. Any other value, or a move parse() can't extend to the source, is refused. sourceMovesTooForm says
    /// which form was read: `Self` (the default) or `ParentTarget` (the parent link's target moves instead).
    bool sourceMovesToo = false;
    QString sourceMovesTooForm = QStringLiteral("Self");
    QStringList unsupported;

    /// Reads the SVar a `StaticEffect$` names (`Mode$ Continuous | Affected$ Card.IsRemembered |
    /// AddType$ ... | RemoveCardTypes$ True | SetPower$ ... | AddKeyword$ ... | AddAbility$ ... | AddTrigger$ ...`) as
    /// the permanent Animate it stands for. `Affected$ Creature.IsRemembered` sets @p creaturesOnly.
    /// Anything the animation has no field for is added to @p reasons (`param:ChangeZone.StaticEffect`).
    static AnimateSpec animateOfStaticEffect(const QString &svarName,
                                             const QMap<QString, QString> &svars,
                                             QStringList &reasons,
                                             bool *creaturesOnly = nullptr);

    /// Parameters a caller answers itself instead of treating as unsupported `zone-param:<key>` (or
    /// `expr:ChangeZone.ChangeNum`) refusals.
    struct ParseOptions
    {
        QSet<QString> handledParams;
        bool allowChangeNumExpr = false;
    };

    /// Parses a `ChangeZone` or `ChangeZoneAll` link. Other APIs yield `unsupported = {"api:<x>"}`.
    static ZoneMoveSpec parse(const ScriptAbility &ability);
    static ZoneMoveSpec parse(const ScriptAbility &ability, const ParseOptions &options);

    /// True when `unsupported` holds any reason not answered by @p options.
    [[nodiscard]] bool hasUnhandled(const ParseOptions &options) const;

    /// Zone name as written in Forge scripts (`Battlefield`, ...). Returns false for unknown names.
    static bool zoneFromName(const QString &name, Zone &out);

    /// The server's zone name (ZoneNames in libcockatrice/utility/zone_names.h) for one Forge zone word, or empty
    /// when the word names no zone the server has (`Ante`, `Any`/`All`, an unknown word). One shared reader for every
    /// variant that carries a `Zone$` option.
    static QString serverZoneName(const QString &forgeZone);

    /// A comma list of Forge zone words as server zone names, in order and without duplicates. False when one word
    /// has no server zone (@p out is left empty), so the caller can report the whole list as unread.
    static bool serverZoneNames(const QString &forgeZones, QStringList &out);
};

/// `GainControl$`: the player forms a shape's server path reads.
enum class GainControlForms
{
    TrueOnly,   ///< only `True`: the shape's resolver reads nobody else.
    Caster,     ///< `True` / `You` (the caster).
    Triggered,  ///< Caster plus the parent link's target and the triggered-player forms.
    NamedTaker, ///< Triggered plus every single-player form the defined resolver reads.
};

/// `GainControl$`: who controls the moved card. Only a move onto the battlefield can change
/// controllers, so any other destination is refused. Empty when the value is one @p forms reads; otherwise one
/// `param:<api>.GainControl` reason. @p api names the effect (ChangeZone, ChangeZoneAll, DigUntil...).
QStringList gainControlReasons(const ScriptAbility &ability,
                               const QString &destination,
                               const QString &api = QStringLiteral("ChangeZone"),
                               GainControlForms forms = GainControlForms::Caster);

/// Why the visibility parameters of a `ChangeZone` / `ChangeZoneAll` can't be honoured, as
/// `param:<api>.<key>` reasons. They change who is shown the moved cards, never which cards move:
/// - `Reveal$ True` shows the moved cards, `Reveal$ False` keeps them private (`All` and other values are not read);
/// - `NoReveal$ True` keeps them private (it can't say so beside `Reveal$ True`);
/// - `AlreadyRevealed$ True`: an earlier link already showed them;
/// - `NoLooking$ True`: the mover already knows the cards and is not shown them again.
/// `Hidden$` is judged by each shape: a pick needs `Hidden$ True`, a named move reads both values.
/// Empty when every given value is one the server can read.
QStringList checkVisibilityParams(const ScriptAbility &ability);

/// Same as checkChangeZoneFromLibrary(), with @p extraAllowed naming shared ChangeZone parameters already judged by
/// the caller and @p deferShuffle omitting the later-link shuffle refusal when the caller defers it to the handler.
QStringList checkChangeZoneFromLibraryDeferred(const ScriptAbility &ability,
                                               bool playerChosen,
                                               const QMap<QString, QString> *svars,
                                               const QSet<QString> &extraAllowed,
                                               bool deferShuffle);

/// Same as checkChangeZoneRememberedFromLibrary(), with @p extraAllowed naming shared ChangeZone parameters already
/// judged by the caller.
QStringList checkChangeZoneRememberedFromLibraryDeferred(const ScriptAbility &ability,
                                                         bool playerChosen,
                                                         const QSet<QString> &extraAllowed);

} // namespace rules

#endif
