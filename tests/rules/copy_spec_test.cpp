// Fixtures are made-up cards written in Forge's script syntax. The corpus test at the bottom reads a real
// cardsfolder from FORGE_CARDSFOLDER (skipped when unset) and only counts; nothing is copied.

#include <QHash>
#include <QSet>
#include <algorithm>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CopySpec parseLine(const QString &abilityText, const QMap<QString, QString> &svars = {})
{
    CopySpec spec;
    const ScriptAbility line = ScriptAbility::parse(abilityText);
    EXPECT_TRUE(CopySpec::parse(line, svars, spec)) << abilityText.toStdString();
    return spec;
}

CardFace faceOf(const QString &text)
{
    return CardScript::parse(text).faces.value(0);
}
} // namespace

TEST(CopySpecApi, OtherApisAreNotCopies)
{
    CopySpec spec;
    EXPECT_FALSE(CopySpec::parse(ScriptAbility::parse("SP$ Draw | NumCards$ 2"), {}, spec));
    EXPECT_FALSE(CopySpec::parse(ScriptAbility::parse("Mode$ ChangesZone | Origin$ Any"), {}, spec));
    EXPECT_FALSE(CopySpec::parse(ScriptAbility::parse("Count$Valid Creature"), {}, spec));
}

TEST(CopyPermanent, TargetedPlain)
{
    const CopySpec s =
        parseLine("SP$ CopyPermanent | Cost$ 2 U | ValidTgts$ Creature.YouCtrl | TgtPrompt$ Select a creature");
    EXPECT_EQ(s.api, CopySpec::Api::CopyPermanent);
    EXPECT_EQ(s.kind, "SP");
    EXPECT_EQ(s.validTgts, "Creature.YouCtrl");
    EXPECT_EQ(s.numCopies, 1);
    EXPECT_FALSE(s.numCopiesIsExpr);
    EXPECT_FALSE(s.tapped);
    EXPECT_EQ(s.duration, CopySpec::Duration::Permanent);
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
}

TEST(CopyPermanent, SelfWithTokenFlags)
{
    const CopySpec s = parseLine("DB$ CopyPermanent | Defined$ Self | NumCopies$ 2 | TokenTapped$ True | "
                                 "TokenAttacking$ True | PumpKeywords$ Haste & Flying | PumpDuration$ EOT | "
                                 "AddTypes$ Artifact & Legendary | SetPower$ 1 | SetToughness$ 4");
    EXPECT_EQ(s.defined, "Self");
    EXPECT_EQ(s.numCopies, 2);
    EXPECT_TRUE(s.tapped);
    EXPECT_TRUE(s.attacking);
    EXPECT_EQ(s.pumpKeywords, (QStringList{"Haste", "Flying"}));
    EXPECT_EQ(s.addTypes, (QStringList{"Artifact", "Legendary"}));
    EXPECT_TRUE(s.setsPower);
    EXPECT_EQ(s.setPower, 1);
    EXPECT_TRUE(s.setsToughness);
    EXPECT_EQ(s.setToughness, 4);
    EXPECT_EQ(s.duration, CopySpec::Duration::EndOfTurn);
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
}

TEST(CopyPermanent, NumCopiesThroughCountExpr)
{
    const QMap<QString, QString> svars{{"X", "Count$Valid Creature.YouCtrl"}, {"Y", "Count$BogusCount"}};
    const CopySpec x = parseLine("SP$ CopyPermanent | ValidTgts$ Creature | NumCopies$ X", svars);
    EXPECT_TRUE(x.numCopiesIsExpr);
    EXPECT_TRUE(x.isSupported()) << x.unsupported.join(",").toStdString();
    BoardView board;
    CardFacts creature;
    creature.typesKnown = true;
    creature.types = {"Creature"};
    creature.youControl = true;
    board.battlefield = {creature, creature, creature};
    EXPECT_EQ(x.numCopiesExpr.evaluate(board), 3);

    const CopySpec y = parseLine("SP$ CopyPermanent | ValidTgts$ Creature | NumCopies$ Y", svars);
    EXPECT_TRUE(y.numCopiesIsExpr);
    EXPECT_FALSE(y.isSupported());
    EXPECT_TRUE(y.unsupported.contains("expr:CopyPermanent.NumCopies"));

    const CopySpec missing = parseLine("SP$ CopyPermanent | ValidTgts$ Creature | NumCopies$ Z", svars);
    EXPECT_FALSE(missing.isSupported());
    const CopySpec zero = parseLine("SP$ CopyPermanent | ValidTgts$ Creature | NumCopies$ 0");
    EXPECT_FALSE(zero.isSupported());
}

