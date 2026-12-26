// t8-837: mana abilities whose SubAbility$ rider is read. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\n") + QString::fromLatin1(body) + '\n';
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
} // namespace

TEST(T8837ManaWords, EndOfTurnSacrificeRiderOnAManaAbilityIsRead)
{
    // Farrelite Priest / Initiates of the Ebon Hand: Add {W}; at the fourth activation, sacrifice at the next end step.
    EXPECT_EQ(
        reasonsOf("A:AB$ Mana | Cost$ 1 | Produced$ W | SubAbility$ DBDelay\n"
                  "SVar:DBDelay:DB$ EndOfTurn | Defined$ Self | AtEOT$ Sacrifice | ConditionActivationLimit$ GE4"),
        QStringList{});
}
