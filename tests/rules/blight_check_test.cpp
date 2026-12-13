// Blight (`Num$`, `Defined$ You` or `Opponent`) and Amass with a computed amount: what the support check accepts.
// Card text is shortened from the Forge scripts.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOfCard(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces.value(0));
    QStringList all;
    for (const AbilitySupport &a : s.abilities) {
        all.append(a.reasons);
    }
    return all;
}

QStringList reasonsOfLink(const QString &link)
{
    return reasonsOfCard(QStringLiteral("Name:Test Blight\nManaCost:2 B\nTypes:Sorcery\nA:SP$ %1\n").arg(link));
}

const QString kTrigger = QStringLiteral(
    "Name:Test Creature\nManaCost:2 B\nTypes:Creature Goblin\nPT:2/2\n"
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigBlight | "
    "TriggerDescription$ test\nSVar:TrigBlight:%1\n");
} // namespace

TEST(BlightCheckTest, SampleLinesAreSupported)
{
    for (const char *link : {"DB$ Blight | Defined$ You | Num$ 1",                         // Shadow Urchin
                             "DB$ Blight | Num$ 1 | Defined$ You",                         // Sinister Gnarlbark
                             "DB$ Blight | Defined$ Opponent | Num$ 1",                    // High Perfect Morcant
                             "DB$ Blight | Defined$ You | Num$ 2 | UnlessCost$ 2 | UnlessPayer$ You"}) { // Chaos Spewer
        const QStringList reasons = reasonsOfCard(kTrigger.arg(QString::fromLatin1(link)));
        EXPECT_TRUE(reasons.isEmpty()) << link << ": " << qPrintable(reasons.join(','));
    }
}

TEST(BlightCheckTest, OtherFormsStayManual)
{
    EXPECT_FALSE(reasonsOfLink(QStringLiteral("Blight | Num$ 1")).isEmpty());
    EXPECT_FALSE(reasonsOfLink(QStringLiteral("Blight | Num$ 1 | Defined$ Player")).isEmpty());
    EXPECT_FALSE(reasonsOfLink(QStringLiteral("Blight | Num$ 0 | Defined$ You")).isEmpty());
    EXPECT_FALSE(reasonsOfLink(QStringLiteral("Blight | Defined$ You")).isEmpty());
    EXPECT_FALSE(reasonsOfLink(QStringLiteral("Blight | Num$ 1 | Defined$ You | ValidTgts$ Opponent")).isEmpty());
}