TEST(CopyPermanent, ReasonsForEverythingElse)
{
    const CopySpec eot = parseLine("SP$ CopyPermanent | ValidTgts$ Creature | AtEOT$ ExileCombat");
    EXPECT_TRUE(eot.isSupported()) << eot.unsupported.join(",").toStdString();
    const CopySpec nonLegendary =
        parseLine("SP$ CopyPermanent | ValidTgts$ Creature | NonLegendary$ True | SetColor$ ChosenColor");
    EXPECT_EQ(nonLegendary.unsupported, (QStringList{"value:CopyPermanent.SetColor"}));
    const CopySpec remembered = parseLine("DB$ CopyPermanent | Defined$ RememberedLKI");
    EXPECT_TRUE(remembered.isSupported()) << remembered.unsupported.join(",").toStdString();
    const CopySpec xPower = parseLine("DB$ CopyPermanent | Defined$ Self | SetPower$ X");
    EXPECT_EQ(xPower.unsupported, (QStringList{"expr:CopyPermanent.SetPower"}));
    const CopySpec longPump =
        parseLine("DB$ CopyPermanent | Defined$ Self | PumpKeywords$ Haste | PumpDuration$ UntilYourNextTurn");
    EXPECT_EQ(longPump.duration, CopySpec::Duration::UntilYourNextTurn);
    EXPECT_EQ(longPump.durationText, "UntilYourNextTurn");
    EXPECT_EQ(longPump.unsupported, QStringList{});
    EXPECT_TRUE(longPump.pumpIsHasteUntilNextTurn());
    const CopySpec protection = parseLine("DB$ CopyPermanent | Defined$ Self | PumpKeywords$ Frobnicate");
    EXPECT_FALSE(protection.isSupported());
    const CopySpec colorSelector = parseLine("SP$ CopyPermanent | ValidTgts$ Creature.Unreadable");
    EXPECT_FALSE(colorSelector.isSupported());
    const CopySpec manyTargets = parseLine("SP$ CopyPermanent | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2");
    EXPECT_EQ(manyTargets.unsupported, QStringList{}); // the tokens of each target
    const CopySpec manyClone = parseLine("SP$ Clone | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2");
    EXPECT_EQ(manyClone.unsupported, (QStringList{"targets:many"}));
    const CopySpec nothing = parseLine("SP$ CopyPermanent | NumCopies$ 2");
    EXPECT_EQ(nothing.unsupported, (QStringList{"source:CopyPermanent"}));
    const CopySpec populate = parseLine("DB$ CopyPermanent | Populate$ True");
    EXPECT_TRUE(populate.populate);
    EXPECT_TRUE(populate.isSupported());
}

TEST(CopyPermanent, AbilityLevelAndAiParamsAreIgnored)
{
    const CopySpec s = parseLine("AB$ CopyPermanent | Cost$ 3 W T | ValidTgts$ Artifact.YouCtrl | Defined$ Targeted | "
                                 "SorcerySpeed$ True | ActivationLimit$ 1 | AILogic$ Always | StackDescription$ None | "
                                 "SpellDescription$ Copy it. | SubAbility$ DBCleanup");
    EXPECT_EQ(s.kind, "AB");
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
}

TEST(CloneSpec, ChoicesAndCloneTarget)
{
    const CopySpec s = parseLine("DB$ Clone | Choices$ Creature.Other | Optional$ True | CloneTarget$ Self | "
                                 "Duration$ UntilEndOfTurn | AddTypes$ Artifact | SetPower$ 2 | SetToughness$ 2");
    EXPECT_EQ(s.api, CopySpec::Api::Clone);
    EXPECT_EQ(s.choices, "Creature.Other");
    EXPECT_EQ(s.choicesSelector.matches([] {
        CardFacts c;
        c.typesKnown = true;
        c.types = {"Creature"};
        return c;
    }()),
              Match::Yes);
    EXPECT_TRUE(s.optional);
    EXPECT_EQ(s.cloneTarget, "Self");
    EXPECT_EQ(s.duration, CopySpec::Duration::EndOfTurn);
    EXPECT_EQ(s.addTypes, (QStringList{"Artifact"}));
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
}

