// T8-411-ATTACH-AND-TRANSFORM-REPLACEMENTS: `Event$ Attached` replacements whose body is a colour choice (Sanctuary
// Blade shape). The choice rides on the Equip ability as its follow-up link. Made-up cards only.

#include <gtest/gtest.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kBlade = "Name:Test Blade\nManaCost:2\nTypes:Artifact Equipment\n"
                     "R:Event$ Attached | ValidCard$ Card.Self | ValidTarget$ Creature | ReplaceWith$ ChooseColor | "
                     "ActiveZones$ Battlefield | Description$ As CARDNAME becomes attached to a creature, choose a "
                     "color.\n"
                     "SVar:ChooseColor:DB$ ChooseColor | Defined$ You\n"
                     "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 2 | AddKeyword$ "
                     "Protection:Card.ChosenColor:chosenColor\n"
                     "K:Equip:3\n";

CardFace parseFace(const QString &text)
{
    return CardScript::parse(text).faces[0];
}
} // namespace

TEST(T8_411AttachReplacements, AttachedChooseColorIsRead)
{
    const CardFace face = parseFace(QString::fromLatin1(kBlade));
    ASSERT_EQ(face.replacements.size(), 1);
    const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements[0]);
    EXPECT_EQ(spec.kind, ReplacementSpec::AttachedChooseColorLine) << spec.reason().toStdString();
    EXPECT_TRUE(spec.isApplied());
    EXPECT_EQ(ReplacementSpec::attachedChooseColorSvar(face), "ChooseColor");
}

TEST(T8_411AttachReplacements, EquipAbilityDoesNotCarryTheChoice)
{
    // The attach handler hooks the attach itself; the equip ability stays a plain Attach.
    const CardFace face = parseFace(QString::fromLatin1(kBlade));
    ScriptAbility equip;
    ASSERT_TRUE(AttachSpec::activatedAbility(face, int(face.abilities.size()), equip));
    EXPECT_FALSE(equip.has(QStringLiteral("SubAbility")));
    EXPECT_EQ(equip.api, "Attach");
}

TEST(T8_411AttachReplacements, WithoutEquipTheLineStaysUnsupported)
{
    // No Equip keyword: nothing would run the choice.
    QString text = QString::fromLatin1(kBlade);
    text.remove(QStringLiteral("K:Equip:3\n"));
    const CardFace face = parseFace(text);
    EXPECT_EQ(ReplacementSpec::parse(face, face.replacements[0]).kind, ReplacementSpec::Unsupported);
}

TEST(T8_411AttachReplacements, AnotherWayToAttachKeepsTheLineUnsupported)
{
    const QString text = QString::fromLatin1(kBlade) +
                         QStringLiteral("T:Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | "
                                        "Execute$ TrigAttach\nSVar:TrigAttach:DB$ Attach | Defined$ Targeted\n");
    const CardFace face = parseFace(text);
    EXPECT_EQ(ReplacementSpec::parse(face, face.replacements[0]).kind, ReplacementSpec::Unsupported);
}

TEST(T8_411AttachReplacements, ABodyThatAsksMoreIsNotRead)
{
    QString text = QString::fromLatin1(kBlade);
    text.replace(QStringLiteral("DB$ ChooseColor | Defined$ You"),
                 QStringLiteral("DB$ ChooseColor | Defined$ You | Random$ True"));
    const CardFace face = parseFace(text);
    EXPECT_EQ(ReplacementSpec::parse(face, face.replacements[0]).kind, ReplacementSpec::Unsupported);
}

TEST(T8_411AttachReplacements, BladeFaceIsSupported)
{
    const FaceSupport s = checkSupport(parseFace(QString::fromLatin1(kBlade)));
    EXPECT_FALSE(s.vetoedByReplacement);
    EXPECT_TRUE(s.vetoReasons.isEmpty()) << s.vetoReasons.join(QLatin1Char(',')).toStdString();
    for (const auto &ability : s.abilities) {
        EXPECT_TRUE(ability.supported);
    }
}
