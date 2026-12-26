// t8-907: a ChangeZone of a Defined card with `DefinedPlayer$ You` and a targeted opponent that only pays the
// UnlessCost (Athreos, God of Passage; Pia's Revolution). Scripts are made-up cards with the same shapes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList refusals(const QString &abilityLine)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1 B\nTypes:Enchantment\n"
                       "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                       "ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigReturn\n"
                       "SVar:TrigReturn:") +
        abilityLine + QStringLiteral("\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out = s.vetoReasons;
    for (const auto &a : s.abilities) {
        out.append(a.reasons);
    }
    return out;
}

const QString kShape = QStringLiteral("DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | "
                                      "Destination$ Hand | UnlessCost$ %1 | UnlessPayer$ Targeted | "
                                      "ValidTgts$ Opponent | IsCurse$ True | Hidden$ True | DefinedPlayer$ You");
} // namespace

TEST(ChangeZoneDefinedYouUnlessPayer, PayLifeShapeIsSupported)
{
    EXPECT_EQ(refusals(kShape.arg(QStringLiteral("PayLife<3>"))), QStringList{});
}

TEST(ChangeZoneDefinedYouUnlessPayer, DamageYouShapeIsSupported)
{
    EXPECT_EQ(refusals(kShape.arg(QStringLiteral("DamageYou<3>"))), QStringList{});
}

TEST(ChangeZoneDefinedYouUnlessPayer, ADefinedPlayerOtherThanYouStaysRefused)
{
    QString line = kShape.arg(QStringLiteral("PayLife<3>"));
    line.replace(QStringLiteral("DefinedPlayer$ You"), QStringLiteral("DefinedPlayer$ Targeted"));
    EXPECT_NE(refusals(line), QStringList{});
}