TEST(CloneSpec, TargetedAndOtherCloneTargets)
{
    const CopySpec t = parseLine("AB$ Clone | Cost$ 2 | ValidTgts$ Creature.YouCtrl | CloneTarget$ ParentTarget");
    EXPECT_TRUE(t.isSupported()) << t.unsupported.join(",").toStdString();
    const CopySpec replaced = parseLine("DB$ Clone | Defined$ Targeted | CloneTarget$ ReplacedCard");
    EXPECT_TRUE(replaced.isSupported());
    const CopySpec valid =
        parseLine("DB$ Clone | Defined$ Self | CloneTarget$ Valid Creature.YouCtrl+NotDefinedTargeted");
    EXPECT_EQ(valid.unsupported, QStringList{}); // read since CLONE-TARGET; the server checks the shape
    const CopySpec nextTurn =
        parseLine("DB$ Clone | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1 | "
                  "Duration$ UntilYourNextTurn | NewName$ Test Mimic | AddTypes$ Legendary & Creature");
    EXPECT_EQ(nextTurn.unsupported, QStringList{});
    EXPECT_EQ(nextTurn.duration, CopySpec::Duration::UntilYourNextTurn);
    // #2637: a temporary copy may keep the activated ability that made it; a spell has no such ability to keep
    const CopySpec nextTurnGain =
        parseLine("AB$ Clone | Cost$ 1 | ValidTgts$ Creature | Duration$ UntilYourNextTurn | GainThisAbility$ True");
    EXPECT_EQ(nextTurnGain.unsupported, QStringList{});
    EXPECT_TRUE(nextTurnGain.gainThisAbility);
    EXPECT_EQ(nextTurnGain.duration, CopySpec::Duration::UntilYourNextTurn);
    const CopySpec spellGain =
        parseLine("SP$ Clone | ValidTgts$ Creature | Duration$ UntilYourNextTurn | GainThisAbility$ True");
    EXPECT_EQ(spellGain.unsupported, (QStringList{"param:Clone.GainThisAbility"}));
    const CopySpec whileSource = parseLine("DB$ Clone | Choices$ Creature | Duration$ UntilHostLeavesPlay");
    EXPECT_EQ(whileSource.unsupported, QStringList{}); // read since #3682: tied to the source
    EXPECT_EQ(whileSource.duration, CopySpec::Duration::UntilHostLeavesPlay);
    const CopySpec longer = parseLine("DB$ Clone | Choices$ Creature | Duration$ UntilTargetedUntaps");
    EXPECT_EQ(longer.unsupported, (QStringList{"duration:UntilTargetedUntaps"}));
    const CopySpec zone = parseLine("DB$ Clone | Choices$ Creature | ChoiceZone$ Graveyard | AddKeywords$ Flying | "
                                    "GainThisAbility$ True | NonLegendary$ True");
    EXPECT_EQ(zone.unsupported, (QStringList{"param:Clone.GainThisAbility"}));
    EXPECT_EQ(zone.choiceZone, QString("Graveyard"));
    // #4784: the source's own pick from a card in exile is read (and run by the Clone handler); the other zones and
    // any exile form with a target or a Defined$ becomer are not.
    const CopySpec exile = parseLine("DB$ Clone | Choices$ Creature.ExiledWithSource | ChoiceZone$ Exile");
    EXPECT_EQ(exile.unsupported, QStringList{});
    EXPECT_EQ(exile.choiceZone, QString("Exile"));
    EXPECT_TRUE(exile.picksCopiedCardFromExile());
    EXPECT_FALSE(parseLine("DB$ Clone | ValidTgts$ Creature | ChoiceZone$ Exile").picksCopiedCardFromExile());
    EXPECT_FALSE(
        parseLine("DB$ Clone | Choices$ Creature | Defined$ Self | ChoiceZone$ Exile").picksCopiedCardFromExile());
    const CopySpec hand = parseLine("DB$ Clone | Choices$ Creature | ChoiceZone$ Hand");
    EXPECT_EQ(hand.unsupported, (QStringList{"value:Clone.ChoiceZone"}));
    EXPECT_FALSE(rules::checkAbilityLink(ScriptAbility::parse("DB$ Clone | Choices$ Creature | ChoiceZone$ Exile"),
                                         false, nullptr)
                     .contains("param:Clone.ChoiceZone"));
    EXPECT_TRUE(rules::checkAbilityLink(ScriptAbility::parse("DB$ Clone | ValidTgts$ Creature | ChoiceZone$ Exile"),
                                        false, nullptr)
                    .contains("param:Clone.ChoiceZone"));
    // Token-only flags are not Clone parameters.
    const CopySpec tokenFlag = parseLine("DB$ Clone | Choices$ Creature | TokenTapped$ True");
    EXPECT_EQ(tokenFlag.unsupported, (QStringList{"param:Clone.TokenTapped"}));
}

TEST(CloneSpec, TriggeredGainThisAbilityReadsAddSVarsThatNameThemselves)
{
    const QMap<QString, QString> svars{
        {"TrigCopy", "DB$ Clone | ValidTgts$ Creature.Other | GainThisAbility$ True | AddSVars$ TrigCopy,X"},
        {"X", "Count$Valid Creature.YouCtrl"}};
    const CopySpec s = parseLine(svars.value("TrigCopy"), svars);
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_TRUE(s.gainThisAbility);
    EXPECT_EQ(s.grantedSelfSvar, QString("TrigCopy"));
    EXPECT_EQ(s.addSVars, (QStringList{"TrigCopy", "X"}));
    EXPECT_EQ(s.grantedAbility.split('\n').size(), 2);
    EXPECT_TRUE(s.grantedAbility.startsWith("SVar:TrigCopy:DB$ Clone"));

    // The line must be one of the SVars it lists, and every name must exist on the face.
    const CopySpec notSelf = parseLine("DB$ Clone | ValidTgts$ Creature | GainThisAbility$ True | AddSVars$ X", svars);
    // The gain form is refused, and nothing granted then runs the bare AddSVars$.
    EXPECT_EQ(notSelf.unsupported, (QStringList{"param:Clone.GainThisAbility", "param:Clone.AddSVars"}));
    const CopySpec missing =
        parseLine("DB$ Clone | ValidTgts$ Creature | GainThisAbility$ True | AddSVars$ Nope", svars);
    EXPECT_EQ(missing.unsupported, (QStringList{"value:Clone.AddSVars", "param:Clone.AddSVars"}));
    // AddSVars$ without GainThisAbility$ (it keeps triggers or statics we cannot add) stays manual.
    const CopySpec alone = parseLine("DB$ Clone | ValidTgts$ Creature | AddSVars$ X", svars);
    EXPECT_EQ(alone.unsupported, (QStringList{"param:Clone.AddSVars"}));
    // An activated line with AddSVars$ stays manual.
    EXPECT_FALSE(parseLine("AB$ Clone | Cost$ T | ValidTgts$ Creature | GainThisAbility$ True | AddSVars$ X", svars)
                     .isSupported());
    // Q5a: a temporary clone that keeps the triggered line is read: the revert drops the grant with the copy.
    const QMap<QString, QString> temp{
        {"T", "DB$ Clone | ValidTgts$ Creature | GainThisAbility$ True | Duration$ UntilEndOfTurn | AddSVars$ T"}};
    EXPECT_TRUE(parseLine(temp.value("T"), temp).isSupported());
}

TEST(CloneSpec, AConditionIsLeftToTheResolversGate)
{
    const QMap<QString, QString> svars{
        {"TrigCopy", "DB$ Clone | Optional$ True | ValidTgts$ Artifact.Other,Enchantment.Other | TargetMin$ 0 | "
                     "TargetMax$ 1 | GainThisAbility$ True | AddSVars$ TrigCopy | ConditionCheckSVar$ X | "
                     "ConditionSVarCompare$ LT1"},
        {"X", "Count$Monarch.1.0"}};
    const CopySpec s = parseLine(svars.value("TrigCopy"), svars);
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_TRUE(s.gainThisAbility);
    // A copied spell has no such gate.
    EXPECT_FALSE(parseLine("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | ConditionCheckSVar$ X", svars)
                     .isSupported());
}

