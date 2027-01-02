// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_MANA_ABILITY_H
#define COCKATRICE_RULES_MANA_ABILITY_H

#include "card_script.h"
#include "cost.h"
#include "count_expr.h"
#include "pt_static.h"
#include "restricted_mana.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <memory>
#include <optional>

/**
 * Mana abilities read from a Forge face (docs/forge-rules.md, "Mana and costs"): `AB$ Mana` lines whose `Cost$`
 * is `T`
 * with optional `PayLife<N>`, `Sac<1/CARDNAME>`, `tapXType<1/Valid>` and a plain mana part (MANA-S9: `1 T`, `T
 * Sac<1/CARDNAME>`, `Sac<1/CARDNAME>` alone), plus the intrinsic ability of each basic land subtype in `Types:`.
 * Parsing only; the server decides whether the board allows it (Blood Moon and friends) and does the tapping and
 * paying.
 */
namespace rules
{

struct ManaAbility
{
    QString source;                 ///< `A:3` (index into CardFace::abilities) or `basic:Forest`
    int amount = 1;                 ///< how many mana one activation adds
    QString fixed;                  ///< letters in `WUBRGC` added as written, when !choose
    bool choose = false;            ///< each of `amount` mana is chosen from `options`
    QString options;                ///< letters in `WUBRGC` to choose from (empty with commanderIdentity)
    bool commanderIdentity = false; ///< `Combo ColorIdentity`: options are the commanders' identity
    /// `Produced$ Chosen` / `Combo W Chosen`: the colour the permanent chose (ChooseColor) joins `options`, read at tap
    /// time.
    bool chosenColor = false;
    /// `Produced$ Special LastNotedType`: one mana of the type the permanent noted (RememberCostMana), read at tap
    /// time.
    bool notedType = false;
    bool singleColor = false;  ///< `Combo G W | Each$ X`: all `amount` mana are of the one colour picked
    bool anyDifferent = false; ///< `Produced$ Combo AnyDifferent`: each of `amount` mana must be a distinct colour
    bool doublePool = false;   ///< `Produced$ Special DoubleManaInPool`: doubles each type of unspent mana in pool
    bool restricted = false;   ///< `RestrictValid$`: the mana is added unrestricted (counters carry none)
    /// The parsed `RestrictValid$` (F4-S2): the auto-payer uses the source only for what it allows; an unreadable one
    /// answers Unknown, so the source is never auto-paid. Meaningful when @c restricted.
    ManaRestriction restriction;
    /// MANA-ADDKEYWORDS: `AddsKeywords$` on the line: keywords the mana carries to the spell it pays for (Haste,
    /// Riot). `addsKeywordsValidText` is `AddsKeywordsValid$` as written (empty: any spell). `addsKeywordsPermanent`
    /// is true without `AddsKeywordsUntil$ UntilEOT` ("gains haste", not "until end of turn"): the keyword stays.
    QStringList addsKeywords;
    QString addsKeywordsValidText;
    ValidSelector addsKeywordsSelector;
    bool addsKeywordsPermanent = false;
    /// MANA-SPENT-TRIGGER: `TriggersWhenSpent$` as written (an SVar of the card holding a `Mode$ SpellCast` line armed
    /// on this ability's mana); empty for ordinary mana. Set only when the line is runnable (spentTriggerRunnable).
    QString spentTriggerSvar;
    int lifeCost = 0;   ///< `PayLife<N>` in the cost: life lost when it is tapped for mana
    int selfDamage = 0; ///< `SubAbility$` `DB$ DealDamage | NumDmg$ N | Defined$ You` (painlands, talismans)
    /// MANA-SUB: the SVar a `SubAbility$` rider (GainLife, Draw, LoseLife, DealDamage, PutCounter, Effect...) names,
    /// when the generic resolver can run its chain. A mana ability uses no stack, so the server resolves it with the
    /// mana.
    QString riderSvar;
    /// The face whose SVars hold `riderSvar` for a granted line (empty: the permanent's own face).
    QString riderFace;
    /// The rider asks its controller something (`DB$ Scry`), so it waits on the stack instead of resolving at once.
    bool riderAsks = false;
    /// The rider reads this turn's activations of its ability (`ConditionActivationLimit$`), so the server counts them
    /// under the `A:` index of `source` even without an `ActivationLimit$`, and hands that index to the rider.
    bool riderCountsActivations = false;
    StaticCondition condition; ///< `IsPresent$` / `CheckSVar$` activation condition (verges, conditional dorks)
    /// Two exclusive `AB$ Mana` / `DB$ Mana` halves (Gemstone Caverns shape): while @c upgradeWhen holds, the ability
    /// produces what @c upgraded says instead. Null for every other ability.
    std::shared_ptr<const ManaAbility> upgraded;
    StaticCondition upgradeWhen;
    /// `SubAbility$` `DB$ Sacrifice | SacValid$ Self` gated on the cost's counter running out (depletion lands):
    /// the permanent is sacrificed when this activation removes its last counter of counterCostType.
    bool sacrificesWhenEmpty = false;
    /// `ActivationZone$ Hand` / `Graveyard` with a cost that exiles the card itself from that zone (Spirit Guides):
    /// `Hand` or `Graveyard`. Empty: a battlefield ability.
    QString activationZone;
    bool taps = true;            ///< the cost has `T` (false for `Sac<1/CARDNAME>` alone and the like)
    bool untaps = false;         ///< the cost has `Q` (the untap symbol): the permanent untaps instead of tapping
    bool sacrificesSelf = false; ///< `Sac<1/CARDNAME>` in the cost: the permanent goes to its owner's graveyard
    /// `Exile<1/CARDNAME>` (`Exile`) or `Return<1/CARDNAME>` (`Hand`): sacrificesSelf is also set, but the permanent
    /// goes to its owner's exile or hand instead, and is not sacrificed. Empty: a sacrifice to the graveyard.
    QString selfDestination;
    /// MANA-SAC: `Sac<1/Valid>` in the cost: the player sacrifices another permanent they control that matches
    /// sacSelector (picked when they tap: Command_TapForMana::sacrifice_card_id). Empty when the cost has none.
    QString sacValid;
    ValidSelector sacSelector;
    QString sacDescription; ///< the cost's own words (`another Goblin`), empty when it has none
    /// MANA-X-SAC: the N is `X` (`Sac<X/Valid>`): the player picks at least one permanent and X is how many they
    /// sacrificed. The amount must then be that same X (`Amount$ X` with `SVar:X:Count$xPaid`).
    bool sacAmountIsX = false;
    QString sacRaw; ///< the whole cost part as written, for naming it in a reason
    /// `Exile<1/Valid>` (Food Chain): the pick in sacValid is exiled, not sacrificed; the amount may read it as
    /// `Exiled$CardManaCost`.
    bool sacToExile = false;
    /// MANA-TAPX: `tapXType<N/Valid>` in the cost: the player taps N untapped permanents they control that match
    /// tapSelector. Picked like the sacrifice above (numeric entries of Command_TapForMana::choice); a cost never has
    /// both. Empty when the cost has none.
    QString tapValid;
    ValidSelector tapSelector;
    int tapAmount = 1; ///< MANA-TAPX: the N of `tapXType<N/Valid>` (1 for the older single-pick form)
    /// MANA-X-TAP: the N is `X` (`tapXType<X/Valid>`): the player picks at least one permanent and X is how many they
    /// picked. The amount must then be that same X (`Amount$ X` with `SVar:X:Count$xPaid`).
    bool tapAmountIsX = false;
    /// MANA-UNTAP-PICK: the pick is `untapYType<N/Valid>`: the permanents must be tapped already (they may be an
    /// opponent's) and become untapped, instead of the reverse.
    bool tapUntaps = false;
    QString tapDescription; ///< the cost's own words (`untapped legendary creature`), empty when it has none
    QString tapRaw;         ///< the whole cost part as written, for naming it in a reason
    /// MANA-COST-PICK: a `Discard<N/Valid>`, `ExileFromGrave<N/Valid>` or `ExileFromHand<N/Valid>` cost part. The
    /// player picks N matching cards from the hand (or the graveyard for ExileFromGrave), sent like the tap picks
    /// above; a cost has at most one of these today.
    struct CardPick
    {
        QString kind; ///< `Discard`, `ExileFromGrave`, `ExileFromHand`; empty when the cost has none
        QString valid;
        ValidSelector selector;
        int amount = 1;
        /// `CollectEvidence<N>`: `amount` is the least summed mana value of the picks (any number of cards), not the
        /// count of them. Not produced by the parser while the tap command carries only one picked card (#2666).
        bool totalManaValue = false;
        /// `Discard<0/Hand>`: the whole hand is discarded, with nothing to pick.
        bool wholeHand = false;
        QString description; ///< the cost's own words, empty when it has none
        QString raw;         ///< the whole cost part as written
    };
    CardPick cardPick;
    /// MANA-EXERT: `Exert<1/CARDNAME>` in the cost (with `T`): the permanent is exerted, so it skips its controller's
    /// next untap step. Server_Card::exerted is the mark; undo clears it again.
    bool exerts = false;
    /// `DB$ Effect | ReplacementEffects$ DontUntap | RememberObjects$ Self | Duration$ UntilTheEndOfYourNextUntap`:
    /// the permanent skips its controller's next untap step, like Exert without being a cost.
    bool doesntUntap = false;
    /// `DB$ Pump | Defined$ Self | KW$ HIDDEN During your next untap step, as you untap your permanents, return <name>
    /// to its owner's hand.` (Undiscovered Paradise): the tap marks the permanent, and its controller's next untap step
    /// returns it to its owner's hand instead of untapping it.
    bool returnsAtUntap = false;
    bool exhaust = false; ///< EXHAUST-MANA: `Exhaust$ True`, each object may activate it once
    /// MANA-ACTIVATION-LIMIT: `ActivationLimit$ N` (an integer >= 1): the permanent may activate it N times a turn. 0:
    /// no limit. The server counts on the permanent (Server_Card::addActivation) under the `A:` index of `source`.
    int activationLimit = 0;
    /// STORAGE-MANA: `SubCounter<X/TYPE>` (or `X1+`, the same X with a minimum of one) in the cost with `Amount$ X`
    /// (`SVar:X:Count$xPaid`): the player picks X from 1 to the TYPE counters on the permanent, removes them and adds X
    /// mana. Empty when the cost has none.
    /// Command_TapForMana::choice: one letter takes every counter; X letters (any mix of the options) take X; a leading
    /// number (`2`, or `2` then a letter) names X.
    QString xCounter;
    /// MANA-BATTERY: `SubAbility$` `DB$ Mana | Produced$ <same> | Amount$ X` (`X:Count$xPaid`) adds X (X >= 0) of
    /// the same mana on top of the main line's base amount.
    bool xAddsBase = false;
    /// `SubCounter<N/TYPE>` with a fixed N >= 1 in the cost: the permanent needs N TYPE counters and loses them when
    /// it is tapped for mana. Empty `counterCostType` when the cost has none.
    QString counterCostType;
    int counterCostAmount = 0;
    bool hasManaCost = false; ///< the cost has a mana part (`1 T`): paid from the pool when it is used
    Cost manaCost;            ///< that mana part alone (no `T`, no parts), for planPayment
    QStringList unsupported;  ///< why the server cannot run it (`produced:Chosen`, `amount:X`, ...)
    /// MANA-ACTIVATION-GATES: `SorcerySpeed$ True` — the casting timing: only in the controller's own main phase
    /// with nothing on the stack. The server refuses the tap otherwise; play by hand still works.
    bool sorcerySpeed = false;
    /// MANA-ACTIVATION-GATES: `ActivationPhases$` — the server phase numbers (1 = upkeep .. 10 = end step) the
    /// ability may be activated in; empty = any. A present but unreadable value is a parse reason instead.
    QSet<int> activationPhases;
    /// MANA-S7: `Amount$ X` with a count in the face's SVars. `amount` is then 1 and the server multiplies
    /// (fixed) or picks (choose) `count` mana, read from the board at tap time.
    bool counted = false;
    CountExpr count;
    /// MANA-S7: `AB$ ManaReflected`: one mana of a colour (or type, with colourless) the permanents matching
    /// `reflectValid` could produce. `options` is worked out by the server from the board.
    bool reflected = false;
    bool reflectType = false; ///< `ColorOrType$ Type`: colourless counts
    /// MANA-QW: `ReflectProperty$ Is`: a colour the matching permanents are (Mox Amber), not one they could produce.
    bool reflectIs = false;
    /// `Valid$ Defined.Imprinted` (Chrome Mox): the colours of the cards imprinted on the source, not of permanents on
    /// the table. reflectValid is then unused.
    bool reflectImprinted = false;
    /// `Valid$ Defined.ValidGraveyard <sel>` (Corrupted Grafstone, The Grey Havens): the colours of the matching cards
    /// in the activator's graveyard. reflectValid is the selector after `ValidGraveyard`.
    bool reflectGraveyard = false;
    /// `Valid$ Defined.ExiledWith` with `ReflectProperty$ Is` (Pit of Offerings): the colours of the cards the
    /// source's own exiled-with records hold, read by the server at tap time. reflectValid is then unused.
    bool reflectExiledWith = false;
    /// MANA-REFLECT-PICK: `Valid$ Defined.Sacrificed` / `Defined.Untapped`: the colours of the permanent the cost
    /// sacrifices or untaps (Squandered Resources, Benthic Explorers). The server reads the pick; before it is made it
    /// offers the colours of every candidate. reflectValid is then unused.
    bool reflectSacrificed = false;
    bool reflectUntapped = false;
    ValidSelector reflectValid;
    /// MANA-EACHCOLOR: `Produced$ Special EachColorAmong_Valid <sel>`: one mana of each colour among the permanents
    /// matching `eachColorValid`, read from the board at tap time (colourless does not count).
    bool eachColor = false;
    ValidSelector eachColorValid;

