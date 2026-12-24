// T5A-TOKEN-PARAMS: the Token params left in the long tail. A Token that remembers the tokens it makes
// (RememberTokens$ / RememberOriginalTokens$) is read when every later link that reads them is one the resolve can
// plan on the real tokens after the pause, a reflexive trigger included. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QString reasons(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const auto &a : s.abilities) {
        all.append(a.reasons);
    }
    return all.join(QStringLiteral(","));
}

bool supported(const char *ability, const char *extra = "")
{
    return reasons(ability, extra).isEmpty();
}

/// The chain a Token link remembering its tokens hands them to: an ImmediateTrigger reading `Remembered`.
const char *kReflexiveTail = "SVar:DBImm:DB$ ImmediateTrigger | RememberObjects$ Remembered | Execute$ TrigGain\n"
                             "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
                             "SVar:X:TriggerRemembered$CardPower\n";
} // namespace

TEST(T5TokenParams, RememberOriginalTokensFeedsAReflexiveTrigger)
{
    // The tokens don't exist while the chain is planned; the resolve pauses, makes them, and plans the
    // ImmediateTrigger on the real board (immediate_trigger_handler reads Remembered from there).
    EXPECT_TRUE(supported("SP$ Token | TokenScript$ g_1_1_saproling | RememberOriginalTokens$ True | "
                          "SubAbility$ DBImm",
                          kReflexiveTail));
}

TEST(T5TokenParams, RememberTokensFeedsAReflexiveTrigger)
{
    EXPECT_TRUE(supported("SP$ Token | TokenScript$ g_1_1_saproling | RememberTokens$ True | SubAbility$ DBImm",
                          kReflexiveTail));
}

TEST(T5TokenParams, RememberingStaysManualWhenALaterLinkCantBePlannedOnTheTokens)
{
    // Manifest isn't one of the links the resumed segment can plan against the made tokens.
    EXPECT_TRUE(reasons("SP$ Token | TokenScript$ g_1_1_saproling | RememberTokens$ True | SubAbility$ D",
                        "SVar:D:DB$ Manifest | Defined$ Remembered\n")
                    .contains(QStringLiteral("token-param:Token.RememberTokens")));
}

TEST(T5TokenParams, RememberSourceIsReadAndAnUnknownValueStaysManual)
{
    // #2942: the token remembers the permanent that made it, so the token's own static can read its counters.
    EXPECT_TRUE(supported("AB$ Token | Cost$ 1 | TokenScript$ g_x_x_saproling | RememberSource$ True"))
        << reasons("AB$ Token | Cost$ 1 | TokenScript$ g_x_x_saproling | RememberSource$ True").toStdString();
    EXPECT_TRUE(reasons("AB$ Token | Cost$ 1 | TokenScript$ g_x_x_saproling | RememberSource$ Maybe")
                    .contains(QStringLiteral("token-param:Token.RememberSource")));
}

TEST(T5TokenParams, AFalseRememberFlagChangesNothing)
{
    EXPECT_TRUE(supported("SP$ Token | TokenScript$ g_1_1_saproling | RememberOriginalTokens$ False"));
    EXPECT_TRUE(supported("SP$ Token | TokenScript$ g_1_1_saproling | RememberTokens$ False"));
}
