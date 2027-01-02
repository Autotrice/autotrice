// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_REPLACEMENT_SPEC_H
#define COCKATRICE_RULES_REPLACEMENT_SPEC_H

#include "card_script.h"
#include "copy_spec.h"
#include "line_filters.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <memory>
#include <optional>
#include <variant>

namespace rules
{

/**
 * Classifies one `R:` line (a replacement effect) so that the coverage tool and the server agree on
 * what it means (docs/forge-rules.md, "Replacements").
 *
 * A line is Inert (its event can never happen under automation, so it changes nothing the server
 * does), one of the applied kinds (Server_Game::applyEnterReplacements applies it when its card
 * enters by hand), or Unsupported (it keeps the face manual, and while such a card is face-up on a
 * battlefield an automated resolve that would cause one of its events is refused). More applied
 * kinds join this enum as the layer learns them.
 */
struct ReplacementSpec
{
    enum Kind
    {
        Inert,
        Unsupported,
        /// `Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ <SVar: DB$ Tap | Defined$
        /// Self | ETB$ True>`
        SelfEntersTapped,
        /// `Event$ Untap | ValidCard$ Card.Self | ValidStepTurnToController$ You | Layer$ CantHappen`
        SelfDoesntUntap,
        /// `Event$ Moved | Destination$ Graveyard | ReplaceWith$ <SVar: DB$ ChangeZone | Defined$ ReplacedCard |
        /// Destination$ Exile/Hand/Library>` whose `redirect` is supported (self "would die", or a global
        /// graveyard-to-exile line). The server applies it to automated moves to a graveyard (blockingReplacer /
        /// moveVerdict); manual moves never pass through it.
        GraveyardRedirect,
        /// `Event$ AddCounter | ValidCard$ <selector> | ReplaceWith$ <SVar: DB$ ReplaceCounter | Amount$
        /// ReplaceCount$CounterNum/Plus.1|Twice|Minus.1>` whose `counterAmount` is supported (Hardened Scales, Doubling
        /// Season style). The server applies it to every counter placement it automates (an effect's PutCounter,
        /// enters-with counters, Adapt/Monstrosity, starting loyalty).
        CounterAmountLine,
        /// `Event$ Untap | ValidCard$ <selector> | ValidStepTurnToController$ You | Layer$ CantHappen` on a permanent
        /// (Containment Protocol, Bind the Monster style "enchanted creature doesn't untap during its controller's
        /// untap step"). The server holds the matching tapped permanents of the active player through their untap step.
        UntapPrevention,
        /// `Event$ Untap | ValidCard$ <selector> | ValidStepTurnToController$ You | ReplaceWith$ <SVar: DB$
        /// RemoveCounter | Defined$ ReplacedCard | CounterType$ T | CounterNum$ N|All>` (Freyalise's Winds): in the
        /// untap step the matching tapped permanent stays tapped and loses the counters instead. Bewitching
        /// Leechcraft's tail (`RememberRemoved$ True` then `DB$ Untap | Defined$ Self` when something was removed)
        /// sets untapIfRemoved. A granted line (`AddReplacementEffect$`) reads the same.
        UntapCounterRemoval,
        /// `Event$ TurnFaceUp | ValidCard$ <selector> | Layer$ CantHappen [| ActiveZones$ Battlefield]
        /// [| PlayerTurn$ True]` on a permanent (Karlov Watchdog, Unable to Scream style "permanents can't be turned
        /// face up"). The server refuses the flip of a matching face-down permanent.
        TurnFaceUpPrevention,
        /// `Event$ RemoveCounter | ValidCard$ <selector> | ValidCounterType$ STUN | Layer$ CantHappen
        /// [| ActiveZones$ Battlefield]` (Fear of Sleep Paralysis: stun counters can't be removed from the matching
        /// permanents). The server keeps the stun counter when the untap step would spend it.
        StunRemovalPrevention,
        /// `Event$ TurnFaceUp | ValidCard$ Card.Self | ReplaceWith$ <SVar: DB$ PutCounter | Defined$ Self |
        /// CounterType$ T[,T...] | CounterNum$ N>` (a morph or disguise permanent turned up with counters). The
        /// server puts the counters as the permanent is turned face up.
        TurnFaceUpCounterLine,
        /// T8-511: `Event$ TurnFaceUp | ValidCard$ Card.Self | ReplaceWith$ <SVar>` where the SVar asks the
        /// controller something as the permanent turns up (a morph form, an Aura's attach, a copy). The server asks
        /// the question in both flip paths and applies the answer; see @ref TurnFaceUpPrompt.
        TurnFaceUpPromptLine,
        /// t8-411: `Event$ Attached | ValidCard$ Card.Self | ReplaceWith$ <SVar: DB$ ChooseColor | Defined$ You>` on an
        /// Equipment (Sanctuary Blade: "as this becomes attached to a creature, choose a color"). The attach handler
        /// plans the choice with every attach of the Equipment (its Equip or another card's `Attach`) and makes it only
        /// once the attach really happens (CR 701.3b). Read only when Equip is the face's one way to attach.
        AttachedChooseColorLine,
        /// `Event$ DamageDone | Prevent$ True` on a permanent whose filters the selector code reads
        /// (`prevention.permanentSupported()`). The server applies it to the damage it automates (combat, effect
        /// damage, fights).
        DamagePrevention,
        /// `Event$ CreateToken | ValidToken$ <selector> | ReplaceWith$ <SVar: DB$ ReplaceToken | Type$ Amount [|
        /// Amount$ Thrice]>` (DOUBLE-TOKEN: "twice / three times that many tokens"). The server applies it to the
        /// tokens an effect creates under its controller's control; several lines multiply, so their order does not
        /// change the result.
        TokenAmountLine,
        /// `Event$ DamageDone | ActiveZones$ Battlefield | ReplaceWith$ <SVar>` that changes the amount: doubling
        /// (`DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ <SVar: ReplaceCount$DamageAmount/Twice>`) or
        /// "prevent N of that damage" (`DB$ ReplaceDamage | Amount$ N` with `PreventionEffect$ True`, N a literal).
        /// The server applies it to the damage it automates (combat and effect damage); fights and mana-ability
        /// damage keep refusing while one is on the battlefield (replacedDamageAmount).
        DamageAmountLine,
        /// `Event$ Moved | ValidCard$ <selector> | Destination$ Battlefield | ReplaceWith$ <SVar: DB$ Tap | Defined$
        /// ReplacedCard | ETB$ True>` on a permanent (Kismet, Authority of the Consuls, Orb of Dreams, Thalia style "X
        /// enter tapped"). The server taps every matching permanent as it enters, read against the line's controller
        /// (`OppCtrl`, `YouCtrl`).
        EntersTappedLine,
        /// `Event$ Moved` ... `DB$ Untap | ETB$ True | Defined$ ReplacedCard` (Gond Gate, Warp Speed): wins over any
        /// tapped line.
        EntersUntappedLine,
        /// `Event$ Moved | [Origin$ Stack |] Destination$ Battlefield | ValidCard$ <selector>.IsRemembered |
        /// ReplaceWith$ <SVar: DB$ PutCounter | Defined$ ReplacedCard | ETB$ True | CounterType[s]$ T[,T...] |
        /// CounterNum$ N>` held by an Effect that remembers a cast spell (`RememberObjects$ TriggeredCard`), applied
        /// as that spell resolves onto the battlefield (Boreal Outrider, Arcane Archery's boon, Heroic Return style
        /// "that creature enters with additional counters"). The server applies it in
        /// Server_Game::applyEnterReplacements, reading the entering card against the Effect's remembered set.
        RememberedEntersWithCounters,
        /// `Event$ Moved | ValidCard$ Card.Self[+props] | Destination$ Battlefield | ReplaceWith$ <SVar: DB$
        /// PutCounter | Defined$ Self | ETB$ True | CounterType[s]$ T[,T...] | CounterNum$ N>` on the card itself
        /// (optionally `ActiveZones$ Battlefield`), with a follow-up chain it keeps: a conditional tap and/or a
        /// permanent Animate (`Keywords$`, `staticAbilities$`). The server applies the counters in
        /// Server_Game::applyEnterReplacements.
        SelfEntersWithCounters,
        /// `Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ <SVar: DB$ ReplaceEffect |
        /// VarName$ LifeGained | VarValue$ <SVar: ReplaceCount$LifeGained/Plus.<N> or /Twice>>` on a permanent
        /// (Angel of Vitality, Boon Reflection style). The server applies it in mutators::changeLife to every gain it
        /// automates (GainLife, lifelink, SetLife and ExchangeLife upwards), in the order that gives the most life.
        LifeGainAmountLine,
        /// `Event$ Mill | ActiveZones$ Battlefield | ValidPlayer$ <You|Opponent|Player.Opponent> | ReplaceWith$ <SVar:
        /// DB$ ReplaceEffect | VarName$ Number | VarValue$ <SVar: ReplaceCount$Number/Plus.<N> or /Twice>>` on a
        /// permanent (Bruvac the Grandiloquent, The Water Crystal style "mills twice / plus four instead"). The server
        /// applies it to every mill it automates.
        MillAmountLine,
        /// `Event$ RollDice | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ <SVar: DB$ ReplaceEffect |
        /// VarName$ Number | VarValue$ ReplaceCount$Number/Plus.1 | SubAbility$ <SVar: DB$ ReplaceEffect | VarName$
        /// Ignore | VarValue$ ReplaceCount$Ignore/Plus.1>>` (Grant an Advantage): the holder's roll of dice rolls one
        /// more die and ignores the lowest. The server applies it where it rolls a RollDice link.
        RollDiceAdvantageLine,
        /// `Event$ RollDice | ActiveZones$ Battlefield | ValidPlayer$ You | ValidSides$ 6 | ReplaceWith$ <SVar: DB$
        /// ReplaceEffect | VarName$ DicePTExchanges | VarType$ CardSet | VarValue$ Self>` (Vedalken Squirrel-Whacker):
        /// the holder's roller may exchange one six-sided result with the holder's base power or base toughness. The
        /// server offers it where it rolls a RollDice link.
        RollDicePtExchangeLine,
        DamageCounterRemovalLine, ///< F2-7: prevents damage to itself and loses +1/+1 counters (see
                                  ///< DamageCounterRemoval)
        /// F2-8: `Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ <SVar: DB$ Draw | NumCards$
        /// N [| SubAbility$ DB$ LoseLife ...]>` (Thought Reflection, Teferi's Ageless Insight, Mr. Spock, Blood
        /// Scrivener, Bard style). Each draw is replaced individually (CR 121.6).
        DrawAmountLine,
        /// `Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen` (\"This spell can't be
        /// countered\"). Casting it is automated; an automated Counter aimed at it is skipped (the counterspell
        /// resolves and does nothing). A `CheckSVar$`/`IsPresent$` condition is judged when the counter resolves
        /// (CR 101.2), never when the target is picked.
        SelfCantBeCountered,
        /// `Event$ Counter | ValidSA$ Spell[.<props>][,...] [| ValidCard$ <selector>] [| ValidCause$ <selector>]
        /// [| CheckSVar$ ...] | Layer$ CantHappen [| ActiveZones$ Battlefield]` on a permanent or held by an Effect
        /// (Rhythm of the Wild, Chimil, Autumn's Veil, Insist style: "spells you control can't be countered"). The
        /// server skips an automated Counter aimed at a spell the `counterGrant` selectors match, judged from the
        /// holder's controller ("You"); its condition and cause are judged as the counter resolves (CR 101.2).
        GrantedCantBeCountered,
        /// `Event$ Destroy | [ActiveZones$ Battlefield |] ValidCard$ Card.Self | Regeneration$ True | ReplaceWith$
        /// <SVar: DB$ Regeneration | Defined$ ReplacedCard>` ("if CARDNAME would be destroyed, regenerate it"). The
        /// server treats it as an intrinsic regeneration: the destroy and lethal-damage paths regenerate the
        /// permanent instead (wouldRegenerate), and the use consumes no shield buff (regenerateCard), unless a
        /// `Mode$ CantRegenerate` static or a `NoRegen$` destroy covers it.
        SelfRegeneration,
        /// `Event$ Destroy | ValidCard$ Card.EnchantedBy | ReplaceWith$ <SVar: DB$ Sacrifice | SubAbility$ <DB$ Pump |
        /// Defined$ Enchanted | KW$ Indestructible>>` on an Aura (Crackling Emergence, Harmonious Emergence): "if
        /// enchanted permanent would be destroyed, instead sacrifice CARDNAME and that permanent gains indestructible
        /// until end of turn". The server reads it where Umbra armor is read (destructionSave): the Aura is sacrificed
        /// and the permanent gains the keyword, its damage stays marked.
        EnchantedDestroySacrificeLine,
        /// C3a: `Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ <selector> | DamageTarget$ Self |
        /// ReplaceWith$ <SVar: DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card>` on a permanent
        /// (Empyrial Archangel, Palisade Giant, Ancient Adamantoise style "all damage that would be dealt to you
        /// [and other permanents you control] is dealt to CARDNAME instead"). The server redirects the damage it
        /// automates (combat and effect damage) to the holder; fights and mana-ability damage keep refusing.
        DamageRedirectLine,
        /// C3b: `Event$ DamageDone | ValidTarget$ <player selector> | ReplaceWith$ <SVar: DB$ Mill | DB$ GainLife>`
        /// whose amount is `ReplaceCount$DamageAmount` ("prevent that damage and each opponent mills that many cards",
        /// Mindskinner, Angel of Suffering, Undead Alchemist, Purity style). `damageBody` says what it does. The
        /// server applies it to combat damage dealt to a player; effect damage and fights keep refusing while one is
        /// on the battlefield.
        DamageBodyLine,
        /// S2a1: `Event$ Moved | [Origin$ ... |] [Destination$ ... |] ReplaceWith$ <SVar: DB$ ChangeZone | Defined$
        /// ReplacedCard | Destination$ Exile/Library>` with only understood extras (`Hidden$`, `Origin$`, `Reveal$`,
        /// `Shuffle$`, `NoShuffle$`, `LibraryPosition$`) whose `moveBody` is supported. The card goes to that zone
        /// instead; moveVerdict applies it to automated and manual moves alike (a library destination says where).
        MoveBodyLine,
        /// T5B: `Event$ Moved | ... | Prevent$ True | Layer$ CantHappen` (Grafdigger's Cage, Kunoros, Worms of the
        /// Earth style "cards can't enter the battlefield"): the move can't happen while the selector matches. The
        /// server refuses automated moves into it (manual moves stay the player's, principle 1).
        MovePreventionLine,
        /// S2a2: `Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | DayTime$ Neither | ReplaceWith$
        /// <SVar: DB$ DayTime | Value$ Day|Night>` (Brimstone Vandal, Firmament Sage, The Celestus style): as the card
        /// enters, it becomes day (or night) if it is neither. The server keeps the day/night state.
        EnterDayTimeLine,
        /// `Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ <SVar: DB$ LoseLife |
        /// LifeAmount$ N | Count$YourLifeTotal>` (Lich): as the card enters, its controller loses that much life.
        EnterLoseLifeLine,
        /// `Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | Layer$ Control | ReplaceWith$ <SVar:
        /// DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent>` then `DB$ ChangeZone | Defined$ ReplacedCard |
        /// GainControl$ ChosenPlayer` (Abby, Xantcha, Captive Audience): the controller picks an opponent and the
        /// permanent enters under that player's control. The enter plan asks and the permanent spell path moves it onto
        /// that player's battlefield; any other route refuses.
        EnterUnderChosenControl,
        /// t8-958: an Effect-held `Event$ Moved | Destination$ Battlefield | ValidCard$ <selector> | Layer$ Copy` line
        /// whose body is `DB$ Clone | Defined$ Remembered | CloneTarget$ ReplacedCard` (Mystic Reflection): every
        /// matching card entering becomes a copy of the remembered creature, once. effect_static.cpp reads the body
        /// and tail and marks the line (`EffectEnterCopy$ True | RetiresEffect$ True`). The enter path applies it
        /// (server_enter_event.cpp applyEffectEnterCopy), so the card no longer stays manual.
        EffectEnterCopyLine,
        /// LOSEMANA-CONVERT: `Event$ LoseMana | [ValidPlayer$ You |] ReplaceWith$ <SVar: DB$ ReplaceMana | ReplaceType$
        /// <colour>>` (Horizon Stone, Kruphix, Omnath, Ozai): unspent mana that would be lost becomes that type
        /// instead. The server applies it in emptyManaPools.
        LoseManaConvertLine,
        /// MANA-PRODUCE-REPLACE: `Event$ ProduceMana | ... | ReplaceWith$ <SVar: DB$ ReplaceMana | ReplaceType$ B |
        /// ReplaceColor$ White | ReplaceAmount$ 2 | ReplaceOnly$ W>>` whose body the server applies to the mana a
        /// mana ability makes (Contamination, Mana Reflection, Nyxbloom Ancient, Quarum Trench Gnomes style). A body
        /// that needs a colour choice (`Any`, `Chosen`) or a filter the server can't judge stays Unsupported.
        ManaProduceLine,
        /// S5c: `Event$ GameLoss | ActiveZones$ Battlefield | ValidPlayer$ <You|Opponent|Player> | Layer$ CantHappen`
        /// ("you can't lose the game", "your opponents can't lose the game"). The life-end handler leaves that player
        /// in the game when a `LosesGame` effect would make them lose. A `ValidLoseReason$` narrows it to one cause.
        GameLossShieldLine,
        /// S5c: `Event$ GameWin | ActiveZones$ Battlefield | ValidPlayer$ <You|Opponent|Player> | Layer$ CantHappen`
        /// ("you can't win the game", "your opponents can't win the game"). The life-end handler drops that player
        /// from the winners when a `WinsGame` effect would make them win, so the game does not end. A
        /// `ValidWinReason$` narrows it to one cause.
        GameWinShieldLine,
        /// S5c: `Event$ LifeReduced | ActiveZones$ Battlefield | ValidPlayer$ You[.lifeGE<n>] | Result$ LT<m> |
        /// IsDamage$ True | ReplaceWith$ ReduceLoss` where the body limits the loss to the player's life above a
        /// floor (Worship, Ali from Cairo, Elderscale Wurm, Angel of Grace). Applied by lifeReplace's loss path.
        LifeReducedLine,
        /// T5B: `Event$ Moved | Destination$ Battlefield | ReplaceWith$ <SVar>` where the body is one of the
        /// questions the enter prompt queue asks as the permanent enters (see @ref enterPrompt). The ETB readers
        /// (EtbDevour::parseFace, EtbCopySpec::parse, EtbChooseSpec::parse) read @ref enterPrompt and the server
        /// asks and applies it in EnterPromptQueue / EnterBatch.
        EnterPromptLine,
        /// `Event$ BeginTurn | ActiveZones$ Battlefield | [ValidPlayer$ <You|Opponent>] | ExtraTurn$ True |
        /// Skip$ True` ("if a player would begin an extra turn, that player skips that turn instead"). The server
        /// drops that extra turn from the queue when it would begin (see @ref extraTurnSkip).
        ExtraTurnSkipLine,
        /// `Event$ Connive | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl | ReplaceWith$ <SVar: DB$ Draw |
        /// SubAbility$ <DB$ Connive | Defined$ ReplacedCard>>` (Leader, Super-Genius): the holder draws @ref
        /// eventBonus extra cards before a creature they control connives. The server adds them in the Connive link.
        ConniveDrawLine,
        /// `Event$ CopySpell | ... | ValidPlayer$ You | ValidSpell$ Spell | ReplaceWith$ <SVar: DB$ ReplaceEffect |
        /// VarName$ Amount | VarValue$ ReplaceCount$Amount/Plus.N>` (Twinning Staff): N more copies of a spell.
        CopySpellAmountLine,
        /// `Event$ Scry | ... | ValidPlayer$ You | ReplaceWith$ <SVar: DB$ ReplaceEffect | VarName$ Num | VarValue$
        /// ReplaceCount$Num/Plus.N>` (Kenessos, Priest of Thassa): the holder's scry looks at N more cards.
        ScryAmountLine,
        /// `Event$ Proliferate | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ <SVar: DB$ ReplaceEffect |
        /// VarName$ Num | VarValue$ ReplaceCount$Num/Twice>` (Tekuthal) and `Event$ Explore | ActiveZones$ Battlefield
        /// | ValidExplorer$ Creature.YouCtrl | ReplaceWith$ <SVar: DB$ Explore | Defined$ ReplacedCard | Num$ 2>`
        /// (Topography Tracker): the holder's proliferate, or a creature the holder controls exploring, happens twice.
        /// The server multiplies the rounds in the Proliferate and Explore handlers (`repeatTimes`).
        RepeatEventLine,
        /// t8-638b: `Event$ Cascade | ValidPlayer$ You | ActiveZones$ Battlefield | ReplaceWith$ <SVar: DB$ ChangeZone
        /// | Hidden$ True | Origin$ Exile | ChooseFromDefined$ ReplacedCards.Land | ChangeNum$ 1 | Destination$
        /// Battlefield | Tapped$ True>` (Averna, the Chaos Bloom): as its holder's controller cascades, they may put a
        /// land among the exiled cards onto the battlefield tapped, before the cast question. The cascade handler asks.
        CascadeLandLine,
        /// t8-638c: `Event$ Learn | ActiveZones$ Graveyard | ValidPlayer$ You | Optional$ True | ReplaceWith$ <SVar:
        /// DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield> | IsPresent$ Card.Self |
        /// PresentZone$ Graveyard` (Retriever Phoenix): while the card is in its owner's graveyard, that player may
        /// return it to the battlefield instead of learning. The learn handler asks.
        LearnReturnLine,
    };

