// B3: ChangeZone WithCounters and AttachedTo, in the parser's support check.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                                        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                        "ValidCard$ Creature | TriggerZones$ Graveyard | Execute$ Trig\n"
                                        "SVar:Trig:DB$ ChangeZone | ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
const char *kBase = "Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | ";
QByteArray line(const char *rest)
{
    return QByteArray(kBase).append(rest);
}
} // namespace

TEST(ChangezoneCountersAttachedSpecTest, SelfReturnWithCountersIsSupported)
{
    EXPECT_TRUE(supported(line("WithCountersType$ P1P1 | WithCountersAmount$ 2").constData()));
    EXPECT_TRUE(supported(line("WithCountersType$ FINALITY").constData()));
}

TEST(ChangezoneCountersAttachedSpecTest, AttachedReturnWithCountersIsSupported)
{
    EXPECT_TRUE(supported(line("AttachedTo$ TriggeredCardLKICopy | WithCountersType$ P1P1").constData()));
    // Positive control: the attached return alone.
    EXPECT_TRUE(supported(line("AttachedTo$ TriggeredCardLKICopy").constData()));
}

TEST(ChangezoneCountersAttachedSpecTest, UnsupportedFormsStayManual)
{
    EXPECT_FALSE(supported(line("WithCountersAmount$ 2").constData()));
    EXPECT_FALSE(supported(line("WithCountersType$ DECAYED").constData()));
    EXPECT_FALSE(supported(line("AttachedTo$ Creature.YouCtrl | WithCountersType$ P1P1").constData()));
    EXPECT_FALSE(
        supported(line("AttachedTo$ TriggeredCardLKICopy | WithCountersType$ P1P1 | Tapped$ True").constData()));
    EXPECT_FALSE(
        supported("Defined$ Self | Origin$ Exile | Destination$ Battlefield | AttachedTo$ TriggeredCardLKICopy | "
                  "WithCountersType$ P1P1"));
}

TEST(ChangezoneCountersAttachedSpecTest, LibrarySearchAttachedToSelfOrParentTargetIsSupported)
{
    const char *search = "Origin$ Library | Destination$ Battlefield | ChangeType$ Aura.YouOwn | ChangeNum$ 1 | ";
    EXPECT_TRUE(supported(QByteArray(search).append("AttachedTo$ Self").constData()));
    EXPECT_TRUE(supported(QByteArray(search).append("AttachedTo$ ParentTarget").constData()));
    // Positive control: the search without a host.
    EXPECT_TRUE(supported(QByteArray(search).constData()));
}

TEST(ChangezoneCountersAttachedSpecTest, LibrarySearchOtherAttachedShapesStayManual)
{
    const char *search = "Origin$ Library | Destination$ Battlefield | ChangeType$ Aura.YouOwn | ChangeNum$ 1 | ";
    EXPECT_FALSE(supported(QByteArray(search).append("AttachedTo$ ChosenCard").constData()));
    EXPECT_FALSE(supported(QByteArray(search).append("AttachedTo$ Self | Tapped$ True").constData()));
    // AttachedToPlayer$ Targeted on a library search is supported since B5 (#1425).
    EXPECT_TRUE(supported(QByteArray(search).append("AttachedToPlayer$ Targeted").constData()));
    // B5 reads AttachedToPlayer$ Targeted; another host is manual.
    EXPECT_FALSE(supported(QByteArray(search).append("AttachedToPlayer$ You").constData()));
    EXPECT_FALSE(
        supported("Origin$ Library | Destination$ Hand | ChangeType$ Aura.YouOwn | ChangeNum$ 1 | AttachedTo$ Self"));
    EXPECT_FALSE(supported(
        "Origin$ Library | Destination$ Battlefield | ChangeType$ Aura.YouOwn | ChangeNum$ 2 | AttachedTo$ Self"));
    // A graveyard alternative origin on a library search is read now.
    EXPECT_TRUE(supported("Origin$ Library | OriginAlternative$ Graveyard | Destination$ Battlefield | "
                          "ChangeType$ Aura.YouOwn | AttachedTo$ Self"));
}

TEST(ChangezoneCountersAttachedSpecTest, HandPickToExileWithCountersIsSupported)
{
    const char *pick = "Origin$ Hand | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | Hidden$ True | ";
    EXPECT_TRUE(supported(QByteArray(pick).append("WithCountersType$ TIME | WithCountersAmount$ 2").constData()));
    EXPECT_TRUE(supported(QByteArray(pick).append("WithCountersType$ TIME").constData()));
}

TEST(ChangezoneCountersAttachedSpecTest, HandPickToExileCounterShapesStayManual)
{
    const char *pick = "Origin$ Hand | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | Hidden$ True | ";
    EXPECT_FALSE(supported(QByteArray(pick).append("WithCountersAmount$ 2").constData()));
    EXPECT_FALSE(supported(QByteArray(pick).append("WithCountersType$ P1P1,TIME").constData()));
    // A keyword counter on a card that is not entering the battlefield stays manual.
    EXPECT_FALSE(supported(QByteArray(pick).append("WithCountersType$ FLYING").constData()));
}

