// t5b-cont-pt-cda: Continuous lines that set power/toughness beside other layers, characteristic-defining
// forms, and two CDA lines on one card. A CDA functions in every zone (CR 604.3), so its keyword/type grant is
// read off the battlefield too; a gated CDA line sets nothing while its gate fails, so two mutually exclusive
// lines are not a duplicate. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{
CardFace faceOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test Static\nManaCost:2\nTypes:Enchantment\n") + QString::fromUtf8(body);
    return CardScript::parse(text).faces.value(0);
}

QStringList reasonsOf(const char *body)
{
    const CardFace face = faceOf(body);
    QStringList reasons;
    for (const ScriptAbility &line : face.statics) {
        reasons += checkStaticLine(face, line);
    }
    return reasons;
}

QStringList vetoOf(const char *body)
{
    return checkSupport(faceOf(body)).vetoReasons;
}

bool names(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QLatin1String(reason));
}
} // namespace

// CR 604.3: a characteristic-defining line names every zone, so the keyword it grants is read in the hand and on the
// stack, not only on the battlefield.
TEST(T5ContPtCdaTest, CdaKeywordGrantIsReadInEveryZone)
{
    const char *body =
        "S:Mode$ Continuous | CharacteristicDefining$ True | AddKeyword$ Flash | IsPresent$ Spirit.YouCtrl\n";
    const CardFace face = faceOf(body);
    const KeywordGrant grant = KeywordGrant::parse(face.statics.value(0), face.svars, true, true);
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(',').toStdString();
    EXPECT_TRUE(grant.zones.all);
    EXPECT_EQ(grant.affected.source, QStringLiteral("Card.Self"));
    const QStringList reasons = reasonsOf(body);
    EXPECT_FALSE(names(reasons, "static-param:Continuous.CharacteristicDefining")) << reasons.join(',').toStdString();
    EXPECT_TRUE(vetoOf(body).isEmpty()) << vetoOf(body).join(',').toStdString();
}

// The CDA flag is only a marker: a keyword the server cannot grant is still named as the blocker.
// Firebending:N is a shown keyword since #2097, so an unknown keyword stands in for the unread one.
TEST(T5ContPtCdaTest, CdaKeywordTheServerCannotGrantStillNamesIt)
{
    const QStringList reasons =
        reasonsOf("S:Mode$ Continuous | CharacteristicDefining$ True | AddKeyword$ BogusKeyword\n");
    EXPECT_TRUE(names(reasons, "keyword:BogusKeyword")) << reasons.join(',').toStdString();
    EXPECT_FALSE(names(reasons, "static-param:Continuous.CharacteristicDefining")) << reasons.join(',').toStdString();
}

// A CDA type grant (`CARDNAME is also a Cleric, Rogue, Warrior, and Wizard`) is read by the type walk in every zone.
TEST(T5ContPtCdaTest, CdaTypeGrantIsRead)
{
    const char *body =
        "S:Mode$ Continuous | Affected$ Card.Self | CharacteristicDefining$ True | AddType$ Cleric & Rogue\n";
    const QStringList reasons = reasonsOf(body);
    EXPECT_FALSE(names(reasons, "static-param:Continuous.CharacteristicDefining")) << reasons.join(',').toStdString();
    EXPECT_TRUE(vetoOf(body).isEmpty()) << vetoOf(body).join(',').toStdString();
}

// A CDA that changes P/T and grants a type works: each layer is read by its own reader.
TEST(T5ContPtCdaTest, CdaPtIsReadBesideTypeAndKeywordGrants)
{
    const char *body = "S:Mode$ Continuous | Affected$ Card.Self | CharacteristicDefining$ True | SetPower$ 7 | "
                       "SetToughness$ 7 | AddType$ Dragon | AddKeyword$ Flying\n";
    const CardFace face = faceOf(body);
    const PtStatic pt = PtStatic::parse(face.statics.value(0), face.svars);
    EXPECT_EQ(pt.kind, PtStatic::Cda);
    EXPECT_EQ(pt.power.constant, 7);
    EXPECT_EQ(pt.toughness.constant, 7);
}

