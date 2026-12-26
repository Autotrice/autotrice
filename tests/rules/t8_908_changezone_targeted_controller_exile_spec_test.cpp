// t8-908: ChangeZone `DefinedPlayer$ TargetedController | Chooser$ TargetedController | Optional$ True` to Exile: the
// controller of the targeted card is asked and may exile it. Made-up cards in Forge's syntax; no card names are
// branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList faceReasons(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Human\nPT:2/2\n") + lines;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.append(support.vetoReasons);
    reasons.removeDuplicates();
    return reasons;
}

const char *kOffer = "A:AB$ ChangeZone | Cost$ 1 W | ValidTgts$ Creature.Other | TgtPrompt$ Select another target "
                     "creature | Optional$ True | DefinedPlayer$ TargetedController | Chooser$ TargetedController | "
                     "Origin$ Battlefield | Destination$ Exile";

} // namespace

TEST(T8908TargetedControllerExileSpec, TheTargetedCardsControllerMayExileIt)
{
    const QStringList reasons = faceReasons(QString::fromLatin1(kOffer));
    EXPECT_TRUE(reasons.isEmpty()) << "REASONS[" << reasons.join(QLatin1Char(',')).toStdString() << "]";
}

TEST(T8908TargetedControllerExileSpec, CountersPutOnAsItIsExiled)
{
    const QStringList reasons = faceReasons(QString::fromLatin1(kOffer) + QStringLiteral(" | WithCountersType$ AEGIS"));
    EXPECT_TRUE(reasons.isEmpty()) << "REASONS[" << reasons.join(QLatin1Char(',')).toStdString() << "]";
}

TEST(T8908TargetedControllerExileSpec, AnotherChooserStaysManual)
{
    QString text = QString::fromLatin1(kOffer);
    text.replace(QStringLiteral("Chooser$ TargetedController"), QStringLiteral("Chooser$ Bogus"));
    EXPECT_FALSE(faceReasons(text).isEmpty());
}

TEST(T8908TargetedControllerExileSpec, WithoutValidTgtsStaysManual)
{
    QString text = QString::fromLatin1(kOffer);
    text.replace(QStringLiteral("ValidTgts$ Creature.Other | TgtPrompt$ Select another target creature | "),
                 QString());
    EXPECT_FALSE(faceReasons(text).isEmpty());
}

TEST(T8908TargetedControllerExileSpec, DefinedTargetedStaysManual)
{
    QString text = QString::fromLatin1(kOffer);
    text.replace(QStringLiteral("ValidTgts$ Creature.Other | TgtPrompt$ Select another target creature | "),
                 QStringLiteral("Defined$ Targeted | "));
    EXPECT_FALSE(faceReasons(text).isEmpty());
}
