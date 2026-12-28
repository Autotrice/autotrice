// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CHOOSE_SPEC_H
#define COCKATRICE_RULES_CHOOSE_SPEC_H

#include "card_script.h"
#include "player_spec.h"

#include <QHash>
#include <QStringList>
#include <optional>

namespace rules
{

/**
 * `ChooseType` / `ChooseColor`: what the player may choose between. Only a closed list can go through the prompt
 * protocol, so a `Type$ Creature` choice is offered from the card scripts (CardScriptLibrary::creatureTypes), `Type$
 * Land` / `Type$ Nonbasic Land` from the land subtypes, `Type$ Card` from the card types and `Type$ Basic Land` from
 * the basic land types, each narrowed by `ValidTypes$` / `InvalidTypes$`; a colour choice from the five colours minus
 * `Exclude$`. Anything else (`Secretly$`, a type read from a zone, free text such as `Type$ Letter`) leaves @ref
 * reasons filled and stays manual. `AtRandom$ True` is read: the server draws from the same list. Parameter names are
 * not checked here: the registered check does that with checkLinkParams().
 */
struct ChooseSpec
{
    enum Kind
    {
        Type,
        Color,
        Name ///< E6: `NameCard` from a fixed `ChooseFromList$`; the name is kept on the source as `chosenName`
    };
    Kind kind = Type;
    QStringList options;    ///< the values on offer, in display order
    QStringList reasons;    ///< why the choice can't be automated (`choose:<why>`); empty when it can
    bool anyNumber = false; ///< `OrColors$ True`: one to five colours, stored together (comma separated)
    bool random = false;    ///< `Random$ True` (colour) / `AtRandom$ True` (name): the game picks, nobody is asked
    /// `ExcludeColorsFrom$ Valid Card.Self`: the source permanent's own colours are dropped from the options when
    /// the choice is made (Opulent Clomper). Only that one selector is read.
    bool excludeSourceColors = false;
    /// EXCLUDE-CHOSEN: `ExcludeChosen$ True`: the names this permanent has already chosen are dropped from the
    /// options. Only read on a fixed list of an activated ability (the permanent keeps the list); a spell, a
    /// sub-ability chain, a typed name and a random pick stay `choose:name-excludechosen`.
    bool excludeChosen = false;
    /// N1: `NameCard` with `ValidCards$` and no list: the player types the name (PICK_TEXT, no options).
    bool open = false;
    QString validCards;       ///< N1: the `ValidCards$` filter the typed name's card must pass (checkNameFilter)
    QString promptText;       ///< N1: `SelectPrompt$`; empty for the default text
    QString validDescription; ///< N1: `ValidDescription$`, shown after the default text
    /// CHOOSE-DEFINED: a `ChooseType` whose `Defined$` is the player a RepeatEach pass is on
    /// (`Player.IsRemembered`, written `RepeatEachPlayer[:<id>]` in the chain) is answered by that player.
    /// @ref chooserId is -1 for the caster, or for the bare form before a pass writes the id in.
    int chooserId = -1;
    /// `ValidTgts$ Player` on a NameCard: the player the link targets names the card (no `Defined$`).
    bool targetedChooser = false;
    /// `Type$ CreatureInTargetedDeck` with `AtRandom$ True`: the options are the creature types among the cards the
    /// targeted player owns (the server narrows them at resolve); `options` holds the library's full list until then.
    bool deckOfTarget = false;
    bool chooserRemembered = false; ///< the script named the chooser as a remembered player