TEST(CloneSpec, TheEntersAsACopyFormWithAConditionStaysManual)
{
    // The as-enters question has no condition gate.
    const CardFace plain = CardScript::parse("Name:Test Ooze\nManaCost:2\nTypes:Creature Ooze\nPT:0/0\n"
                                             "K:ETBReplacement:Copy:DBCopy:Optional\n"
                                             "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n")
                               .faces[0];
    EXPECT_TRUE(EtbCopySpec::parse(plain).unsupported.isEmpty());
    const CardFace gated =
        CardScript::parse("Name:Test Ooze\nManaCost:2\nTypes:Creature Ooze\nPT:0/0\n"
                          "K:ETBReplacement:Copy:DBCopy:Optional\n"
                          "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | ConditionCheckSVar$ N | "
                          "ConditionSVarCompare$ EQ1\nSVar:N:Remembered$Amount\n")
            .faces[0];
    EXPECT_FALSE(EtbCopySpec::parse(gated).unsupported.isEmpty());
    // The Mimeoplasm's shape: the keyword starts another chain, whose last link is a Clone with a condition.
    const CardFace chained =
        CardScript::parse("Name:Test Ooze\nManaCost:2\nTypes:Creature Ooze\nPT:0/0\n"
                          "K:ETBReplacement:Copy:ChooseTwo:Optional\n"
                          "SVar:ChooseTwo:DB$ ChooseCard | Defined$ You | Amount$ 2 | Choices$ Creature | "
                          "ChoiceZone$ Graveyard | RememberChosen$ True | SubAbility$ CopyChosen\n"
                          "SVar:CopyChosen:DB$ Clone | Defined$ ChosenCard | ConditionCheckSVar$ N | "
                          "ConditionSVarCompare$ EQ1\nSVar:N:Remembered$Amount\n")
            .faces[0];
    EXPECT_FALSE(EtbCopySpec::parse(chained).unsupported.isEmpty());
}

TEST(CloneSpec, GainThisAbilityOnAnSvarLineWithoutAddSVars)
{
    // Q5a: a line held by an SVar is run by a trigger (`Execute$`) or an ability (`SubAbility$`) of the host, even
    // when it says `AB$`: the copy keeps what runs it, never an activated ability of its own.
    const QMap<QString, QString> svars{
        {"MimicCopy", "AB$ Clone | Cost$ 1 | Defined$ TriggeredCardLKICopy | GainThisAbility$ True"},
        {"RootCopy", "DB$ Clone | Defined$ Remembered | GainThisAbility$ True"},
        {"Brief", "DB$ Clone | Defined$ Self | Duration$ UntilYourNextTurn | GainThisAbility$ True"}};
    const CopySpec trig = parseLine(svars.value("MimicCopy"), svars);
    EXPECT_TRUE(trig.isSupported()) << trig.unsupported.join(",").toStdString();
    EXPECT_EQ(trig.grantedSelfSvar, QString("MimicCopy"));
    EXPECT_EQ(trig.grantedAbility, QString("SVar:MimicCopy:") + svars.value("MimicCopy"));
    const CopySpec root = parseLine(svars.value("RootCopy"), svars);
    EXPECT_TRUE(root.isSupported()) << root.unsupported.join(",").toStdString();
    EXPECT_EQ(root.grantedSelfSvar, QString("RootCopy"));
    const CopySpec brief = parseLine(svars.value("Brief"), svars);
    EXPECT_TRUE(brief.isSupported()) << brief.unsupported.join(",").toStdString();
    EXPECT_EQ(brief.duration, CopySpec::Duration::UntilYourNextTurn);
    // No SVar holds this line and it is a DB: it has nothing to be run by on the host.
    const CopySpec loose = parseLine("DB$ Clone | Defined$ Imprinted | GainThisAbility$ True", svars);
    EXPECT_EQ(loose.unsupported, (QStringList{"param:Clone.GainThisAbility"}));
}

TEST(CloneSpec, GrantedLinesMustCarryTheSvarsTheyRun)
{
    const QMap<QString, QString> chain{
        {"TrigEnter",
         "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigEnterBis"},
        {"TrigEnterBis", "DB$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ TrigEnterTer"},
        {"TrigEnterTer", "DB$ GainLife | LifeAmount$ 1"}};
    // Execute$ names an SVar the copy does not keep.
    const CopySpec missing =
        parseLine("DB$ CopyPermanent | Defined$ Self | AddTriggers$ TrigEnter | AddSVars$ TrigEnter", chain);
    EXPECT_EQ(missing.unsupported, (QStringList{"value:CopyPermanent.AddTriggers"}));
    // The trigger and its first link are kept, but that link's own SubAbility$ is not.
    const CopySpec deep = parseLine(
        "DB$ CopyPermanent | Defined$ Self | AddTriggers$ TrigEnter | AddSVars$ TrigEnter,TrigEnterBis", chain);
    EXPECT_EQ(deep.unsupported, (QStringList{"value:CopyPermanent.AddTriggers"}));
    // Every SVar the chain reaches is granted: accepted.
    const CopySpec complete = parseLine(
        "DB$ CopyPermanent | Defined$ Self | AddTriggers$ TrigEnter | AddSVars$ TrigEnter,TrigEnterBis,TrigEnterTer",
        chain);
    EXPECT_TRUE(complete.isSupported()) << complete.unsupported.join(",").toStdString();
}

