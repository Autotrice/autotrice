// Typed continuation structs and LinkBuilder read back exactly as their script lines do (#4656).
#include <gtest/gtest.h>
#include <libcockatrice/rules/link_builder.h>

using namespace rules;

namespace
{

LinkBuilder builderFor(const QString &line)
{
    const QStringList parts = line.split(QStringLiteral(" | "));
    const auto halves = [](const QString &part) {
        const int at = part.indexOf(QStringLiteral("$ "));
        return std::make_pair(part.left(at), part.mid(at + 2));
    };
    const auto head = halves(parts.first());
    LinkBuilder builder(head.first, head.second);
    for (int i = 1; i < parts.size(); ++i) {
        const auto pair = halves(parts[i]);
        builder.param(pair.first, pair.second);
    }
    return builder;
}

} // namespace

TEST(LinkBuilder, BuildEqualsParse)
{
    const QStringList samples{
        "DB$ Nothing",
        "DB$ Nothing | ValidTgts$ Creature.OppCtrl",
        "DB$ Nothing | SubAbility$ DBNext",
        "DB$ Cleanup | ClearRemembered$ True",
        "DB$ Cleanup | EmptyRemembered$ True",
        "DB$ Token | TokenScript$ c_1_1_a_soldier | TokenAmount$ 2",
        "DB$ Tap | Defined$ Self",
        "DB$ Connive | ConniveStage$ Draw | ConniveCtrl$ 1 | ConniveSubject$ 12 | ConniveNum$ 2 | ConniveLeft$ 1",
        "DB$ CharmMemory | Ability$ DBA,DBB | Restriction$ ThisTurn | Modes$ DBA",
        "DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | Destination$ Graveyard",
        "DB$ TargetOnly | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2",
        "DB$ PutCounter | Defined$ Self | CounterType$ LORE | CounterNum$ 3",
        "DB$ PutCounter | CounterType$ LORE | CounterNum$ 1",
        "DB$ Mill | Defined$ You",
        "DB$ Radiation | Num$ 2",
        "DB$ GainLife | UnlessCost$ 2",
        "DB$ Counter | ValidTgts$ Card | TargetType$ Spell",
        "DB$ Draw | Defined$ You | NumCards$ 1",
        "DB$ Animate | Defined$ Self | Types$ Creature,Artifact | Duration$ UntilEndOfTurn",
        "DB$ VoteDone | VoteResults$ A:1,B:2",
        "DB$ StoreSVar | SVar$ X | Type$ Number | Expression$ 3",
        "DB$ SetState | Mode$ TurnFaceUp | Optional$ True | ValidNewFace$ Card",
        "SP$ Attach | ValidTgts$ Creature.inZoneGraveyard | TgtZone$ Graveyard",
        "SP$ Destroy | ValidTgts$ Card",
        "AB$ Mana | Cost$ T | Produced$ G",
        "AB$ Draw | Forecast$ True | Cost$ 1 U",
        "AB$ Cycling | Cost$ 2",
        "AB$ Unearth | Cost$ B",
    };
    for (const QString &line : samples) {
        const LinkBuilder builder = builderFor(line);
        EXPECT_TRUE(builder.build() == ScriptAbility::parse(line)) << line.toStdString();
    }
}

