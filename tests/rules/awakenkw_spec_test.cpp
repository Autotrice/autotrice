// Awaken keyword: `K:Awaken:<N>:<cost>` is an optional additional cost that puts N +1/+1 counters on a land you control
// and animates it. Scripts are made-up cards.

#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport check(const char *text)
{
    return checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
}

QStringList awakenReasons(const FaceSupport &s)
{
    for (const KeywordSupport &k : s.keywordLines) {
        if (k.family == QLatin1String("Awaken")) {
            return k.reasons;
        }
    }
    return {QStringLiteral("no Awaken line")};
}

bool abilitiesSupported(const FaceSupport &s)
{
    for (const AbilitySupport &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return !s.abilities.isEmpty();
}
} // namespace

TEST(AwakenkwSpecTest, ExpandsIntoKickerAndKickedLinks)
{
    const CardScript script =
        CardScript::parse("Name:Test\nManaCost:1 U\nTypes:Sorcery\nK:Awaken:3:5 U\nA:SP$ Draw | NumCards$ 2\n");
    const CardFace &face = script.faces[0];
    EXPECT_TRUE(face.keywords.contains(QStringLiteral("Awaken:3:5 U")));
    const auto awakenCost = std::find_if(face.statics.begin(), face.statics.end(), [](const ScriptAbility &s) {
        return s.api == QLatin1String("AlternativeCost");
    });
    ASSERT_NE(awakenCost, face.statics.end());
    EXPECT_EQ(awakenCost->param("Cost"), QStringLiteral("5 U"));
    EXPECT_EQ(awakenCost->param("Awaken"), QStringLiteral("True"));
    EXPECT_EQ(face.abilities[0].param("SubAbility"), rules::keywordSVar(u"AwakenCounters"));
    const ScriptAbility counters = ScriptAbility::parse(face.svars.value("__kw_AwakenCounters"));
    EXPECT_EQ(counters.api, QStringLiteral("PutCounter"));
    EXPECT_EQ(counters.param("CounterNum"), QStringLiteral("3"));
    EXPECT_EQ(counters.param("ValidTgts"), QStringLiteral("Land.YouCtrl"));
    const ScriptAbility animate = ScriptAbility::parse(face.svars.value("__kw_AwakenAnimate"));
    EXPECT_EQ(animate.api, QStringLiteral("Animate"));
    EXPECT_EQ(animate.param("Duration"), QStringLiteral("Permanent"));
}

TEST(AwakenkwSpecTest, SupportedAfterAMultiLinkChain)
{
    const FaceSupport s =
        check("Name:Test\nManaCost:1 U\nTypes:Sorcery\nK:Awaken:4:5 U\n"
              "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | LifeAmount$ 2\n");
    EXPECT_TRUE(awakenReasons(s).isEmpty()) << awakenReasons(s).join(",").toStdString();
    EXPECT_TRUE(abilitiesSupported(s));
}

TEST(AwakenkwSpecTest, SupportedAfterATargetedSpell)
{
    const FaceSupport s = check("Name:Test\nManaCost:1 U\nTypes:Instant\nK:Awaken:3:5 U\n"
                                "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | NumDef$ +1\n");
    EXPECT_TRUE(awakenReasons(s).isEmpty());
    EXPECT_TRUE(abilitiesSupported(s));
}

TEST(AwakenkwSpecTest, UnreadableShapesStayManual)
{
    for (const char *keyword : {"K:Awaken:X:5 U", "K:Awaken:0:5 U", "K:Awaken:3", "K:Awaken:3:",
                                "K:Awaken:3:Sac<1/Land>", "K:Awaken:3:5 U:extra", "K:Awaken:3:5 U | Foo$ Bar"}) {
        const QByteArray text =
            QByteArray("Name:Test\nManaCost:1 U\nTypes:Sorcery\n") + keyword + "\nA:SP$ Draw | NumCards$ 2\n";
        const FaceSupport s = check(text.constData());
        EXPECT_FALSE(awakenReasons(s).isEmpty()) << keyword;
    }
}

TEST(AwakenkwSpecTest, WithAnotherKickerOrNoSpellStaysManual)
{
    EXPECT_FALSE(awakenReasons(check("Name:Test\nManaCost:1 U\nTypes:Sorcery\nK:Awaken:3:5 U\nK:Kicker:2\n"
                                     "A:SP$ Draw | NumCards$ 2\n"))
                     .isEmpty());
    EXPECT_FALSE(
        awakenReasons(check("Name:Test\nManaCost:1 U\nTypes:Creature Bear\nPT:1/1\nK:Awaken:3:5 U\n")).isEmpty());
}
