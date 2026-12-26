// F3-4: memoryUseOf says when a permanent has to keep what it remembers between resolves.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/memory_spec.h>

using namespace rules;

namespace
{
MemoryUse useOf(const char *body)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n") + QString::fromLatin1(body);
    return memoryUseOf(CardScript::parse(text).faces[0]);
}
} // namespace

TEST(MemorySpecTest, SameChainOnlyDoesNotPersist)
{
    EXPECT_FALSE(useOf("A:AB$ Destroy | Cost$ T | ValidTgts$ Creature | RememberTargets$ True | SubAbility$ DBDraw\n"
                       "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | SubAbility$ DBClean\n"
                       "SVar:X:Remembered$Amount\n"
                       "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n")
                     .persistsRemembered);
}

TEST(MemorySpecTest, NothingRememberedDoesNotPersist)
{
    EXPECT_FALSE(useOf("A:AB$ Draw | Cost$ T | NumCards$ 1\nT:Mode$ Phase | Phase$ Upkeep | Execute$ TrigDraw\n"
                       "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n")
                     .persistsRemembered);
}

TEST(MemorySpecTest, TwoAbilitiesPersist)
{
    const MemoryUse use = useOf("A:AB$ Destroy | Cost$ T | ValidTgts$ Creature | RememberTargets$ True\n"
                                "T:Mode$ Phase | Phase$ Upkeep | Execute$ TrigDraw\n"
                                "SVar:TrigDraw:DB$ Draw | Defined$ Remembered | NumCards$ 1\n");
    EXPECT_TRUE(use.persistsRemembered);
}

TEST(MemorySpecTest, ReadThroughACountSvarPersists)
{
    EXPECT_TRUE(
        useOf("T:Mode$ ChangesZone | ValidCard$ Card.Self | Destination$ Battlefield | Execute$ TrigExile\n"
              "SVar:TrigExile:DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
              "RememberChanged$ True\n"
              "T:Mode$ Phase | Phase$ Upkeep | Execute$ TrigPump\n"
              "SVar:TrigPump:DB$ Pump | Defined$ You | NumAtt$ X\n"
              "SVar:X:Count$ValidExile Card.IsRemembered\n")
            .persistsRemembered);
}

TEST(MemorySpecTest, ReadByAStaticPersists)
{
    EXPECT_TRUE(useOf("A:AB$ Destroy | Cost$ T | ValidTgts$ Creature | RememberTargets$ True\n"
                      "S:Mode$ Continuous | Affected$ Creature.IsRemembered | AddPower$ 1\n")
                    .persistsRemembered);
}

TEST(MemorySpecTest, ReadByAReplacementPersists)
{
    EXPECT_TRUE(useOf("A:AB$ Destroy | Cost$ T | ValidTgts$ Creature | RememberTargets$ True\n"
                      "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Creature.IsRemembered | "
                      "ReplaceWith$ Prevent | Prevent$ True\n"
                      "SVar:Prevent:DB$ ReplaceEffect | VarName$ Prevented | VarValue$ 0\n")
                    .persistsRemembered);
}

TEST(MemorySpecTest, SagaChaptersPersist)
{
    EXPECT_TRUE(useOf("K:Chapter:2:DBOne,DBTwo\n"
                      "SVar:DBOne:DB$ Destroy | ValidTgts$ Creature | RememberTargets$ True\n"
                      "SVar:DBTwo:DB$ Draw | Defined$ Remembered | NumCards$ 1\n")
                    .persistsRemembered);
}

TEST(MemorySpecTest, SagaChapterThatBothRemembersAndReadsInOneChainDoesNot)
{
    EXPECT_FALSE(useOf("K:Chapter:2:DBOne,DBTwo\n"
                       "SVar:DBOne:DB$ Destroy | ValidTgts$ Creature | RememberTargets$ True | SubAbility$ DBRead\n"
                       "SVar:DBRead:DB$ Draw | Defined$ Remembered | NumCards$ 1\n"
                       "SVar:DBTwo:DB$ Draw | NumCards$ 1\n")
                     .persistsRemembered);
}

