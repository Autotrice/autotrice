// t5a-zone-continuous-affectedzone: Continuous AffectedZone$ Stack / Graveyard / Hand / All. The zone reason names
// only zones that no reader on the line walks: a zone reader that owns the line reports its own refusal (an unread
// keyword, a parameter it cannot take) instead of a second, generic zone tag. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList vetoOf(const QString &staticLine)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + staticLine + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

QString zoneReason(const char *zone)
{
    return QStringLiteral("zone:Continuous.AffectedZone.") + QString::fromLatin1(zone);
}

QString stackLine(const QString &rest)
{
    return QStringLiteral("Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | ") + rest;
}

QString handLine(const QString &rest)
{
    return QStringLiteral("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand | ") + rest;
}

QString graveyardLine(const QString &rest)
{
    return QStringLiteral("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard | ") + rest;
}
} // namespace

TEST(T5ZoneContinuousAffectedZoneTest, TheStackKeywordReaderKeepsItsZone)
{
    const QString line = stackLine(QStringLiteral("AddKeyword$ Convoke"));
    EXPECT_TRUE(vetoOf(line).isEmpty()) << vetoOf(line).join(',').toStdString();
    const ZoneKeywordGrant grant = ZoneKeywordGrant::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(',').toStdString();
    EXPECT_TRUE(grant.stack);
}

TEST(T5ZoneContinuousAffectedZoneTest, AnUnreadStackKeywordKeepsOnlyItsKeywordReason)
{
    const QString line = stackLine(QStringLiteral("AddKeyword$ Foretell"));
    const QStringList veto = vetoOf(line);
    EXPECT_TRUE(veto.contains(QStringLiteral("zone-keyword:Foretell"))) << veto.join(',').toStdString();
    EXPECT_FALSE(veto.contains(zoneReason("Stack"))) << veto.join(',').toStdString();
}

TEST(T5ZoneContinuousAffectedZoneTest, AnUnreadHandKeywordKeepsOnlyItsKeywordReason)
{
    const QString line = handLine(QStringLiteral("AddKeyword$ Madness:ManaCost"));
    const QStringList veto = vetoOf(line);
    EXPECT_TRUE(veto.contains(QStringLiteral("zone-keyword:Madness"))) << veto.join(',').toStdString();
    EXPECT_FALSE(veto.contains(zoneReason("Hand"))) << veto.join(',').toStdString();
}

TEST(T5ZoneContinuousAffectedZoneTest, AnUnreadGraveyardKeywordKeepsOnlyItsKeywordReason)
{
    const QString line = graveyardLine(QStringLiteral("AddKeyword$ Embalm:3 W"));
    const QStringList veto = vetoOf(line);
    EXPECT_TRUE(veto.contains(QStringLiteral("zone-keyword:Embalm"))) << veto.join(',').toStdString();
    EXPECT_FALSE(veto.contains(zoneReason("Graveyard"))) << veto.join(',').toStdString();
}

TEST(T5ZoneContinuousAffectedZoneTest, ASecondaryMarkerDoesNotRefuseAZoneGrant)
{
    // Lo and Li, Twin Tutors: Secondary$ True only hides the line's text; the Lifelink grant on the stack is read.
    const QString line = QStringLiteral("Mode$ Continuous | Affected$ Lesson.YouCtrl | AffectedZone$ Stack | "
                                        "AddKeyword$ Lifelink | Secondary$ True");
    const ZoneKeywordGrant grant = ZoneKeywordGrant::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(',').toStdString();
    EXPECT_TRUE(vetoOf(line).isEmpty()) << vetoOf(line).join(',').toStdString();
}

TEST(T5ZoneContinuousAffectedZoneTest, AStackGrantWithAKeyTheZoneReaderCannotTakeStaysManual)
{
    // The zone reader cannot take AddPower$: the P/T half would silently do nothing on the stack, so the line must
    // not pass just because a zone reader is present.
    EXPECT_FALSE(vetoOf(stackLine(QStringLiteral("AddKeyword$ Convoke | AddPower$ 1"))).isEmpty());
}

TEST(T5ZoneContinuousAffectedZoneTest, AGraveyardLineWithNoZoneReaderStaysManual)
{
    // RemoveAllAbilities$ on cards in a graveyard is read (t8-614a); a P/T change on the same line is not.
    const QString line = graveyardLine(QStringLiteral("RemoveAllAbilities$ True"));
    EXPECT_FALSE(vetoOf(line).contains(zoneReason("Graveyard"))) << vetoOf(line).join(',').toStdString();
    const QString withPt = graveyardLine(QStringLiteral("RemoveAllAbilities$ True | AddPower$ 1"));
    EXPECT_FALSE(vetoOf(withPt).isEmpty());
}

