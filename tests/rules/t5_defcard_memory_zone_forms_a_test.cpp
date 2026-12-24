// t5a-defcard-memory-zone-forms-a: zone-scoped `Valid<Zone> <selector>` forms, combat references in `Valid`,
// filtered `Remembered.<selector>`, and `X & Y` combined values (each part judged for the API that reads it).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList{QStringLiteral("<no ability>")} : s.abilities[0].reasons;
}

bool supported(const QString &text)
{
    return reasons(text).isEmpty();
}

QString card(const QString &first, const QString &sub = QString())
{
    QString text =
        QStringLiteral("Name:Test Zone Forms\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ") + first + QLatin1Char('\n');
    if (!sub.isEmpty()) {
        text += sub + QLatin1Char('\n');
    }
    return text;
}
} // namespace

TEST(DefcardMemoryZoneForms, ZoneScopedFormsParse)
{
    for (const char *form : {"ValidExile Card.YouOwn", "ValidHand Land.IsRemembered", "ValidLibrary Creature"}) {
        const DefinedSpec spec = DefinedSpec::parse(QString::fromLatin1(form));
        EXPECT_EQ(spec.kind, DefinedSpec::ValidZone) << form;
        EXPECT_TRUE(spec.isSupported()) << form;
        EXPECT_FALSE(spec.zone.isEmpty()) << form;
    }
    EXPECT_EQ(DefinedSpec::parse("ValidExile Card.YouOwn").zone, QStringLiteral("Exile"));
    EXPECT_EQ(DefinedSpec::parse("ValidHand Card").zone, QStringLiteral("Hand"));
    EXPECT_EQ(DefinedSpec::parse("ValidLibrary Card").zone, QStringLiteral("Library"));
    // The selector is parsed like any other Valid form's.
    EXPECT_FALSE(DefinedSpec::parse("ValidExile Creature.Bogus$Prop").isSupported());
    EXPECT_FALSE(DefinedSpec::parse("ValidHand ").isSupported());
}

TEST(DefcardMemoryZoneForms, ZoneScopedFormsAreReadByZoneMovesOnly)
{
    const DefinedSpec hand = DefinedSpec::parse("ValidHand Card.YouOwn");
    EXPECT_TRUE(hand.reasons("ChangeZone", false).isEmpty());
    // Play pools exiled cards this way (#2594), and no other zone's.
    EXPECT_EQ(DefinedSpec::parse("ValidExile Card").reasons("Play", false), QStringList{});
    EXPECT_EQ(hand.reasons("Play", false), QStringList{QStringLiteral("defined:Play.ValidHand Card.YouOwn")});
    EXPECT_EQ(DefinedSpec::parse("ValidGraveyard Card").reasons("Play", false),
              QStringList{QStringLiteral("defined:Play.ValidGraveyard Card")});
    // Any other effect acts on the battlefield and can't reach a card in that zone.
    EXPECT_EQ(hand.reasons("PutCounter", true),
              QStringList{QStringLiteral("defined:PutCounter.ValidHand Card.YouOwn")});
    EXPECT_EQ(hand.reasons("Destroy", false), QStringList{QStringLiteral("defined:Destroy.ValidHand Card.YouOwn")});
    // #2563: a Pump reads it where its PumpZone$ reaches (ChangeZoneAndPutCounterReadValidSelectors below).
    EXPECT_EQ(hand.reasons("Pump", true), QStringList{});
    // A selector the server doesn't understand still names its part.
    const DefinedSpec unreadable = DefinedSpec::parse("ValidExile Creature.Bogus$Prop");
    EXPECT_TRUE(unreadable.reasons("ChangeZone", false).contains(QStringLiteral("valid:Bogus$Prop")));
}

TEST(DefcardMemoryZoneForms, BattlefieldValidParsesCombatReferences)
{
    // `blockedBySource` is answered only for battlefield cards, so a plain `Valid` accepts it.
    const DefinedSpec blocked = DefinedSpec::parse("Valid Creature.blockedBySource");
    EXPECT_EQ(blocked.kind, DefinedSpec::ValidCards);
    EXPECT_TRUE(blocked.isSupported());
    EXPECT_TRUE(blocked.reasons("ChangeZone", true).isEmpty());
    // A zone-scoped form names non-battlefield cards; a combat reference stays unreadable there.
    EXPECT_FALSE(DefinedSpec::parse("ValidGraveyard Creature.blockedBySource").isSupported());
}

