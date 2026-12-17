// CE6: effects end when a remembered card moves or a step begins (25 cards).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &spell, const QString &svars)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Instant\nA:SP$ ") + spell + QLatin1Char('\n') + svars;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    if (s.abilities.size() != 1) {
        return {QStringLiteral("abilities:%1").arg(s.abilities.size())};
    }
    return s.abilities[0].reasons;
}

const QString kExile =
    QStringLiteral("SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n");

QStringList leaveReasons(const QString &set, const QString &validCard, const QString &trigExtra = QString())
{
    const QString spell = QStringLiteral("Effect | ValidTgts$ Creature | ") + set +
                          QStringLiteral(" | Triggers$ OutOfSight | ReplacementEffects$ Dazzle");
    const bool imprints = set.contains(QLatin1String("Imprint"));
    const bool remembers = set.contains(QLatin1String("Remember"));
    const QString held = imprints && remembers ? QStringLiteral("Creature.IsImprinted+IsRemembered")
                         : imprints            ? QStringLiteral("Card.IsImprinted")
                                               : QStringLiteral("Card.IsRemembered");
    const QString svars =
        QStringLiteral("SVar:OutOfSight:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ ") +
        validCard + trigExtra + QStringLiteral(" | Execute$ ExileEffect | Static$ True\n") + kExile +
        QStringLiteral("SVar:Dazzle:Event$ DamageDone | ValidTarget$ ") + held + QStringLiteral(" | Prevent$ True\n");
    return reasonsOf(spell, svars);
}
} // namespace

TEST(EffectEndTriggerSpecTest, ImprintedCardLeavingEndsTheEffect)
{
    EXPECT_EQ(leaveReasons("ImprintCards$ ThisTargetedCard", "Creature.IsImprinted"), QStringList{});
    EXPECT_EQ(leaveReasons("ImprintCards$ ThisTargetedCard", "Card.IsImprinted"), QStringList{});
}

TEST(EffectEndTriggerSpecTest, RememberedCardLeavingEndsTheEffect)
{
    EXPECT_EQ(leaveReasons("RememberObjects$ Targeted", "Card.IsRemembered"), QStringList{});
}

TEST(EffectEndTriggerSpecTest, BothSetsLeavingEndsTheEffect)
{
    EXPECT_EQ(leaveReasons("RememberObjects$ Targeted | ImprintCards$ ThisTargetedCard",
                           "Card.IsImprinted,Card.IsRemembered"),
              QStringList{});
}

TEST(EffectEndTriggerSpecTest, LeavingFormsTheWatchCannotReadStayManual)
{
    // ExcludedDestinations$ is not "left the battlefield": the matcher would have to read it.
    EXPECT_FALSE(leaveReasons("RememberObjects$ Targeted", "Card.IsRemembered", " | ExcludedDestinations$ Battlefield")
                     .isEmpty());
    // A set the link keeps nothing for.
    EXPECT_FALSE(leaveReasons("ImprintCards$ ThisTargetedCard", "Card.IsRemembered").isEmpty());
    // Any other selector.
    EXPECT_FALSE(leaveReasons("ImprintCards$ ThisTargetedCard", "Creature.IsImprinted+YouCtrl").isEmpty());
    // Origin$ Exile watches a card the effect would have to follow into exile.
    const QString exileOrigin = QStringLiteral(
        "TargetOnly | ValidTgts$ Creature | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | RememberObjects$ Targeted | Triggers$ Gone\n"
        "SVar:Gone:Mode$ ChangesZone | Origin$ Exile | Destination$ Any | ValidCard$ Card.IsRemembered | "
        "Execute$ ExileEffect | Static$ True\n");
    const int nl = exileOrigin.indexOf(QLatin1Char('\n'));
    EXPECT_FALSE(reasonsOf(exileOrigin.left(nl), exileOrigin.mid(nl + 1) + kExile).isEmpty());
}

TEST(EffectEndTriggerSpecTest, EndTriggerNeedsPlainSelfExile)
{
    const QString svars = QStringLiteral(
        "SVar:Gone:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.IsRemembered | "
        "Execute$ Other | Static$ True\n"
        "SVar:Other:DB$ GainLife | LifeAmount$ 1\n");
    EXPECT_FALSE(
        reasonsOf("TargetOnly | ValidTgts$ Creature | SubAbility$ DBEffect",
                  svars + QStringLiteral("SVar:DBEffect:DB$ Effect | RememberObjects$ Targeted | Triggers$ Gone\n"))
            .isEmpty());
}

TEST(EffectEndTriggerSpecTest, UntapStepOfARememberedPlayerEndsTheEffect)
{
    const QString svars =
        QStringLiteral(
            "SVar:Gone:Mode$ Phase | Phase$ Untap | ValidPlayer$ Player.IsRemembered | TriggerZones$ Command | "
            "Static$ True | Execute$ ExileEffect\n") +
        kExile;
    for (const char *target : {"Player", "Opponent"}) {
        EXPECT_EQ(reasonsOf(QStringLiteral("Effect | ValidTgts$ %1 | RememberObjects$ Targeted | Triggers$ Gone | "
                                           "Duration$ Permanent")
                                .arg(QLatin1String(target)),
                            svars),
                  QStringList{})
            << target;
    }
}

TEST(EffectEndTriggerSpecTest, UntapStepOfTheRememberedCardsControllerStaysManual)
{
    // Player.controlsCard.IsRemembered needs the turn player's board read; not part of this slice.
    const QString svars = QStringLiteral("SVar:Gone:Mode$ Phase | Phase$ Untap | ValidPlayer$ "
                                         "Player.controlsCard.IsRemembered | TriggerZones$ Command "
                                         "| Static$ True | Execute$ ExileEffect\n") +
                          kExile;
    EXPECT_FALSE(reasonsOf("Effect | ValidTgts$ Creature | RememberObjects$ Targeted | ExileOnMoved$ Battlefield | "
                           "Triggers$ Gone | Duration$ Permanent",
                           svars)
                     .isEmpty());
}