TEST(CloneSpec, GrantedAbilityChainMustBeGranted)
{
    const QMap<QString, QString> svars{
        {"ABDraw", "AB$ Draw | Cost$ T | Defined$ You | NumCards$ 1 | SubAbility$ DBGain"},
        {"DBGain", "DB$ GainLife | LifeAmount$ 2"}};
    const CopySpec missing = parseLine("DB$ Clone | Choices$ Creature | AddAbilities$ ABDraw", svars);
    EXPECT_EQ(missing.unsupported, (QStringList{"value:Clone.AddAbilities"}));
    const CopySpec complete =
        parseLine("DB$ Clone | Choices$ Creature | AddAbilities$ ABDraw | AddSVars$ DBGain", svars);
    EXPECT_TRUE(complete.isSupported()) << complete.unsupported.join(",").toStdString();
}

TEST(CloneSpec, GrantedChainMayReachTheLineThatMadeTheCopy)
{
    // GainThisAbility$ encodes its own SVar, so a granted trigger may run it even when AddSVars$ is absent.
    const QString line = "DB$ Clone | ValidTgts$ Creature | GainThisAbility$ True | AddTriggers$ TrigSelf";
    const QMap<QString, QString> svars{
        {"TrigSelf",
         "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigCopy"},
        {"TrigCopy", line}};
    const CopySpec s = parseLine(line, svars);
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_EQ(s.grantedSelfSvar, QString("TrigCopy"));
}

TEST(CopySpec, BareAddSVarsPathsAreUnchanged)
{
    // Clone's bare AddSVars$ (nothing granted runs them) stays manual.
    const QMap<QString, QString> svars{{"X", "Count$Valid Creature.YouCtrl"}};
    const CopySpec clone = parseLine("DB$ Clone | Choices$ Creature | AddSVars$ X", svars);
    EXPECT_EQ(clone.unsupported, (QStringList{"param:Clone.AddSVars"}));
    // A copied spell has no face to grant lines to: the key is refused as an unknown parameter and not walked.
    const CopySpec spell = parseLine("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | AddSVars$ X", svars);
    EXPECT_EQ(spell.unsupported, (QStringList{"param:CopySpellAbility.AddSVars"}));
}

TEST(CloneSpec, DefinedCardWithoutTargetOrChoices)
{
    // Q5a: Clone of a card the ability names (Self, trigger card, remembered, imprinted, chosen).
    for (const char *defined :
         {"Self", "TriggeredCard", "TriggeredCardLKICopy", "Remembered", "RememberedLKI", "Imprinted", "ChosenCard"}) {
        const CopySpec s = parseLine(QStringLiteral("DB$ Clone | Defined$ %1 | Duration$ UntilEndOfTurn").arg(defined));
        EXPECT_TRUE(s.isSupported()) << defined << " " << s.unsupported.join(",").toStdString();
        EXPECT_TRUE(s.clonesDefinedCard()) << defined;
    }
    const CopySpec withSelf = parseLine("DB$ Clone | Defined$ Imprinted | CloneTarget$ Self | Optional$ True");
    EXPECT_TRUE(withSelf.isSupported()) << withSelf.unsupported.join(",").toStdString();
    EXPECT_TRUE(withSelf.optional);
    // Forms outside the slice stay manual (Exiled / ExiledWith are subject forms read by the shared reader since
    // T5A-COPY-SUBJECT).
    EXPECT_TRUE(parseLine("DB$ Clone | Defined$ Exiled").isSupported());
    EXPECT_TRUE(parseLine("DB$ Clone | Defined$ ExiledWith").isSupported());
    EXPECT_FALSE(parseLine("DB$ Clone | Defined$ TriggeredCards").isSupported());
    // A targeted or chosen Clone is not the defined form.
    EXPECT_FALSE(parseLine("DB$ Clone | ValidTgts$ Creature").clonesDefinedCard());
    EXPECT_FALSE(parseLine("DB$ Clone | Choices$ Creature").clonesDefinedCard());
    // The same Defined$ on CopyPermanent is a subject too (T6-COPY-SUBJECT).
    EXPECT_TRUE(parseLine("DB$ CopyPermanent | Defined$ Imprinted").isSupported());
}

TEST(CloneSpec, ChoiceZoneGraveyardRejectedForNonEtbAbility)
{
    CardFace face;
    face.name = QStringLiteral("Test Activated Clone");
    face.abilities = {
        ScriptAbility::parse(QStringLiteral("AB$ Clone | Cost$ 2 | Choices$ Creature | ChoiceZone$ Graveyard"))};
    const FaceSupport support = checkSupport(face);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities[0].supported);
    EXPECT_TRUE(support.abilities[0].reasons.contains(QStringLiteral("param:Clone.ChoiceZone")));
}