    [[nodiscard]] bool isSupported() const
    {
        return unsupported.isEmpty();
    }
};

/// The face's mana abilities in a stable order: scripted `A:` lines first, then intrinsic basic land types.
/// @p extraTypes are types a static gave the permanent (MANA-S7): a granted basic land type adds its intrinsic ability.
QList<ManaAbility> manaAbilities(const CardFace &face, const QStringList &extraTypes = {});

/// GRANTED-ABILITIES S2: one `AB$ Mana` line a static grants. @c key is `G:<controllerId>:<grantorCardId>:<SVar>`
/// (stable while the grant lasts), @c grantor the grantor's face (the line's SVars live there).
struct GrantedManaLine
{
    QString key;
    ScriptAbility line;
    const CardFace *grantor = nullptr;
};

/// The reasons the activate path can't run the chain of @p line, a granted activated ability whose SVars are on
/// @p grantor. A Mana line that is no mana ability is judged as the stack resolves it, like a printed one.
/// @p remembers says the host keeps cards the chain can read (an Effect's emblem).
QStringList checkGrantedChain(const CardFace &grantor, const ScriptAbility &line, bool remembers = false);

/// One granted line as a ManaAbility whose `source` is @p key. A rider (`SubAbility$`) or an activation condition is
/// reported unsupported: both read the grantor's SVars at tap time and the mana path reads the permanent's own face.
ManaAbility parseGrantedMana(const CardFace &grantor, const ScriptAbility &line, const QString &key);

/// The face's abilities as above, then @p granted ones (always last, so printed positions never move).
QList<ManaAbility>
manaAbilities(const CardFace &face, const QStringList &extraTypes, const QList<GrantedManaLine> &granted);

/// Why ability @p abilityIndex of the face (an `AB$ Mana` or `ManaReflected` line) is not run by the mana path: a
/// `mana-cost:<part>` naming the cost part it does not pay (`mana-cost:tapXType<2/Creature>`, `mana-cost:X`), else the
/// parse reasons. Empty when the server taps it for mana, and
/// for abilities that are not mana abilities.
QStringList manaAbilityReasons(const CardFace &face, int abilityIndex);

/// REMOVE-TYPES: what a Continuous static takes away in layer 4 (CR 205.1a, 613.1d) before its AddType$ is added.
struct TypeRemoval
{
    QStringList words;          ///< `RemoveType$`: the card types and supertypes it names
    bool cardTypes = false;     ///< `RemoveCardTypes$ True`: every card type (supertypes stay)
    bool creatureTypes = false; ///< `RemoveCreatureTypes$ True`: every creature subtype
    bool artifactTypes = false; ///< `RemoveArtifactTypes$ True`: every artifact subtype