// `SetPower$ AffectedX` is counted once per affected card (a card's own counters).
TEST(T5ContPtCdaTest, SetPtAffectedXIsCountedPerAffectedCard)
{
    const char *body =
        "S:Mode$ Continuous | Affected$ Creature.YouCtrl | SetPower$ AffectedX | SetToughness$ AffectedX\n"
        "SVar:AffectedX:Count$CardCounters.P1P1\n";
    const CardFace face = faceOf(body);
    const PtStatic pt = PtStatic::parse(face.statics.value(0), face.svars);
    EXPECT_EQ(pt.kind, PtStatic::Set);
    EXPECT_TRUE(pt.power.perAffected);
    EXPECT_TRUE(pt.toughness.perAffected);
    EXPECT_TRUE(vetoOf(body).isEmpty()) << vetoOf(body).join(',').toStdString();
}

// A Set P/T line beside a granted replacement is read: the P/T is layer 7b, the replacement its own reader.
TEST(T5ContPtCdaTest, SetPtWithAGrantedReplacementIsRead)
{
    const char *body = "S:Mode$ Continuous | AffectedDefined$ Self | SetPower$ 1 | SetToughness$ 4 | "
                       "AddReplacementEffect$ In | IsPresent$ Card.Self+counters_GE1_LEVEL\n"
                       "SVar:In:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ETBTap\n"
                       "SVar:ETBTap:DB$ Tap | ETB$ True | Defined$ Self\n";
    const CardFace face = faceOf(body);
    const PtStatic pt = PtStatic::parse(face.statics.value(0), face.svars);
    EXPECT_EQ(pt.kind, PtStatic::Set);
    EXPECT_EQ(pt.power.constant, 1);
    EXPECT_EQ(pt.toughness.constant, 4);
    EXPECT_TRUE(vetoOf(body).isEmpty()) << vetoOf(body).join(',').toStdString();
}

// A Set P/T line beside SetColor and RemoveAllAbilities: layers 5, 6 and 7b of one line.
TEST(T5ContPtCdaTest, SetPtWithSetColorAndRemoveAllAbilitiesIsRead)
{
    const char *body =
        "S:Mode$ Continuous | Affected$ Creature | SetPower$ 1 | SetToughness$ 1 | SetColor$ Green & White | "
        "RemoveAllAbilities$ True\n";
    const CardFace face = faceOf(body);
    const PtStatic pt = PtStatic::parse(face.statics.value(0), face.svars);
    EXPECT_EQ(pt.kind, PtStatic::Set);
    EXPECT_TRUE(vetoOf(body).isEmpty()) << vetoOf(body).join(',').toStdString();
}

// Two CDA lines with mutually exclusive gates are not a duplicate: a gated line sets nothing while its gate fails,
// and the server evaluates each line's gate.
TEST(T5ContPtCdaTest, TwoGatedCdaLinesAreNotADuplicate)
{
    const char *body =
        "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X | Condition$ PlayerTurn\n"
        "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ 2 | SetToughness$ 2 | Condition$ NotPlayerTurn\n"
        "SVar:X:Count$Valid Swamp.OppCtrl/Plus.2\n";
    const QStringList veto = vetoOf(body);
    EXPECT_FALSE(names(veto, "cda:duplicate")) << veto.join(',').toStdString();
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

// Two ungated CDA lines that set the same side still stay manual: at runtime one number would win silently.
TEST(T5ContPtCdaTest, TwoUngatedCdaLinesAreADuplicate)
{
    const QStringList veto =
        vetoOf("S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ 1 | SetToughness$ 1\n"
               "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ 2 | SetToughness$ 2\n");
    EXPECT_TRUE(names(veto, "cda:duplicate")) << veto.join(',').toStdString();
}
