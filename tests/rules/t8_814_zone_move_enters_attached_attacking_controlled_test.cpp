// RememberTokens$ on a Token link that makes its token attached: the token is remembered for the next link.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(T8ZoneMoveEntersAttachedTest, AttachedTokenMayRememberItself)
{
    EXPECT_TRUE(supported("Token | TokenScript$ role_monster | AttachedTo$ Targeted | ValidTgts$ Creature.YouCtrl | "
                          "RememberTokens$ True | SubAbility$ DBClean",
                          "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True"));
}

TEST(T8ZoneMoveEntersAttachedTest, AttachedTokenStillRefusesTappedAndImprint)
{
    EXPECT_FALSE(supported("Token | TokenScript$ role_monster | AttachedTo$ Targeted | ValidTgts$ Creature | "
                           "TokenTapped$ True"));
    EXPECT_FALSE(supported("Token | TokenScript$ role_monster | AttachedTo$ Targeted | ValidTgts$ Creature | "
                           "ImprintTokens$ True"));
}

// Forum Filibuster shape: a targeted graveyard return attached to the token a delayed trigger remembers.
TEST(T8ZoneMoveEntersAttachedTest, TargetedReturnAttachesToTheRememberedToken)
{
    EXPECT_TRUE(supported("ChangeZone | ValidTgts$ Aura.YouOwn,Equipment.YouOwn | TargetMin$ 0 | TargetMax$ 1 | "
                          "Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ DelayTriggerRememberedLKI"));
}

TEST(T8ZoneMoveEntersAttachedTest, TargetedReturnStillRefusesUnknownHost)
{
    EXPECT_FALSE(supported("ChangeZone | ValidTgts$ Aura.YouOwn | Origin$ Graveyard | Destination$ Battlefield | "
                           "AttachedTo$ Bogus Host"));
}

// The whole upkeep trigger: a token, then a reflexive trigger whose targeted return attaches to that token.
TEST(T8ZoneMoveEntersAttachedTest, UpkeepTriggerWithAReflexiveAttachedReturnIsSupported)
{
    const QString text = QStringLiteral(
        "Name:Test Filibuster\nManaCost:3 W W\nTypes:Enchantment\n"
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken\n"
        "SVar:TrigToken:DB$ Token | TokenScript$ wb_2_1_inkling_flying | RememberOriginalTokens$ True | "
        "TokenOwner$ You | SubAbility$ DBImm\n"
        "SVar:DBImm:DB$ ImmediateTrigger | TriggerAmount$ Remembered$Amount | RememberObjects$ Remembered | "
        "RememberEach$ True | Execute$ TrigReturn | SubAbility$ DBCleanup\n"
        "SVar:TrigReturn:DB$ ChangeZone | ValidTgts$ Aura.YouOwn,Equipment.YouOwn | TargetMin$ 0 | TargetMax$ 1 | "
        "Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ DelayTriggerRememberedLKI\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    const CardScript script = CardScript::parse(text);
    const FaceSupport s = checkSupport(script.faces[0]);
    EXPECT_TRUE(s.abilities.size() >= 1);
    for (const AbilitySupport &a : s.abilities) {
        EXPECT_TRUE(a.supported) << a.reasons.join(QLatin1Char(',')).toStdString();
    }
}