TEST(LinkBuilder, TypedContinuationsMatchParse)
{
    const QList<std::pair<ScriptAbility, QString>> cases{
        {NothingLink{}.toAbility(), "DB$ Nothing"},
        {NothingLink{.validTgts = QStringLiteral("Creature.OppCtrl")}.toAbility(),
         "DB$ Nothing | ValidTgts$ Creature.OppCtrl"},
        {NothingLink{.subAbility = QStringLiteral("DBNext")}.toAbility(), "DB$ Nothing | SubAbility$ DBNext"},
        {CleanupLink{.clearRemembered = true}.toAbility(), "DB$ Cleanup | ClearRemembered$ True"},
        {CleanupLink{.emptyRemembered = true}.toAbility(), "DB$ Cleanup | EmptyRemembered$ True"},
        {TargetOnlyLink{.validTgts = QStringLiteral("Creature"),
                        .targetMin = QStringLiteral("0"),
                        .targetMax = QStringLiteral("2"),
                        .tgtPrompt = QStringLiteral("Pick")}
             .toAbility(),
         "DB$ TargetOnly | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2 | TgtPrompt$ Pick"},
        {TokenLink{.tokenScript = QStringLiteral("c_1_1_a_soldier"), .tokenAmount = 2}.toAbility(),
         "DB$ Token | TokenScript$ c_1_1_a_soldier | TokenAmount$ 2"},
        {TapLink{.defined = QStringLiteral("Self")}.toAbility(), "DB$ Tap | Defined$ Self"},
        {TapLink{.defined = QStringLiteral("You"),
                 .cardChoices = QStringLiteral("Artifact.YouCtrl,Creature.YouCtrl"),
                 .anyNumber = true,
                 .choiceAmount = 3,
                 .choiceExactly = true,
                 .choicePrompt = QStringLiteral("Tap 3")}
             .toAbility(),
         "DB$ Tap | Defined$ You | CardChoices$ Artifact.YouCtrl,Creature.YouCtrl | AnyNumber$ True | ChoiceAmount$ 3 "
         "| ChoiceExactly$ True | ChoicePrompt$ Tap 3"},
        {CharmMemoryLink{.ability = QStringLiteral("DBA,DBB"),
                         .restriction = QStringLiteral("ThisTurn"),
                         .modes = {QStringLiteral("DBA")}}
             .toAbility(),
         "DB$ CharmMemory | Ability$ DBA,DBB | Restriction$ ThisTurn | Modes$ DBA"},
        {ConniveStageLink{
             .stage = QStringLiteral("Draw"), .controllerId = 1, .subjectId = 12, .num = 2, .left = 1, .rest = {3, 4}}
             .toAbility(),
         "DB$ Connive | ConniveStage$ Draw | ConniveCtrl$ 1 | ConniveSubject$ 12 | ConniveNum$ 2 | ConniveLeft$ 1 | "
         "ConniveRest$ 3,4"},
        {ChosenModeRecordLink{.mode = QStringLiteral("DB1")}.toAbility(), "DB$ ChosenModeRecord | Mode$ DB1"},
        {StoreSVarLink{.svar = QStringLiteral("X"), .type = QStringLiteral("Number"), .expression = QStringLiteral("3")}
             .toAbility(),
         "DB$ StoreSVar | SVar$ X | Type$ Number | Expression$ 3"},
        {ChangeZoneLink{.defined = QStringLiteral("Remembered"),
                        .origin = QStringLiteral("Battlefield"),
                        .destination = QStringLiteral("Graveyard")}
             .toAbility(),
         "DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | Destination$ Graveyard"},
        {BranchProbeLink{.branchConditionSVar = QStringLiteral("X")}.toAbility(),
         "DB$ Branch | BranchConditionSVar$ X"},
        {UnlessCostProbeLink{.unlessCost = QStringLiteral("2")}.toAbility(), "DB$ GainLife | UnlessCost$ 2"},
        {SetStateLink{.mode = QStringLiteral("TurnFaceUp"),
                      .optional = true,
                      .validNewFace = QStringLiteral("Card"),
                      .turnUpStage = 7,
                      .turnUpCtrl = 1}
             .toAbility(),
         "DB$ SetState | Mode$ TurnFaceUp | Optional$ True | ValidNewFace$ Card | TurnUpStage$ 7 | TurnUpCtrl$ 1"},
        {SetStateLink{.mode = QStringLiteral("Transform"), .defined = QStringLiteral("Self")}.toAbility(),
         "DB$ SetState | Mode$ Transform | Defined$ Self"},
        {AnimateLink{.defined = QStringLiteral("Self"),
                     .types = QStringLiteral("Creature,Artifact"),
                     .duration = QStringLiteral("UntilEndOfTurn")}
             .toAbility(),
         "DB$ Animate | Defined$ Self | Types$ Creature,Artifact | Duration$ UntilEndOfTurn"},
        {PutCounterLink{.defined = QStringLiteral("Self"), .counterType = QStringLiteral("LORE"), .counterNum = 3}
             .toAbility(),
         "DB$ PutCounter | Defined$ Self | CounterType$ LORE | CounterNum$ 3"},
        {PutCounterLink{.counterType = QStringLiteral("LORE"), .counterNum = 1}.toAbility(),
         "DB$ PutCounter | CounterType$ LORE | CounterNum$ 1"},
        {VoteDoneLink{.voteReveal = QStringList{QStringLiteral("YQ=="), QStringLiteral("Yg==")}}.toAbility(),
         "DB$ VoteDone | VoteReveal$ YQ==,Yg=="},
        {VoteDoneLink{.voteResults = QStringList{QStringLiteral("1=A"), QStringLiteral("2=B")}}.toAbility(),
         "DB$ VoteDone | VoteResults$ 1=A,2=B"},
        {RepeatEachLink{.repeatPlayers = QStringLiteral("Player"), .repeatSubAbility = QStringLiteral("DBVote")}
             .toAbility(),
         "DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBVote"},
        {AttachLink{.validTgts = QStringLiteral("Creature.inZoneGraveyard"), .tgtZone = QStringLiteral("Graveyard")}
             .toAbility(),
         "SP$ Attach | ValidTgts$ Creature.inZoneGraveyard | TgtZone$ Graveyard"},
        {AttachLink{.validTgts = QStringLiteral("Creature")}.toAbility(), "SP$ Attach | ValidTgts$ Creature"},
        {CounterLink{.validTgts = QStringLiteral("Card"), .targetType = QStringLiteral("Spell")}.toAbility(),
         "DB$ Counter | ValidTgts$ Card | TargetType$ Spell"},
        {VentureLink{.undercity = true}.toAbility(), "DB$ Venture | Undercity$ True"},
        {TakeInitiativeLink{}.toAbility(), "DB$ TakeInitiative"},
        {BecomeMonarchLink{}.toAbility(), "DB$ BecomeMonarch"},
        {DrawLink{.defined = QStringLiteral("You"), .numCards = 1}.toAbility(),
         "DB$ Draw | Defined$ You | NumCards$ 1"},
        {DestroyLink{.validTgts = QStringLiteral("Card")}.toAbility(), "SP$ Destroy | ValidTgts$ Card"},
        {BookkeepingLink{.clearNotedCardsFor = {QStringLiteral("Discard"), QStringLiteral("Draw")}}.toAbility(),
         "DB$ Bookkeeping | ClearNotedCardsFor$ Discard,Draw"},
        {ManaAbilityLink{.cost = QStringLiteral("T"), .produced = QStringLiteral("G")}.toAbility(),
         "AB$ Mana | Cost$ T | Produced$ G"},
        {CyclingAbilityLink{}.toAbility(), "AB$ Cycling"},
        {UnearthAbilityLink{}.toAbility(), "AB$ Unearth"},
    };
    for (const auto &[built, line] : cases) {
        EXPECT_TRUE(built == ScriptAbility::parse(line)) << line.toStdString();
    }
}

TEST(LinkBuilder, ParamOrderKept)
{
    const ScriptAbility link =
        LinkBuilder::db("Draw").param("NumCards", 2).param("Defined", "You").sub("DBNext").build();
    ASSERT_EQ(link.params.size(), 3); // the `DB$ Draw` head is kind and api, not a param
    EXPECT_EQ(link.params[0].first, "NumCards");
    EXPECT_EQ(link.params[0].second, "2");
    EXPECT_EQ(link.params[1].first, "Defined");
    EXPECT_EQ(link.params[2].first, "SubAbility");
}

TEST(LinkBuilder, PreservesDelimitersInValuesWithoutReparsing)
{
    const ScriptAbility link = TargetOnlyLink{.tgtPrompt = QStringLiteral("Pick A | B$ C")}.toAbility();
    ASSERT_EQ(link.params.size(), 1);
    EXPECT_EQ(link.params[0].first, "TgtPrompt");
    EXPECT_EQ(link.params[0].second, "Pick A | B$ C");
}

TEST(LinkBuilder, InvalidKindReturnsInvalidAbility)
{
    EXPECT_FALSE(LinkBuilder(QStringLiteral("Count"), QStringLiteral("Valid")).build().isValid());
}