    /// Events an automated resolve can cause, as a bit set (see events).
    enum EventKind
    {
        MoveEvent = 1,     ///< Moved, Destroy, Discard: cards changing zone
        DamageEvent = 2,   ///< DamageDone
        LifeGainEvent = 4, ///< GainLife
        LifeLossEvent = 8, ///< LifeReduced, LoseLife
        DrawEvent = 16,    ///< Draw, DrawCards
        AddCounterEvent = 32,
        CreateTokenEvent = 64,
        ManaEvent = 128,        ///< ProduceMana: a permanent tapped for mana (the server's mana taps and DB$ Mana)
        CounterEvent = 256,     ///< Counter: a spell or ability being countered
        LoseManaEvent = 512,    ///< LoseMana: unspent mana emptying from mana pools
        BeginPhaseEvent = 1024, ///< BeginPhase: beginning or skipping a step or phase
        BeginTurnEvent = 2048,  ///< BeginTurn: beginning or skipping a turn
        MillEvent = 4096,       ///< Mill: cards put from a library into a graveyard
        /// RemoveCounter: stun counters taken off by an automated effect. Only `StunRemovalPrevention` lines carry it
        /// (the server enforces those at the untap step, so every other removal path refuses while one is live).
        RemoveCounterEvent = 8192,
        ConniveEvent = 16384,      ///< Connive: a permanent conniving
        CopySpellEvent = 32768,    ///< CopySpell: copies of a spell being made
        ScryEvent = 65536,         ///< Scry
        ProliferateEvent = 131072, ///< Proliferate: a player proliferating
        ExploreEvent = 262144,     ///< Explore: a creature exploring
        GameLossEvent = 524288,    ///< GameLoss: a player would lose the game (an Effect's body replaces it)
        CascadeEvent = 1048576,    ///< Cascade: a player cascading (after the last card is exiled)
        LearnEvent = 2097152,      ///< Learn: a player learning
        /// Transform: the line's own permanent turning to this face (an Effect or ChoosePlayer body runs as it does)
        TransformEvent = 4194304,
    };

