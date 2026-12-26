/** @file lose_abilities_test.cpp
 *  @brief F3 PR 5: LOSE-ABILITIES (`RemoveAllAbilities$ True` on Mode$ Continuous statics).
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/lose_abilities.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/statics/static_checks.h>

using namespace rules;

namespace
{

QStringList reasonsFor(const QString &line, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.svars = svars;
    QStringList reasons;
    statics::checkContinuous(face, ScriptAbility::parse(line), reasons);
    return reasons;
}

FaceSupport supportOf(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}

} // namespace

TEST(LoseAbilitiesTest, PlainAndAuraRemoveAllAbilitiesAreSupported)
{
    EXPECT_TRUE(
        reasonsFor(QStringLiteral("Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True")).isEmpty());
    EXPECT_TRUE(
        reasonsFor(QStringLiteral(
                       "Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | RemoveAllAbilities$ True"))
            .isEmpty());
    EXPECT_TRUE(
        reasonsFor(QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | RemoveAllAbilities$ True")).isEmpty());
    EXPECT_FALSE(supportOf(QStringLiteral("Name:Test Dress Down\nManaCost:1 U\nTypes:Enchantment\n"
                                          "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True\n"))
                     .vetoed);
}

TEST(LoseAbilitiesTest, RemoveAllAbilitiesBesidePtStaticsRuns)
{
    const QString fresh = QStringLiteral(
        "Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ -5 | RemoveAllAbilities$ True");
    EXPECT_TRUE(reasonsFor(fresh).isEmpty()) << reasonsFor(fresh).join(',').toStdString();
    const PtStatic ptAdd = PtStatic::parse(ScriptAbility::parse(fresh));
    EXPECT_EQ(ptAdd.kind, PtStatic::Additive);
    EXPECT_EQ(ptAdd.power.constant, -5);

    const QString setPt = QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
                                         "SetPower$ 1 | SetToughness$ 1 | RemoveAllAbilities$ True");
    EXPECT_TRUE(reasonsFor(setPt).isEmpty()) << reasonsFor(setPt).join(',').toStdString();
    const PtStatic ptSet = PtStatic::parse(ScriptAbility::parse(setPt));
    EXPECT_EQ(ptSet.kind, PtStatic::Set);
    EXPECT_EQ(ptSet.power.constant, 1);
    EXPECT_EQ(ptSet.toughness.constant, 1);
}

TEST(LoseAbilitiesTest, MeasurableGateIsSupportedAndUnmeasurableRefused)
{
    EXPECT_TRUE(
        reasonsFor(
            QStringLiteral("Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True | Condition$ PlayerTurn"))
            .isEmpty());
    EXPECT_TRUE(reasonsFor(QStringLiteral("Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True | "
                                          "IsPresent$ Artifact.YouCtrl | PresentCompare$ GE1"))
                    .isEmpty());
    EXPECT_FALSE(
        reasonsFor(
            QStringLiteral("Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True | CheckSVar$ Missing"))
            .isEmpty());
}

TEST(LoseAbilitiesTest, UnsupportedValuesZonesAndCombinationsStayManual)
{
    const QString badVal = QStringLiteral("Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ False");
    EXPECT_TRUE(reasonsFor(badVal).contains(QStringLiteral("static-param:Continuous.RemoveAllAbilities")));

    // EffectZone$ is the host zone, not the affected zone: a graveyard-hosted removal still removes battlefield
    // abilities. A zone the walk doesn't read stays manual.
    const QString graveHost =
        QStringLiteral("Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True | EffectZone$ Graveyard");
    EXPECT_TRUE(reasonsFor(graveHost).isEmpty()) << reasonsFor(graveHost).join(',').toStdString();
    const QString badZone =
        QStringLiteral("Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True | EffectZone$ Hand");
    EXPECT_FALSE(reasonsFor(badZone).isEmpty());

    // t8-614a: the graveyard is read (Yixlid Jailer); every other zone stays manual.
    const QString graveyardZone =
        QStringLiteral("Mode$ Continuous | AffectedZone$ Graveyard | Affected$ Card | RemoveAllAbilities$ True");
    EXPECT_TRUE(reasonsFor(graveyardZone).isEmpty()) << reasonsFor(graveyardZone).join(',').toStdString();
    for (const char *zone : {"Library", "Hand", "Exile", "Stack"}) {
        const QString otherAffectedZone = QStringLiteral("Mode$ Continuous | AffectedZone$ ") +
                                          QString::fromLatin1(zone) +
                                          QStringLiteral(" | Affected$ Card | RemoveAllAbilities$ True");
        EXPECT_FALSE(reasonsFor(otherAffectedZone).isEmpty()) << zone;
    }
    // A graveyard line takes the removal only: a P/T change beside it would apply on the battlefield alone.
    EXPECT_FALSE(reasonsFor(QStringLiteral("Mode$ Continuous | AffectedZone$ Graveyard | Affected$ Card | "
                                           "RemoveAllAbilities$ True | AddPower$ 1"))
                     .isEmpty());

    const QString withTypeRemoval =
        QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddType$ Citizen | "
                       "RemoveCreatureTypes$ True | RemoveAllAbilities$ True");
    EXPECT_TRUE(reasonsFor(withTypeRemoval).isEmpty()); // layer 4 is TypeGrant's, layer 6 is this static's

    const QString withLandTypes = QStringLiteral(
        "Mode$ Continuous | Affected$ Land | AddType$ Swamp | RemoveLandTypes$ True | RemoveAllAbilities$ True");
    EXPECT_TRUE(reasonsFor(withLandTypes).isEmpty());

    const QString withCda = QStringLiteral(
        "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ 1 | SetToughness$ 1 | RemoveAllAbilities$ True");
    EXPECT_FALSE(reasonsFor(withCda).isEmpty());
    EXPECT_EQ(PtStatic::parse(ScriptAbility::parse(withCda)).kind, PtStatic::Unsupported);

    const QString badPt =
        QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | AddPower$ Missing | RemoveAllAbilities$ True");
    EXPECT_FALSE(reasonsFor(badPt).isEmpty());
    EXPECT_EQ(PtStatic::parse(ScriptAbility::parse(badPt)).kind, PtStatic::Unsupported);
}

TEST(LoseAbilitiesTest, LoseAbilitiesStaticParsesDirectFieldsAndCombinedPt)
{
    const LoseAbilitiesStatic plain = LoseAbilitiesStatic::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True")));
    EXPECT_TRUE(plain.present);
    EXPECT_TRUE(plain.supported());
    EXPECT_TRUE(plain.affected.isSupported());
    EXPECT_FALSE(plain.condition.conditional);

    const LoseAbilitiesStatic combined = LoseAbilitiesStatic::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | AddPower$ -1 | RemoveAllAbilities$ True")));
    EXPECT_TRUE(combined.present);
    EXPECT_TRUE(combined.supported());
    EXPECT_TRUE(combined.affected.isSupported());

    const LoseAbilitiesStatic unsupported = LoseAbilitiesStatic::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ False")));
    EXPECT_TRUE(unsupported.present);
    EXPECT_FALSE(unsupported.supported());
    EXPECT_TRUE(unsupported.unsupported.contains(QStringLiteral("static-param:Continuous.RemoveAllAbilities")));
}

TEST(LoseAbilitiesTest, StrippedCdaPtParsesReadableAndRejectsUnreadable)
{
    int power = -1;
    int toughness = -1;
    EXPECT_TRUE(parseStrippedCdaPt(QStringLiteral("*/*"), power, toughness));
    EXPECT_EQ(power, 0);
    EXPECT_EQ(toughness, 0);

    EXPECT_TRUE(parseStrippedCdaPt(QStringLiteral("*/1+*"), power, toughness));
    EXPECT_EQ(power, 0);
    EXPECT_EQ(toughness, 1);

    EXPECT_TRUE(parseStrippedCdaPt(QStringLiteral("2+*/3"), power, toughness));
    EXPECT_EQ(power, 2);
    EXPECT_EQ(toughness, 3);

    EXPECT_FALSE(parseStrippedCdaPt(QStringLiteral("X/*"), power, toughness));
    EXPECT_FALSE(parseStrippedCdaPt(QStringLiteral("1+X/*"), power, toughness));
    EXPECT_TRUE(parseStrippedCdaPt(QStringLiteral("2/2"), power, toughness));
    EXPECT_EQ(power, 2);
    EXPECT_EQ(toughness, 2);
}

