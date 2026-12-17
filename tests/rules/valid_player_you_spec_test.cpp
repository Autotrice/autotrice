// E1: `Affected$ You` is a player word, not a card selector: a player-keyword static (Hexproof / Shroud /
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
    // A mixed line also grants the keyword to permanents (KeywordGrant judges those; M2-3 reads the `You` part
    // as the player's keyword), but a keyword a player can't hold keeps the `You` refusal.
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
        bool CardFacts::*known;
        bool CardFacts::*controls;
    };
    const Form forms[] = {
        {"Creature.ControlledBy TargetedController", &CardFacts::targetedControllerKnown,
         &CardFacts::controlledByTargetedController},
        {"Creature.ControlledBy ChosenPlayer", &CardFacts::chosenPlayerKnown, &CardFacts::controlledByChosenPlayer},
        {"Creature.ControlledBy ParentTarget", &CardFacts::parentTargetKnown, &CardFacts::controlledByParentTarget}};
    for (const Form &form : forms) {
        const ValidSelector s = ValidSelector::parse(QString::fromLatin1(form.text));
        ASSERT_TRUE(s.isSupported()) << form.text;
        CardFacts yes = creature();
        yes.*form.known = true;
        yes.*form.controls = true;
        CardFacts no = creature();
        no.*form.known = true;
        EXPECT_EQ(s.matches(yes), Match::Yes) << form.text;
        EXPECT_EQ(s.matches(no), Match::No) << form.text;
        EXPECT_EQ(s.matches(creature()), Match::Unknown) << form.text; // nothing for the server to fill
    }
}

TEST(ValidPlayerYouSpecTest, SpawnerAndPlayerTargetHandlersStayRefused)
{
    // Spawner>... needs the spawning trigger's event stored on the delayed trigger/effect it creates; nothing does.
    {
        const FaceSupport s = supportOf("A:SP$ Destroy | ValidTgts$ Creature.ControlledBy Spawner>TriggeredTarget");
        ASSERT_EQ(s.abilities.size(), 1u);
        // ControlledBy Spawner>TriggeredTarget is read since A5 (#1432).
        EXPECT_TRUE(s.abilities[0].supported);
    }
    const FaceSupport pump = supportOf("A:SP$ Pump | ValidTgts$ Player | KW$ Hexproof");
    ASSERT_EQ(pump.abilities.size(), 1u);
    EXPECT_FALSE(pump.abilities[0].supported);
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