    Kind kind = Unsupported;
    QString event;  ///< Event$ value, or `?` when the line did not parse.
    int events = 0; ///< EventKind bits the line reacts to; 0 for events the server never causes.
    /// The line only concerns the card carrying it (`ValidCard$ Card.Self`, `ValidTarget$ Card.Self`).
    bool selfOnly = false;
    /// `Event$ Moved` zone filters (Forge names, `Battlefield`, `Graveyard`, ...); empty means any.
    QStringList origins;
    QStringList destinations;
    /// `ActiveZones$` (Forge zone names, comma-separated); empty when the line names none. A holder's line is active
    /// only while the holder is in one of these zones (an Effect's line is active while the Effect is).
    QStringList activeZones;
    QString validCard; ///< ValidCard$ (Moved) or ValidTarget$ (DamageDone), verbatim.

    /**
     * How a `SelfEntersTapped` line decides whether the permanent enters tapped:
     * - `Unconditional`: always enters tapped (`DB$ Tap | Defined$ Self | ETB$ True`).
     * - `ConditionPresent`: enters tapped when pre-ETB permanents matching `selector` satisfy `compare`
     *   (checklands, fastlands, slowlands, Mystic Sanctuary, etc.).
     * - `ConditionOpponents`: enters tapped when live opponent count satisfies `compare`
     * (`PlayerCountOpponents$Amount`).
     * - `ConditionLowestLife`: enters tapped when the lowest live player life total satisfies `compare`
     *   (`PlayerCountPlayers$LowestLifeTotal`).
     * - `ConditionNotYourTurn`: enters tapped when the controller is not the active player
     *   (`ConditionPlayerTurn$ False`).
     * - `ConditionStartingPlayerTurns`: enters tapped when the controller's `Count$StartingPlayer.<a>.<b>` value
     *   (plus their own turn count for `Count$YourTurns/Plus.`) satisfies `compare` (Captivating Crossroads,
     *   Desert Cenote, Potential Horizon).
     * - `UnlessPayLife`: prompts the controller (`UNLESS_PAY`) to pay `payLife` life or enter tapped
     *   (shocklands `PayLife<2>`, bolt-land MDFCs `PayLife<3>`).
     * - `UnlessReveal`: prompts the controller (`UNLESS_PAY`) to reveal a hand card matching `selector` or enter
     *   tapped (`Reveal<1/Plains;Swamp/...>`, `Reveal<1/Elf>`); with no such card in hand it enters tapped.
     * - `UnlessRevealOrControl`: like `UnlessReveal`, but a matching permanent the controller already controls also
     *   keeps it untapped (`Reveal<1/Soldier>` with a Soldier on the battlefield): no prompt then.
     * - `ConditionSVar`: `ConditionCheckSVar$ checkSvar` (an expression one of the count expressions reads)
     *   satisfies `compare` (`LandTapped`'s turn checks).
     */
    struct EnterTapped
    {
        enum Mode
        {
            Unconditional,
            ConditionPresent,
            ConditionOpponents,
            ConditionLowestLife,
            ConditionNotYourTurn,
            ConditionStartingPlayerTurns,
            UnlessPayLife,
            UnlessReveal,
            UnlessRevealOrControl,
            ConditionSVar,
        };
        Mode mode = Unconditional;
        ValidSelector selector; ///< ConditionPresent; UnlessReveal/UnlessRevealOrControl: what may be revealed or held
        ConditionCompare compare; ///< ConditionPresent / ConditionOpponents / ConditionLowestLife / StartingPlayerTurns
                                  ///< / ConditionSVar
        /// ConditionStartingPlayerTurns: `Count$StartingPlayer.<starting>.<otherwise>`: the value added for the
        /// starting player and for anyone else.
        int startingValue = 0;
        int otherwiseValue = 0;
        bool usesYourTurns = false; ///< the expression also added the controller's own turn count (`Count$YourTurns`)
        int payLife = 0;            ///< UnlessPayLife (> 0)
        QString checkSvar;          ///< ConditionSVar: the SVar whose expression is evaluated on entry
        QString counterType;        ///< Unconditional: it also enters with `counterCount` counters of this type
        int counterCount = 0;       ///< 0 when the line puts no counters
        /// T6: `ValidCause$` alternatives of the Moved line (empty when it names none), judged by
        /// @ref ReplacementSpec::matchEnterCause. Set for a self enters-tapped line and for a global
        /// EntersTappedLine (parse stores it in the same field).
        QStringList causes;
    };

    /**
     * Description of a "would go to the graveyard, goes elsewhere instead" line (self "would die ->
     * exile / hand / library", or Rest in Peace / Leyline of the Void style global redirects). When
     * supported() the kind is GraveyardRedirect and the server applies it to automated moves to a
     * graveyard; otherwise (reasons not empty) the kind stays Unsupported and the server keeps refusing.
     */
    struct Redirect
    {
        bool present = false;             ///< the line has the redirect shape (reasons may still rule it out)
        bool selfOnly = false;            ///< `ValidCard$ Card.Self`
        QString newDestination;           ///< `Exile`, `Hand` or `Library` (Forge names)
        int libraryPosition = 0;          ///< for Library: 0 top, -1 bottom (Forge `LibraryPosition$`)
        ValidSelector validCard;          ///< which cards, when not selfOnly
        bool ownerFilterOpponent = false; ///< the selector restricts to cards an opponent owns (`OppOwn`)
        bool excludeHolder = false;       ///< `Other` property: every match except the permanent holding the line
        /// `Discard$ True | EffectOnly$ True`: only a card discarded by an effect (not a cost, not a state move)
        bool effectDiscardOnly = false;
        /// `Optional$ True`: the card's owner may decline, and the card then goes to the graveyard as usual
        bool optional = false;
        /// `ValidCause$ SpellAbility.OppCtrl`: only when an opponent of the line's controller causes the discard
        bool opponentCauseOnly = false;
        bool reveal = false; ///< the card is revealed as it is redirected
        /// `ActiveZones$ Hand`: the card's own line, active while it sits in the hand (Dodecapod)
        bool activeInHand = false;
        /// `Destination$ Battlefield` in the body: the discarded card enters instead of reaching the graveyard
        bool enterBattlefield = false;
        QString counterType; ///< `WithCountersType$` on an entering card (Dodecapod: P1P1)
        int counterAmount = 1;
        QStringList reasons; ///< why the server could not apply it; empty when supported
        [[nodiscard]] bool supported() const
        {
            return present && reasons.isEmpty();
        }
    };

    /**
     * S2a1: a `Event$ Moved` line whose `ReplaceWith$` body sends the card to another zone instead:
     * `DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Exile|Library` with an optional `RememberChanged$`,
     * `Shuffle$`, `Reveal$`, `Hidden$`, `Origin$` and `LibraryPosition$`. The subject (`ValidCard$` / `ValidLKI$`) is
     * read like `redirect`'s. When supported() the kind is MoveBodyLine and moveVerdict sends the card to
     * `newDestination` (the owner's zone) for any move the line matches, automated or made by hand.
     */
    struct MoveBody
    {
        bool present = false;             ///< the line has the redirect shape (reasons may still rule it out)
        bool selfOnly = false;            ///< `ValidCard$ Card.Self`
        ValidSelector validCard;          ///< which cards, when not selfOnly
        bool ownerFilterOpponent = false; ///< the selector restricts to cards an opponent owns (`OppOwn`)
        bool excludeHolder = false;       ///< `Other` property: every match except the permanent holding the line
        /// CAST-VIA-MAYPLAY: the subject is `Card.CastSa Spell.MayPlaySource` — the moved card is a spell cast through
        /// a play permission (a may-play static), which the move verdict judges against the cast's sources.
        bool castMayPlay = false;
        QString newDestination;  ///< `Exile` or `Library` (Forge names)
        int libraryPosition = 0; ///< for Library: 0 top, -1 bottom (Forge `LibraryPosition$`)
        bool shuffle = false;    ///< `Shuffle$ True`: the card is shuffled in (no position)
        bool notCycled = false;  ///< `Cycling$ False`: the line skips a card discarded by cycling
        bool notFizzled = false; ///< `Fizzle$ False`: the line skips a spell that was countered or fizzled
        /// `FoundSearchingLibrary$ True`: only a card a library search found matches (never a draw, mill or scry).
        bool foundSearching = false;
        /// `ExiledWithEffectSource$ True` on the body: the exiled card is recorded as exiled with the Effect's source.
        bool exiledWithEffectSource = false;
        QString fromZone; ///< the body's `Origin$` when it names one zone (empty for `All` or none)
        /// `RememberChanged$ True`: the moved card is the chain's `Remembered` card (only read with a follow-up).
        bool rememberChanged = false;
        /// The body's first `SubAbility$` SVar: the links after the move. The planner rewrites `ReplacedCard` to the
        /// `Remembered` card (and `ReplacedCardController` to `ReplacedPlayer`).
        QString followUpSvar;
        /// T8-003: `WithCountersType$` / `WithCountersAmount$` on the body: counters put on the card where it lands
        /// (Darigaaz Reincarnated's egg counters, a void counter on a card exiled by Dauthi Voidwalker). One literal
        /// counter type; the amount is 1 when left out.
        QString counterType;
        int counterAmount = 1;
        QStringList reasons; ///< why the server could not apply it; empty when supported
        [[nodiscard]] bool hasFollowUp() const
        {
            return !followUpSvar.isEmpty() || !counterType.isEmpty();
        }
        [[nodiscard]] bool supported() const
        {
            return present && reasons.isEmpty();
        }
    };

    /**
     * T5B: `Event$ Moved | [ActiveZones$ Battlefield] | [Origin$ ...] | [Destination$ ...] | ValidCard$/ValidLKI$
     * <selector> | Prevent$ True | Layer$ CantHappen`: the move can't happen while the selector matches (a
     * graveyard card can't enter the battlefield, lands can't enter, ...). The server refuses automated moves;
     * a move made by hand still works (principle 1). @ref origins and @ref destinations narrow it.
     */
    struct MovePrevention
    {
        bool present = false;
        ValidSelector validCard; ///< ValidCard$/ValidLKI$ with `Other` lifted into @ref excludeHolder
        bool selfOnly = false;
        bool excludeHolder = false;
    };

    /**
     * COUNTER-REPLACE: a "that many plus one / twice / half / one fewer counters are put on it instead" line for
     * counters placed on permanents or players. ValidCard$ (and an optional ValidCounterType$) is read, plus
     * REPLACE-QW-2's `ValidPlayer$ You` (counters you get), `ValidSource$ You`/`Opponent` (counters you or an opponent
     * put) and `ValidObject$` (cards, a bare `You` for yourself, and `Player` for any player). Other players, other
     * sources, effect-zone Command lines and other amounts stay Unsupported. Which placements the line is about is in
     * @ref filters.
     */
    struct CounterAmount
    {
        enum Mode
        {
            PlusOne,
            Twice,
            MinusOne,
            HalfDown, ///< `ReplaceCount$CounterNum/HalfDown`: half, rounded down (Vorinclex, Halving Season)
            HalfUp,   ///< `ReplaceCount$CounterNum/HalfUp`: half, rounded up
        };
        Mode mode = PlusOne;
        bool effectOnly = false; ///< `EffectOnly$ True`: not for counters a rule of the game puts

        /// The new count for @p count counters. PlusOne adds one, Twice doubles, HalfDown/HalfUp halve it and MinusOne
        /// takes one away (never below 0).
        [[nodiscard]] int apply(int count) const
        {
            switch (mode) {
                case PlusOne:
                    return count + 1;
                case Twice:
                    return count * 2;
                case HalfDown:
                    return count / 2;
                case HalfUp:
                    return (count + 1) / 2;
                case MinusOne:
                    return count > 0 ? count - 1 : 0;
            }
            return count;
        }
    };

