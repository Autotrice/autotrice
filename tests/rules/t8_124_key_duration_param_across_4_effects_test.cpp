// t8-124 (Shared keys): the `Duration` parameter across the effects that read it one value at a time.
// ChangeText: no Duration$ is Forge's default, Permanent (Crystal Spray, Trait Doctoring, Whim of Volrath name none);
// the text change is an annotation kept as long as the object stays, so only Permanent (or none) is read.
// ChangeZone: Duration$ UntilHostLeavesPlay is judged from every Origin part, not the raw string (Cloak and Dagger,
// Entwined picks from hand and battlefield).
// Goad (AsLongAsControl) keeps its own accepted value: the server has no duration for it yet, so it stays manual
// with its reason. Protection reads Duration$ Permanent (the handler keeps the buff until the permanent leaves).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList reasonsOf(const char *kind, const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + QString::fromLatin1(kind) +
                         QStringLiteral("$ ") + QString::fromLatin1(ability) + QLatin1Char('\n') +
                         QString::fromLatin1(extra);
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? QStringList{QStringLiteral("(no ability)")} : support.abilities[0].reasons;
}

bool supported(const char *kind, const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + QString::fromLatin1(kind) +
                         QStringLiteral("$ ") + QString::fromLatin1(ability) + QLatin1Char('\n') +
                         QString::fromLatin1(extra);
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.size() == 1 && support.abilities[0].supported;
}

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}

const char *kChangeTextTarget = "ChangeText | ValidTgts$ Card | TgtZone$ Stack,Battlefield | ";

} // namespace

// ---------------------------------------------------------------- ChangeText

TEST(T8_124KeyDurationParamAcross4Effects, ChangeTextWithoutDurationIsPermanent)
{
    // The three cards that raised param:ChangeText.Duration name no Duration$; Forge's default is Permanent and the
    // server keeps the text change on the card indefinitely.
    EXPECT_TRUE(
        supported("SP", (QString::fromLatin1(kChangeTextTarget) + QStringLiteral("ChangeColorWord$ Choose Choose"))
                            .toLatin1()
                            .constData()));
    EXPECT_TRUE(supported("SP", (QString::fromLatin1(kChangeTextTarget) +
                                 QStringLiteral("ChangeTypeWord$ ChooseBasicLandType ChooseBasicLandType"))
                                    .toLatin1()
                                    .constData()));
    // The real cards reach ChangeText from a parent GenericChoice: Defined$ ParentTarget instead of ValidTgts$.
    const QStringList parent = reasonsOf("DB", "ChangeText | Defined$ ParentTarget | ChangeColorWord$ Choose Choose");
    EXPECT_FALSE(has(parent, "param:ChangeText.Duration")) << parent.join(',').toStdString();
}

TEST(T8_124KeyDurationParamAcross4Effects, ChangeTextOtherDurationsStayManual)
{
    // Nothing reverts the annotation at end of turn, so only Permanent (or none) is read.
    EXPECT_FALSE(supported("SP", (QString::fromLatin1(kChangeTextTarget) +
                                  QStringLiteral("Duration$ UntilEndOfTurn | ChangeColorWord$ Choose Choose"))
                                     .toLatin1()
                                     .constData()));
    const QStringList reasons =
        reasonsOf("SP", "ChangeText | ValidTgts$ Card | Duration$ UntilEndOfTurn | ChangeColorWord$ Choose Choose");
    EXPECT_TRUE(has(reasons, "param:ChangeText.Duration")) << reasons.join(',').toStdString();
}

// ---------------------------------------------------------------- ChangeZone