TEST(MemorySpecTest, ReaderThatRemembersFirstDoesNotCount)
{
    // The second ability remembers before it reads, so it never reads the first one's memory.
    EXPECT_FALSE(
        useOf("A:AB$ Destroy | Cost$ T | ValidTgts$ Creature | RememberTargets$ True\n"
              "T:Mode$ Phase | Phase$ Upkeep | Execute$ TrigRemember\n"
              "SVar:TrigRemember:DB$ Destroy | ValidTgts$ Creature | RememberTargets$ True | SubAbility$ DBRead\n"
              "SVar:DBRead:DB$ Draw | Defined$ Remembered | NumCards$ 1\n")
            .persistsRemembered);
}

TEST(MemorySpecTest, UnsupportedRememberingAbilityIsFlagged)
{
    const MemoryUse use = useOf("A:AB$ Frobnicate | Cost$ T | ValidTgts$ Creature | RememberTargets$ True\n"
                                "T:Mode$ Phase | Phase$ Upkeep | Execute$ TrigDraw\n"
                                "SVar:TrigDraw:DB$ Draw | Defined$ Remembered | NumCards$ 1\n");
    EXPECT_TRUE(use.persistsRemembered);
    EXPECT_TRUE(use.writerUnsupported);
}

TEST(MemorySpecTest, ChapterDoneByHandIsFlagged)
{
    const MemoryUse use = useOf("K:Chapter:2:DBOne,DBTwo\n"
                                "SVar:DBOne:DB$ Frobnicate | RememberDrawn$ True\n"
                                "SVar:DBTwo:DB$ Draw | Defined$ You | NumCards$ X\n"
                                "SVar:X:Remembered$Amount\n");
    EXPECT_TRUE(use.persistsRemembered);
    EXPECT_TRUE(use.writerUnsupported);
}

TEST(MemorySpecTest, AutomatedChapterIsNotFlagged)
{
    // The second chapter also reads the memory before it adds to it, which alone doesn't make it one to do by hand.
    const MemoryUse use = useOf("K:Chapter:2:DBOne,DBTwo\n"
                                "SVar:DBOne:DB$ Draw | Defined$ You | NumCards$ 1 | RememberDrawn$ True\n"
                                "SVar:DBTwo:DB$ Draw | Defined$ You | NumCards$ 1 | ConditionDefined$ Remembered | "
                                "ConditionPresent$ Card | RememberDrawn$ True\n");
    EXPECT_TRUE(use.persistsRemembered);
    EXPECT_FALSE(use.writerUnsupported);
    EXPECT_FALSE(use.writesAsItEnters);
}

TEST(MemorySpecTest, ReplacementThatRemembersIsFlagged)
{
    const MemoryUse use = useOf("R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | "
                                "ReplaceWith$ DBCounters\n"
                                "SVar:DBCounters:DB$ RemoveCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | "
                                "CounterNum$ 1 | RememberRemoved$ True\n"
                                "A:AB$ Draw | Cost$ T | NumCards$ X\n"
                                "SVar:X:Remembered$Amount\n");
    EXPECT_TRUE(use.persistsRemembered);
    EXPECT_TRUE(use.writerUnsupported);
}

TEST(MemorySpecTest, StepDoneAsItEntersIsNoted)
{
    const MemoryUse use = useOf("K:ETBReplacement:Copy:ChooseSpell\n"
                                "SVar:ChooseSpell:DB$ ChangeZone | ChangeType$ Instant.YouOwn | ChangeNum$ 1 | "
                                "Hidden$ True | Origin$ Graveyard | Destination$ Exile | RememberChanged$ True | "
                                "Mandatory$ True\n"
                                "A:AB$ Draw | Cost$ T | NumCards$ X\n"
                                "SVar:X:Remembered$Amount\n");
    EXPECT_TRUE(use.persistsRemembered);
    EXPECT_TRUE(use.writesAsItEnters);
}

TEST(MemorySpecTest, ChainRemembersFollowsTheChain)
{
    const CardScript script = CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                       "T:Mode$ Phase | Phase$ Upkeep | Execute$ TrigA\n"
                       "SVar:TrigA:DB$ Draw | NumCards$ 1 | SubAbility$ DBB\n"
                       "SVar:DBB:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | RememberChanged$ True\n"
                       "T:Mode$ Phase | Phase$ End | Execute$ TrigC\n"
                       "SVar:TrigC:DB$ Draw | NumCards$ 1\n"));
    const CardFace &face = script.faces[0];
    EXPECT_TRUE(chainRemembers(face, face.triggers[0]));
    EXPECT_FALSE(chainRemembers(face, face.triggers[1]));
}