    /**
     * DOUBLE-TOKEN: a "creates twice (or three times) that many of those tokens instead" line. Only ValidToken$ is read
     * (against the planned token, with `YouCtrl` meaning the line's controller); lines about players (`ValidPlayer$`),
     * other replacement bodies (`AddToken`, `ReplaceToken`), Command-zone effect lines and conditions stay Unsupported.
     */
    struct TokenAmount
    {
        enum Mode
        {
            Multiply, ///< `factor` times the count
            HalfDown, ///< `Amount$ HalfDown`: half, rounded down (Halving Season)
            HalfUp,   ///< `Amount$ HalfUp`: half, rounded up
        };
        Mode mode = Multiply;
        int factor = 2;           ///< Multiply: 2 (`Amount` omitted) or 3 (`Amount$ Thrice`)
        ValidSelector validToken; ///< ValidToken$
        bool effectOnly =
            false; ///< `EffectOnly$ True`: informational, every token the server makes comes from an effect
        bool playerYou = false; ///< `ValidPlayer$ You`: only tokens created under the holder's controller's control
        bool playerOpponent = false; ///< `ValidPlayer$ Opponent`: only tokens created by the holder's opponents
        /// `Type$ AddToken` (Chatterfang, Peregrin Took, Xorn): the creation also makes @c addAmount tokens of this
        /// script and the count does not change (factor 1). Empty for a multiplying line.
        QString addScript;
        int addAmount = 0; ///< `Amount$`; 0 when omitted: "that many" of the matching tokens (Chatterfang)
        /// `Type$ ReplaceToken | TokenScript$ a,b` (Divine Visitation, Academy Manufactor): each matching token becomes
        /// one of every script here. Empty for a line that only scales the count.
        QStringList replaceScripts;
        /// `Optional$ True` (Flitwing): the controller may decline the replacement, so the token planner asks.
        bool optional = false;
        /// `ReplaceWith$` a `DB$ GenericChoice` between `Type$ ReplaceToken` bodies (Jinnie Fay): the label and the
        /// scripts of each branch. Empty for any other line; replaceScripts is then filled from the chosen branch.
        QList<QPair<QString, QStringList>> choices;
        /// `IsPresent$ Card.Self+IsSolved` (Case of the Pilfered Proof): only while the holding Case is solved.
        bool holderSolved = false;
        /// `Type$ ReplaceController | NewController$ You` with `Layer$ Control` (Crafty Cutpurse): the matching tokens
        /// are created under the holder's controller instead. The count and kinds do not change.
        bool controllerYou = false;
        /// t8-438b `TokenScript$ Chosen | ValidChoices$ Card.EquippedBy|Card.EnchantedBy` (Mirrormind Crown, Moonlit
        /// Meditation): the tokens become copies of the permanent the holder is attached to. Always optional.
        bool copyOfAttached = false;
        /// t8-438c `ValidChoices$ Creature.Other` (Esix): copyOfAttached, but the player picks the permanent to copy
        /// from those @ref copyPick matches (the holder itself is "Other").
        bool copyPicked = false;
        /// `PlayerTurn$ True` (Esix): only during the turn of the holder's controller.
        bool playerTurn = false;
        ValidSelector copyPick;
        /// `CheckSVar$ X | SVarCompare$ EQ0` with X "tokens you created this turn": only the first creation each turn.
        bool oncePerTurn = false;
        /// `IsPresent$ Card.Self+AttachedTo Creature`: only while the holder is attached to a creature.
        bool holderAttached = false;

        /// The new count of one matching token kind: Multiply scales it, HalfDown/HalfUp halve it.
        [[nodiscard]] int apply(int count) const
        {
            switch (mode) {
                case Multiply:
                    return count * factor;
                case HalfDown:
                    return count / 2;
                case HalfUp:
                    return (count + 1) / 2;
            }
            return count;
        }
    };

    /**
     * BEGIN-TURN-SKIP: a `Event$ BeginTurn | ActiveZones$ Battlefield | [ValidPlayer$ <You|Opponent>] | ExtraTurn$
     * True | Skip$ True` line ("if a player would begin an extra turn, that player skips that turn instead").
     * The server drops that extra turn from the queue when it would begin. Any other key (IsPresent$, Optional$,
     * ReplaceWith$, a body) is not read.
     */
    struct ExtraTurnSkip
    {
        /// Whose extra turn the line skips, judged against the permanent's controller. Every player when none is named.
        enum class Who
        {
            EveryPlayer,
            Holder,   ///< `ValidPlayer$ You`: only the controller's extra turn
            Opponent, ///< `ValidPlayer$ Opponent`: only an opponent's extra turn
        };
        bool present = false;
        Who who = Who::EveryPlayer;

        /// Whether the permanent carrying this line, controlled by @p holderPlayerId, skips @p turnPlayerId's extra
        /// turn.
        [[nodiscard]] bool appliesTo(int turnPlayerId, int holderPlayerId) const
        {
            if (!present) {
                return false;
            }
            switch (who) {
                case Who::EveryPlayer:
                    return true;
                case Who::Holder:
                    return holderPlayerId == turnPlayerId;
                case Who::Opponent:
                    return holderPlayerId != turnPlayerId;
            }
            return false;
        }

        static ExtraTurnSkip parse(const ScriptAbility &line);
    };

    /**
     * FX-PREVENT: a "prevent all damage" line (`Event$ DamageDone | Prevent$ True`), applied only when an Effect holds
     * it (the server's effect replacement list). The kind stays Unsupported for a permanent's own line.
     */
    struct Prevention
    {
        bool present = false; ///< `Event$ DamageDone | Prevent$ True` with no ReplaceWith, or the token form
        /// PREVENT-TOKEN: `PreventionEffect$ True | ReplaceWith$ <DB$ Token>` whose amount is the damage: the combat
        /// damage is prevented and that many tokens of this script are made. Empty for a plain prevention.
        QString tokenScript;
        /// CHOOSESOURCE-PREVENT: `ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard`: the source a ChooseSource link
        /// of the same resolve chose (@ref source then holds only the extra colour / type words, if any).
        bool chosenSource = false;
        /// With @ref chosenSource: the prevented damage is dealt by the Effect's card to the controller of the chosen
        /// source (Deflecting Palm).
        bool reflectsToSourceController = false;
        /// With @ref chosenSource, above 0: "prevent the next N damage" to the one target the Effect remembered
        /// (`ReplaceWith$ <DB$ ReplaceDamage | Amount$ N>`); the shield is used up as it prevents.
        int shieldAmount = 0;
        /// With @ref chosenSource: @ref source holds colour / type words the chosen source must fit (judged by the
        /// server when the shield is made).
        bool narrowsSource = false;
        /// `PreventionEffect$ True | ReplaceWith$ <exile the Effect>`: prevents one damage event, then the Effect ends.
        bool nextOnly = false;
        /// RX1: the Effect's line ended with the self-exile tail (`effectReplacementLine` dropped it): the Effect is
        /// used up once the line prevented a damage event. For a chosen-source shield it only means @ref nextOnly.
        bool retiresEffect = false;
        /// RX2: the Effect's controller also gains life equal to the damage prevented. With @ref retiresEffect the
        /// life is gained once and the Effect ends; without it (t8-487) the shield lasts and each prevented amount
        /// gains life.
        bool gainsLife = false;
        /// RX3: with @ref retiresEffect: the damage is not prevented but dealt to this player instead: `You` (the
        /// Effect's controller) or `ReplacedSourceController` (the controller of the damage's source). Empty for a
        /// plain prevention. A line with it never counts as a prevention.
        QString redirectTo;
        bool combatOnly = false;      ///< `IsCombat$ True`
        bool nonCombatOnly = false;   ///< `IsCombat$ False`
        bool anySource = true;        ///< no ValidSource$
        ValidSelector source;         ///< ValidSource$ (a card)
        bool blockedByHolder = false; ///< `blockedBySource`: only a source the line's holder is blocking
        bool blockingHolder = false;  ///< `blockingSource`: only a source that is blocking the holder
        /// `ValidCause$ Spell.IsTargeting Self | CauseIsSource$ True`: only a source that is a spell on the stack
        /// targeting the line's holder (Bronze Horse). A permanent's own line only.
        bool spellTargetsHolder = false;
        /// `RelativeToSource$ Creature.SharesColorWith`: only a victim card that shares a colour with the source.
        bool sharesColorWithSource = false;
        bool hellbent = false;   ///< `Hellbent$ True`: only while the holder's controller has no cards in hand
        bool playerTurn = false; ///< `PlayerTurn$ True`: only during the turn of the line's holder (its controller)
        /// `IsPresent$` / `CheckSVar$` gate of a permanent's own `Prevent$ True` line ("as long as you control another
        /// creature, prevent all damage ..."), measured from the holder's side of the table. An Effect's line keeps it
        /// unsupported.
        StaticCondition condition;
        QString amountOp;            ///< `DamageAmount$ LE3`: LE, LT, GE, GT or EQ; empty when the amount is not read
        int amountN = 0;             ///< the number of `DamageAmount$`
        bool anyTarget = true;       ///< no ValidTarget$
        bool targetYou = false;      ///< `You`: the effect's controller
        bool targetPlayer = false;   ///< `Player`: any player
        bool targetOpponent = false; ///< `Opponent`
        bool targetEnchantedPlayer = false; ///< `Player.EnchantedBy`: the player the holder enchants
        bool targetChosenPlayer = false;    ///< `Player.Chosen`: the player the holder chose
        bool targetChosenCtrl = false;      ///< `Permanent.ChosenCtrl`: a permanent the holder's chosen player controls
        bool hasTargetCard = false;
        ValidSelector targetCard; ///< the card alternatives of ValidTarget$
        QStringList reasons;      ///< why the server can't apply it as an Effect's line; empty when supported
        /// A permanent's own line (`ActiveZones$ Battlefield` or none): `Self`, `EnchantedBy` and `YouCtrl` read
        /// against the permanent carrying it. Conditional lines (PlayerTurn$, IsPresent$, CheckSVar$, ValidCause$) are
        /// not.
        QStringList permanentReasons;
        [[nodiscard]] bool supported() const
        {
            return present && reasons.isEmpty();
        }
        [[nodiscard]] bool permanentSupported() const
        {
            return present && permanentReasons.isEmpty();
        }
    };

    /**
     * DAMAGE-AMOUNT: the amount change of a `DamageAmountLine`. The filters (source, target, combat) are the
     * Prevention ones read for a permanent's own line (`filter.permanentSupported()`).
     */
    struct DamageAmount
    {
        enum Mode
        {
            Double,
            PreventN,
            Plus,
            RaiseToPower,   ///< less than the holder's power (`DamageAmount$ LTX`) becomes that power
            ToCounters,     ///< `ValidTarget$ Card.Self`: the holder takes no damage, it gets that many `counterType`
                            ///< counters
            Triple,         ///< `ReplaceCount$DamageAmount/Thrice`
            Minus,          ///< `ReplaceCount$DamageAmount/Minus.N` as a new amount (not prevention); never below 0
            HalfUp,         ///< `ReplaceDamage` prevention of half, rounded up (the damage left is rounded down)
            PreventAllButN, ///< `ReplaceDamage` prevention of `Minus.N` of it: all but `amount` is prevented
            HalfDown,       ///< `ReplaceCount$DamageAmount/HalfDown`: prevention of half, rounded down (the damage
                            ///< left is rounded up)
            SetTo,          ///< `VarValue$ <n>`: the damage becomes n
        };
        Mode mode = Double;
        bool present = false; ///< set when the line's body is an understood damage amount
        int amount = 0;       ///< PreventN: how much of the damage is prevented; Plus: how much is added;
                              ///< Minus: how much is taken off; PreventAllButN: how much still gets through
        QString counterType;  ///< ToCounters: `+1/+1` or `-1/-1`
        /// ToCounters: a fixed `CounterNum$ <n>` (Ironscale Hydra's one counter); 0 means "that many", the damage.
        int counterAmount = 0;
        /// ToCounters: the body says `Defined$ Self`, so the counters go on the holder, not the damaged card.
        bool countersOnHolder = false;
        /// PreventN or Plus: a count (`Amount$ X` with `SVar:X:Count$...`) the server evaluates from the holder's
        /// side each time instead of `amount`; empty for a literal. A count that can't be worked out applies nothing.
        QString amountVar;
        Prevention filter; ///< `filter.condition` holds an `IsPresent$` / `CheckSVar$` gate, measured by the server
    };