    /// @p creatureTypes is the library's CardScriptLibrary::creatureTypes(), read from the Forge cardsfolder; a
    /// `Type$ Creature` choice with an empty list can't be offered and reports `choose:creature-types-unavailable`.
    /// Null (the support check, which can't see the library) assumes the list exists.
    /// @p svars is the face's SVars. Only with them can a colour choice of `OrColors$ True` or `Random$ True` be read:
    /// the stored value holds several colours then, so every later link that reads it must be an Animate
    /// (readOnlyByAnimate()). Without them (the enters-the-battlefield choice, a check without SVars) those two stay
    /// `choose:color-shape`.
    /// @p landTypes is the library's CardScriptLibrary::landTypes(): the options of `Type$ Land` / `Type$ Nonbasic
    /// Land`. Null assumes the list exists.
    static ChooseSpec parse(const ScriptAbility &link,
                            const QStringList *creatureTypes = nullptr,
                            const QMap<QString, QString> *svars = nullptr,
                            const QStringList *landTypes = nullptr);
};

/**
 * True when the colour @p link stores is read only by `Animate | Colors$ ChosenColor` links: its SubAbility$ chain is
 * made of Animate and Cleanup links with at least one such Animate, no other link names `ChosenColor`, and no other
 * SVar of the face does. Other readers of the stored colour (mana, protection, SetColor statics, selectors) expect
 * exactly one colour; abilities, statics and triggers that are not SVars can't be seen from here.
 */
bool readOnlyByAnimate(const ScriptAbility &link, const QMap<QString, QString> &svars);

/**
 * CHOSEN-STATE: `ChooseCard` of permanents, the caster choosing: "choose a creature you control" (`Defined$ You` or
 * none, `ChoiceZone$ Battlefield` or none, `Choices$ <selector>`, `Amount$` / `MinAmount$` integers, `Mandatory$`).
 * The chosen cards are what later links read as `Defined$ ChosenCard`; they are also kept on the source permanent
 * for later resolves. `RememberChosen$` adds them to the resolve's remembered cards and `ImprintChosen$` imprints
 * them on the source. Hidden zones, random choices, another player choosing and the rest leave @ref reasons filled.
 * Inside a RepeatEach over players (repeat_each.h) the iteration's player may be the chooser, and the cards may be
 * limited to that player's battlefield or graveyard, optionally to those with the greatest power or mana value.
 * `Defined$ Player` (or `Opponent`, `ChosenPlayer`) makes every player it names choose in turn, each answering their
 * own prompt; the chosen cards of all of them are what later links read. `ValidTgts$` naming only players makes the
 * targeted player the chooser (@ref targetedChooser); a lone card target with nothing else to narrow it is itself the
 * choice (taken without asking). `DefinedCards$ Remembered` chooses among the cards this resolve remembered.
 */
struct ChooseCardSpec
{
    /// `ChooseEach$ A & B & C`: one card for each entry, among the `Choices$` cards that also match it.
    QStringList each;
    QString choices; ///< the `Choices$` selector
    int amount = 1;  ///< most cards chosen
    /// `Amount$ X`: a count the server works out when the choice is made (an SVar or `Count$` form, no target). Empty
    /// for a whole number; @ref amount is then 1 until the server fills it in.
    QString amountExpr;
    int minAmount = -1; ///< fewest cards chosen; -1 when the script doesn't say (then `Mandatory$` decides)
    bool mandatory = false;
    bool rememberChosen = false;
    bool imprintChosen = false;
    int chooserId = -1; ///< the RepeatEach player who chooses; -1 is the caster
    /// `Defined$ Player` / `Opponent` / `ChosenPlayer`: each player it names chooses in turn, from their own cards when
    /// `ControlledByPlayer$ Chooser` says so. Empty when the caster (or the RepeatEach player) is the only chooser.
    QString chooserDefined;
    /// `ValidTgts$ Opponent` / `Player` (no `Defined$`): "target opponent chooses a creature they control". The player
    /// the link targets is the one asked; `Choices$` may read `TargetedPlayerCtrl`.
    bool targetedChooser = false;
    bool ofRememberedPlayer = false; ///< only the iteration player's cards are candidates
    int controllerId = -1;           ///< that player; -1 in the support check
    /// `ChoiceOwner$`: only cards owned by that player are candidates (written by RepeatEachPlan); -1 otherwise.
    int ownerId = -1;
    bool chooserCards = false; ///< `ControlledByPlayer$ Chooser`/`You`: only the chooser's own cards are candidates
    /// `ControlledByPlayer$ Left|Right`: only the cards of the chooser's neighbour in turn order (left is the next
    /// player, right the previous one). Empty otherwise.
    QString controlledByRelative;
    /// `StartingWith$ You|Opponent`: which chooser answers first when several choose ("each player chooses, starting
    /// with you"); the others follow. Empty when the script doesn't say (or no other player chooses).
    QString startingWith;
    QString greatest; ///< `Power` or `CMC`: only the candidates with the most of it
    /// Every `ChoiceZone$` entry, in script order (default `Battlefield`). A list (`Hand,Graveyard`) pools the cards
    /// of each zone; an unknown zone is named in @ref reasons and left out.
    QStringList zones;
    bool graveyard = false; ///< `ChoiceZone$ Graveyard`: a public zone, any chooser reads it
    bool exile = false;     ///< `ChoiceZone$ Exile`
    bool hand = false;      ///< `ChoiceZone$ Hand`: the chooser's own hand
    /// `ChoiceZone$ Library`: the caster's own library, read only through the cards this resolve remembered
    /// (@ref fromRemembered) or, with `AtRandom$`, every card of theirs the selector accepts.
    bool library = false;
    bool command = false; ///< `ChoiceZone$ Command`: the command zone is one of @ref zones
    bool fromRemembered =
        false;                 ///< an exile choice among the cards this resolve remembered (every alternative says so)
    bool forgetOthers = false; ///< `ForgetOtherRemembered$`: only the chosen cards stay remembered
    /// `AtRandom$ True`: the server picks the cards itself from the candidates and nobody is asked (the pick is kept on
    /// the resolve, like ChangeZone's AtRandom). Not with `ChooseEach$` or a greatest-value filter.
    bool random = false;
    /// Q3b2: `DefinedCards$ Targeted|TargetedCard|ParentTarget|ExiledWith`: the pool is the cards the link (@ref
    /// ownTargets) or its parent targeted, or the cards exiled with the source, not `Choices$`. `Targeted`,
    /// `ParentTarget` or `ExiledWith`; empty otherwise.
    QString definedCards;
    bool ownTargets = false; ///< the link's own `ValidTgts$` cards are the pool
    /// `TgtZone$` beside those targets: the cards are read where the route says (ChooseCard: battlefield or
    /// graveyard), and the targets themselves are the choice, taken without asking again.
    bool targetZoneChoice = false;
    /// `ControlAndNot$ True`: each chooser takes one of their own candidates and one of another player's.
    bool controlAndNot = false;
    /// `EachDifferentPower$ True`: one candidate of every power among them.
    bool eachDifferentPower = false;
    /// `WithDifferentPowers$ True`: the cards chosen together have different powers.
    bool differentPowers = false;
    /// `WithTotalPower$ N`: any number of the chooser's creatures whose total power is at most N.
    std::optional<int> maxTotalPower;
    QStringList reasons; ///< why the choice can't be automated; empty when it can

