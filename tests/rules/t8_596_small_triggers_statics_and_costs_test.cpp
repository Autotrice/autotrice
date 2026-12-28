// t8-596: small triggers, statics and costs. Each test runs a script through checkSupport and states whether the
// card is playable; the scripts are copies of the Forge ones for the cards named in each test.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/land_play_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
/// Empty when every ability, static and trigger of the face is supported; else the reasons found.
QString whyNot(const QString &script)
{
    const CardScript parsed = CardScript::parse(script);
    const FaceSupport s = checkSupport(parsed.faces[0]);
    QStringList out = s.vetoReasons;
    for (const AbilitySupport &a : s.abilities) {
        if (!a.supported) {
            out += a.reasons;
        }
    }
    return out.join(QLatin1Char(','));
}
} // namespace

// Conjurer's Ban: the Effect's `CantPlayLand | ValidCard$ Card.NamedCard` forbids only the chosen name.
TEST(T8_596, ConjurersBanNamedLandLockIsSupported)
{
    const QString why = whyNot(
        QStringLiteral("Name:Test Ban\nManaCost:W B\nTypes:Sorcery\n"
                       "A:SP$ NameCard | Defined$ You | SubAbility$ DBEffect | AILogic$ MostProminentInHumanDeck\n"
                       "SVar:DBEffect:DB$ Effect | StaticAbilities$ STCantCast,STCantPlayLand | SubAbility$ DBDraw | "
                       "Duration$ UntilYourNextTurn\n"
                       "SVar:STCantCast:Mode$ CantBeCast | ValidCard$ Card.NamedCard | Description$ x\n"
                       "SVar:STCantPlayLand:Mode$ CantPlayLand | ValidCard$ Card.NamedCard\n"
                       "SVar:DBDraw:DB$ Draw\n"));
    EXPECT_TRUE(why.isEmpty()) << why.toStdString();
}

TEST(T8_596, NamedLandLockIsReadOnlyFromAnEffect)
{
    const ScriptAbility line = ScriptAbility::parse(QStringLiteral("Mode$ CantPlayLand | ValidCard$ Card.NamedCard"));
    EXPECT_FALSE(LandPlayStatic::parse(line).isSupported()); // a printed static has no chosen name to read
    const LandPlayStatic fromEffect = LandPlayStatic::forEffect(line);
    EXPECT_TRUE(fromEffect.isSupported());
    EXPECT_TRUE(fromEffect.namedCardOnly);
}

TEST(T8_596, OtherLandSelectorsStayManual)
{
    const ScriptAbility line = ScriptAbility::parse(QStringLiteral("Mode$ CantPlayLand | ValidCard$ Card.Basic"));
    EXPECT_FALSE(LandPlayStatic::forEffect(line).isSupported());
}