    /// C3a: a `DamageRedirectLine`: the damage that matches `filter` is dealt to the holder instead. The filters
    /// (source, target, combat) are the Prevention ones read for a permanent's own line
    /// (`filter.permanentSupported()`).
    struct DamageRedirect
    {
        Prevention filter;
    };

    /// C3b: a `DamageBodyLine`. The body takes the damage that matches `filter` (a player victim) and replaces it.
    struct DamageBody
    {
        enum Api
        {
            Mill,
            GainLife,
            PutCounter, ///< `DB$ PutCounter | Defined$ Self`: counters on the holder (Force Bubble, Nine Lives style)
            /// S2b: `DB$ ReplaceEffect | VarName$ Affected | VarValue$ <where> | VarType$ Card|Player` or
            /// `DB$ ReplaceSplitDamage | DamageTarget$ <where>`: the damage is dealt to `redirectTo` instead.
            Redirect,
            /// t5b: an ordinary handler chain (PutCounter/GainLife/Draw/Token/Dig/Mill links, followed through
            /// `SubAbility$`) run by planReplacementBody. Its `ReplaceCount$DamageAmount` amounts are bound to the
            /// damage it replaces, and `Defined$ ReplacedTarget` / `ReplacedSourceController` name the damaged
            /// player / the controller of the damage's source.
            Chain
        };
        enum Who
        {
            Victim,    ///< `Defined$ ReplacedTarget`
            You,       ///< `Defined$ You` (or omitted): the holder's controller
            Opponents, ///< `Defined$ Opponent`: each opponent of the holder's controller
        };
        /// S2b: where a `Redirect` body sends the damage.
        enum RedirectTo
        {
            Holder,           ///< `VarValue$ Self` / `EffectSource`: this permanent
            Controller,       ///< `VarValue$ You`: the holder's controller
            SourceController, ///< `VarValue$ ReplacedSourceController`: the damage source's controller
            Remembered,       ///< `VarValue$ Remembered`: the card or player the holder remembers
            AttachedTo,       ///< `VarValue$ Enchanted` / `Equipped`: the permanent the holder is attached to
            VictimController  ///< `VarValue$ ReplacedTargetController`: the controller of the damaged card
        };
        Api api = Mill;
        Who who = Victim;
        RedirectTo redirectTo = Holder;
        /// S2b: `ReplaceSplitDamage` sends at most this much (`Amount$`, default 1) and the rest is dealt normally;
        /// 0 sends all of it.
        int split = 0;
        int multiplier = 1;  ///< `ReplaceCount$DamageAmount` (1) or `/Twice` (2)
        QString counterType; ///< PutCounter: Forge's name (`DEPLETION`, `P1P1`)
        int fixedCount = 0;  ///< PutCounter: a literal `CounterNum$ N` (then `multiplier` is unused); 0 = the amount
        bool prevention = false;    ///< `PreventionEffect$ True`: the damage is prevented (else "instead")
        bool alwaysReplace = false; ///< `AlwaysReplace$ True`: the body runs even when nothing could be prevented
        /// `ReplacementResult$ Updated`: the event still happens after the body (the damage is dealt; Wolverine
        /// heals the damage already on him but takes the new damage).
        bool updated = false;
        Prevention filter;
    };

    /// F2-7: a `DamageCounterRemovalLine`: damage that would be dealt to the holder is prevented and it loses +1/+1
    /// counters, `count` of them or (`thatMany`) as many as the damage. Damage that can't be prevented is dealt and the
    /// counters go all the same (`AlwaysReplace$ True`). The line names no source and no other filter.
    struct DamageCounterRemoval
    {
        QString counterType; ///< `+1/+1`
        int count = 1;
        bool thatMany = false;
        bool needsCounter = false; ///< `ValidTarget$ Card.Self+counters_GE1_P1P1`: only while it has such a counter
        /// The links after the RemoveCounter (`SubAbility$`), run once its counters are off with the removed count
        /// remembered as a number.
        ScriptAbility tail;
    };

    /// LIFE-GAIN-REPLACE: a `LifeGainAmountLine` makes the life gained `gained * multiplier + add`
    /// (`Twice`: multiplier 2; `Plus.N`: add N). `ValidPlayer$ You` names the holder's own gain, `Opponent` an
    /// opponent's, and no player filter every gain. A `Prevent$ True` line (Sulfuric Vortex) makes the gain 0
    /// instead, and a `CheckSVar$`/`SVarCompare$` gate (Phial of Galadriel, on your life total) is measured by the
    /// server before the line applies.
    struct LifeGainAmount
    {
        int add = 0;
        int multiplier = 1;
        bool you = false;      ///< `ValidPlayer$ You`
        bool opponent = false; ///< `ValidPlayer$ Opponent`
        bool prevent = false;  ///< `Prevent$ True`: the gain becomes 0
        /// `ReplaceWith$ <SVar: DB$ LoseLife | LifeAmount$ ReplaceCount$LifeGained>` (Plague Drone, Tainted
        /// Remedy): the player loses that much life instead of gaining it.
        bool loseInstead = false;
        /// `ReplaceWith$ <SVar: DB$ Draw | Defined$ You | NumCards$ ReplaceCount$LifeGained>` (Nefarious Lich): the
        /// holder gains no life and draws that many cards instead.
        bool drawInstead = false;
        /// `ValidSource$ SpellAbility` (Rain of Gore, with loseInstead): only a gain that a spell or ability causes
        /// its controller to gain is replaced.
        bool spellAbilityCause = false;
        /// A gate the server measures (`CheckSVar$`/`SVarCompare$`); unconditional when not conditional.
        StaticCondition condition;
    };

    /// MILL-REPLACE: a `MillAmountLine` mills `count * multiplier + add` cards instead (`Twice`: multiplier 2;
    /// `Plus.N`: add N). `ValidPlayer$ You` names the holder's own mill, `Opponent`/`Player.Opponent` an opponent's,
    /// and no player filter every mill. Several lines apply as the milling player orders them; the server uses the
    /// order that mills the fewest cards.
    struct MillAmount
    {
        int add = 0;
        int multiplier = 1;
        bool you = false;      ///< `ValidPlayer$ You`
        bool opponent = false; ///< `ValidPlayer$ Opponent` or `Player.Opponent`
    };

    /// F2-8: a `DrawAmountLine` replaces a single draw of its controller with `numCards` draws (and `loseLife` life
    /// lost, for Blood Scrivener), gated by `notFirstInDrawStep` (Teferi's Ageless Insight, Bard, Archive) and
    /// `hellbent` (Blood Scrivener, Phial of Galadriel).
    struct DrawAmount
    {
        int numCards = 2;
        int loseLife = 0;
        bool notFirstInDrawStep = false; ///< `NotFirstCardInDrawStep$ True`
        bool hellbent = false;           ///< `Hellbent$ True`
        /// `FirstExtraCardDrawnThisTurn$ True`: only the first draw of the turn beyond the one its drawer's own draw
        /// step makes (Reed Richards, Smartest Man) is replaced.
        bool firstExtra = false;
        /// t5b: `Prevent$ True`: the draw is skipped instead of drawn (numCards is then 0).
        bool prevent = false;
        /// t8-339: `Prevent$ True | Optional$ True`: the controller is asked whether to skip this draw.
        bool optional = false;
    };

    /// C1-2: a `ReplaceWith$ <DB$ ...>` body on a Draw/DrawCards line that no other parser took. `kind` stays
    /// `Unsupported` (everything that blocks on it keeps blocking); the planner reads this side field. Filled only when
    /// every parameter on the line is one the draw gate reads.
    struct RunChain
    {
        QString svar;          ///< the `ReplaceWith$` name
        ScriptAbility body;    ///< first link; `SubAbility$` is followed by the planner
        bool optional = false; ///< `Optional$ True`
        /// C1-7: `OptionalDecider$` verbatim; empty is the replacing permanent's controller. Only `You` is automated.
        QString optionalDecider;
        /// C1-9: `NotFirstCardInDrawStep$ True`: the first card its drawer draws in their own draw step is not
        /// replaced.
        bool notFirstInDrawStep = false;
        /// C1-9: `CheckSVar$ X | SVarCompare$ LE<n>` with `X` = `Count$ValidHand Card.YouOwn`: the line applies only
        /// while its controller has at most this many cards in hand (-1: no such check).
        int handMax = -1;
        /// C1-9: `Number$` verbatim (`GE2` is the only value a draw body reads).
        QString number;
        /// T6: any other `IsPresent$` / `CheckSVar$` gate of the line (Archmage Ascension's "as long as CARDNAME has
        /// six or more quest counters"). The draw gate measures it against the holder's board before the line applies;
        /// an unmeasurable gate keeps the line manual.
        StaticCondition condition;
        /// D3: the body ended with the self-exile tail (`ChangeZone | Defined$ Self | Origin$ Command | Destination$
        /// Exile`), which @ref body no longer follows: the Effect that holds the line is used up when the body runs.
        bool retiresEffect = false;
    };

    /// C2a: an `Event$ Moved | Destination$ Battlefield | ReplaceWith$ <DB$ ChangeZone | Defined$ ReplacedCard |
    /// Destination$ Exile|Library>` line on a permanent (Containment Priest, "if a creature would enter and it wasn't
    /// cast, exile it instead"). `kind` stays `Unsupported`: the server does not apply the exile yet. It reads
    /// `validCard` only to tell a card the line certainly does not touch (the move then goes on) from one it might
    /// (still refused).
    struct EnterRedirect
    {
        bool present = false;
        ValidSelector validCard;
        QString newDestination; ///< `Exile` or `Library`
        bool shuffle = false;   ///< `Shuffle$ True` (Library)
    };

