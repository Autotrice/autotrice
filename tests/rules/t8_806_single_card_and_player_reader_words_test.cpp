// t8-806: `RemoveCounter | Defined$ Opponent` (Final Act) and `TriggeredCard.sharesControllerWith` (Tectonic
// Instability). Support-level checks on made-up scripts.

#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *abilities)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + QString::fromLatin1(abilities);
    QStringList out;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    for (const auto &a : s.abilities) {
        out.append(a.reasons);
    }
    return out;
}
} // namespace

TEST(T8806Test, RemoveCounterDefinedOpponentIsRead)
{
    const QStringList reasons =
        reasonsOf("A:SP$ RemoveCounter | CounterType$ All | CounterNum$ All | Defined$ Opponent\n");
    std::cerr << "error: R " << reasons.join(QLatin1Char(',')).toStdString() << "\n";
    EXPECT_TRUE(reasons.isEmpty());
}

TEST(T8806Test, RemoveCounterDefinedOtherPlayersStayManual)
{
    EXPECT_FALSE(reasonsOf("A:SP$ RemoveCounter | CounterType$ All | CounterNum$ All | Defined$ Targeted\n").isEmpty());
    EXPECT_FALSE(reasonsOf("A:SP$ RemoveCounter | CounterType$ P1P1 | CounterNum$ 1 | Defined$ Opponent\n").isEmpty());
}

TEST(T8806Test, TriggeredCardSharesControllerWithIsRead)
{
    const QStringList reasons = reasonsOf("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ "
                                          "Land | TriggerZones$ Battlefield | Execute$ TrigTap\n"
                                          "SVar:TrigTap:DB$ TapAll | ValidCards$ "
                                          "TriggeredCard.sharesControllerWith+Land\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
    EXPECT_TRUE(ValidSelector::parse("TriggeredCard.sharesControllerWith+Land").isSupported());
}
