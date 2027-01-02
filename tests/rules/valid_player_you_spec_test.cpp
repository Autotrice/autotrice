// `Affected$ You` is a player word, not a card selector: a player-keyword static (Hexproof / Shroud /
// Protection:<quality>) no longer reports `valid:You`, so it stops vetoing the abilities of its own card.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *lines)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n") + QString::fromLatin1(lines) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

QStringList reasonsOf(const char *lines)
{
    return supportOf(lines).vetoReasons;
}
} // namespace

TEST(ValidPlayerYouSpecTest, PlayerKeywordStaticsNoLongerReportValidYou)
{
    for (const char *line :
         {"S:Mode$ Continuous | Affected$ You | AddKeyword$ Hexproof | Description$ x",
          "S:Mode$ Continuous | Affected$ You | AddKeyword$ Shroud | Description$ x",
          "S:Mode$ Continuous | Affected$ You | AddKeyword$ Protection:Card.Red:red | Description$ x",
          "S:Mode$ Continuous | Affected$ You | AddKeyword$ Hexproof | EffectZone$ Battlefield | "
          "Description$ x"}) {
        const FaceSupport s = supportOf(line);
        EXPECT_TRUE(s.vetoReasons.isEmpty()) << line << ": " << s.vetoReasons.join(',').toStdString();
        EXPECT_FALSE(s.vetoed) << line;
    }
}

TEST(ValidPlayerYouSpecTest, PlayerKeywordStaticDoesNotVetoItsCardsAbility)
{
    const FaceSupport s = supportOf("S:Mode$ Continuous | Affected$ You | AddKeyword$ Hexproof | Description$ x\n"
                                    "A:AB$ Draw | Cost$ T | NumCards$ 1");
    EXPECT_FALSE(s.abilitiesVetoed);
    ASSERT_EQ(s.abilities.size(), 1u);
    EXPECT_TRUE(s.abilities[0].supported);
}

TEST(ValidPlayerYouSpecTest, StaticsThatAreNotPurelyAPlayerKeywordStayManual)
{
    // A mixed line also grants the keyword to permanents (KeywordGrant judges those; another reader reads the `You`
    // part as the player's keyword), but a keyword a player can't hold keeps the `You` refusal.
    EXPECT_TRUE(reasonsOf("S:Mode$ Continuous | Affected$ You,Creature.YouCtrl | AddKeyword$ Hexproof | Description$ x")
                    .isEmpty());
    EXPECT_TRUE(reasonsOf("S:Mode$ Continuous | Affected$ You,Creature.YouCtrl | AddKeyword$ Flying | Description$ x")
                    .contains(QStringLiteral("valid:You")));
    // A keyword a player can't hold.
    EXPECT_TRUE(reasonsOf("S:Mode$ Continuous | Affected$ You | AddKeyword$ Flying | Description$ x")
                    .contains(QStringLiteral("valid:You")));
    // A static that works from another zone is not read as the player's keyword.
    EXPECT_FALSE(reasonsOf("S:Mode$ Continuous | Affected$ You | AddKeyword$ Hexproof | EffectZone$ Graveyard | "
                           "Description$ x")
                     .isEmpty());
    // Extra params the player reader doesn't know.
    EXPECT_FALSE(reasonsOf("S:Mode$ Continuous | Affected$ You | AddKeyword$ Hexproof | AddPower$ 1 | Description$ x")
                     .isEmpty());
}

namespace
{
CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    return f;
}
} // namespace

TEST(ValidPlayerYouSpecTest, ControlledByTargetedControllerChosenPlayerParentTarget)
{
    struct Form
    {
        const char *text;
        void (*set)(CardFacts &, bool);
    };
    const Form forms[] = {
        {"Creature.ControlledBy TargetedController",
         [](CardFacts &f, bool v) {
             f.targetedControllerKnown = true;
             f.controlledByTargetedController = v;
         }},
        {"Creature.ControlledBy ChosenPlayer",
         [](CardFacts &f, bool v) {
             f.chosenPlayerKnown = true;
             f.controlledByChosenPlayer = v;
         }},
        {"Creature.ControlledBy ParentTarget",
         [](CardFacts &f, bool v) {
             f.parentTargetKnown = true;
             f.controlledByParentTarget = v;
         }},
    };
    for (const Form &form : forms) {
        const ValidSelector s = ValidSelector::parse(QString::fromLatin1(form.text));
        ASSERT_TRUE(s.isSupported()) << form.text;
        CardFacts yes = creature();
        form.set(yes, true);
        CardFacts no = creature();
        form.set(no, false);
        EXPECT_EQ(s.matches(yes), Match::Yes) << form.text;
        EXPECT_EQ(s.matches(no), Match::No) << form.text;
        EXPECT_EQ(s.matches(creature()), Match::Unknown) << form.text; // nothing for the server to fill
    }
}