    /**
     * T5B: an `Event$ Moved | Destination$ Battlefield | ReplaceWith$ <SVar>` line whose body asks something as the
     * permanent enters. The kind is EnterPromptLine. The body is one of:
     * - `Devour`: `DB$ Sacrifice | Defined$ You | SacValid$ <selector> | Optional$ True | RememberSacrificed$ True |
     *   SubAbility$ <DB$ PutCounter | Defined$ Self | ETB$ True | CounterType$ P1P1 | CounterNum$ <Remembered>>`
     *   (Devouring Hellion, Shimatsu the Bloodcloaked): the controller may sacrifice any number of matching
     *   permanents and the card enters with @ref perSacrifice counters for each.
     * - `Copy`: `DB$ Clone | Choices$ <selector>` with the enter-copy exceptions (Protean Raider): the card becomes a
     *   copy of a chosen permanent. @ref optional and @ref checkSvar are read.
     * - `Choice`: `DB$ GenericChoice | Choices$ <SVar,...>` where each SVar is a `DB$ Clone | Defined$ Self` with
     *   P/T, keyword or type changes (Primal Clay, Aquamorph Entity, Primal Plasma, Corrupted Shapeshifter): the
     *   controller picks one form.
     * - `ChoosePlayer`: `DB$ ChoosePlayer | Choices$ Player.Opponent | SubAbility$ <DB$ ChangeZone | Destination$
     *   Battlefield | Defined$ ReplacedCard | GainControl$ ChosenPlayer>` (Captive Audience, Xantcha): the permanent
     *   enters under an opponent's control.
     * - `PayBefore`: `DB$ Sacrifice | SacValid$ <selector> | Defined$ You | RememberSacrificed$ True | [Amount$ N] |
     *   SubAbility$ <DB$ ChangeZone | Origin$ All | Destination$ Graveyard | Defined$ ReplacedCard |
     *   ConditionCheckSVar$ X | ConditionSVarCompare$ LT<N> | SubAbility$ <DB$ ChangeZone | Origin$ All |
     *   Destination$ Battlefield | Defined$ ReplacedCard | ConditionSVarCompare$ GE<N>>>` with `X:Remembered$Amount`
     *   (Lotus Vale, Kjeldoran Outpost, Scorched Ruins): the card stays only if the controller sacrificed the
     *   permanents; otherwise it goes to its owner's graveyard. @ref paySelector and @ref payAmount are read.
     *   The same shape with `DB$ Discard | DiscardValid$ <selector> | Mode$ TgtChoose | RememberDiscarded$ True |
     *   Optional$ True` asks for a card discarded from hand instead (Mox Diamond); @ref payDiscard is then set.
     * The reasons are empty when the server can ask and apply it; otherwise they say what it can't read.
     */
    struct EnterPrompt
    {
        enum class Kind
        {
            None,
            Devour,
            Reveal, ///< Amplify: reveal matching cards from hand, a counter each (no zone change)
            Copy,
            Choice,
            ChoosePlayer,
            PayBefore,
            PayLife, ///< "as this enters, pay any amount of life" (@ref svar; @ref payLifeMax is its XMax$)
        };
        Kind kind = Kind::None;
        QString svar; ///< the ReplaceWith$ name
        /// Choice: an uncalled coin flip picks the form instead of a player; @ref choices is {heads, tails}.
        QString sacrificeAll; ///< as it enters, its controller sacrifices all of these (Sheltered Valley)
        bool coinFlip = false;
        QStringList reasons; ///< why the recognized shape can't be automated; empty when it can
        /// Devour: what may be sacrificed and the counters each sacrificed permanent gives.
        QString sacrificeSelector;
        int perSacrifice = 0;
        /// PayBefore: the permanents the controller sacrifices to keep the card, and how many.
        QString paySelector;
        int payAmount = 1;
        /// PayBefore: the payment is a discard from hand (`DB$ Discard | DiscardValid$ <selector>`, Mox Diamond), not a
        /// sacrifice; @ref paySelector then names the cards that may be discarded.
        bool payDiscard = false;
        /// PayLife: the SVar capping the life paid (XMax$); empty when only the life total caps it.
        QString payLifeMax;
        /// Copy: "you may" (Optional$ True) and the CountExpr gate (CheckSVar$) the line names.
        bool optional = false;
        QString checkSvar;
        /// Choice: the SVars the chooser picks from.
        QStringList choices;
        /// Choice: `Defined$ Opponent` (Tribute): an opponent of the controller answers, not the controller.
        bool opponentChooses = false;
        /// Choice of a type (`DB$ ChooseType`, Banner of Kinship): the `SubAbility$ PutCounter | ETB$ True` that
        /// follows it puts @ref chooseCounterAmount (a `Count$Valid ...` SVar text) counters of @ref chooseCounterType
        /// on the card once the type is chosen. Both are empty when nothing follows.
        QString chooseCounterType;
        QString chooseCounterAmount;
        /// Choice of a player (`DB$ ChoosePlayer`, Canker Abomination): the controller picks one and the card keeps it;
        /// the same counter fields name what is put on it, read with that player as `ChosenCtrl`.
        bool choosePlayer = false;
        /// Choice of a type followed by `DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ PayLife<N> | UnlessPayer$
        /// You` (Multiversal Passage): the controller may pay this much life once the type is chosen, else the card
        /// enters tapped. Zero when there is no such follow-up. Read as an UnlessPayLife enters-tapped condition.
        int tapUnlessPayLife = 0;
    };

    /// `EffectEnterCopy`: the entering cards an Effect's enter-as-a-copy line covers (t8-958).
    struct EffectEnterCopy
    {
        bool present = false;
        ValidSelector validCard; ///< `ValidCard$` (Creature,Planeswalker)
        bool retiresEffect = false;
    };

    /// `EnterLoseLife`: the card's own enter line makes its controller lose life as it enters.
    struct EnterLoseLife
    {
        bool present = false;
        bool allLife = false; ///< `LifeAmount$` is the controller's whole life total (`Count$YourLifeTotal`)
        int amount = 0;       ///< a fixed amount, when not allLife
    };

    /// `EnterDayTime`: a `DayTime$ Neither` enter line makes it day (or night) as the card enters.
    struct EnterDayTime
    {
        enum Value
        {
            Day,
            Night,
        };
        bool present = false;
        Value value = Day; ///< the `DB$ DayTime | Value$` of the body
    };

    /// LOSEMANA-CONVERT: a `LoseMana` line whose body turns the mana that would be lost into one type instead
    /// (`DB$ ReplaceMana | ReplaceType$ <colour>`). Applied by emptyManaPools: the mana moves to that pool counter.
    struct LoseManaConvert
    {
        bool present = false;
        int type = -1;          ///< ManaPool index (0..5 = WUBRGC) the mana becomes; -1 when not read
        bool anyPlayer = false; ///< no ValidPlayer$ (or Player): every player's pool, else only the holder's controller
    };

    /// S5c: a `GameLossShieldLine`/`GameWinShieldLine`: who does not lose (or win) the game while the holder is
    /// active.
    struct GameEndShield
    {
        bool present = false;
        enum class Who
        {
            You,      ///< `ValidPlayer$ You`: the holder's controller
            Opponent, ///< `ValidPlayer$ Opponent`: everyone but the holder's controller
            Player,   ///< `ValidPlayer$ Player`: every player
        };
        Who who = Who::You;
        /// `ValidLoseReason$` (or, for a win shield, `ValidWinReason$`) verbatim (`LifeReachedZero`, `Milled`, ...);
        /// empty = every way of losing or winning. A caller that knows the reason only applies the shield when it
        /// matches.
        QString reason;
        /// A gate the server measures before the shield applies (`IsPresent$ Planeswalker.Gideon+YouCtrl` on
        /// Gideon of the Trials); unconditional when not conditional.
        StaticCondition condition;
        /// Whether a player @p playerId loses (or wins) the game from @p reason while the holder is controlled by
        /// @p holderPlayerId. @p reason empty means the caller can't tell: only a shield for every reason applies.
        [[nodiscard]] bool shields(int playerId, int holderPlayerId, const QString &why) const
        {
            if (!present || (!reason.isEmpty() && (why.isEmpty() || reason != why))) {
                return false;
            }
            switch (who) {
                case Who::You:
                    return playerId == holderPlayerId;
                case Who::Opponent:
                    return playerId != holderPlayerId;
                case Who::Player:
                    return true;
            }
            return false;
        }
    };

    /// S5c: a `LifeReducedLine`: a life loss is limited so the total does not drop below @ref floor.
    struct LifeReduced
    {
        bool present = false;
        /// The life total the loss is limited to (1 for Worship and Ali from Cairo, 7 for Elderscale Wurm): the body
        /// is `ReplaceCount$Amount/LimitMax.Difference` with `Difference:Count$YourLifeTotal/Minus.<floor>`.
        int floor = 1;
        /// `ValidPlayer$ You.lifeGE<n>`: the line applies only while the player has at least this much life (0 when
        /// no such suffix is named).
        int minLife = 0;
        /// `IsDamage$ True`: only damage causes the loss (every ReduceLoss line names it).
        bool damageOnly = true;
        /// A gate the server measures before the line applies (`IsPresent$ Creature.YouCtrl` on Worship and Serra
        /// the Benevolent); unconditional when not conditional.
        StaticCondition condition;
        /// `ValidPlayer$ Opponent` (Bloodletter of Aclazotz): an opponent's loss, not the holder's.
        bool opponent = false;
        /// `PlayerTurn$ True`: only during the holder's turn.
        bool yourTurn = false;
        /// `ReplaceCount$Amount/Twice`: the loss is doubled instead of limited.
        bool doubles = false;
        /// `Monarch$ True | Layer$ CantHappen` (Archon of Coronation): damage doesn't cause the holder to lose life.
        bool monarchOnly = false;
        /// The loss is prevented entirely (`preventAll`, while @ref monarchOnly holds).
        bool preventAll = false;
    };

    /// C1-9: a body that is itself `DB$ Draw | Defined$ <You / ReplacedPlayer / both> | NumCards$ <N or
    /// ReplaceCount$Number/Plus.N>`. The draw gate turns it into draws by other players instead of running a handler.
    struct DrawBody
    {
        /// Who draws, in the order the body names them: true = the player whose draw was replaced, false = You.
        QList<bool> order;
        int numCards = 1;          ///< fixed count, or the added count when @c plusReplaced
        bool plusReplaced = false; ///< `ReplaceCount$Number/Plus.N`: the replaced count plus N
    };
    /// Reads @p link as a DrawBody; nullopt for any other shape (extra parameters, a sub-ability, a target).
    static std::optional<DrawBody> parseDrawBody(const CardFace &face, const ScriptAbility &link);

    /// C2b (Archelos shape): `IsPresent$ Card.Self+tapped|untapped` on an `EntersTappedLine` / `EntersUntappedLine`:
    /// the line applies only while the permanent carrying it is in that state.
    enum class HolderState
    {
        Any,
        Tapped,
        Untapped
    };

    /// `RememberedEntersWithCounters`: the counters an entering card gets from an Effect's or a permanent's
    /// `Event$ Moved | Destination$ Battlefield | ReplaceWith$ <DB$ PutCounter | Defined$ ReplacedCard | ETB$ True>`
    /// line. The subject is `ValidCard$`: `<selector>.IsRemembered` (the Effect remembered it; Heroic Return's
    /// `Hero.IsRemembered`), `Card.EffectSource` (it is the Effect's own source card), or any other selector the
    /// server can judge (Arlinn's `Creature.YouCtrl`).
    struct RememberedCounters
    {
        ValidSelector validCard;      ///< the entering card must match (empty when the subject is only `.IsRemembered`)
        bool needsRemembered = true;  ///< the subject was `<selector>.IsRemembered`: the card is in the Effect's set
        bool effectSource = false;    ///< the subject was `Card.EffectSource`: the card is the Effect's source card
        bool battlefieldHeld = false; ///< `ActiveZones$ Battlefield`: a permanent's line about other entering cards
        bool selfProps = false; ///< the subject was `Card.Self+props`: `validCard` is judged against the entering card
        QStringList counterTypes;
        int counterNum = 0;  ///< literal `CounterNum$`
        QString counterExpr; ///< `CounterNum$` as a `CountExpr` when not a literal (`Count$ChosenNumber`, ...)
        /// `CounterNum$ X` with `X:CastSA>Returned$CardManaCost` (Scarlet Spider): the mana value of the creature the
        /// cast returned to hand as its cost, as it was (CR 608.2h). The server reads it off the entering card.
        bool counterReturnedMv = false;
        bool afterSelfExile = false; ///< the body's `SubAbility$` is the self-exile tail
        /// The chain then taps the card (`DB$ Tap | ETB$ True | Defined$ ReplacedCard`), when `tapCheckSvar` holds
        /// (`ConditionCheckSVar$`/`ConditionSVarCompare$`; empty means unconditionally).
        bool tapAfter = false;
        QString tapCheckSvar;
        ConditionCompare tapCompare;
        /// The chain then animates the card permanently (`DB$ Animate | Defined$ Self | Duration$ Permanent`):
        /// keywords it gains and `staticAbilities$` SVars of its own face it keeps.
        QStringList animateKeywords;
        QStringList animateStatics;
        /// The rest of the chain, after the links the enter batch applies itself (the tap, the Animate, the self-exile
        /// tail): the SVar of its first link, empty when there is none. The card's own line only. The links are checked
        /// like a Moved body's follow-ups (replacementBodySvars names), and only APIs whose planned effects run once
        /// the card is on the battlefield are offered: today a reflexive trigger (`DB$ ImmediateTrigger | Execute$
        /// <SVar>`, Pharika's Spawn), which the server puts on the stack after the card enters (CR 603.12).
        QString followUpSvar;
        /// Why the body's follow-up chain was not read (`enterFollowUp.<link>...`, or the `followUp.<api>...` reason
        /// the replacement-body chain check gives): empty when it was read or there is none. Set only by the
        /// follow-up gate, so a line refused earlier (its counters, its subject) leaves it empty. A line refused for
        /// it is labelled `<Event>.<followUpReason>`, the reason checkSupport vetoes the card with.
        QString followUpReason;
    };