TEST(CopySpellAbilitySpec, TriggeredAndTargeted)
{
    const CopySpec triggered =
        parseLine("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True | "
                  "Amount$ 2");
    EXPECT_EQ(triggered.api, CopySpec::Api::CopySpellAbility);
    EXPECT_TRUE(triggered.mayChooseTarget);
    EXPECT_EQ(triggered.numCopies, 2);
    EXPECT_TRUE(triggered.isSupported()) << triggered.unsupported.join(",").toStdString();

    const CopySpec targeted =
        parseLine("SP$ CopySpellAbility | Cost$ 1 U U | TargetType$ Spell | "
                  "ValidTgts$ Instant,Sorcery | TgtPrompt$ Select a spell | MayChooseTarget$ True");
    EXPECT_EQ(targeted.targetType, "Spell");
    EXPECT_EQ(targeted.validTgts, "Instant,Sorcery");
    EXPECT_TRUE(targeted.isSupported()) << targeted.unsupported.join(",").toStdString();

    const CopySpec abilities =
        parseLine("AB$ CopySpellAbility | Cost$ T | TargetType$ Activated.YouCtrl,Triggered.YouCtrl | "
                  "ValidTgts$ Card | MayChooseTarget$ False");
    EXPECT_FALSE(abilities.mayChooseTarget);
    EXPECT_TRUE(abilities.isSupported()) << abilities.unsupported.join(",").toStdString();

    // COPY-SPELL: an ability's source may be an emblem; the server never has one on a stack, so it is not a blocker.
    const CopySpec emblem = parseLine("AB$ CopySpellAbility | Cost$ 2 T | TargetType$ Triggered.YouCtrl | "
                                      "ValidTgts$ Card,Emblem | MayChooseTarget$ True");
    EXPECT_TRUE(emblem.isSupported()) << emblem.unsupported.join(",").toStdString();
    EXPECT_EQ(emblem.validTgts, "Card,Emblem");
}

TEST(CopySpellAbilitySpec, AmountExprAndReasons)
{
    const QMap<QString, QString> svars{{"X", "Count$Valid Creature.YouCtrl"}};
    const CopySpec x = parseLine("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Amount$ X", svars);
    EXPECT_TRUE(x.numCopiesIsExpr);
    EXPECT_TRUE(x.isSupported());
    const CopySpec other = parseLine("DB$ CopySpellAbility | Defined$ Parent | Controller$ You | UnlessCost$ 2 | "
                                     "TargetType$ Everything");
    EXPECT_EQ(other.unsupported, (QStringList{"param:CopySpellAbility.Controller", "param:CopySpellAbility.UnlessCost",
                                              "targettype:Everything"}));
    // NumCopies is the CopyPermanent spelling.
    const CopySpec wrongKey = parseLine("DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | NumCopies$ 2");
    EXPECT_EQ(wrongKey.unsupported, (QStringList{"param:CopySpellAbility.NumCopies"}));
}

TEST(CopySpecFace, FindsAbilitiesAndSvarChains)
{
    const CardFace face = faceOf("Name:Mirror Mage\n"
                                 "ManaCost:2 U\n"
                                 "Types:Creature Wizard\n"
                                 "PT:2/2\n"
                                 "A:AB$ CopyPermanent | Cost$ T | Defined$ Self | SubAbility$ DBClone\n"
                                 "SVar:DBClone:DB$ Clone | Choices$ Creature.Other | Optional$ True\n"
                                 "SVar:X:Count$Valid Creature\n"
                                 "A:SP$ Draw | NumCards$ 1\n");
    const QList<CopySpec> specs = CopySpec::parseFace(face);
    ASSERT_EQ(specs.size(), 2);
    EXPECT_EQ(specs.at(0).api, CopySpec::Api::CopyPermanent);
    EXPECT_EQ(specs.at(1).api, CopySpec::Api::Clone);
    EXPECT_TRUE(specs.at(0).isSupported());
    EXPECT_TRUE(specs.at(1).isSupported());
    EXPECT_TRUE(CopySpec::parseFace(faceOf("Name:Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n")).isEmpty());
}

// Counts, per API, how many real script files have copy abilities and how many of those parse with no reason.
// A file counts as parsing fully when every copy ability on every face parses supported.
TEST(CopySpecCorpus, CountsRealFiles)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to a Forge cardsfolder to count real files";
    }
    CardScriptLibrary library;
    ASSERT_GT(library.index(folder), 0);

    QHash<int, int> filesWith, filesFull, abilitiesAll, abilitiesOk;
    QHash<QString, int> reasons;
    for (const QString &path : library.paths()) {
        const auto script = library.load(path);
        if (!script) {
            continue;
        }
        QSet<int> apis, badApis;
        for (const CardFace &face : script->faces) {
            for (const CopySpec &spec : CopySpec::parseFace(face)) {
                const int api = static_cast<int>(spec.api);
                apis.insert(api);
                ++abilitiesAll[api];
                if (spec.isSupported()) {
                    ++abilitiesOk[api];
                } else {
                    badApis.insert(api);
                    for (const QString &r : spec.unsupported) {
                        ++reasons[r];
                    }
                }
            }
        }
        for (const int api : apis) {
            ++filesWith[api];
            if (!badApis.contains(api)) {
                ++filesFull[api];
            }
        }
    }
    const char *names[] = {"CopyPermanent", "Clone", "CopySpellAbility"};
    for (int api = 0; api < 3; ++api) {
        std::cout << "COPYSPEC " << names[api] << ": files " << filesWith[api] << ", parse fully " << filesFull[api]
                  << "; abilities " << abilitiesAll[api] << ", supported " << abilitiesOk[api] << "\n";
    }
    QList<QPair<int, QString>> ranked;
    for (auto it = reasons.cbegin(); it != reasons.cend(); ++it) {
        ranked.append({it.value(), it.key()});
    }
    std::sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    for (int i = 0; i < ranked.size() && i < 25; ++i) {
        std::cout << "COPYSPEC reason " << ranked.at(i).first << " " << ranked.at(i).second.toStdString() << "\n";
    }
    EXPECT_GT(filesWith[0] + filesWith[1] + filesWith[2], 0);
}