TEST(T5ZoneContinuousAffectedZoneTest, AllIsReadByTheCrossZoneTypeReader)
{
    const QString line =
        QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AffectedZone$ All | AddType$ Goblin");
    const QStringList veto = vetoOf(line);
    EXPECT_FALSE(veto.contains(zoneReason("All"))) << veto.join(',').toStdString();
}

TEST(T5ZoneContinuousAffectedZoneTest, AllWithPtOutsideTheBattlefieldStaysManual)
{
    // P/T statics are applied on the battlefield only; `All` promises them in every zone.
    const QString line = QStringLiteral(
        "Mode$ Continuous | Affected$ Creature.YouCtrl | AffectedZone$ All | AddPower$ 1 | AddToughness$ 1");
    EXPECT_TRUE(vetoOf(line).contains(zoneReason("All"))) << vetoOf(line).join(',').toStdString();
}

TEST(T5ZoneContinuousAffectedZoneTest, EffectZoneAllColourStaticIsReadOnlyOnItsOwnCard)
{
    // Read since #3484 (Fallaji Wayfarer): the card has the colour in every zone.
    const QStringList own = vetoOf(QStringLiteral(
        "Mode$ Continuous | Affected$ Card.Self | CharacteristicDefining$ False | EffectZone$ All | SetColor$ All"));
    EXPECT_TRUE(own.isEmpty()) << own.join(',').toStdString();
    // #2302: the server's colour walk (applyColorStatics) reads a line on other cards from the battlefield only, so
    // one hosted in every zone would do nothing from a graveyard or exile: it names its host zone.
    const QStringList others =
        vetoOf(QStringLiteral("Mode$ Continuous | Affected$ Creature | EffectZone$ All | SetColor$ Black"));
    EXPECT_TRUE(others.contains(QStringLiteral("zone:Continuous.EffectZone.All"))) << others.join(',').toStdString();
    // A printed command-zone line (Onakke Catacomb) isn't walked either.
    const QStringList command =
        vetoOf(QStringLiteral("Mode$ Continuous | EffectZone$ Command | Affected$ Creature | SetColor$ Black"));
    EXPECT_TRUE(command.contains(QStringLiteral("zone:Continuous.EffectZone.Command")))
        << command.join(',').toStdString();
}

TEST(T5ZoneContinuousAffectedZoneTest, AllColourLinesAreReadInEveryZone)
{
    for (const char *line : {"Mode$ Continuous | Affected$ Card | AffectedZone$ All | SetColor$ White",
                             "Mode$ Continuous | Affected$ Card | AffectedZone$ All | AddColor$ ChosenColor"}) {
        const QStringList veto = vetoOf(QString::fromLatin1(line));
        EXPECT_FALSE(veto.contains(zoneReason("All"))) << line << ": " << veto.join(',').toStdString();
    }
}

TEST(T5ZoneContinuousAffectedZoneTest, AllWithAPtHalfKeepsTheOtherZonesRefused)
{
    // The colour applies everywhere, but the P/T reader works on the battlefield only.
    const QString line =
        QStringLiteral("Mode$ Continuous | Affected$ Card | AffectedZone$ All | SetColor$ White | AddPower$ 1");
    EXPECT_TRUE(vetoOf(line).contains(zoneReason("All"))) << vetoOf(line).join(',').toStdString();
}

TEST(T5ZoneContinuousAffectedZoneTest, TheBattlefieldIsNeverTheZoneBlocker)
{
    // AffectedZone$ Battlefield is the default: an unread key is the reason, not the zone.
    const QString line = QStringLiteral("Mode$ Continuous | Affected$ Creature | AffectedZone$ Battlefield | Bogus$ 1");
    const QStringList veto = vetoOf(line);
    EXPECT_TRUE(veto.contains(QStringLiteral("static-param:Continuous.Bogus"))) << veto.join(',').toStdString();
    EXPECT_FALSE(veto.contains(zoneReason("Battlefield"))) << veto.join(',').toStdString();
}

TEST(T5ZoneContinuousAffectedZoneTest, AnUnsupportedZoneWordKeepsTheWrittenForm)
{
    const QString line = QStringLiteral("Mode$ Continuous | Affected$ Creature | AffectedZone$ Foo | AddPower$ 1");
    EXPECT_TRUE(vetoOf(line).contains(zoneReason("Foo"))) << vetoOf(line).join(',').toStdString();
}
