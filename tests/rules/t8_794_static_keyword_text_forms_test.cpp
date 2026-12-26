// T8-794: an Effect's static grants a `Prevent all [combat] damage that would be dealt by CARDNAME.` sentence
// (Hunter's Ambush, Undergrowth, Shieldmage Elder). The server reads the granted sentence like a Pump's. Made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport support(const char *keyword, const char *affected = "Creature.nonGreen")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2 G\nTypes:Instant\n"
                                        "A:SP$ Effect | StaticAbilities$ KWPump\n"
                                        "SVar:KWPump:Mode$ Continuous | AffectedZone$ Battlefield | Affected$ ") +
                         QString::fromLatin1(affected) + QStringLiteral(" | AddKeyword$ ") +
                         QString::fromLatin1(keyword) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}
} // namespace

TEST(T8794StaticKeywordTextForms, EffectGrantsOfThePreventSentencesAreSupported)
{
    for (const char *keyword : {"Prevent all combat damage that would be dealt by CARDNAME.",
                                "Prevent all damage that would be dealt by CARDNAME.",
                                "Prevent all damage that would be dealt to CARDNAME."}) {
        const FaceSupport s = support(keyword);
        ASSERT_EQ(s.abilities.size(), 1) << keyword;
        EXPECT_TRUE(s.abilities[0].supported) << keyword << ": " << s.abilities[0].reasons.join(',').toStdString();
    }
}

TEST(T8794StaticKeywordTextForms, OtherDottedKeywordsStayManual)
{
    const FaceSupport s = support("Prevent all damage that would be dealt by somebody else.");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
}

TEST(T8794StaticKeywordTextForms, BattlefieldAndStackGrantIsReadAsAStackGrant)
{
    const ZoneKeywordGrant g = ZoneKeywordGrant::parse(ScriptAbility::parse(QStringLiteral(
        "Mode$ Continuous | Affected$ Card.IsRemembered | AffectedZone$ Battlefield,Stack | AddKeyword$ Prevent all "
        "damage that would be dealt by CARDNAME.")));
    EXPECT_TRUE(g.present);
    EXPECT_TRUE(g.stack);
    EXPECT_TRUE(effectStackKeywordGrantSupported(g));
}
