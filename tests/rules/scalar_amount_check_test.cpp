// Amass `Num$`, Surveil `Amount$` and Incubate/Manifest/ManifestDread `Amount$` may be an amount the server works out
// when it resolves (an SVar), as Scry's is; one that reads a target or a trigger stays manual. Made-up Forge-syntax
// cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &link, const QString &svar)
{
    const QString text =
        QStringLiteral("Name:Test Amount\nManaCost:2 U\nTypes:Sorcery\nA:SP$ %1\nSVar:X:%2\n").arg(link, svar);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces.value(0));
    QStringList all;
    for (const AbilitySupport &a : s.abilities) {
        all.append(a.reasons);
    }
    return all;
}

const char *kLinks[][2] = {
    {"Amass | Type$ Zombie | Num$ X", "expr:Amass.Num"},
    {"Surveil | Amount$ X", "expr:Surveil.Amount"},
    {"Incubate | Amount$ X", "expr:Incubate.Amount"},
    {"Manifest | Amount$ X", "expr:Manifest.Amount"},
};
} // namespace

TEST(ScalarAmountCheckTest, ComputedAmountsAreAccepted)
{
    for (const auto &link : kLinks) {
        EXPECT_TRUE(reasonsOf(QString::fromLatin1(link[0]), QStringLiteral("Count$ValidHand Card.YouCtrl")).isEmpty())
            << link[0];
        EXPECT_TRUE(reasonsOf(QString::fromLatin1(link[0]), QStringLiteral("Number$3/Plus.1")).isEmpty()) << link[0];
        EXPECT_TRUE(reasonsOf(QString::fromLatin1(link[0]), QStringLiteral("Number$2/Minus.2")).isEmpty())
            << link[0]
            << qPrintable(reasonsOf(QString::fromLatin1(link[0]), QStringLiteral("Number$2/Minus.2")).join(','));
    }
}

TEST(ScalarAmountCheckTest, AmountsTheServerCannotReadStayRefused)
{
    for (const auto &link : kLinks) {
        // An unknown count, and a name no SVar defines.
        EXPECT_TRUE(reasonsOf(QString::fromLatin1(link[0]), QStringLiteral("Count$NoSuchThing"))
                        .contains(QString::fromLatin1(link[1])))
            << link[0];
        const QString undefined = QString::fromLatin1(link[0]).replace(QStringLiteral("$ X"), QStringLiteral("$ Y"));
        EXPECT_TRUE(reasonsOf(undefined, QStringLiteral("Number$3")).contains(QString::fromLatin1(link[1])))
            << qPrintable(undefined);
        // A target or trigger amount is not in the context the effect resolves in.
        EXPECT_TRUE(reasonsOf(QString::fromLatin1(link[0]), QStringLiteral("TriggerCount$Amount"))
                        .contains(QString::fromLatin1(link[1])))
            << link[0];
        EXPECT_TRUE(reasonsOf(QString::fromLatin1(link[0]), QStringLiteral("Targeted$CardPower"))
                        .contains(QString::fromLatin1(link[1])))
            << link[0];
    }
}

TEST(ScalarAmountCheckTest, LiteralsAndOtherReasonsAreUnchanged)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral("Amass | Type$ Zombie | Num$ 2"), QStringLiteral("Number$1")).isEmpty());
    EXPECT_TRUE(reasonsOf(QStringLiteral("Amass | Type$ Zombie | Num$ 0"), QStringLiteral("Number$1"))
                    .contains(QStringLiteral("expr:Amass.Num")));
    EXPECT_TRUE(reasonsOf(QStringLiteral("Surveil | Amount$ 21"), QStringLiteral("Number$1"))
                    .contains(QStringLiteral("cap:Surveil.Amount")));
    EXPECT_TRUE(reasonsOf(QStringLiteral("Manifest | Amount$ 0"), QStringLiteral("Number$1"))
                    .contains(QStringLiteral("expr:Manifest.Amount")));
    // Still no targets on Amass, and the Amass type is still required.
    EXPECT_TRUE(
        reasonsOf(QStringLiteral("Amass | Type$ Zombie | Num$ X | ValidTgts$ Creature"), QStringLiteral("Number$2"))
            .contains(QStringLiteral("targets:Amass")));
    EXPECT_TRUE(reasonsOf(QStringLiteral("Amass | Num$ X"), QStringLiteral("Number$2"))
                    .contains(QStringLiteral("param:Amass.Type")));
}