    [[nodiscard]] bool any() const
    {
        return cardTypes || creatureTypes || artifactTypes || !words.isEmpty();
    }
    /// It can take a card type or supertype away, so card-type tests (Creature, Land ...) may change.
    [[nodiscard]] bool touchesCardTypes() const
    {
        return cardTypes || !words.isEmpty();
    }
    /// Takes the types away from @p types, adds @p add, then drops the subtypes of a card type this took away unless
    /// @p add names them. @p planeswalkerTypes are the words of @p types known to be planeswalker types.
    void apply(QStringList &types, const QStringList &add, const QStringList &planeswalkerTypes = {}) const;

    /// True for the keys read here. `RemoveLandTypes$` is read apart (TypeGrant::removesLandTypesOf).
    static bool isKey(const QString &key);
    static bool isOn(const ScriptAbility &ability);
};

/// A plain `S:Mode$ Continuous | AddType$ ...` line (MANA-S7), for the types it gives the cards it affects, the
/// creature types it gives (`AddAllCreatureTypes$ True`), and the types it takes away (`removal`). `unsupported`
/// lists why the server can't run it. A grant may be gated (`condition`); the caller evaluates it.
struct TypeGrant
{
    bool present = false; ///< a Continuous static with AddType$, AddAllCreatureTypes$ or a TypeRemoval key
    /// `AffectedZone$`: the zones the line applies in (Battlefield by default). The battlefield readers use the
    /// grant when it names Battlefield; the cross-zone reader in the server also reads it for the other zones.
    AffectedZones zones;
    ValidSelector affected;
    TypeRemoval removal;     ///< taken away before `types` are added
    QStringList types;       ///< each type word added, `AllBasicLandType` expanded
    bool chosenType = false; ///< `AddType$ ChosenType`: also the type the source chose (Server_Card::chosenType)
    /// `AddType$ AllNonBasicLandType`: every land type but the five basics (Planar Nexus). The server expands it from
    /// the library's land types, since the parser has no library.
    bool allNonBasicLandTypes = false;
    /// CONT-GRANTS-4: `AddAllCreatureTypes$ True`: each affected creature is every creature type (changeling).
    bool allCreatureTypes = false;
    int station = 0; ///< SET-PT-STATION: `Station$ N`, the grant holds only while the source has N+ charge counters
    QStringList unsupported;

