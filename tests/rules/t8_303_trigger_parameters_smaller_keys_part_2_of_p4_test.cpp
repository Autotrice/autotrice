// t8-303 part 4: Mode$ Attacks TargetMin$/TargetMax$ 1 (the chain's ValidTgts targets) and an inert ValidSource$;
// Mode$ ChangesZone ValidCards$ read as the ValidCard$ typo. Attached TargetRelativeToSource and AbilityTriggered
// ValidSpellAbility need engine facts that do not exist yet and stay refused.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList faceReasons(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Giant\nPT:1/1\n") + lines;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.append(support.vetoReasons);
    reasons.removeDuplicates();
    return reasons;
}

QString attacks(const QString &extra)
{
    return QStringLiteral("T:Mode$ Attacks | ValidCard$ Card.Self | %1 | Execute$ TrigFight\n"
                          "SVar:TrigFight:DB$ Fight | Defined$ Self | ValidTgts$ Creature.DefenderCtrl\n")
        .arg(extra);
}

} // namespace

TEST(T8303Attacks, TargetMinMaxOneIsRead)
{
    const QStringList reasons = faceReasons(attacks(QStringLiteral("TargetMin$ 1 | TargetMax$ 1")));
    EXPECT_FALSE(reasons.join(QLatin1Char(',')).contains(QStringLiteral("Attacks.Target")))
        << reasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8303Attacks, OtherTargetCountsStayRefused)
{
    const QStringList reasons = faceReasons(attacks(QStringLiteral("TargetMin$ 2 | TargetMax$ 3")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("trigger-param:Attacks.TargetMin")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("trigger-param:Attacks.TargetMax")));
}

TEST(T8303Attacks, ValidSourceIsInert)
{
    const QStringList reasons = faceReasons(attacks(QStringLiteral("ValidSource$ Card.OppCtrl")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("trigger-param:Attacks.ValidSource")));
}

TEST(T8303ChangesZone, ValidCardsIsReadAsValidCard)
{
    const QStringList reasons = faceReasons(
        QStringLiteral("T:Mode$ ChangesZone | ValidCards$ Creature.YouCtrl | Destination$ Battlefield | "
                       "TriggerZones$ Battlefield | Execute$ TrigDraw\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("trigger-param:ChangesZone.ValidCards")))
        << reasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8303StillManual, UnbackedKeysStayRefused)
{
    EXPECT_TRUE(faceReasons(QStringLiteral("T:Mode$ Attached | ValidTarget$ Creature | TargetRelativeToSource$ cmcLEX | "
                                           "Execute$ TrigDraw\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n"))
                    .join(QLatin1Char(','))
                    .contains(QStringLiteral("Attached.TargetRelativeToSource")));
}
