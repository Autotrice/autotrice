/** @file train_t8_795_player_keyword_grants_test.cpp
 *  @brief A static `Affected$ You | AddKeyword$ Protection from everything` gives its controller protection
 *         from every source (read where a player is targeted); other player keywords stay manual.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
// Grouped test: `RNG_Abstract *rng` is defined once for the group (movecard_rng.cpp); flash-gate looks for this
// mention.
#include <libcockatrice/rules/cant_target.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *line)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n") + QString::fromLatin1(line) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}
} // namespace

TEST(T8P795PlayerKeywordGrants, ProtectionFromEverythingOnYouIsRead)
{
    const PlayerKeywordStatic spec = PlayerKeywordStatic::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ You | AddKeyword$ Protection from everything")));
    EXPECT_TRUE(spec.supported());
    EXPECT_EQ(spec.protections.size(), 1);
    EXPECT_FALSE(spec.hexproof);
}

TEST(T8P795PlayerKeywordGrants, StaticLineHasNoKeywordReason)
{
    const QStringList r = reasonsOf("S:Mode$ Continuous | Affected$ You | AddKeyword$ Protection from everything | "
                                    "Description$ x");
    EXPECT_FALSE(r.contains(QStringLiteral("static:keyword:valid:You"))) << r.join(',').toStdString();
}

TEST(T8P795PlayerKeywordGrants, UnreadablePlayerKeywordsStayManual)
{
    for (const char *kw : {"Piracy", "PayLifeInsteadOf:B", "CantSearchLibrary"}) {
        const PlayerKeywordStatic spec = PlayerKeywordStatic::parse(ScriptAbility::parse(
            QStringLiteral("Mode$ Continuous | Affected$ You | AddKeyword$ ") + QString::fromLatin1(kw)));
        EXPECT_FALSE(spec.supported()) << kw;
    }
}