    /// `RemoveLandTypes$ True` the server runs beside a plain AddType$: not with AddAbility/AddPower/AddToughness,
    /// whose combination with a type change is not applied end-to-end (those stay manual).
    [[nodiscard]] static bool removesLandTypesOf(const ScriptAbility &ability);

    /// True for a Continuous line that changes types: `AddType$`, `AddAllCreatureTypes$` or a Remove key.
    static bool isOn(const ScriptAbility &ability);

    [[nodiscard]] bool supported() const
    {
        return present && unsupported.isEmpty() &&
               (!types.isEmpty() || chosenType || removal.any() || allCreatureTypes || allNonBasicLandTypes);
    }
    StaticCondition condition; ///< the shared gate (Condition$, IsPresent$, CheckSVar$); not conditional when none
    /// @p anyZone: read the line even when its `AffectedZone$` names no battlefield (the server's cross-zone reader,
    /// which matches the card's own zone). The default keeps a line that changes nothing on the battlefield absent.
    static TypeGrant
    parse(const ScriptAbility &ability, const QMap<QString, QString> &svars = {}, bool anyZone = false);

    /// J2d: true when the server can work out what this grant does from the grants before it alone: supported, no gate,
    /// no chosen type, and its `Affected$` reads no type another grant could change. Then a type test on the board
    /// is answerable while the line is out (typeGrantsOf applies it in layer order).
    [[nodiscard]] bool decidedInLayerOrder(const ScriptAbility &ability) const;