    static ChooseCardSpec parse(const ScriptAbility &link, const QMap<QString, QString> *svars = nullptr);
};

/**
 * CHOOSESOURCE-PREVENT: the `Choices$` of a `ChooseSource` link. The caster picks a card (a permanent or a spell on the
 * stack); emblems are never damage sources here, so an `Emblem[.props]` alternative adds nothing. A card alternative is
 * `Card[.props]` or a bare card type (`Artifact`, `Land`); `<Color>Source` reads as the colour and `ChosenColorSource`
 * as the colour the holder chose. Any other alternative (`SharesColorWith ...`) is not read.
 */
struct ChooseSourceSpec
{
    /// The selector text of the card alternatives (`Card.Red,Card.Black`); empty with @ref reasons filled when the
    /// choices can't be read. The support check and the server's picker both read it.
    QString selector;
    QStringList reasons;

    static ChooseSourceSpec parse(const ScriptAbility &link);
};

/**
 * `ChooseDirection`: the player who controls the source chooses left or right. Turn order is not changed; a later
 * link of the same resolve (`ChangeController$ NextPlayerInChosenDirection`) reads the direction.
 */
struct ChooseDirectionSpec
{
    QStringList
        reasons; ///< why the choice can't be automated (`choosedirection:<why>` or `param:<key>`); empty when it can