TEST(ValidPlayerYouSpecTest, RemoveCounterOnATargetedPlayerIsSupported)
{
    // A player counter kind (or All) is taken off the targeted player, like PutCounter puts it on.
    for (const char *line : {"A:SP$ RemoveCounter | ValidTgts$ Player | CounterType$ poison | CounterNum$ 1",
                             "A:SP$ RemoveCounter | ValidTgts$ Opponent | CounterType$ Energy | CounterNum$ 2",
                             "A:SP$ RemoveCounter | ValidTgts$ Player | CounterType$ All",
                             "A:SP$ RemoveCounter | ValidTgts$ Player | CounterType$ All | CounterNum$ All",
                             "A:SP$ RemoveCounter | ValidTgts$ Player | CounterType$ poison"}) {
        const FaceSupport s = supportOf(line);
        ASSERT_EQ(s.abilities.size(), 1u) << line;
        EXPECT_TRUE(s.abilities[0].supported) << line << ": " << s.abilities[0].reasons.join(',').toStdString();
    }
}

TEST(ValidPlayerYouSpecTest, RemoveCounterOnACardOrMixedTargetStaysManual)
{
    // A card counter is not a player counter: only the targeted-player form is routed to the player path.
    const FaceSupport card = supportOf("A:SP$ RemoveCounter | ValidTgts$ Player | CounterType$ P1P1 | CounterNum$ 1");
    ASSERT_EQ(card.abilities.size(), 1u);
    EXPECT_FALSE(card.abilities[0].supported);
    EXPECT_TRUE(card.abilities[0].reasons.contains(QStringLiteral("valid:Player")));
    // A mixed card-or-player target still names a card the player path can't take.
    const FaceSupport mixed = supportOf("A:SP$ RemoveCounter | ValidTgts$ Creature,Player | CounterType$ poison");
    ASSERT_EQ(mixed.abilities.size(), 1u);
    EXPECT_FALSE(mixed.abilities[0].supported);
    EXPECT_TRUE(mixed.abilities[0].reasons.contains(QStringLiteral("valid:Player")));
}

TEST(ValidPlayerYouSpecTest, SpawnerControlledByFormsParse)
{
    // The reflexive trigger carries its spawner's event players. A delayed trigger still can't (Next).
    for (const char *line : {"A:SP$ Destroy | ValidTgts$ Creature.ControlledBy Spawner>TriggeredTarget",
                             "A:SP$ Destroy | ValidTgts$ Creature.ControlledBy Spawner>TriggeredPlayer",
                             "A:SP$ Destroy | ValidTgts$ Creature.ControlledBy Spawner>TriggeredDefendingPlayer"}) {
        const FaceSupport s = supportOf(line);
        ASSERT_EQ(s.abilities.size(), 1u) << line;
        EXPECT_TRUE(s.abilities[0].supported) << line << ": " << s.abilities[0].reasons.join(',').toStdString();
    }
}

TEST(ValidPlayerYouSpecTest, PumpAndOtherHandlersOnAPlayerTargetStayManual)
{
    // A player target for Pump needs player keyword state for every keyword; Destroy and Counter have no player
    // subject. They are not covered yet.
    for (const char *line : {"A:SP$ Pump | ValidTgts$ Player | KW$ Hexproof", "A:SP$ Destroy | ValidTgts$ Player",
                             "A:SP$ Counter | ValidTgts$ Player | TargetType$ Spell"}) {
        const FaceSupport s = supportOf(line);
        ASSERT_EQ(s.abilities.size(), 1u) << line;
        EXPECT_FALSE(s.abilities[0].supported) << line;
        EXPECT_TRUE(s.abilities[0].reasons.contains(QStringLiteral("valid:Player")))
            << line << ": " << s.abilities[0].reasons.join(',').toStdString();
    }
}

TEST(ValidPlayerYouSpecTest, ValidTgtsPlayerOnDamageGoesThroughPlayerSpec)
{
    // valid:Player already routes through PlayerSpec for a player-targeting API (DealDamage etc.), so no change is
    // needed there. Handlers without a player-target path (PutCounter, Pump, Destroy, ...) still refuse; the Pump
    // case above pins that.
    const FaceSupport s = supportOf("A:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 1");
    ASSERT_EQ(s.abilities.size(), 1u);
    EXPECT_FALSE(s.abilities[0].reasons.contains(QStringLiteral("valid:Player")));
}