TEST(DefcardMemoryZoneForms, CombinedFormsJudgeEachPartForTheApi)
{
    // A graveyard part is read by ChangeZone, refused for the effects that act on the battlefield.
    const DefinedSpec both = DefinedSpec::parse("Valid Card.Self & ValidGraveyard Card.YouOwn");
    EXPECT_EQ(both.kind, DefinedSpec::Combined);
    EXPECT_TRUE(both.isSupported());
    EXPECT_TRUE(both.reasons("ChangeZone", true).isEmpty());
    EXPECT_EQ(both.reasons("Pump", true),
              QStringList{QStringLiteral("defined:Pump.Valid Card.Self & ValidGraveyard Card.YouOwn")});

    // A player part still names no card for Pump (and only Pump reads it).
    const DefinedSpec withPlayer = DefinedSpec::parse("You & Valid Permanent.YouCtrl");
    EXPECT_EQ(withPlayer.kind, DefinedSpec::Combined);
    EXPECT_TRUE(withPlayer.reasons("Pump", true).isEmpty());
    EXPECT_EQ(withPlayer.reasons("Destroy", false),
              QStringList{QStringLiteral("defined:Destroy.You & Valid Permanent.YouCtrl")});

    // A zone-scoped part is read by the zone move too.
    const DefinedSpec zoned = DefinedSpec::parse("Self & ValidHand Card.IsRemembered");
    EXPECT_EQ(zoned.kind, DefinedSpec::Combined);
    EXPECT_TRUE(zoned.reasons("ChangeZone", false).isEmpty());
    EXPECT_EQ(zoned.reasons("PutCounter", false),
              QStringList{QStringLiteral("defined:PutCounter.Self & ValidHand Card.IsRemembered")});

    // A union with an exiled-with part names no single origin the server can plan from, so it stays manual.
    const DefinedSpec exiled = DefinedSpec::parse("ExiledWith & Valid Card");
    EXPECT_EQ(exiled.kind, DefinedSpec::Combined);
    EXPECT_EQ(exiled.reasons("ChangeZone", true),
              QStringList{QStringLiteral("defined:ChangeZone.ExiledWith & Valid Card")});
}

TEST(DefcardMemoryZoneForms, FilteredRememberingMustBeReadable)
{
    const DefinedSpec remembered = DefinedSpec::parse("Remembered.Creature");
    EXPECT_EQ(remembered.kind, DefinedSpec::Remembered);
    EXPECT_TRUE(remembered.isSupported());
    EXPECT_EQ(remembered.reasons("Pump", false), QStringList{});

    const DefinedSpec unreadable = DefinedSpec::parse("Remembered.Creature.Bogus$Prop");
    EXPECT_EQ(unreadable.kind, DefinedSpec::Remembered);
    EXPECT_FALSE(unreadable.isSupported());
    EXPECT_TRUE(unreadable.reasons("Pump", false).contains(QStringLiteral("valid:Bogus$Prop")));
}

TEST(DefcardMemoryZoneForms, ChangeZoneAndPutCounterReadValidSelectors)
{
    EXPECT_TRUE(supported(card(QStringLiteral("ChangeZone | Defined$ Valid Card.Self | Origin$ Battlefield | "
                                              "Destination$ Hand"))));
    EXPECT_TRUE(supported(card(QStringLiteral("PutCounter | Defined$ Valid Creature.YouCtrl+Other | "
                                              "CounterType$ P1P1 | CounterNum$ 1"))));
    // A zone-scoped form is read by the move's own Defined check and by its origin policy.
    EXPECT_TRUE(supported(card(QStringLiteral("ChangeZone | Defined$ ValidHand Card.nonChosenCard | Origin$ Hand | "
                                              "Destination$ Exile"))));
    // #2563: a Pump that can't reach the zone keeps the form manual; one whose PumpZone$ names it reads it.
    EXPECT_EQ(reasons(card(QStringLiteral("Pump | Defined$ ValidLibrary Creature | NumAtt$ 1"))),
              QStringList{QStringLiteral("param:Pump.PumpZone")});
    EXPECT_EQ(reasons(card(QStringLiteral("Pump | Defined$ ValidLibrary Creature | PumpZone$ Hand | NumAtt$ 1 | "
                                          "Duration$ Perpetual"))),
              QStringList{QStringLiteral("param:Pump.PumpZone")});
    EXPECT_EQ(reasons(card(QStringLiteral("Pump | Defined$ ValidLibrary Creature | PumpZone$ Library | NumAtt$ 1 | "
                                          "Duration$ Perpetual"))),
              QStringList{});
}