    static ChooseDirectionSpec parse(const ScriptAbility &link);
};

/**
 * W19-14: `ChooseNumber`: the player who controls the source picks one whole number from `Min$` (default 0) to `Max$`.
 * The number lasts for the rest of the resolve, where a later link reads it as `Count$ChosenNumber` (the SVar `X`).
 * Both bounds are integers or (J3) expressions read when the choice is made, and the range is short enough to list in a
 * prompt; a lone `Min$` is asked as one free number from it up. `ChooseAnyNumber$`, `ExcludeNumbers$`, another player
 * choosing and a number that no later link reads leave @ref reasons filled, except the player of a RepeatEach pass
 * (`Defined$ Player.IsRemembered`), who answers the prompt. `Random$ True` (RANDOM-PICKS) is read: the server draws the
 * number itself instead of asking.
 */
struct ChooseNumberSpec
{
    static constexpr int kMaxOptions = 50; ///< most numbers one prompt lists
    int min = 0;
    int max = 0;
    /// J3: a bound that is an SVar, a `Count$...` or X rather than an integer; the server reads it when the choice is
    /// made. Empty when the bound is an integer (then @ref min / @ref max hold it).
    QString minExpr;
    QString maxExpr;
    /// Q3b2: no `Min$` / `Max$` (any non-negative number, up to kMaxFree): asked as a free number, not a list.
    bool unbounded = false;
    /// RANDOM-PICKS: `Random$ True`; the server picks the number with its RNG, nobody is asked.
    bool random = false;
    /// SECRET-NUMBERS: several players (Player, Opponent, TargetedAndYou) each choose with `Secretly$ True` and the
    /// script runs results on them (secret_number_expand.h); plain integer bounds or none, never Random$.
    bool group = false;
    /// CHOOSE-DEFINED: a RepeatEach pass player chooses the number (`Defined$ Player.IsRemembered`);
    /// @ref chooserId is that player's id, or -1 before a pass writes it in (and for the caster).
    int chooserId = -1;
    bool chooserRemembered = false; ///< the script named the chooser as a remembered player
    /// A single player the shared player resolver names (`Defined$ EnchantedController`); the server finds them when
    /// the choice is made and they answer. Empty for the caster or a RepeatEach pass player.
    QString chooserDefined;
    static constexpr int kMaxFree = 1000000; ///< highest number a free-number prompt accepts
    QStringList
        reasons; ///< why the choice can't be automated (`choosenumber:<why>` or `param:<key>`); empty when it can

