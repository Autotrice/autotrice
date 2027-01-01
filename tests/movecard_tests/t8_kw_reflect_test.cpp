/** @file t8_kw_reflect_test.cpp
 *  @brief Reflect (`K:Reflect:<cost>`): "as this enters, each opponent may pay the cost; when they do, they create a
 *  token copy of it that lacks this ability" reads as an enter trigger with an opponent-paid copy.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_automation.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using namespace rules;

namespace
{
const char *kLotus = "Name:Test Lotus\n"
                     "ManaCost:0\n"
                     "Types:Artifact\n"
                     "K:Reflect:0\n"
                     "A:AB$ Mana | Cost$ T Exile<1/CARDNAME> | Produced$ Any | Amount$ 3\n"
                     "Oracle:Reflect {0}\n";
} // namespace

TEST(T8KwReflect, KeywordRowIsRead)
{
    bool found = false;
    for (const KeywordAutomation &row : keywordAutomationTable()) {
        if (row.family == QLatin1String("Reflect")) {
            found = true;
            EXPECT_EQ(row.kind, KeywordKind::Read);
        }
    }
    EXPECT_TRUE(found);
}

TEST(T8KwReflect, BecomesAnOpponentPaidTokenCopyTrigger)
{
    const CardScript script = CardScript::parse(QString::fromLatin1(kLotus));
    ASSERT_FALSE(script.faces.isEmpty());
    const CardFace &face = script.faces.first();
    ASSERT_TRUE(face.svars.contains(rules::keywordSVar(u"ReflectCopy")));
    EXPECT_TRUE(face.svars.value(rules::keywordSVar(u"ReflectCopy"))
                    .contains(QStringLiteral("RepeatPlayers$ Player.Opponent")));
    const QString copy = face.svars.value(rules::keywordSVar(u"ReflectCopyOne"));
    EXPECT_TRUE(copy.contains(QStringLiteral("CopyPermanent"))) << copy.toStdString();
    EXPECT_TRUE(copy.contains(QStringLiteral("UnlessCost$ 0"))) << copy.toStdString();
    EXPECT_TRUE(copy.contains(QStringLiteral("UnlessPayer$ Player.IsRemembered"))) << copy.toStdString();
    EXPECT_TRUE(copy.contains(QStringLiteral("Controller$ Player.IsRemembered"))) << copy.toStdString();
    EXPECT_TRUE(copy.contains(QStringLiteral("UnlessSwitched$ True"))) << copy.toStdString();
    EXPECT_TRUE(copy.contains(QStringLiteral("RemoveKeywords$ Reflect"))) << copy.toStdString();
    bool trigger = false;
    for (const ScriptAbility &t : face.triggers) {
        trigger |= t.param(QStringLiteral("Execute")) == rules::keywordSVar(u"ReflectCopy") &&
                   t.param(QStringLiteral("Destination")) == QLatin1String("Battlefield");
    }
    EXPECT_TRUE(trigger);
}

TEST(T8KwReflect, ScriptIsSupported)
{
    const CardScript script = CardScript::parse(QString::fromLatin1(kLotus));
    ASSERT_FALSE(script.faces.isEmpty());
    const FaceSupport support = checkSupport(script.faces.first());
    EXPECT_FALSE(support.vetoed);
    for (const AbilitySupport &a : support.abilities) {
        EXPECT_TRUE(a.reasons.isEmpty()) << a.reasons.join(',').toStdString();
    }
    for (const KeywordSupport &k : support.keywordLines) {
        EXPECT_TRUE(k.reasons.isEmpty()) << k.reasons.join(',').toStdString();
    }
}

TEST(T8KwReflect, RemoveKeywordsReflectStripsParameterisedKeyword)
{
    EXPECT_TRUE(keywordRemovalMatches(QStringLiteral("Reflect"), QStringLiteral("Reflect:0")));
    EXPECT_TRUE(keywordRemovalMatches(QStringLiteral("Reflect"), QStringLiteral("Reflect:{1}")));
    EXPECT_FALSE(keywordRemovalMatches(QStringLiteral("Reflect"), QStringLiteral("Flying")));
}