    /**
     * MANA-PRODUCE-GATE / MANA-PRODUCE-REPLACE: the filters and `ReplaceWith$` body of an `Event$ ProduceMana` line
     * ("if a land is tapped for mana, it produces B instead", Contamination, Mana Reflection, Ritual of Subdual
     * style). A line whose filters and body the server reads is applied to the mana a mana ability makes
     * (@ref ManaProduceLine); one it can't read stays Unsupported and the tap is refused when it could apply.
     * Anything not read sets @c unreadable, which counts as "could apply".
     */
    struct ManaProduce
    {
        enum Activator
        {
            AnyActivator, ///< no ValidActivator$
            You,          ///< the line's controller activates it
            Opponent,     ///< an opponent of the line's controller activates it
            Other,        ///< a ValidActivator$ the server does not read
        };
        bool present = false;
        bool hasValidCard = false;
        ValidSelector validCard; ///< ValidCard$: the permanent producing the mana
        Activator activator = AnyActivator;
        bool hasAmount = false;
        ConditionCompare amount; ///< ManaAmount$ (GE2): how much mana the ability makes
        bool spellOnly = false;  ///< ValidSA$ names only spells: mana abilities are not meant
        /// ValidSA$ `SpellAbility.YouCtrl`: only the line controller's spells and abilities, so a mana ability
        /// tapped by another player is not meant.
        bool controllerOnly = false;
        bool saUnreadable = false; ///< a ValidSA$ form the server does not read
        bool unreadable = false;   ///< a parameter or value the server does not read
        QStringList activeZones;   ///< ActiveZones$; empty = the line works where its card is on the battlefield
        /// MANA-PRODUCE-REPLACE: the `ReplaceWith$` body, read so the tap path can apply it instead of refusing.
        bool bodyRead = false;    ///< the body is a `ReplaceMana` the server read
        int type = -1;            ///< ReplaceType$/ReplaceMana$: WUBRGC index every produced mana becomes, -1 none
        int color = -1;           ///< ReplaceColor$: WUBRGC index every coloured mana becomes, -1 none
        int only = -1;            ///< ReplaceOnly$: only produced mana of this type is replaced, -1 every type
        int amountMultiplier = 1; ///< ReplaceAmount$: the produced amount is multiplied by this
        bool needsChoice = false; ///< ReplaceColor$ Chosen: a colour the server does not pick
        /// ReplaceType$/ReplaceMana$ Any ("mana of a color of your choice", Mirri, Pulse of Llanowar, Harvest Mage):
        /// the tap asks the activator for the colour and every produced mana becomes it.
        bool chooseAny = false;
        /// `ReplaceMana$` (Damping Sphere: "{C} instead of any other type and amount"; Harvest Mage's `Any`: "one mana
        /// of a color of your choice"): the mana the tap makes becomes a single one. `ReplaceType$` keeps the amount.
        bool singleMana = false;
        /// The line is one an `AB$ Effect | ReplacementEffects$` names (Harvest Mage): the server reads it from the
        /// active Effect in the Command zone, unlike a Vanguard card's own `ActiveZones$ Command` line (Mirri).
        bool effectHeld = false;
        /// True when the server can apply this line to a tap: a body it read that changes something and needs no
        /// colour choice, and no filter it could not read.
        [[nodiscard]] bool replacesMana() const
        {
            // A line active only somewhere else (a graveyard) never sees the mana a mana ability makes.
            const bool activeWhereManaIsMade =
                activeZones.isEmpty() || activeZones.contains(QStringLiteral("Battlefield")) ||
                // The server reads Effects in the Command zone, not Vanguard cards
                // (Mirri), so a colour choice there is applied only to an Effect's line.
                (activeZones.contains(QStringLiteral("Command")) && (!chooseAny || effectHeld));
            return present && bodyRead && !unreadable && !needsChoice && activeWhereManaIsMade &&
                   (type >= 0 || color >= 0 || amountMultiplier > 1 || chooseAny);
        }
    };

    /// `Event$ Untap` on a permanent: which permanents (read against the card carrying the line) don't untap.
    struct UntapBlock
    {
        ValidSelector validCard;
        /// The line's gate (`CheckSVar$`/`SVarCompare$`, `IsPresent$`/`PresentCompare$`/`PresentZone$`,
        /// `Condition$`...): the permanent doesn't untap only while it holds. The untap walks judge it from the
        /// holder's side, as the shared StaticCondition reader does everywhere else.
        StaticCondition condition;
        /// The plain `IsPresent$` count as written, kept for the untap-effect walk (tap_untap_handler.cpp), which
        /// reads it without a StaticCondition. hasPresent is false when the line has no IsPresent$.
        bool hasPresent = false;
        ValidSelector present;
        QString presentOp = QStringLiteral("GE"); ///< `PresentCompare$`: LE, LT, GE, GT or EQ
        int presentN = 1;
        /// True when the line names `ValidStepTurnToController$ You` (only the untap step is held). False for a bare
        /// `Layer$ CantHappen` line: the permanent also can't become untapped from an untap effect.
        bool stepOnly = true;
        /// C4: the subject reads the Effect's remembered cards (`<selector>.IsRemembered`); only an Effect holds such a
        /// line (parseEffectUntapBlock), a permanent's own line never sets it.
        bool rememberedCards = false;
        /// R1: an Effect's line whose subject names no remembered card holds every permanent its selector matches in
        /// the Effect controller's own untap step (rememberedCards is false, activator true). C4:
        /// `ValidStepTurnToController$ Player.Activator`: the step held is the one of the Effect's controller
        /// ("doesn't untap during your next untap step"), not of the card's controller.
        bool activator = false;
        /// S5c: `ValidStepTurnToController$ Player.IsRemembered`: the step held is the one of the player the Effect
        /// remembers (Blinding Beam: "creatures don't untap during target player's next untap step").
        bool rememberedPlayer = false;
    };

    /// UntapCounterRemoval: what the step takes off a permanent that would have untapped.
    struct UntapCounterBlock
    {
        ValidSelector validCard;
        StaticCondition condition;
        QString counterType;         ///< the counter kind, as the script spells it
        int amount = 0;              ///< counters removed; 0 means all of that kind
        bool untapIfRemoved = false; ///< it untaps when at least one counter came off
    };

    /// C4: reads an `Event$ Untap` line held by an Effect: `ValidCard$ <selector>.IsRemembered |
    /// ValidStepTurnToController$ You|Player.Activator | Layer$ CantHappen`. False for any other shape (a permanent's
    /// own line goes through parse()).
    static bool parseEffectUntapBlock(const ScriptAbility &line, UntapBlock &out);

    /// `Event$ TurnFaceUp | Layer$ CantHappen` on a permanent: which permanents can't be turned face up.
    struct TurnFaceUpBlock
    {
        ValidSelector validCard;
        /// The line's gate (`PlayerTurn$ True`, `CheckSVar$`, ...): the block holds only while it does. Judged from
        /// the holder's controller, as the shared StaticCondition reader does everywhere else.
        StaticCondition condition;
    };

    /// `Event$ RemoveCounter | ValidCounterType$ STUN | Layer$ CantHappen`: which permanents keep their stun counters.
    struct StunRemovalBlock
    {
        ValidSelector validCard;
        StaticCondition condition;
    };

    /// `Event$ TurnFaceUp | ValidCard$ Card.Self | ReplaceWith$ <SVar: DB$ PutCounter | Defined$ Self |
    /// CounterType$ T[,T...] | CounterNum$ N>`: the counters a face-down permanent gets as it is turned face up.
    struct TurnFaceUpCounters
    {
        QStringList counterTypes; ///< CounterType$/CounterTypes$, one or more
        int counterNum = 0;       ///< a literal amount; 0 when @ref counterExpr is set
        QString counterExpr;      ///< a computed amount (`Count$...`), read against the permanent at apply time
    };

    /// T8-511: `Event$ TurnFaceUp | ValidCard$ Card.Self | ReplaceWith$ <SVar>` where the SVar is a question asked
    /// as the permanent turns up. Only the shapes the server can ask and apply are read.
    struct TurnFaceUpPrompt
    {
        enum class Kind
        {
            None,
            /// `DB$ GenericChoice | Defined$ You | Choices$ A,B`: pick one branch, each a Clone of the permanent.
            Branch,
            /// `DB$ Attach | Choices$ <selector> | Object$ Self [| Optional$ True]`: attach to a chosen permanent.
            Attach,
            /// `DB$ Clone | Choices$ <selector> [| Duration$ UntilFacedown]`: become a copy of a chosen permanent.
            Clone,
        };
        Kind kind = Kind::None;
        QStringList branches; ///< Branch: the Choices$ SVar names, in order
        QString choices;      ///< Attach/Clone: the Choices$ selector as written
        QString choiceTitle;  ///< Attach: ChoiceTitle$ (the prompt text)
        bool optional = false;
        CopySpec clone; ///< Clone: the parsed copy (choicesSelector names the candidates)
    };

    /// GrantedCantBeCountered: the spells shielded. Each alternative is `ValidSA$` (leading `Spell` read as `Card`)
    /// and, when the line has one, ANDed with `ValidCard$`.
    struct CounterGrant
    {
        QList<ValidSelector> spells;
        ValidSelector validCard;
        bool hasValidCard = false;
        /// `ValidSA$` words `Activated` / `Triggered`: the line also shields that kind of ability on the stack
        /// (Spider-Punk). Only read with no `ValidCard$` / `ValidCause$` (an ability has no card type to judge).
        bool activated = false;
        bool triggered = false;
        /// `ValidCause$`: the countering spell (Autumn's Veil: "by blue or black spells"), judged when the counter
        /// resolves. `Spell` is read as `Card`, like ValidSA$.
        ValidSelector cause;
        bool hasValidCause = false;
        /// `CheckSVar$`/`SVarCompare$`, `IsPresent$`/...: the shield holds only while the condition does. It is
        /// judged when the counter resolves (CR 101.2), never when the target is picked.
        StaticCondition condition;
    };

    /**
     * S5a: the follow-up a `DB$ PreventDamage` shield runs once it actually prevented damage. `PreventionSubAbility$`
     * names a body read with `ShieldEffectTarget$` as its subject and `PreventedDamage` as its amount; only the
     * bodies the server can run are read here, so the shield is never automated with its follow-up dropped.
     */
    struct ShieldFollowUp
    {
        enum class Target
        {
            You,      ///< ShieldEffectTarget$ You: the shield's controller
            Targeted, ///< ShieldEffectTarget$ Targeted: the shield's target (a card, or a player)
        };
        enum class Api
        {
            GainLife,  ///< DB$ GainLife | Defined$ ShieldEffectTarget | LifeAmount$ PreventedDamage
            PutCounter ///< DB$ PutCounter | Defined$ ShieldEffectTarget | CounterType$ T | CounterNum$ PreventedDamage
        };
        bool present = false;
        Api api = Api::GainLife;
        Target target = Target::You;
        QString counterType; ///< PutCounter: Forge's counter name (`P1P1`)
        /// Parses @p link when it is a `PreventDamage` shield with a follow-up the server can run; false keeps it
        /// manual. @p svars are the face's.
        static bool parse(const ScriptAbility &link, const QMap<QString, QString> &svars, ShieldFollowUp &out);
    };

    /// EntersTappedLine / EntersUntappedLine payload.
    struct EntersTappedGlobal
    {
        ValidSelector validCard;
        HolderState holder = HolderState::Any;
        bool selfExile = false;
        QStringList causes;
    };

    /// CounterAmountLine payload (boxes LineFilters to keep the inline variant compact).
    struct CounterAmountPayload
    {
        CounterAmount amount;
        std::shared_ptr<const LineFilters> filters;
    };

    /// DamageBodyLine payload pairing the parsed damage body with its RunChain.
    struct DamageBodyWithChain
    {
        DamageBody body;
        RunChain runChain;
    };