TEST(T8_124KeyDurationParamAcross4Effects, ChangeZoneUntilHostReadsEveryOriginPart)
{
    // Cloak and Dagger, Entwined: a pick from hand and battlefield, exiled until the host leaves.
    const QStringList twoZones =
        reasonsOf("DB", "ChangeZone | Origin$ Hand,Battlefield | Destination$ Exile | DefinedPlayer$ Targeted | "
                        "Chooser$ You | ChangeNum$ 1 | ChangeType$ Card.targetedBy,Card.nonLand+inZoneHand | "
                        "Hidden$ True | Duration$ UntilHostLeavesPlay");
    EXPECT_FALSE(has(twoZones, "param:ChangeZone.Duration")) << twoZones.join(',').toStdString();
    // The order in the list does not matter.
    const QStringList reversed =
        reasonsOf("DB", "ChangeZone | Origin$ Battlefield,Hand | Destination$ Exile | ChangeType$ Card | "
                        "Duration$ UntilHostLeavesPlay");
    EXPECT_FALSE(has(reversed, "param:ChangeZone.Duration")) << reversed.join(',').toStdString();
    // The single battlefield origin stays read (the O-Ring shape).
    const QStringList battlefield =
        reasonsOf("DB", "ChangeZone | Origin$ Battlefield | Destination$ Exile | ChangeType$ Card | "
                        "Duration$ UntilHostLeavesPlay");
    EXPECT_FALSE(has(battlefield, "param:ChangeZone.Duration")) << battlefield.join(',').toStdString();
}

TEST(T8_124KeyDurationParamAcross4Effects, ChangeZoneOtherDurationShapesStayManual)
{
    // A hand origin without ChangeType$ names nothing to pick there.
    const QStringList handOnly =
        reasonsOf("DB", "ChangeZone | Origin$ Hand | Destination$ Exile | Duration$ UntilHostLeavesPlay");
    EXPECT_TRUE(has(handOnly, "param:ChangeZone.Duration")) << handOnly.join(',').toStdString();
    // Another duration, and another destination.
    const QStringList otherDuration =
        reasonsOf("DB", "ChangeZone | Origin$ Battlefield | Destination$ Graveyard | Duration$ UntilEndOfTurn");
    EXPECT_TRUE(has(otherDuration, "param:ChangeZone.Duration")) << otherDuration.join(',').toStdString();
}

// ---------------------------------------------------------------- Goad

TEST(T8_124KeyDurationParamAcross4Effects, GoadAsLongAsControlStaysManual)
{
    // Vislor Turlough: goaded for as long as the new controller controls it. The goad buff only knows the default
    // (until the goader's next turn) and Permanent, so the value stays manual.
    const QStringList reasons = reasonsOf("DB", "Goad | Defined$ Self | Duration$ AsLongAsControl");
    EXPECT_TRUE(has(reasons, "param:Goad.Duration")) << reasons.join(',').toStdString();
    // Permanent is the one value read.
    EXPECT_TRUE(supported("DB", "Goad | Defined$ Self | Duration$ Permanent"));
    EXPECT_TRUE(supported("DB", "Goad | Defined$ Self"));
}

// ---------------------------------------------------------------- Protection

TEST(T8_124KeyDurationParamAcross4Effects, ProtectionPermanentBesideDefinedGainsIsRead)
{
    // Opal Titan: Gains$ Defined TriggeredCard protects from each colour of the spell the trigger is about, and
    // Duration$ Permanent keeps the buff until the permanent leaves the battlefield (the trigger's
    // ConditionDefined$ TriggeredCard gate is judged with the trigger).
    EXPECT_TRUE(supported("DB", "Protection | Gains$ Defined TriggeredCard | Duration$ Permanent"));
    // Another duration is not read: the handler only knows the turn's end and Permanent.
    const QStringList other = reasonsOf("DB", "Protection | Gains$ Defined TriggeredCard | Duration$ UntilNextTurn");
    EXPECT_TRUE(has(other, "param:Protection.Duration")) << other.join(',').toStdString();
    // A fixed colour gain stays read.
    EXPECT_TRUE(supported("SP", "Protection | ValidTgts$ Creature | Gains$ red"));
}
