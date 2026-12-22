// Continuous static keys (part 2 of 3, part 1 of 4): the Continuous catch-all keys AddColor,
// AddReplacementEffect, AddStaticAbility, AddTrigger and AddType are read when the reader of
// each layer on the line accepts its own keys.
//
// Card scripts are the real Forge ones (Ghoulflesh, Karn, Urban Burgeoning) or made-up cards with
// the same shape. The support check is the one the coverage dump uses: no veto reason means the
// server runs every layer the line changes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList vetoOf(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

QString cardText(const QString &line, const QString &extra = QString())
{
    return QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + line + QLatin1Char('\n') + extra;
}

} // namespace

// --- AddColor beside P/T and types -------------------------------------------------------------

TEST(T8_309ContinuousStaticKeysPart2, MixedAddColorLineAppliesEveryLayer)
{
    // Ghoulflesh: one line gives -1/-1, the Zombie type and black.
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:Ghoulflesh\nManaCost:B\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                                         "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
                                         "AddPower$ -1 | AddToughness$ -1 | AddType$ Zombie | AddColor$ Black\n"))
            .faces[0];
    ASSERT_FALSE(face.statics.isEmpty());
    const ScriptAbility line = face.statics.first();
    EXPECT_EQ(PtStatic::parse(line, face.svars).kind, PtStatic::Additive);
    EXPECT_TRUE(TypeGrant::parse(line, face.svars).supported())
        << TypeGrant::parse(line, face.svars).unsupported.join(',').toStdString();
    const QStringList veto = checkSupport(face).vetoReasons;
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(T8_309ContinuousStaticKeysPart2, PlainAddColorLineIsStillRead)
{
    // The form that already worked stays: a line that only adds a colour.
    const QStringList veto = vetoOf(cardText(QStringLiteral("Mode$ Continuous | Affected$ Creature | AddColor$ Red")));
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(T8_309ContinuousStaticKeysPart2, AnUnreadColourOnAMixedLineStaysManual)
{
    // The mixed line is not accepted blindly: the colour reader still judges its own value.
    const QStringList veto =
        vetoOf(cardText(QStringLiteral("Mode$ Continuous | Affected$ Creature | AddPower$ 1 | AddToughness$ 1 | "
                                       "AddType$ Zombie | AddColor$ Pink")));
    EXPECT_TRUE(veto.contains(QStringLiteral("color:Pink"))) << veto.join(',').toStdString();
}

// --- AddType on a command-zone host with a per-card P/T ------------------------------------------

TEST(T8_309ContinuousStaticKeysPart2, CommandHostSetPtWithAddTypeIsRead)
{
    // Karn: a vanguard static hosted in the command zone animates every noncreature artifact you
    // control, with power and toughness each equal to its mana value.
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:Karn\nManaCost:no cost\nTypes:Vanguard\n"
                                         "S:Mode$ Continuous | EffectZone$ Command | Affected$ "
                                         "Artifact.nonCreature+YouCtrl | SetPower$ AffectedX | SetToughness$ "
                                         "AffectedX | AddType$ Creature\n"
                                         "SVar:AffectedX:Count$CardManaCost\n"))
            .faces[0];
    ASSERT_FALSE(face.statics.isEmpty());
    const ScriptAbility line = face.statics.first();
    const PtStatic pt = PtStatic::parse(line, face.svars);
    EXPECT_EQ(pt.kind, PtStatic::Set);
    EXPECT_TRUE(pt.reasons.isEmpty()) << pt.reasons.join(',').toStdString();
    EXPECT_TRUE(TypeGrant::parse(line, face.svars).supported());
    const QStringList veto = checkSupport(face).vetoReasons;
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(T8_309ContinuousStaticKeysPart2, ATypeGrantFromAnUnwalkedHostZoneStaysManual)
{
    // Only the command zone is read beside the battlefield: a hand-hosted type grant changes nothing.
    const QStringList veto = vetoOf(cardText(
        QStringLiteral("Mode$ Continuous | EffectZone$ Hand | Affected$ Artifact.nonCreature+YouCtrl | AddType$ "
                       "Creature")));
    EXPECT_TRUE(veto.contains(QStringLiteral("static-param:Continuous.EffectZone"))) << veto.join(',').toStdString();
}

// --- AddStaticAbility granting a mode the walk reads --------------------------------------------

TEST(T8_309ContinuousStaticKeysPart2, GrantedUntapOtherStaticIsRead)
{
    // Urban Burgeoning: the enchanted land has "Untap this land during each other player's untap step."
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:Urban Burgeoning\nManaCost:G\nTypes:Enchantment Aura\n"
                                         "K:Enchant:Land\n"
                                         "S:Mode$ Continuous | AffectedDefined$ Enchanted | AddStaticAbility$ "
                                         "BurgeoningUntap\n"
                                         "SVar:BurgeoningUntap:Mode$ UntapOtherPlayer | ValidCard$ Card.Self\n"))
            .faces[0];
    ASSERT_FALSE(face.statics.isEmpty());
    const AbilityGrant grant = AbilityGrant::parse(face.statics.first(), face);
    EXPECT_TRUE(grant.present);
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(',').toStdString();
    EXPECT_TRUE(grant.otherStatics);
    const QStringList veto = checkSupport(face).vetoReasons;
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(T8_309ContinuousStaticKeysPart2, AGrantedStaticWithAnUnreadKeyStaysManual)
{
    // The granted line is judged by its own reader: a key it cannot read keeps the grant manual.
    const QStringList veto =
        vetoOf(QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment Aura\nK:Enchant:Land\n"
                              "S:Mode$ Continuous | AffectedDefined$ Enchanted | AddStaticAbility$ S\n"
                              "SVar:S:Mode$ UntapOtherPlayer | ValidCard$ Card.Self | Foo$ Bar\n"));
    EXPECT_TRUE(veto.contains(QStringLiteral("static-param:Continuous.AddStaticAbility")))
        << veto.join(',').toStdString();
}