    /// With @p svars (the face's SVars) a bound that is not an integer is accepted when the expression is one the
    /// server evaluates and reads no target; without them it is refused as `choosenumber:bounds`.
    static ChooseNumberSpec parse(const ScriptAbility &link, const QMap<QString, QString> *svars = nullptr);
    /// A chain-ending, non-random, non-secret `DB$ ChooseNumber` whose number is read by `Count$ChosenNumber` on the
    /// face rather than by a later link (Shapeshifter's upkeep choice): the server keeps it on the source permanent
    /// for statics to read, as the enters-the-battlefield choice does.
    static bool keptOnSource(const ScriptAbility &link, const QMap<QString, QString> *svars);
};

/// SECRET-NUMBERS: @p svars with each read of `Count$ChosenNumber` standing as @p number, for judging and planning
/// a result that runs once per chooser.
QMap<QString, QString> secretNumberSvars(const QMap<QString, QString> &svars, int number = 1);

class CardScriptLibrary;

/// Q3c: true when @p link is a `MakeCard | Name$ ChosenName | Conjure$ True` into a zone: the one reader of a
/// NameCard's name that needs no stored name (it takes the name the same resolve chose).
bool conjuresChosenName(const ScriptAbility &link);

/// N1: true when @p filter is made only of type words and `non` type words joined by `.`, `+` and `,`
/// (`Card.nonLand`, `Creature`, `Card.nonBasic+nonLand`). Anything else (`cmcEQX`) is not read here.
bool nameFilterSupported(const QString &filter);

/// N1: true when a face with the type line @p types passes @p filter (see nameFilterSupported). A mana value test
/// (`cmcEQX`) is not read here and fails.
bool nameFilterMatches(const QString &filter, const QString &types);

/// Q3c: like nameFilterSupported(), and a mana value test `cmc<EQ|NE|LE|GE|LT|GT><n|Var>` is read too, for a name the
/// game picks at random (nobody types it, so the server holds each candidate face). A `Var` must be an SVar of @p
/// svars that is a computable amount expression (`X` / `M`); without SVars a test with a variable is not read.
bool nameFilterSupportedAtRandom(const QString &filter, const QMap<QString, QString> *svars);

/// Q3c: the names of the SVars @p filter's mana value tests read (`cmcEQX` gives X), each once.
QStringList nameFilterVariables(const QString &filter);

/// Q3c: true when a face with the type line @p types and mana value @p manaValue passes @p filter. @p variables gives
/// each SVar a test reads (nameFilterVariables()); a test whose variable is missing fails.
bool nameFilterMatchesFace(const QString &filter,
                           const QString &types,
                           int manaValue,
                           const QHash<QString, int> &variables);

/// Q3c: the card names in @p library whose front face passes @p filter, sorted (the candidates of a random name).
QStringList
randomNameCandidates(const CardScriptLibrary &library, const QString &filter, const QHash<QString, int> &variables);

/// N1: what a typed card name turned into.
struct NamedCardResult
{
    enum Status
    {
        Ok,
        Unknown,  ///< no card of that name in the library (or the joined name of a split card)
        Forbidden ///< a card, but the filter does not allow it
    } status = Unknown;
    QString name; ///< the face's own name, set when Ok
};

/// N1: looks @p typed up in @p library (case and accents folded), takes the matching face's own name (one half of a
/// split card, either face of a double-faced card) and checks @p filter against that face's types.
NamedCardResult resolveTypedCardName(const CardScriptLibrary &library, const QString &typed, const QString &filter);

/// The reasons the registered check gives for a ChooseType / ChooseColor @p link (parameters, who chooses, the list).
QStringList checkChooseLink(const ScriptAbility &link);

/// CHOOSE-TYPE-SPELLS: `choose:spell-reader` for each later link of the chain after the ChooseType or ChooseColor @p
/// choose (by `SubAbility$`, in @p svars) that reads the chosen type or colour but isn't one the server hands the
/// spell's choice to.
QStringList chosenTypeSpellReaderReasons(const ScriptAbility &choose, const QMap<QString, QString> *svars);

/// N2: for a `SP$ NameCard`, `choose:spell-reader` for each later link of its chain that reads `NamedCard` where the
/// server can't hand it the name (it lasts for the resolve only). Empty for anything else, or without SVars.
QStringList chosenNameSpellReaderReasons(const ScriptAbility &choose, const QMap<QString, QString> *svars);

/**
 * "As CARDNAME enters, choose a creature type / a color" (PROMPT-S4b): `K:ETBReplacement:Other:<SVar>` where the SVar
 * is a plain `DB$ ChooseType`, `DB$ ChooseColor` or (N3) `DB$ NameCard` that @ref ChooseSpec reads, or one of the
 * forms with a field of its own below (a player, a number, odd or even, a direction, a named mode). Every
 * `ETBReplacement:Other` line that needs a player's decision is an enter choice, whatever its link (`Attach |
 * Choices$`, `Optional$ True`, ...), so @ref present is true even when the server cannot ask it (@ref unsupported then
 * says why). Lines that decide nothing (counters, prepared, dice, ...) are different enter replacements: @ref present
 * stays false for them.
 */
struct EtbChooseSpec
{
    bool present = false; ///< a player decides something as the permanent enters, whether or not the server can ask it
    QString svar;
    ScriptAbility link;      ///< the SVar's ability
    QStringList unsupported; ///< `etbchoose:<why>`; empty when the server can do it
    /// The line is for some entries only (`:Mandatory::Card.Self+escaped`): what this card must match. Such a line is
    /// never asked, and refused only when the card may match. Empty: every entry.
    QString gate;
    QString description; ///< the card's text of the choice ("As CARDNAME enters, ..."); set by @ref parse
    /// T5B: a `GenericChoice | Choices$ <SVar,...>` body whose branches are `DB$ Clone | Defined$ Self` forms (Primal
    /// Clay, Aquamorph Entity): the chooser picks one and the card takes that form. Empty for the ChooseType forms.
    QStringList branchSvars;
    /// No one chooses: an uncalled coin flip picks between @ref branchSvars {heads, tails} (Molten Sentry).
    QString sacrificeAll; ///< as it enters, its controller sacrifices all of these (Sheltered Valley)
    bool coinFlip = false;
    /// KW-TRIBUTE: the branches are chosen by an opponent of the controller (`Defined$ Opponent`), not the controller.
    bool opponentChooses() const
    {
        return !branchSvars.isEmpty() && PlayerSpec::parse(link.param(QStringLiteral("Defined"))).isOpponentsOnly();
    }
    /// `DB$ ChoosePlayer | Defined$ You | Choices$ Player[.Opponent]`: the controller picks a player and the permanent
    /// keeps it (Cursed Rack); @ref link is that ability, @ref opponentsOnly narrows the offer to the opponents.
    bool playerChoice = false;
    bool opponentsOnly = false;
    /// `DB$ ChooseNumber | Defined$ You`: the controller names a number as the permanent enters and it keeps it
    /// (`Count$ChosenNumber`, `cmcEQChosen`); @ref number holds the bounds, @ref secretNumber means it is not
    /// published (`KeepSecret$ True`). @ref unsupported says why a form the enter paths cannot ask stays manual.
    bool numberChoice = false;
    bool secretNumber = false;
    ChooseNumberSpec number;
    /// `DB$ ChooseEvenOdd | Defined$ You`: the controller picks odd or even as the permanent enters and it keeps it.
    bool evenOddChoice = false;
    /// `DB$ ChooseDirection | Defined$ You`: the controller picks left or right as the permanent enters and it keeps
    /// it (Pramikon, Sky Rampart). Stored on the permanent as "Left" / "Right" (the same slot as the parity).
    bool directionChoice = false;
    /// `DB$ GenericChoice | Choices$ <SVar,...> | SetChosenMode$ True` whose branches are `DB$ Nothing`: the controller
    /// picks one of these names as the permanent enters and it keeps it as its chosen mode (`ChosenMode<Name>`, the
    /// Siege cycles). Empty for the other choices.
    QStringList modeSvars;
    /// t8-638: the number is life paid as the permanent enters (@ref numberChoice is also set), at most the life the
    /// controller may pay and, when @ref payLifeMax names one, that amount.
    bool payLife = false;
    QString payLifeMax;
    /// `K:ETBReplacement:Copy|Other:<SVar>` whose SVar is a mandatory `DB$ ChangeZone` of one card from your graveyard
    /// into exile that the permanent remembers (Living Lore); @ref link is that ability and its `ChangeType$` picks
    /// the cards on offer. Only the fully readable shape is present: any other stays an unread keyword.
    bool exileChoice = false;
    /// The players on offer out of @p livePlayerIds (the controller @p controllerId is among them).
    [[nodiscard]] QList<int> choosablePlayerIds(const QList<int> &livePlayerIds, int controllerId) const;

    bool isReadable() const
    {
        return present && unsupported.isEmpty();
    }
    /// What a refusal tells the player: the card's text of the choice for @p cardName, then @p why, or
    /// @ref unsupported when that is empty.
    [[nodiscard]] QString refusalReason(const QString &cardName, const QString &why = {}) const;
    /// One `K:` line of @p face (without the `K:`).
    static EtbChooseSpec parseLine(const QString &line, const CardFace &face);
    /// The face's enters-choose line; a second one is reported as unsupported.
    static EtbChooseSpec parse(const CardFace &face);
};

} // namespace rules

#endif
