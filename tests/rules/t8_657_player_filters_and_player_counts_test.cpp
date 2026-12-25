// t8-657: player filters and player counts. Scripts are copies of card shapes; checks go through checkSupport only.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport check(const char *text)
{
    return checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
}

bool anyReason(const FaceSupport &s, const QString &reason)
{
    for (const AbilitySupport &a : s.abilities) {
        if (a.reasons.contains(reason)) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST(PlayerFiltersAndCounts, EachExistingCounterOnAPermanentOrPlayerIsRead)
{
    const FaceSupport s = check("Name:T\nManaCost:3\nTypes:Artifact Creature Human\nPT:2/2\n"
                                "A:AB$ PutCounter | Cost$ T | ValidTgts$ Permanent,Player | CounterType$ "
                                "ExistingCounter | EachExistingCounter$ True | CounterNum$ 1 | SorcerySpeed$ True\n");
    EXPECT_FALSE(anyReason(s, QStringLiteral("valid:Player")));
    ASSERT_FALSE(s.abilities.isEmpty());
    EXPECT_TRUE(s.abilities.first().supported) << s.abilities.first().reasons.join(";").toStdString();
}

TEST(PlayerFiltersAndCounts, TriggeredEachExistingCounterOnAPermanentOrPlayerIsRead)
{
    const FaceSupport s =
        check("Name:T\nManaCost:3\nTypes:Creature Human\nPT:2/2\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
              "TrigInc\n"
              "SVar:TrigInc:DB$ PutCounter | ValidTgts$ Permanent,Player | CounterType$ ExistingCounter | "
              "EachExistingCounter$ True | CounterNum$ 1\n");
    EXPECT_FALSE(anyReason(s, QStringLiteral("valid:Player")));
}

TEST(PlayerFiltersAndCounts, PickedExistingCounterOnAPlayerStaysManual)
{
    // Without EachExistingCounter$ the caster picks one kind; the player branch reads only the each-kind form.
    const FaceSupport s = check("Name:T\nManaCost:3\nTypes:Artifact\n"
                                "A:AB$ PutCounter | Cost$ 3 T | ValidTgts$ Permanent,Player | CounterType$ "
                                "ExistingCounter | CounterNum$ 1\n");
    EXPECT_TRUE(anyReason(s, QStringLiteral("valid:Player")));
}

TEST(PlayerFiltersAndCounts, FixedKindOnAPermanentOrPlayerStaysManual)
{
    const FaceSupport s = check("Name:T\nManaCost:3\nTypes:Artifact\n"
                                "A:AB$ PutCounter | Cost$ T | ValidTgts$ Permanent,Player | CounterType$ P1P1 | "
                                "CounterNum$ 1\n");
    EXPECT_TRUE(anyReason(s, QStringLiteral("valid:Player")));
}
