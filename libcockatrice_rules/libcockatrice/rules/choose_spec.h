#ifndef COCKATRICE_RULES_CHOOSE_SPEC_H
#define COCKATRICE_RULES_CHOOSE_SPEC_H

#include "card_script.h"

#include <QStringList>

namespace rules
{

/**
 * `ChooseType` / `ChooseColor`: what the player may choose between. Only a closed list can go through the prompt
 * protocol, so a `Type$ Creature` choice is offered from the card scripts (CardScriptLibrary::creatureTypes), `Type$ Card` from the card types and
 * `Type$ Basic Land` from the basic land types, each narrowed by `ValidTypes$` / `InvalidTypes$`; a colour choice
 * from the five colours minus `Exclude$`. Anything else (`AtRandom$`, `Secretly$`, a type read from a zone, free
 * text such as `Type$ Letter`) leaves @ref reasons filled and stays manual. Parameter names are not checked here:
 * the registered check does that with checkLinkParams().
 */
struct ChooseSpec
{
    enum Kind
    {
        Type,
        Color
    };
    Kind kind = Type;
    QStringList options; ///< the values on offer, in display order
    QStringList reasons; ///< why the choice can't be automated (`choose:<why>`); empty when it can

    /// @p creatureTypes is the library's CardScriptLibrary::creatureTypes(), read from the Forge cardsfolder; a
    /// `Type$ Creature` choice with an empty list can't be offered and reports `choose:creature-types-unavailable`.
    /// Null (the support check, which can't see the library) assumes the list exists.
    static ChooseSpec parse(const ScriptAbility &link, const QStringList *creatureTypes = nullptr);
};

/**
 * CHOSEN-STATE: `ChooseCard`, the caster choosing: "choose a creature you control" (`Defined$ You` or
 * none, `ChoiceZone$ Battlefield` or none, or `Hand` for the caster's own cards (CHOOSECARD-HAND), `Choices$ <selector>`, `Amount$` / `MinAmount$` integers, `Mandatory$`).
 * The chosen cards are what later links read as `Defined$ ChosenCard`; they are also kept on the source permanent
 * for later resolves. `RememberChosen$` adds them to the resolve's remembered cards and `ImprintChosen$` imprints
 * them on the source. Libraries, another player's hand, random choices, another player choosing and the rest leave @ref reasons filled.
 */
struct ChooseCardSpec
{
    QString choices;     ///< the `Choices$` selector
    bool fromHand = false; ///< `ChoiceZone$ Hand`: the cards come from the caster's hand
    int amount = 1;      ///< most cards chosen
    int minAmount = -1;  ///< fewest cards chosen; -1 when the script doesn't say (then `Mandatory$` decides)
    bool mandatory = false;
    bool rememberChosen = false;
    bool imprintChosen = false;
    QStringList reasons; ///< why the choice can't be automated; empty when it can

    static ChooseCardSpec parse(const ScriptAbility &link);
};

/// The reasons the registered check gives for a ChooseType / ChooseColor @p link (parameters, who chooses, the list).
QStringList checkChooseLink(const ScriptAbility &link);

/**
 * "As CARDNAME enters, choose a creature type / a color" (PROMPT-S4b): `K:ETBReplacement:Other:<SVar>` where the SVar
 * is a plain `DB$ ChooseType` or `DB$ ChooseColor` that @ref ChooseSpec reads. Other `ETBReplacement:Other` lines
 * (a player, a number, a card) are not this spec's: @ref present stays false for them.
 */
struct EtbChooseSpec
{
    bool present = false;   ///< the line is an enters-choose replacement of ChooseType / ChooseColor
    QString svar;
    ScriptAbility link;     ///< the SVar's ability
    QStringList unsupported; ///< `etbchoose:<why>`; empty when the server can do it

    bool isReadable() const
    {
        return present && unsupported.isEmpty();
    }
    /// One `K:` line of @p face (without the `K:`).
    static EtbChooseSpec parseLine(const QString &line, const CardFace &face);
    /// The face's enters-choose line; a second one is reported as unsupported.
    static EtbChooseSpec parse(const CardFace &face);
};

} // namespace rules

#endif
