// Phasing: Imprinted cleanup when a card phases out: Phasing: Imprinted cleanup when a card phases out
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

TEST(PhasingImprintSpecTest, ImprintedDefinedStaysSupported)
{
    // The phasing cleanup is server-side; the script forms that read an imprint are unchanged.
    EXPECT_TRUE(supported("ChangeZone | Defined$ Imprinted | Origin$ Exile | Destination$ Hand"));
}