// KW-ETBREPLACEMENT: checkKeywords recognises `K:ETBReplacement:Copy` lines and judges them as the server does.
TEST(EtbReplacementCopyKeyword, LinesAreRecognisedAndJudgedByEtbCopySpec)
{
    CardFace face;
    face.name = "Cl";
    face.keywords = {"ETBReplacement:Copy:DBCopy:Optional"};
    face.svars.insert("DBCopy", "DB$ Clone | Choices$ Creature.Other");
    FaceSupport s = checkSupport(face);
    EXPECT_FALSE(s.vetoed);
    ASSERT_EQ(s.keywordLines.size(), 1);
    EXPECT_TRUE(s.keywordLines[0].recognised);
    EXPECT_TRUE(s.keywordLines[0].parsed) << s.keywordLines[0].reasons.join(",").toStdString();
    EXPECT_EQ(s.keywordLines[0].family, QStringLiteral("ETBReplacement"));

    // ETB-CLONE-MODS: the copy exceptions AddTypes$, AddKeywords$, SetPower$/SetToughness$ are read.
    face.svars.insert("DBCopy", "DB$ Clone | Choices$ Creature.Other | AddTypes$ Artifact | AddKeywords$ Haste | "
                                "SetPower$ 7 | SetToughness$ 7");
    s = checkSupport(face);
    EXPECT_TRUE(s.keywordLines[0].parsed) << s.keywordLines[0].reasons.join(",").toStdString();
    const EtbCopySpec mods = EtbCopySpec::parse(face);
    EXPECT_EQ(mods.clone.addTypes, QStringList({"Artifact"}));
    EXPECT_EQ(mods.clone.addKeywords, QStringList({"Haste"}));
    EXPECT_TRUE(mods.clone.setsPower);
    EXPECT_EQ(mods.clone.setToughness, 7);

    // A Clone the server cannot read (a computed P/T, a rename, a duration) stays recognised but unparsed.
    for (const char *line : {"DB$ Clone | Choices$ Creature.Other | SetPower$ X",
                             "DB$ Clone | Choices$ Creature.Other | GainThisAbility$ True",
                             "DB$ Clone | Choices$ Creature.Other | Duration$ UntilEndOfTurn",
                             "DB$ Clone | Choices$ Creature.Other | AddKeywords$ Crew:3"}) {
        face.svars.insert("DBCopy", line);
        s = checkSupport(face);
        EXPECT_TRUE(s.keywordLines[0].recognised);
        EXPECT_FALSE(s.keywordLines[0].parsed) << line;
        EXPECT_FALSE(s.keywordLines[0].reasons.isEmpty());
    }

    // Two copy lines: the server refuses the face (etbcopy:several), so neither line counts as parsed.
    face.svars.insert("DBCopy", "DB$ Clone | Choices$ Creature.Other");
    face.keywords = {"ETBReplacement:Copy:DBCopy:Optional", "ETBReplacement:Copy:DBCopy:Optional"};
    s = checkSupport(face);
    ASSERT_EQ(s.keywordLines.size(), 2);
    EXPECT_FALSE(s.keywordLines[0].parsed);
    EXPECT_FALSE(s.keywordLines[1].parsed);

    // Other ETBReplacement kinds are untouched by this branch.
    face.keywords = {"ETBReplacement:Other:Something"};
    face.svars.insert("Something", "DB$ Mill | Defined$ You | NumCards$ 4");
    s = checkSupport(face);
    EXPECT_FALSE(s.keywordLines[0].recognised);
}

TEST(EtbReplacementCopyKeyword, RealCards)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to a Forge cardsfolder to read real cards";
    }
    CardScriptLibrary library;
    ASSERT_GT(library.index(folder), 0);
    // Clone: plain Choices$ copy, readable. Activated Sleeper: copies from a graveyard (ChoiceZone$ Graveyard) with
    // AddTypes$, readable.
    for (const auto &[name, parsed] : {std::pair{"Clone", true}, std::pair{"Activated Sleeper", true}}) {
        const auto found = library.find(QString::fromUtf8(name));
        ASSERT_TRUE(found) << name;
        const FaceSupport support = checkSupport(found.script->faces[0]);
        bool seen = false;
        for (const KeywordSupport &k : support.keywordLines) {
            if (k.family == QLatin1String("ETBReplacement")) {
                seen = true;
                EXPECT_TRUE(k.recognised) << name;
                EXPECT_EQ(k.parsed, parsed) << name << " " << k.reasons.join(",").toStdString();
            }
        }
        EXPECT_TRUE(seen) << name;
    }
}

// Q5b: CopyPermanent RememberTokens$ with a later link that puts counters on the tokens.
TEST(CopyPermanentRememberTokens, CountersOnTheTokensAreReadAndFlagged)
{
    const QMap<QString, QString> svars = {
        {"DBPut", "DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 6 | SubAbility$ DBCleanup"},
        {"DBCleanup", "DB$ Cleanup | ClearRemembered$ True"}};
    const CopySpec s = parseLine(
        "SP$ CopyPermanent | ValidTgts$ Permanent.YouCtrl | AddTypes$ Creature & Fractal | RememberTokens$ True | "
        "SubAbility$ DBPut",
        svars);
    EXPECT_TRUE(s.rememberTokens);
    EXPECT_TRUE(s.tokensReadLater);
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
}

