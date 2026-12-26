// T8-105: an Animate's `staticAbilities$` grants. Scripts are made-up cards.

#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *ability, const char *svars)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Creature Bear\nPT:1/1\nA:") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(svars);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
bool grantRefused(const QStringList &reasons)
{
    for (const QString &r : reasons) {
        if (r.startsWith(QLatin1String("grants:staticAbilities"))) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST(T8105, CantSacrificeGrantedToTheReceiverIsRead)
{
    EXPECT_FALSE(
        grantRefused(reasonsOf("SP$ Animate | ValidTgts$ Creature | staticAbilities$ SCantSac | Duration$ Permanent",
                               "SVar:SCantSac:Mode$ CantSacrifice | ValidCard$ Card.Self | Description$ x\n")));
    EXPECT_FALSE(grantRefused(
        reasonsOf("SP$ Animate | ValidTgts$ Creature | staticAbilities$ SCantSac | Duration$ UntilTheEndOfYourNextTurn",
                  "SVar:SCantSac:Mode$ CantSacrifice | ValidCard$ Card.Self | Description$ x\n")));
}

TEST(T8105, CantSacrificeOfOtherCardsStaysManual)
{
    EXPECT_TRUE(grantRefused(reasonsOf("SP$ Animate | ValidTgts$ Creature | staticAbilities$ SCantSac",
                                       "SVar:SCantSac:Mode$ CantSacrifice | ValidCause$ Triggered.YouCtrl\n")));
    EXPECT_TRUE(grantRefused(reasonsOf("SP$ Animate | ValidTgts$ Creature | staticAbilities$ SCantSac",
                                       "SVar:SCantSac:Mode$ CantSacrifice | ValidCard$ Creature.YouCtrl\n")));
}

TEST(T8105, OnlyTheYourTurnConditionIsRead)
{
    // Restless Spire: "during your turn" is read since #4055, as a keyword that counts on its controller's turn only.
    EXPECT_FALSE(grantRefused(
        reasonsOf("AB$ Animate | Cost$ U R | Defined$ Self | Power$ 2 | Toughness$ 1 | staticAbilities$ STFirstStrike",
                  "SVar:STFirstStrike:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ First Strike | Condition$ "
                  "PlayerTurn\n")));
    // Any other condition would apply all the time if read as a plain buff.
    EXPECT_TRUE(grantRefused(
        reasonsOf("AB$ Animate | Cost$ U R | Defined$ Self | Power$ 2 | Toughness$ 1 | staticAbilities$ STFirstStrike",
                  "SVar:STFirstStrike:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ First Strike | Condition$ "
                  "NotPlayerTurn\n")));
}