TEST(ChangezoneCountersAttachedSpecTest, GraveyardToExileWithCountersIsSupported)
{
    EXPECT_TRUE(supported("ValidTgts$ Creature | Origin$ Graveyard | Destination$ Exile | "
                          "WithCountersType$ TIME | WithCountersAmount$ 2"));
    EXPECT_TRUE(supported("Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | Destination$ Exile | "
                          "WithCountersType$ HIT"));
}

TEST(ChangezoneCountersAttachedSpecTest, BattlefieldAndStackToExileWithCountersIsSupported)
{
    EXPECT_TRUE(supported("ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
                          "WithCountersType$ TIME | WithCountersAmount$ 2"));
    EXPECT_TRUE(supported("Origin$ Stack | Destination$ Exile | WithCountersType$ TIME | WithCountersAmount$ 3"));
}

TEST(ChangezoneCountersAttachedSpecTest, SelfExileFromTheBattlefieldWithCountersIsSupported)
{
    EXPECT_TRUE(
        supported("Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | WithCountersType$ FETCH"));
}

TEST(ChangezoneCountersAttachedSpecTest, GainControlFromLibraryAndHandIsSupported)
{
    EXPECT_TRUE(supported("Origin$ Library | Destination$ Battlefield | ValidTgts$ Opponent | "
                          "ChangeType$ Artifact | GainControl$ True"));
    EXPECT_TRUE(supported("Origin$ Hand | Destination$ Battlefield | ValidTgts$ Opponent | "
                          "ChangeType$ Creature | GainControl$ True"));
    // GainControl only makes sense onto the battlefield.
    EXPECT_FALSE(supported("Origin$ Hand | Destination$ Exile | ChangeType$ Creature | GainControl$ True"));
}

TEST(ChangezoneCountersAttachedSpecTest, TargetedGraveyardReturnAttachedToSelfIsSupported)
{
    EXPECT_TRUE(supported("ValidTgts$ Aura.YouOwn | Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ Self"));
    EXPECT_TRUE(supported("ValidTgts$ Aura | Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ Self | "
                          "GainControl$ True"));
    // Another host on a targeted move stays manual.
    EXPECT_FALSE(
        supported("ValidTgts$ Aura | Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ TriggeredCardLKICopy"));
}

TEST(ChangezoneCountersAttachedSpecTest, SelfReturnAttachedToChosenCardOrDelayedTriggerIsSupported)
{
    EXPECT_TRUE(supported(
        "Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ ChosenCard | GainControl$ True"));
    EXPECT_TRUE(supported(
        "Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ DelayTriggerRememberedLKI"));
}

TEST(ChangezoneCountersAttachedSpecTest, HandPickAttachedToSelfOrParentTargetIsSupported)
{
    const char *pick = "Origin$ Hand | Destination$ Battlefield | ChangeType$ Aura | ChangeNum$ 1 | Hidden$ True | ";
    EXPECT_TRUE(supported(QByteArray(pick).append("AttachedTo$ Self").constData()));
    EXPECT_TRUE(supported(QByteArray(pick).append("AttachedTo$ ParentTarget").constData()));
    EXPECT_TRUE(supported(QByteArray(pick).constData())); // positive control
}

TEST(ChangezoneCountersAttachedSpecTest, HandPickAttachedTappedIsSupported)
{
    const char *pick = "Origin$ Hand | Destination$ Battlefield | ChangeType$ Aura | ChangeNum$ 1 | Hidden$ True | ";
    EXPECT_TRUE(supported(QByteArray(pick).append("AttachedTo$ Self | Tapped$ True").constData()));
    EXPECT_TRUE(supported(QByteArray(pick).append("AttachedTo$ ParentTarget | Tapped$ True").constData()));
}

TEST(ChangezoneCountersAttachedSpecTest, HandPickOtherAttachedShapesStayManual)
{
    const char *pick = "Origin$ Hand | Destination$ Battlefield | ChangeType$ Aura | ChangeNum$ 1 | Hidden$ True | ";
    EXPECT_FALSE(supported(QByteArray(pick).append("AttachedTo$ ChosenCard").constData()));
    EXPECT_FALSE(supported(QByteArray(pick).append("AttachedTo$ Self | Attacking$ True").constData()));
    EXPECT_FALSE(supported(QByteArray(pick).append("AttachedToPlayer$ Targeted").constData()));
    EXPECT_FALSE(supported("Origin$ Hand | Destination$ Library | ChangeType$ Aura | Hidden$ True | AttachedTo$ Self"));
    EXPECT_FALSE(
        supported("Origin$ Hand | Destination$ Battlefield | ChangeType$ Aura | ChangeNum$ 2 | AttachedTo$ Self"));
}