TEST(CopyPermanentRememberTokens, NothingReadingThemIsNotFlagged)
{
    const QMap<QString, QString> svars = {{"DBCleanup", "DB$ Cleanup | ClearRemembered$ True"}};
    const CopySpec s =
        parseLine("SP$ CopyPermanent | ValidTgts$ Creature | RememberTokens$ True | SubAbility$ DBCleanup", svars);
    EXPECT_TRUE(s.rememberTokens);
    EXPECT_FALSE(s.tokensReadLater);
    EXPECT_TRUE(s.isSupported());
}

// Read since #3035: Life of the Party goads the tokens, Jaxis, the Troublemaker gives them a trigger.
TEST(CopyPermanentRememberTokens, GoadAndAnimateOnTheTokensAreReadAndFlagged)
{
    for (const char *reader : {"DB$ Goad | Defined$ Remembered | Duration$ Permanent | SubAbility$ DBCleanup",
                               "DB$ Animate | Defined$ Remembered | Triggers$ Dies | SubAbility$ DBCleanup"}) {
        const QMap<QString, QString> svars = {{"DBRead", reader}, {"DBCleanup", "DB$ Cleanup | ClearRemembered$ True"}};
        const CopySpec s =
            parseLine("SP$ CopyPermanent | ValidTgts$ Creature | RememberTokens$ True | SubAbility$ DBRead", svars);
        EXPECT_TRUE(s.isSupported()) << reader << s.unsupported.join(",").toStdString();
        EXPECT_TRUE(s.tokensReadLater) << reader;
    }
}

TEST(CopyPermanentRememberTokens, OtherReadersStayManual)
{
    for (const char *reader :
         {"DB$ Tap | Defined$ Remembered | SubAbility$ DBCleanup", "DB$ Goad | ValidTgts$ Creature.!IsRemembered",
          "DB$ ChangeZoneAll | ChangeType$ Card.token+!IsRemembered | Origin$ Battlefield | "
          "Destination$ Exile",
          "DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | Optional$ True",
          "DB$ PutCounter | ValidTgts$ Creature | Defined$ Remembered | CounterType$ P1P1"}) {
        const QMap<QString, QString> svars = {{"DBRead", reader}, {"DBCleanup", "DB$ Cleanup | ClearRemembered$ True"}};
        CopySpec s;
        ASSERT_TRUE(CopySpec::parse(
            ScriptAbility::parse("SP$ CopyPermanent | ValidTgts$ Creature | RememberTokens$ True | SubAbility$ DBRead"),
            svars, s));
        EXPECT_FALSE(s.isSupported()) << reader;
        EXPECT_TRUE(s.unsupported.contains("param:CopyPermanent.RememberTokens")) << reader;
    }
}

TEST(CloneSpec, AddStaticAbilitiesGrantsTheStaticLineToTheCopy)
{
    // Cephalid Facetaker / Dollhouse of Horrors shape: the copy's face gets the `S:` line and the SVars it names.
    const QMap<QString, QString> svars{
        {"Unblockable",
         "Mode$ CantBlockBy | ValidAttacker$ Creature.Self | Description$ This creature can't be blocked."},
        {"ConstructBuff", "Mode$ Continuous | AffectedDefined$ Self | AddPower$ X | AddToughness$ X"},
        {"X", "Count$Valid Construct.YouCtrl"}};
    const CopySpec clone = parseLine(
        "DB$ Clone | ValidTgts$ Creature.Other | SetPower$ 1 | SetToughness$ 4 | AddStaticAbilities$ Unblockable",
        svars);
    EXPECT_TRUE(clone.isSupported()) << clone.unsupported.join(",").toStdString();
    EXPECT_EQ(clone.grantedAbility, QString("S:") + svars.value("Unblockable"));
    const CopySpec token = parseLine("DB$ CopyPermanent | Defined$ Self | AddStaticAbilities$ ConstructBuff", svars);
    EXPECT_TRUE(token.isSupported()) << token.unsupported.join(",").toStdString();
    EXPECT_TRUE(token.grantedAbility.contains(QStringLiteral("S:") + svars.value("ConstructBuff")));
    EXPECT_TRUE(token.grantedAbility.contains(QStringLiteral("SVar:X:Count$Valid Construct.YouCtrl")));
    // A name the face does not define stays manual.
    const CopySpec missing = parseLine("DB$ Clone | Defined$ Self | AddStaticAbilities$ Nope", svars);
    EXPECT_EQ(missing.unsupported, (QStringList{"value:Clone.AddStaticAbilities"}));
}

TEST(CloneSpec, AddStaticAbilitiesReadsAnEquipCostChangeAndRefusesOtherActivatedFilters)
{
    // Firion shape: the server prices an Equip ability, so the grant is read.
    const QMap<QString, QString> svars{
        {"EquipDiscount", "Mode$ ReduceCost | ValidCard$ Card.Self | ValidSpell$ Activated.Equip | Amount$ 2"},
        {"LoyaltyDiscount", "Mode$ ReduceCost | ValidCard$ Card.Self | ValidSpell$ Activated.Loyalty | Amount$ 1"}};
    const CopySpec token = parseLine("DB$ CopyPermanent | Defined$ Self | AddStaticAbilities$ EquipDiscount", svars);
    EXPECT_TRUE(token.isSupported()) << token.unsupported.join(",").toStdString();
    // An ability kind the server does not price stays manual.
    const CopySpec loyalty =
        parseLine("DB$ CopyPermanent | Defined$ Self | AddStaticAbilities$ LoyaltyDiscount", svars);
    EXPECT_FALSE(loyalty.isSupported());
    EXPECT_TRUE(loyalty.unsupported.contains("value:CopyPermanent.AddStaticAbilities"));
}
