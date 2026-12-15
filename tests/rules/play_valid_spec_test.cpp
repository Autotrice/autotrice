// Play: Valid$ pools and nothing-remembered handling.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList{"none"} : s.abilities[0].reasons;
}

bool refused(const char *ability, const char *reason)
{
    return reasonsOf(ability).contains(QLatin1String(reason));
}
} // namespace

TEST(PlayValidSpecTest, ZonePoolsOfOwnHandGraveyardExileStayAutomated)
{
    EXPECT_TRUE(
        reasonsOf("Play | Valid$ Card.YouOwn | ValidZone$ Hand | ValidSA$ Spell | WithoutManaCost$ True").isEmpty());
    EXPECT_TRUE(
        reasonsOf("Play | Valid$ Card.YouOwn | ValidZone$ Graveyard,Exile | ValidSA$ Spell | WithoutManaCost$ True")
            .isEmpty());
}

TEST(PlayValidSpecTest, PoolNamingAnotherPlayersCardsStaysRefused)
{
    EXPECT_TRUE(
        refused("Play | Valid$ Card | ValidZone$ Hand | ValidSA$ Spell | WithoutManaCost$ True", "param:Play.Valid"));
    // a library pool hides its order
    EXPECT_TRUE(refused("Play | Valid$ Card.YouOwn | ValidZone$ Library | ValidSA$ Spell | WithoutManaCost$ True",
                        "param:Play.Valid"));
}

TEST(PlayValidSpecTest, ImprintedExiledWithSourcePoolIsAutomated)
{
    // Isochron Scepter shape
    EXPECT_TRUE(reasonsOf("Play | Valid$ Card.IsImprinted+ExiledWithSource | ValidZone$ Exile | Amount$ All | "
                          "WithoutManaCost$ True | ValidSA$ Spell | Optional$ True | CopyCard$ True")
                    .isEmpty());
}

TEST(PlayValidSpecTest, RememberedPlayWithoutProducerIsRefused)
{
    EXPECT_TRUE(refused("Play | Defined$ Remembered | WithoutManaCost$ True", "param:Play.nothing-remembered"));
}

TEST(PlayValidSpecTest, RememberedPlayAfterProducerIsAutomated)
{
    EXPECT_TRUE(reasonsOf("ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | Hidden$ True | "
                          "Mandatory$ True | RememberChanged$ True | SubAbility$ DBPlay",
                          "SVar:DBPlay:DB$ Play | Defined$ Remembered | WithoutManaCost$ True")
                    .isEmpty());
}