    /// MoveBodyLine payload when parseRedirect() also recognized and rejected the same line (preserves
    /// redirect().reasons).
    struct MoveBodyWithRedirect
    {
        MoveBody body;
        Redirect redirect;
    };

    /// Side-channel payloads retained for `Unsupported` lines so gates, refusals, and effect shields can still inspect
    /// the parsed shapes without bloating applied ReplacementSpec instances.
    struct UnsupportedData
    {
        std::optional<ManaProduce> manaProduce;
        std::optional<EnterPrompt> enterPrompt;
        std::shared_ptr<const DamageAmount> damageAmount;
        std::shared_ptr<const Prevention> prevention;
        std::optional<Redirect> redirect;
        std::optional<MoveBody> moveBody;
        std::optional<RememberedCounters> rememberedCounters;
        std::shared_ptr<const RunChain> runChain;
        std::optional<EnterRedirect> enterRedirect;
        std::shared_ptr<const LineFilters> filters;
    };

    /// Per-kind payload storage. Small/common payloads live inline (zero heap allocations); large rare payloads
    /// (>= ~592 bytes, mostly due to StaticCondition/Prevention/CopySpec) are boxed via shared_ptr<const T> for O(1)
    /// copy and a compact ReplacementSpec footprint.
    using Payload = std::variant<std::monostate,
                                 EnterTapped,
                                 EntersTappedGlobal,
                                 Redirect,
                                 MoveBody,
                                 MovePrevention,
                                 CounterAmountPayload,
                                 TokenAmount,
                                 ExtraTurnSkip,
                                 DamageCounterRemoval,
                                 MillAmount,
                                 DrawAmount,
                                 EnterPrompt,
                                 EffectEnterCopy,
                                 EnterLoseLife,
                                 EnterDayTime,
                                 LoseManaConvert,
                                 RememberedCounters,
                                 ManaProduce,
                                 TurnFaceUpCounters,
                                 int, // eventBonus or repeatTimes, distinguished by kind
                                 std::shared_ptr<const Prevention>,
                                 std::shared_ptr<const DamageAmount>,
                                 std::shared_ptr<const DamageRedirect>,
                                 std::shared_ptr<const DamageBodyWithChain>,
                                 std::shared_ptr<const MoveBodyWithRedirect>,
                                 std::shared_ptr<const LifeGainAmount>,
                                 std::shared_ptr<const GameEndShield>,
                                 std::shared_ptr<const LifeReduced>,
                                 std::shared_ptr<const UntapBlock>,
                                 std::shared_ptr<const UntapCounterBlock>,
                                 std::shared_ptr<const TurnFaceUpBlock>,
                                 std::shared_ptr<const StunRemovalBlock>,
                                 std::shared_ptr<const TurnFaceUpPrompt>,
                                 std::shared_ptr<const CounterGrant>,
                                 std::shared_ptr<const UnsupportedData>>;

    Payload payload;

    [[nodiscard]] const EnterTapped &enterTapped() const;
    [[nodiscard]] const QStringList &enterCauses() const;
    [[nodiscard]] const ValidSelector &entersTappedValid() const;
    [[nodiscard]] HolderState entersTappedHolder() const;
    [[nodiscard]] bool entersTappedSelfExile() const;
    [[nodiscard]] const Redirect &redirect() const;
    [[nodiscard]] const MoveBody &moveBody() const;
    [[nodiscard]] const MovePrevention &movePrevention() const;
    [[nodiscard]] const CounterAmount &counterAmount() const;
    [[nodiscard]] const LineFilters &filters() const;
    [[nodiscard]] const TokenAmount &tokenAmount() const;
    [[nodiscard]] TokenAmount *mutableTokenAmount();
    [[nodiscard]] const ExtraTurnSkip &extraTurnSkip() const;
    [[nodiscard]] const Prevention &prevention() const;
    [[nodiscard]] const DamageAmount &damageAmount() const;
    [[nodiscard]] const DamageRedirect &damageRedirect() const;
    [[nodiscard]] const DamageBody &damageBody() const;
    [[nodiscard]] const DamageCounterRemoval &damageRemoval() const;
    [[nodiscard]] const LifeGainAmount &lifeGain() const;
    [[nodiscard]] const MillAmount &millAmount() const;
    [[nodiscard]] int eventBonus() const;
    [[nodiscard]] int repeatTimes() const;
    [[nodiscard]] const DrawAmount &drawAmount() const;
    [[nodiscard]] const RunChain *runChain() const;
    void setRunChain(RunChain chain);
    [[nodiscard]] const EnterRedirect &enterRedirect() const;
    [[nodiscard]] const EnterPrompt &enterPrompt() const;
    [[nodiscard]] const EffectEnterCopy &effectEnterCopy() const;
    [[nodiscard]] const EnterLoseLife &enterLoseLife() const;
    [[nodiscard]] const EnterDayTime &enterDayTime() const;
    [[nodiscard]] const LoseManaConvert &loseManaConvert() const;
    [[nodiscard]] const GameEndShield &gameLoss() const;
    [[nodiscard]] const GameEndShield &gameWin() const;
    [[nodiscard]] const LifeReduced &lifeReduced() const;
    [[nodiscard]] const RememberedCounters &rememberedCounters() const;
    [[nodiscard]] const ManaProduce &manaProduce() const;
    [[nodiscard]] const UntapBlock &untapBlock() const;
    [[nodiscard]] const UntapCounterBlock &untapCounter() const;
    [[nodiscard]] const TurnFaceUpBlock &turnFaceUpBlock() const;
    [[nodiscard]] const StunRemovalBlock &stunRemovalBlock() const;
    [[nodiscard]] const TurnFaceUpCounters &turnFaceUpCounters() const;
    [[nodiscard]] const TurnFaceUpPrompt &turnFaceUpPrompt() const;
    [[nodiscard]] const CounterGrant &counterGrant() const;

    /// False when a Moved line names zones that this move (Forge zone names; empty = unspecified)
    /// can't match. Other events always match.
    [[nodiscard]] bool matchesMove(const QString &origin, const QString &destination) const;
    /// Short `Event[.detail]` label for the coverage report; reasons are `replacement:` plus this.
    QString label;

    [[nodiscard]] bool isInert() const
    {
        return kind == Inert;
    }
    /// True for the kinds the server applies itself (they do not keep the face manual).
    [[nodiscard]] bool isApplied() const
    {
        return kind == SelfEntersTapped || kind == SelfDoesntUntap || kind == GraveyardRedirect ||
               kind == CounterAmountLine || kind == UntapPrevention || kind == UntapCounterRemoval ||
               kind == TurnFaceUpPrevention || kind == StunRemovalPrevention || kind == TurnFaceUpCounterLine ||
               kind == TurnFaceUpPromptLine || kind == AttachedChooseColorLine || kind == DamagePrevention ||
               kind == TokenAmountLine || kind == DamageAmountLine || kind == EntersTappedLine ||
               kind == EntersUntappedLine || kind == RememberedEntersWithCounters || kind == SelfEntersWithCounters ||
               kind == LifeGainAmountLine || kind == MillAmountLine || kind == RollDiceAdvantageLine ||
               kind == RollDicePtExchangeLine || kind == DamageCounterRemovalLine || kind == DrawAmountLine ||
               kind == SelfCantBeCountered || kind == GrantedCantBeCountered || kind == SelfRegeneration ||
               kind == EnchantedDestroySacrificeLine || kind == DamageRedirectLine || kind == DamageBodyLine ||
               kind == MoveBodyLine || kind == EnterDayTimeLine || kind == EnterLoseLifeLine ||
               kind == EnterUnderChosenControl || kind == LoseManaConvertLine || kind == ManaProduceLine ||
               kind == GameLossShieldLine || kind == GameWinShieldLine || kind == LifeReducedLine ||
               kind == EnterPromptLine || kind == ConniveDrawLine || kind == CopySpellAmountLine ||
               kind == ScryAmountLine || kind == RepeatEventLine || kind == CascadeLandLine ||
               kind == LearnReturnLine || kind == EffectEnterCopyLine;
    }
    [[nodiscard]] QString reason() const
    {
        return QStringLiteral("replacement:") + label;
    }

    /// Events the server never causes: losing or winning the game is only a notice, never automated.
    /// Counter, LoseMana, BeginPhase, and BeginTurn were retired from this set once the server automated
    /// counterspells, mana pool emptying, and phase/turn transitions; adding automation for GameLoss or
    /// GameWin must move it out of this set in the same change.
    static const QSet<QString> &inertEvents();

    /// C1-2: true only if `runChain` is set, the server runs a body for the line's event (a draw or damage, #2391) and
    /// every link of the body (followed through `SubAbility$`) has an API on the allow-list. The allow-list is keyed by
    /// event (one row per event, not one reader per SVar name).
    [[nodiscard]] bool bodySupported(const CardFace &face) const;
    /// The first body link API the event-keyed allow-list does not take (empty when every link is allowed, or when
    /// there is no run chain): a refusal is labelled by that smaller key.
    [[nodiscard]] QString firstUnsupportedBodyApi(const CardFace &face) const;

    /// `K:Daybound` read as the `DayTime$ Neither` enter line it stands for: "If it's neither day nor night, it
    /// becomes day as this permanent enters" (CR 702.145a). True with @p out set to Day. Nightbound names only a
    /// back face, so it has no enter line.
    static bool parseDayNightKeywordEnter(const CardFace &face, EnterDayTime &out);

    static ReplacementSpec parse(const CardFace &face, const ScriptAbility &line);
    /// t8-411: the SVar naming the `DB$ ChooseColor` body of the face's applied @ref AttachedChooseColorLine, or empty.
    static QString attachedChooseColorSvar(const CardFace &face);
    /// t8-965: every SVar of the applied attach choice chain (1-2 of ChooseColor / ChooseType / NameCard) in the order
    /// they are asked, or empty. @ref attachedChooseColorSvar is its first.
    static QStringList attachedChooseSvars(const CardFace &face);
    /// True when @p face carries the applied self-regeneration replacement (see @ref SelfRegeneration): the server
    /// regenerates the permanent instead of destroying it, without spending a shield.
    static bool hasSelfRegeneration(const CardFace &face);
    /// True when @p face is an Aura carrying the applied @ref EnchantedDestroySacrificeLine: the server sacrifices it
    /// instead of destroying what it enchants, which gains indestructible until end of turn.
    static bool hasEnchantedDestroySacrifice(const CardFace &face);
    /// F2-6: true for any `Event$ Moved` line into the battlefield whose body is `DB$ Untap`, whether or not `parse`
    /// supports it (an `IsPresent$` or `ValidCause$` form is not). The server leaves taps manual while one exists.
    static bool isEntersUntappedShape(const CardFace &face, const ScriptAbility &line);
    /// T6: judges a Moved line's `ValidCause$` from what the server knows of the move: @p fromZone is the Forge
    /// origin zone, @p cardIsLand whether the entering card is a land, and @p causeControllerIsHolder whether the
    /// spell or land play was controlled by the line holder's controller. Yes/No when the cause is readable; Unknown
    /// for causes the server does not track (`MayPlaySource`: played through a may-play effect, other cause nouns),
    /// so the caller keeps the line manual. An empty list matches.
    static Match
    matchEnterCause(const QStringList &causes, const QString &fromZone, bool cardIsLand, bool causeControllerIsHolder);
};

/// @p svars with the names a replacement body gives the replaced card rewritten: `ReplacedCard` is the moved card,
/// which the replacement body planner names `Remembered`, and `ReplacedCardController` is `ReplacedPlayer`. The parser
/// checks a body's follow-up links against these SVars, and the server plans them from the same.
QMap<QString, QString> replacementBodySvars(QMap<QString, QString> svars);
/// One SVar text rewritten the way replacementBodySvars does (the single place the two renames live).
QString replacementBodyText(QString text);

// Exact size is 512 bytes on MSVC x64 (down from 15,904 bytes before converting to std::variant).
static_assert(sizeof(ReplacementSpec) <= 576,
              "ReplacementSpec grew; box large payload alternatives instead of flattening them");

} // namespace rules

#endif