TEST(LoseAbilitiesTest, KeywordBesideRemovalAndSetPtIsRead)
{
    // Stasis-Field-shaped: base P/T, loses all abilities, then has a keyword (layer 6 grant after the removal).
    const QString stasis = QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | SetPower$ 0 | "
                                          "SetToughness$ 2 | RemoveAllAbilities$ True | AddKeyword$ Defender");
    EXPECT_TRUE(reasonsFor(stasis).isEmpty()) << reasonsFor(stasis).join(',').toStdString();
    EXPECT_TRUE(LoseAbilitiesStatic::parse(ScriptAbility::parse(stasis)).supported());
    EXPECT_EQ(PtStatic::parse(ScriptAbility::parse(stasis)).kind, PtStatic::Set);

    // Darksteel-Mutation-shaped: type change and removal beside the keyword.
    const QString mutation = QStringLiteral(
        "Mode$ Continuous | AffectedDefined$ Enchanted | SetPower$ 0 | SetToughness$ 1 | AddType$ Artifact & Creature "
        "& Insect | RemoveCreatureTypes$ True | RemoveCardTypes$ True | RemoveAllAbilities$ True | AddKeyword$ "
        "Indestructible");
    EXPECT_TRUE(reasonsFor(mutation).isEmpty()) << reasonsFor(mutation).join(',').toStdString();
    EXPECT_FALSE(
        supportOf(QStringLiteral("Name:Test Mutation\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                                 "S:") +
                  mutation + QStringLiteral("\n"))
            .vetoed);
}

TEST(LoseAbilitiesTest, KeywordBesideRemovalStillRefusesWhatItCannotRead)
{
    // A colour added beside the removal is read (Deep Freeze); a word that is not a colour keeps the line manual.
    const QString color = QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | SetPower$ 0 | "
                                         "SetToughness$ 4 | AddColor$ %1 | RemoveAllAbilities$ True | "
                                         "AddKeyword$ Defender");
    const QStringList blue = reasonsFor(color.arg(QStringLiteral("Blue")));
    EXPECT_TRUE(blue.isEmpty()) << blue.join(',').toStdString();
    EXPECT_TRUE(reasonsFor(color.arg(QStringLiteral("Purple"))).contains(QStringLiteral("color:Purple")));
    // A keyword the grant reader refuses keeps the line manual.
    const QString odd = QStringLiteral("Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True | "
                                       "AddKeyword$ Cycling:2");
    EXPECT_FALSE(KeywordGrant::parse(ScriptAbility::parse(odd)).keywords.isEmpty());
}