    /// True for a line that only takes the Creature type from its own permanent and whose only gate compares a devotion
    /// with a number (the Theros Gods' "as long as your devotion to white is less than five"). Devotion reads mana
    /// costs, never a type, so no other type change can alter it (CR 613.8): the line is decided once those mana costs
    /// are known.
    [[nodiscard]] bool decidedByDevotion(const ScriptAbility &ability, const QMap<QString, QString> &svars) const;
};

/// A `T:Mode$ TapsForMana` trigger whose effect adds fixed mana (MANA-S7), e.g. "whenever you tap a Swamp for mana,
/// add an additional {B}". Triggers whose effect is not mana are not listed.
struct ManaBonus
{
    ValidSelector valid;       ///< `ValidCard$`: the permanent tapped
    bool activatorYou = false; ///< `Activator$ You`: only when the trigger's controller taps
    /// `Mode$ ManaAdded`: fires for any mana ability of the permanent, not only one with {T} in its cost.
    bool manaAdded = false;
    QString fixed; ///< letters added, already multiplied by Amount$
    /// `Produced$ Chosen` / `ChosenColor` on the trigger: it applies only when the tap added the colour the
    /// trigger's source chose. `producedMatch` is `Produced$ R` (only when R was added).
    bool producedChosen = false;
    QString producedMatch;
    /// The effect is `DB$ Mana | Produced$ Chosen`: it adds one mana of the trigger source's chosen colour.
    bool chosenColor = false;
    /// MANA-QW: `DB$ ManaReflected | ReflectProperty$ Produced` (Kinnan, Dictate of Karametra): one more mana of a type
    /// the tapped permanent just produced, added to the tapping player's pool. `fixed` is then empty.
    bool reflectProduced = false;
    bool reflectType = false; ///< `ColorOrType$ Type`: colourless counts (else colours only)
    /// `DB$ RepeatEach | RepeatCards$ <valid> | RepeatSubAbility$ <ManaReflected>` (Sasaya's Essence): the reflected
    /// mana is added once for each battlefield card matching @c repeatSelector (read against the tapped permanent as
    /// `TriggeredCard`), instead of once. @c repeatExcludesTapped is the `+!TriggeredCard` part: the tapped permanent
    /// itself is not counted.
    bool repeatEach = false;
    ValidSelector repeatSelector;
    bool repeatExcludesTapped = false;
    /// `Produced$ Any` / `Combo Any`: `anyColorAmount` mana of colours (WUBRG) the tapping player picks. `fixed` is
    /// then empty.
    bool anyColor = false;
    int anyColorAmount = 1;
    /// `IsPresent$` / `PresentDefined$` (and the other gate keys) on the trigger: the bonus applies only while the
    /// condition holds, judged on the board when the permanent is tapped ("you" is the tapping player).
    StaticCondition gate;
    /// `CheckDefinedPlayer$` as written (`You.isMonarch`, ...): a designation the server tracks. Empty when none.
    QString checkDefinedPlayer;
    /// `TriggerZones$ Command`: the bonus is held by a card in the command zone (a vanguard, a plane), so the mana path
    /// applies it from there only, and a battlefield permanent's bonus never applies from the command zone.
    bool commandZone = false;
    /// `Produced$ <letter> | Amount$ <count>`: `fixed` is repeated by the count, read from the board at tap time.
    bool counted = false;
    CountExpr count;
    /// MANA-SUB: the SVar of the `SubAbility$` rider chain the mana bonus runs with the mana (Barbflare Gremlin's
    /// damage), judged by the same checks as an activated mana ability's rider (riderRunnable). Empty when the bonus
    /// has none. The server runs it through the generic resolver with the trigger source as its source and the tapped
    /// permanent as `TriggeredCard`.
    QString riderSvar;
    QStringList unsupported; ///< why the server cannot add it
    int triggerIndex = -1;   ///< index of the T: line in CardFace::triggers
};

QList<ManaBonus> manaBonuses(const CardFace &face);

/// The bonus one `Mode$ TapsForMana` line adds, its Execute$ read from @p face; empty when it adds no mana.
std::optional<ManaBonus> manaBonusOf(const CardFace &face, const ScriptAbility &trigger);

/// manaBonusOf for a line an end-of-turn Effect holds (`Triggers$`): forms the mana path can't run there are
/// listed in ManaBonus::unsupported.
std::optional<ManaBonus> effectManaBonusOf(const CardFace &face, const ScriptAbility &trigger);

/// Colour letters (`WUBRG` order) of a card's colour identity: the mana cost, `Colors:` indicator and mana
/// symbols in the oracle text of every face. Empty for a colourless identity.
QString colorIdentity(const CardScript &script);

} // namespace rules

#endif
