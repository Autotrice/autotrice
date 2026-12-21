// t6-defined-key-on-apis-b: second pass over the player-, source- and copy-valued keys an API's parameter set was
// missing. This pass reads a player-valued `DefinedKW$` hint through the shared player reader. Scripts are made-up
// cards (Forge's own scripts are never copied here).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : s.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.append(s.vetoReasons);
    return reasons;
}

QStringList spell(const char *ability, const char *extra = "")
{
    return reasonsOf(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ %1\n%2")
                         .arg(QString::fromLatin1(ability), QString::fromLatin1(extra)));
}

/// One trigger line whose Execute$ chain is @p svar.
QStringList chain(const char *trigger, const char *svar)
{
    return reasonsOf(QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Human\nPT:1/1\nT:Mode$ %1 | Execute$ DB\n"
                                    "SVar:DB:%2\n")
                         .arg(QString::fromLatin1(trigger), QString::fromLatin1(svar)));
}

void expectSupported(const QStringList &reasons)
{
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(QLatin1Char(',')).toStdString();
}
} // namespace

// A triggered hint is read from the trigger's record like any other player key.
TEST(T6DefinedKeyOnApisB, TriggeredPlayerHintIsReadFromTheTrigger)
{
    expectSupported(chain("LifeGained | ValidPlayer$ You",
                          "DB$ Pump | Defined$ Self | "
                          "KW$ Protection:Player.PlayerUID_ChosenPlayerUID:ChosenPlayerName | "
                          "DefinedKW$ TriggeredPlayer"));
}

// PUMP-PARAMS: `DefinedKW$` names the parameter inside `KW$`. The server reads the keyword text itself, so a hint
// the text spells changes nothing; a player-valued hint names who that parameter is, and the shared player reader
// resolves it from the trigger, a target or the chain.
TEST(T6DefinedKeyOnApisB, PlayerHintBesideAParameterizedKeywordIsRead)
{
    // Protection from the chosen player: `You` is resolved by the shared reader, never spelled in the keyword.
    expectSupported(spell("Pump | Defined$ Self | "
                          "KW$ Protection:Player.PlayerUID_ChosenPlayerUID:ChosenPlayerName | DefinedKW$ You"));
    // A player an earlier link of the chain targeted.
    expectSupported(reasonsOf(QStringLiteral(
        "Name:Test\nManaCost:1\nTypes:Sorcery\n"
        "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | "
        "SubAbility$ DB\n"
        "SVar:DB:DB$ Pump | Defined$ Self | "
        "KW$ Protection:Player.PlayerUID_ChosenPlayerUID:ChosenPlayerName | DefinedKW$ TargetedPlayer\n")));
    // With no player in reach the same hint stays manual.
    EXPECT_EQ(spell("Pump | Defined$ Self | "
                    "KW$ Protection:Player.PlayerUID_ChosenPlayerUID:ChosenPlayerName | DefinedKW$ TargetedPlayer"),
              QStringList{"param:Pump.DefinedKW"});
    // A non-player hint the keyword text spells is unchanged.
    expectSupported(spell("Pump | Defined$ Self | KW$ Hexproof:ChosenColor | DefinedKW$ ChosenColor"));
}

// A hint naming neither a player the context supplies nor text inside the keyword may mean another keyword was
// intended: manual.
TEST(T6DefinedKeyOnApisB, UnreadableHintsStayManual)
{
    EXPECT_EQ(spell("Pump | Defined$ Self | KW$ Hexproof:ChosenColor | DefinedKW$ ChosenPlayer"),
              QStringList{"param:Pump.DefinedKW"});
    EXPECT_EQ(spell("Pump | Defined$ Self | KW$ Flying | DefinedKW$ ChosenColor"), QStringList{"param:Pump.DefinedKW"});
    EXPECT_EQ(spell("Pump | Defined$ Self | DefinedKW$ ChosenColor"), QStringList{"param:Pump.DefinedKW"});
}
