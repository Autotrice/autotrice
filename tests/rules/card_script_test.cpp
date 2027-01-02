// Fixtures are made-up cards written in Forge's script syntax. Forge's own scripts are GPL-3
// and are never copied into this repository.

#include <QFile>
#include <QTemporaryDir>
#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/etb_counter.h>
#include <libcockatrice/rules/hand_size_static.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/panharmonicon_static.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{

const char *kSpark = "Name:Test Spark\n"
                     "ManaCost:R\n"
                     "Types:Instant\n"
                     "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | AILogic$ Burn | SpellDescription$ Two damage.\n"
                     "AI:RemoveDeck:Random\n"
                     "DeckHints:Type$Wizard\n"
                     "Oracle:Test Spark deals 2 damage to any target.\n";

const char *kBuffer = "Name:Test Bannerman\n"
                      "ManaCost:2 W\n"
                      "Types:Creature Human Soldier\n"
                      "PT:2/3\n"
                      "K:Vigilance\n"
                      "S:Mode$ Continuous | Affected$ Creature.Other+YouCtrl | AddPower$ 1 | AddToughness$ 1 | "
                      "Description$ Other creatures you control get +1/+1.\n"
                      "SVar:PlayMain1:TRUE\n"
                      "Oracle:Other creatures you control get +1/+1.\n";

const char *kSplit = "Name:Ember\n"
                     "ManaCost:R\n"
                     "Types:Instant\n"
                     "A:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 1 | SubAbility$ DBDraw | SpellDescription$ x\n"
                     "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"
                     "AlternateMode:Split\n"
                     "Oracle:x\n"
                     "\n"
                     "ALTERNATE\n"
                     "\n"
                     "Name:Frost\n"
                     "ManaCost:U\n"
                     "Types:Instant\n"
                     "A:SP$ Subgame | SpellDescription$ y\n"
                     "Oracle:y\n";

} // namespace

TEST(CardScriptParse, ReadsHeaderAndSplitsOnFirstColonOnly)
{
    const CardScript script = CardScript::parse(QString::fromUtf8(kBuffer) + "SVar:X:Count$Valid Creature.YouCtrl\n");
    ASSERT_EQ(script.faces.size(), 1);
    const CardFace &face = script.faces[0];
    EXPECT_EQ(face.name, "Test Bannerman");
    EXPECT_EQ(face.manaCost, "2 W");
    EXPECT_EQ(face.types, "Creature Human Soldier");
    EXPECT_EQ(face.keywords, QStringList{"Vigilance"});
    EXPECT_EQ(face.svars.value("X"), "Count$Valid Creature.YouCtrl");
    EXPECT_EQ(face.svars.value("PlayMain1"), "TRUE");
    int p = 0, t = 0;
    ASSERT_TRUE(face.basePowerToughness(p, t));
    EXPECT_EQ(p, 2);
    EXPECT_EQ(t, 3);
}

TEST(CardScriptParse, LivingWeaponBecomesItsEntersTrigger)
{
    // KW-LIVING-WEAPON: the keyword is written as the enters trigger that makes the Germ and attaches the Equipment
    // to it, in one chain (the Germ is 0/0, so the attach must be part of the same resolve).
    const CardScript script = CardScript::parse(
        QStringLiteral("Name:Test Living Weapon\nManaCost:2\nTypes:Artifact Equipment\nK:Living Weapon\nK:Equip:1\n"));
    ASSERT_EQ(script.faces.size(), 1);
    const CardFace &face = script.faces[0];
    ASSERT_EQ(face.triggers.size(), 1);
    const ScriptAbility &trigger = face.triggers.first();
    EXPECT_EQ(trigger.kind, QStringLiteral("Mode"));
    EXPECT_EQ(trigger.api, QStringLiteral("ChangesZone"));
    EXPECT_EQ(trigger.param(QStringLiteral("ValidCard")), QStringLiteral("Card.Self"));
    EXPECT_EQ(trigger.param(QStringLiteral("Execute")), rules::keywordSVar(u"LivingWeaponToken"));
    const ScriptAbility token = ScriptAbility::parse(face.svars.value(rules::keywordSVar(u"LivingWeaponToken")));
    EXPECT_EQ(token.api, QStringLiteral("Token"));
    EXPECT_EQ(token.param(QStringLiteral("TokenScript")), QStringLiteral("b_0_0_phyrexian_germ"));
    EXPECT_EQ(token.param(QStringLiteral("TokenOwner")), QStringLiteral("You"));
    EXPECT_EQ(token.param(QStringLiteral("RememberTokens")), QStringLiteral("True"));
    EXPECT_EQ(token.param(QStringLiteral("SubAbility")), rules::keywordSVar(u"LivingWeaponAttach"));
    const ScriptAbility attach = ScriptAbility::parse(face.svars.value(rules::keywordSVar(u"LivingWeaponAttach")));
    EXPECT_EQ(attach.api, QStringLiteral("Attach"));
    EXPECT_EQ(attach.param(QStringLiteral("Defined")), QStringLiteral("Remembered"));
}

TEST(CardScriptParse, AbilityLineKeepsKindApiAndParams)
{
    const ScriptAbility a = ScriptAbility::parse("SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2");
    EXPECT_EQ(a.kind, "SP");
    EXPECT_EQ(a.api, "DealDamage");
    EXPECT_EQ(a.param("ValidTgts"), "Any");
    EXPECT_EQ(a.param("NumDmg"), "2");
    EXPECT_FALSE(a.has("Defined"));

    const ScriptAbility s = ScriptAbility::parse("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1");
    EXPECT_EQ(s.kind, "Mode");
    EXPECT_EQ(s.api, "Continuous");
}

TEST(CardScriptParse, PlainSvarIsNotAnAbility)
{
    EXPECT_FALSE(ScriptAbility::parse("Count$Valid Creature.YouCtrl").isValid());
    EXPECT_FALSE(ScriptAbility::parse("TRUE").isValid());
}

TEST(CardScriptParse, UnknownStarPowerIsNotABase)
{
    CardFace face;
    face.pt = "*/1+*";
    int p = 0, t = 0;
    EXPECT_FALSE(face.basePowerToughness(p, t));
}

TEST(CardScriptParse, IgnoresHintsAndCommentsButRecordsUnknownKeys)
{
    const CardScript script = CardScript::parse(QString::fromUtf8(kSpark) + "# a comment\nMystery:1\n");
    EXPECT_EQ(script.faces[0].unknownKeys, QStringList{"Mystery"});
}

TEST(CardScriptParse, SplitCardHasTwoFacesAndJoinedName)
{
    const CardScript script = CardScript::parse(kSplit);
    ASSERT_EQ(script.faces.size(), 2);
    EXPECT_TRUE(script.isSplit());
    EXPECT_EQ(script.cockatriceName(), "Ember // Frost");
    EXPECT_EQ(script.faceIndex("frost"), 1);
}

TEST(CardScriptParse, CrlfLinesParseTheSame)
{
    QString text = QString::fromUtf8(kSpark);
    text.replace("\n", "\r\n");
    EXPECT_EQ(CardScript::parse(text).faces[0].abilities[0].param("NumDmg"), "2");
}

TEST(CardScriptLibrary, FindsByFaceAndJoinedNameCaseInsensitively)
{
    CardScriptLibrary library;
    library.addScript("e/ember_frost.txt", kSplit);
    library.addScript("t/test_spark.txt", kSpark);
    EXPECT_EQ(library.size(), 2);

    const auto joined = library.find("ember // frost");
    ASSERT_TRUE(joined);
    EXPECT_EQ(joined.face, -1);

    const auto back = library.find("Frost");
    ASSERT_TRUE(back);
    EXPECT_EQ(back.face, 1);
    EXPECT_EQ(back.script, joined.script) << "one parse is cached per file";

    EXPECT_FALSE(library.find("No Such Card"));
}

TEST(ScriptSupport, KeywordLinesAreReportedAndNeverVeto)
{
    CardFace face;
    face.name = "Kw";
    face.keywords = {"Flying",        "Enchant:Creature:creature", "Equip:2",           "Cycling:2",
                     "Flashback:Foo", "etbCounter:P1P1:2",         "etbCounter:P1P1:X", "Protection from black"};
    const FaceSupport s = checkSupport(face);
    EXPECT_FALSE(s.vetoed);
    EXPECT_FALSE(s.anythingAutomated(face));
    ASSERT_EQ(s.keywordLines.size(), 8);
    EXPECT_EQ(s.keywordLines[0].source, QStringLiteral("K:0"));
    EXPECT_FALSE(s.keywordLines[0].recognised);
    EXPECT_TRUE(s.keywordLines[1].parsed);
    EXPECT_EQ(s.keywordLines[1].family, QStringLiteral("Enchant"));
    EXPECT_TRUE(s.keywordLines[2].parsed);
    EXPECT_TRUE(s.keywordLines[3].parsed);
    EXPECT_TRUE(s.keywordLines[4].recognised);
    EXPECT_FALSE(s.keywordLines[4].parsed);
    EXPECT_FALSE(s.keywordLines[4].reasons.isEmpty());
    EXPECT_TRUE(s.keywordLines[5].parsed);
    EXPECT_TRUE(s.keywordLines[6].recognised);
    EXPECT_FALSE(s.keywordLines[6].parsed);
    EXPECT_EQ(s.keywordLines[7].family, QStringLiteral("Protection"));
    EXPECT_TRUE(s.keywordLines[7].recognised);
}

TEST(ScriptSupport, SimpleSpellIsSupportedIgnoringAiAndText)
{
    const FaceSupport s = checkSupport(CardScript::parse(kSpark).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
    EXPECT_FALSE(s.vetoed);
}

TEST(ScriptSupport, AdditiveAnthemIsSupported)
{
    const CardFace face = CardScript::parse(kBuffer).faces[0];
    const FaceSupport s = checkSupport(face);
    EXPECT_FALSE(s.vetoed) << s.vetoReasons.join(", ").toStdString();
    EXPECT_TRUE(s.anythingAutomated(face));
}

TEST(ScriptSupport, ChainIsJudgedThroughSubAbilities)
{
    const CardScript script = CardScript::parse(kSplit);
    EXPECT_TRUE(checkSupport(script.faces[0]).abilities[0].supported);

    const FaceSupport frost = checkSupport(script.faces[1]);
    EXPECT_FALSE(frost.abilities[0].supported);
    EXPECT_EQ(frost.abilities[0].reasons, QStringList{"api:Subgame"});
}

TEST(ScriptSupport, UnknownParamOrExpressionBlocksTheAbility)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ DealDamage | Defined$ You | NumDmg$ X | DividedAsYouChoose$ 2"));
    const FaceSupport s = checkSupport(face);
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.contains("expr:DealDamage.NumDmg"));
    EXPECT_TRUE(s.abilities[0].reasons.contains("param:DealDamage.DividedAsYouChoose"));
}

namespace
{
QStringList spellReasons(const QString &spell, const QString &svar = QString())
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse(spell));
    if (!svar.isEmpty()) {
        face.svars.insert("DB", svar);
    }
    return checkSupport(face).abilities[0].reasons;
}
} // namespace

TEST(ScriptSupport, DiscardAndSacrificeNeedAPlayerPickedChoice)
{
    EXPECT_TRUE(spellReasons("SP$ Discard | ValidTgts$ Player | NumCards$ 2 | Mode$ TgtChoose").isEmpty());
    EXPECT_TRUE(spellReasons("SP$ Discard | Defined$ You | Mode$ TgtChoose | DiscardValid$ Card.nonLand").isEmpty());
    EXPECT_TRUE(spellReasons("SP$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature | Amount$ 1").isEmpty());
    EXPECT_TRUE(spellReasons("SP$ Sacrifice | ValidTgts$ Player | SacValid$ Artifact").isEmpty());
    // RevealTgtChoose: the target picks from the discarder's revealed hand (Rakdos Augermage); the arm asks it.
    EXPECT_TRUE(spellReasons("SP$ Discard | Defined$ You | Mode$ RevealTgtChoose").isEmpty());
    EXPECT_EQ(spellReasons("SP$ Discard | Defined$ You | NumCards$ X | Mode$ TgtChoose"),
              QStringList{"expr:Discard.NumCards"});
    EXPECT_EQ(spellReasons("SP$ Discard | Defined$ Targeted | Mode$ TgtChoose"),
              QStringList{"defined:Discard.Targeted"});
    EXPECT_EQ(spellReasons("SP$ Sacrifice | Defined$ You"), QStringList{"param:Sacrifice.SacValid-missing"});
    EXPECT_EQ(spellReasons("SP$ Sacrifice | SacValid$ Creature | Amount$ X"), QStringList{"expr:Sacrifice.Amount"});
}

// EXPR-AMOUNTS-3: a Sacrifice's Amount can be a count the server works out, like the other amounts.
TEST(ScriptSupport, SacrificeAmountIsComputed)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ Sacrifice | SacValid$ Land | Amount$ X"));
    face.svars.insert("X", "Count$Valid Land.YouCtrl/HalfUp");
    EXPECT_TRUE(checkSupport(face).abilities[0].reasons.isEmpty());
    face.svars.insert("X", "Count$NoSuchKeyword");
    EXPECT_EQ(checkSupport(face).abilities[0].reasons, QStringList{"count:NoSuchKeyword"});
}

TEST(ScriptSupport, PicksThatFollowAChangeStayManual)
{
    // A pick after a Draw is asked against the hand as the draw leaves it; only other hand changes stay manual.
    EXPECT_TRUE(spellReasons("SP$ Draw | NumCards$ 2 | SubAbility$ DB", "DB$ Discard | Defined$ You | Mode$ TgtChoose")
                    .isEmpty());
    // F1-6: a plain last pick by one player is asked once the first part has happened; other picks stay manual.
    EXPECT_FALSE(
        spellReasons("SP$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Defined$ Self | SubAbility$ DB",
                     "DB$ Discard | Defined$ You | Mode$ TgtChoose")
            .contains(QStringLiteral("prompt:after-changezone")));
    EXPECT_TRUE(
        spellReasons("SP$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Defined$ Self | SubAbility$ DB",
                     "DB$ Discard | Defined$ Player.Opponent | Mode$ TgtChoose")
            .isEmpty());
    EXPECT_EQ(spellReasons("SP$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Defined$ Self | SubAbility$ DB",
                           "DB$ Discard | Defined$ Player.Opponent | Mode$ TgtChoose | Optional$ True")
                  .last(),
              QStringLiteral("prompt:after-changezone"));
    EXPECT_TRUE(spellReasons("SP$ Discard | Defined$ You | Mode$ TgtChoose | SubAbility$ DB", "DB$ Draw | NumCards$ 1")
                    .isEmpty());
    EXPECT_FALSE(spellReasons("SP$ Token | TokenScript$ w_1_1 | SubAbility$ DB", "DB$ Sacrifice | SacValid$ Creature")
                     .contains(QStringLiteral("prompt:after-token")));
    EXPECT_TRUE(spellReasons("SP$ Discard | Defined$ You | Mode$ TgtChoose | SubAbility$ DB",
                             "DB$ Discard | Defined$ Player.Opponent | Mode$ TgtChoose")
                    .isEmpty());
    EXPECT_EQ(spellReasons("SP$ Discard | Defined$ You | Mode$ TgtChoose | SubAbility$ DB",
                           "DB$ Discard | Defined$ Player.Opponent | Mode$ TgtChoose | Optional$ True"),
              QStringList{"prompt:after-discard"});
}

TEST(ScriptSupport, ExileCardnameFromTheStackIsASelfExileLink)
{
    EXPECT_TRUE(ScriptAbility::parse("DB$ ChangeZone | Origin$ Stack | Destination$ Exile").isSpellSelfExile());
    EXPECT_TRUE(
        ScriptAbility::parse("DB$ ChangeZone | Origin$ Stack | Destination$ Exile | Defined$ Self").isSpellSelfExile());
    EXPECT_FALSE(ScriptAbility::parse("DB$ ChangeZone | Origin$ Stack | Destination$ Exile | Defined$ Parent")
                     .isSpellSelfExile());
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ Draw | NumCards$ 1 | SubAbility$ DBX"));
    face.svars.insert("DBX", "DB$ ChangeZone | Origin$ Stack | Destination$ Exile");
    EXPECT_TRUE(checkSupport(face).abilities[0].reasons.isEmpty());
    face.svars["DBX"] = "DB$ ChangeZone | Origin$ Stack | Destination$ Exile | WithCountersType$ TIME";
    EXPECT_TRUE(checkSupport(face).abilities[0].reasons.isEmpty()); // CHANGEZONE-V3
    face.svars["DBX"] = "DB$ ChangeZone | Origin$ Stack | Destination$ Exile | WithCountersType$ Flying";
    EXPECT_FALSE(checkSupport(face).abilities[0].reasons.isEmpty());
}

TEST(ScriptSupport, MissingSubAbilitySvarIsReported)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ Draw | NumCards$ 1 | SubAbility$ DBGone"));
    EXPECT_EQ(checkSupport(face).abilities[0].reasons, QStringList{"svar-missing:DBGone"});
}

TEST(ScriptSupport, ReplacementOrNonAdditiveStaticVetoesTheWholeFace)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ Draw | NumCards$ 1"));
    face.statics.append(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | SetPower$ 1 | Bogus$ Foo"));
    face.replacements.append(ScriptAbility::parse("Event$ Moved | ValidCard$ Card.Self"));
    const FaceSupport s = checkSupport(face);
    EXPECT_TRUE(s.vetoed);
    EXPECT_TRUE(s.vetoReasons.contains("static-param:Continuous.SetPower"));
    EXPECT_TRUE(s.vetoReasons.contains("replacement:Moved"));
    EXPECT_FALSE(s.abilities[0].supported) << "a vetoed face runs nothing";
    EXPECT_FALSE(s.anythingAutomated(face));
}

TEST(ScriptSupport, ScopedVetoesAllowEvendoStyleEtbAndManaWhileReportingVeto)
{
    CardFace face;
    face.name = QStringLiteral("Test Evendo");
    face.types = QStringLiteral("Land Planet");
    face.replacements.append(ScriptAbility::parse(
        "Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ETBTapped"));
    face.svars.insert("ETBTapped", "DB$ Tap | Defined$ Self | ETB$ True");
    face.abilities.append(ScriptAbility::parse("AB$ Mana | Cost$ T | Produced$ G"));
    face.keywords.append("Station");
    face.statics.append(ScriptAbility::parse(
        "Mode$ Continuous | AffectedDefined$ Self | Station$ 12 | AddAbility$ EvendoMana | Description$ STATION 12+"));
    face.svars.insert("EvendoMana", "AB$ Mana | Cost$ G T | Produced$ G | Amount$ X");
    face.svars.insert("X", "Count$Valid Creature.YouCtrl");

    const FaceSupport s = checkSupport(face);
    EXPECT_FALSE(s.vetoed) << s.vetoReasons.join(", ").toStdString(); // the Station$ mana grant is run now
    EXPECT_FALSE(s.vetoedByStatic);
    EXPECT_FALSE(s.etbVetoed);
    EXPECT_FALSE(s.abilitiesVetoed);
    EXPECT_TRUE(s.hasAutomatedEtb(face));
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported);
}

TEST(ScriptSupport, ScopedVetoesClassifyStaticsAndReplacementsConservatively)
{
    // Unsupported Moved -> Battlefield replacement vetoes both ETB and printed abilities.
    {
        CardFace face;
        face.replacements.append(
            ScriptAbility::parse("Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield"));
        face.abilities.append(ScriptAbility::parse("AB$ Mana | Cost$ T | Produced$ G"));
        const FaceSupport s = checkSupport(face);
        EXPECT_TRUE(s.vetoed);
        EXPECT_TRUE(s.etbVetoed);
        EXPECT_TRUE(s.abilitiesVetoed);
        EXPECT_FALSE(s.hasAutomatedEtb(face));
        EXPECT_FALSE(s.abilities[0].supported);
    }
    // Unsupported AddType$ / SetPower$ / unknown static mode vetoes both ETB and abilities.
    for (const char *line : {"Mode$ Continuous | Affected$ Creature | SetPower$ 1 | Bogus$ Foo",
                             "Mode$ Continuous | Affected$ Land | AddType$ Island | Condition$ Custom",
                             "Mode$ Frobnicate | Affected$ Creature"}) {
        CardFace face;
        face.statics.append(ScriptAbility::parse(line));
        const FaceSupport s = checkSupport(face);
        EXPECT_TRUE(s.vetoed) << line;
        EXPECT_TRUE(s.etbVetoed) << line;
        EXPECT_TRUE(s.abilitiesVetoed) << line;
    }
    // Cost-modifying / activation-blocking statics do not veto ETB, but do veto printed abilities.
    for (const char *line : {"Mode$ ReduceCost | ValidCard$ Card.Self | Amount$ X",
                             "Mode$ CantBeActivated | ValidCard$ Card.Self | Condition$ Custom"}) {
        CardFace face;
        face.replacements.append(ScriptAbility::parse(
            "Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ETBTapped"));
        face.svars.insert("ETBTapped", "DB$ Tap | Defined$ Self | ETB$ True");
        face.statics.append(ScriptAbility::parse(line));
        face.abilities.append(ScriptAbility::parse("AB$ Draw | Cost$ T | NumCards$ 1"));
        const FaceSupport s = checkSupport(face);
        EXPECT_TRUE(s.vetoed) << line;
        EXPECT_FALSE(s.etbVetoed) << line;
        EXPECT_TRUE(s.abilitiesVetoed) << line;
        EXPECT_TRUE(s.hasAutomatedEtb(face)) << line;
        EXPECT_FALSE(s.abilities[0].supported) << line;
    }
}

TEST(ScriptSupport, PlainCombatKeywordGrantsDoNotVetoTheFace)
{
    for (const char *line : {"Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying & First Strike",
                             "Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Vigilance",
                             "Mode$ Continuous | AffectedDefined$ Enchanted | AddKeyword$ Lifelink | Description$ x",
                             "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Hexproof",
                             "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying & Shroud",
                             "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Ward:2",
                             "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Ward:{1}{U}",
                             "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying | AddPower$ 1",
                             "Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 2 | "
                             "AddToughness$ 2 | AddKeyword$ Flying & Trample",
                             "Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 1",
                             "Mode$ Continuous | AffectedDefined$ Enchanted | AddToughness$ 3",
                             "Mode$ Continuous | AffectedDefined$ Enchanted | AddKeyword$ "
                             "Protection:Card.Black:black:Card.CardUID_HostCardUID",
                             // An exception naming a card the server can read is read too (ProtectionSpec).
                             "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ "
                             "Protection:Card.Black:black:Aura.YouCtrl"}) {
        CardFace face;
        face.statics.append(ScriptAbility::parse(line));
        const FaceSupport s = checkSupport(face);
        EXPECT_FALSE(s.vetoedByStatic) << line;
        EXPECT_TRUE(s.vetoReasons.isEmpty()) << line;
    }
}

TEST(ScriptSupport, ParameterisedAndUnreadableKeywordGrantsStayVetoed)
{
    for (const char *line :
         {"Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ "
          "Protection:Card.Black:black:Odd.Thing", // an exception the selector can't read stays manual
          "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Ward:Sacrifice a creature",
          "Mode$ Continuous | AffectedDefined$ Remembered | AddKeyword$ Flying",
          "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying | Condition$ TestNeverSupported",
          "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying | AffectedZone$ Graveyard"}) {
        CardFace face;
        face.statics.append(ScriptAbility::parse(line));
        const FaceSupport s = checkSupport(face);
        EXPECT_TRUE(s.vetoedByStatic) << line;
    }
    CardFace face;
    face.statics.append(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | AddKeyword$ Ward:Pay 3 life"));
    EXPECT_TRUE(checkSupport(face).vetoReasons.contains("keyword:Ward:Pay 3 life"));
}

TEST(ReplacementSpec, InertEventsDoNotVetoAndOthersDo)
{
    CardFace face;
    face.replacements.append(
        ScriptAbility::parse("Event$ GameLoss | ActiveZones$ Battlefield | ValidPlayer$ You | Layer$ CantHappen"));
    face.replacements.append(
        ScriptAbility::parse("Event$ GameWin | ActiveZones$ Battlefield | ValidPlayer$ Opponent | Layer$ CantHappen"));
    FaceSupport s = checkSupport(face);
    EXPECT_FALSE(s.vetoed);
    EXPECT_FALSE(s.vetoedByReplacement);
    // S5c: the can't-lose layer of GameLoss and the can't-win layer of GameWin are applied by the life-end handler.
    EXPECT_EQ(ReplacementSpec::parse(face, face.replacements[0]).kind, ReplacementSpec::GameLossShieldLine);
    EXPECT_TRUE(ReplacementSpec::parse(face, face.replacements[0]).isApplied());
    EXPECT_EQ(ReplacementSpec::parse(face, face.replacements[1]).kind, ReplacementSpec::GameWinShieldLine);
    EXPECT_TRUE(ReplacementSpec::parse(face, face.replacements[1]).isApplied());

    face.replacements.append(ScriptAbility::parse("Event$ Counter | ValidSA$ Spell | ReplaceWith$ Nothing"));
    s = checkSupport(face);
    EXPECT_TRUE(s.vetoed);
    EXPECT_TRUE(s.vetoedByReplacement);
    EXPECT_FALSE(s.vetoedByStatic);
    EXPECT_EQ(s.vetoReasons, QStringList{"replacement:Counter.Nothing"});
}

TEST(ReplacementSpec, ClassifiesEventKindsAndSelfOnly)
{
    const CardFace face;
    const ReplacementSpec moved = ReplacementSpec::parse(
        face, ScriptAbility::parse("Event$ Moved | ValidCard$ Card.Self | Destination$ Graveyard"));
    EXPECT_EQ(moved.kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(moved.events, int(ReplacementSpec::MoveEvent));
    EXPECT_TRUE(moved.selfOnly);

    const ReplacementSpec damage =
        ReplacementSpec::parse(face, ScriptAbility::parse("Event$ DamageDone | ValidTarget$ Player | Prevent$ True"));
    EXPECT_EQ(damage.events, int(ReplacementSpec::DamageEvent));
    EXPECT_FALSE(damage.selfOnly);
    EXPECT_EQ(damage.kind,
              ReplacementSpec::DamagePrevention); // REPL-UNTAP-PREVENT: a permanent's own shield is applied

    EXPECT_TRUE(
        ReplacementSpec::parse(face, ScriptAbility::parse("Event$ Moved | ValidCard$ Card.Self+kicked")).selfOnly);
    EXPECT_FALSE(
        ReplacementSpec::parse(face, ScriptAbility::parse("Event$ Moved | ValidCard$ Card.nonToken")).selfOnly);

    const ReplacementSpec etb = ReplacementSpec::parse(
        face, ScriptAbility::parse("Event$ Moved | ValidCard$ Creature.OppCtrl | Destination$ Battlefield"));
    EXPECT_FALSE(etb.matchesMove("Battlefield", "Graveyard"));
    EXPECT_FALSE(etb.matchesMove("Stack", "Graveyard"));
    EXPECT_TRUE(etb.matchesMove("Hand", "Battlefield"));
    const ReplacementSpec any = ReplacementSpec::parse(face, ScriptAbility::parse("Event$ Moved | ValidCard$ Card"));
    EXPECT_TRUE(any.matchesMove("Battlefield", "Exile"));
    const ReplacementSpec dies = ReplacementSpec::parse(
        face, ScriptAbility::parse("Event$ Moved | Origin$ Battlefield | Destination$ Graveyard"));
    EXPECT_TRUE(dies.matchesMove("Battlefield", "Graveyard"));
    EXPECT_FALSE(dies.matchesMove("Stack", "Graveyard"));

    EXPECT_EQ(ReplacementSpec::parse(face, ScriptAbility::parse("Event$ GainLife")).events,
              int(ReplacementSpec::LifeGainEvent));
    EXPECT_EQ(ReplacementSpec::parse(face, ScriptAbility::parse("Event$ DrawCards")).events,
              int(ReplacementSpec::DrawEvent));
    EXPECT_EQ(ReplacementSpec::parse(face, ScriptAbility::parse("Event$ Transform")).events,
              int(ReplacementSpec::TransformEvent));
    EXPECT_EQ(ReplacementSpec::parse(face, ScriptAbility::parse("Event$ AssembleContraption")).events, 0);
    EXPECT_EQ(ReplacementSpec::parse(face, ScriptAbility()).reason(), QStringLiteral("replacement:?"));
}

namespace
{

/// A face with one trigger line and an SVar TrigDraw that draws a card.
FaceSupport supportForTrigger(const QString &trigger, const QString &svar = "DB$ Draw | NumCards$ 1")
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(trigger));
    face.svars.insert("TrigDraw", svar);
    return checkSupport(face);
}

const QString kSelfEtb = "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                         "Execute$ TrigDraw | TriggerDescription$ When this enters, draw a card.";

} // namespace

TEST(ScriptSupport, SelfEntersTriggerWithADrawChainIsSupported)
{
    const FaceSupport s = supportForTrigger(kSelfEtb);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
    EXPECT_EQ(s.abilities[0].source, "T:0");
    EXPECT_TRUE(TriggerSpec::parse(ScriptAbility::parse(kSelfEtb)).matches(TriggerSpec::Event::Entered));
    CardFace face;
    face.triggers.append(ScriptAbility::parse(kSelfEtb));
    face.svars.insert("TrigDraw", "DB$ Draw");
    EXPECT_TRUE(s.anythingAutomated(face));
}

TEST(ScriptSupport, SelfDiesTriggerIsSupportedAndSpecSaysWhichEvent)
{
    const QString dies = "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                         "Execute$ TrigDraw | TriggerDescription$ When this dies, draw a card.";
    const FaceSupport s = supportForTrigger(dies);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(dies));
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::Dies));
    EXPECT_FALSE(spec.matches(TriggerSpec::Event::Entered));
    EXPECT_TRUE(spec.selfOnly);
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_FALSE(TriggerSpec::parse(ScriptAbility::parse(kSelfEtb)).matches(TriggerSpec::Event::Dies));
    EXPECT_TRUE(TriggerSpec::parse(ScriptAbility::parse("Mode$ Attacks | ValidCard$ Card.Self")).unsupported.isEmpty());
}

TEST(ScriptSupport, OriginMayBeAbsentAndOptionalDeciderYouIsSupported)
{
    EXPECT_TRUE(
        supportForTrigger("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw")
            .abilities[0]
            .supported);
    EXPECT_TRUE(supportForTrigger("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | "
                                  "Execute$ TrigDraw | OptionalDecider$ You | Secondary$ True")
                    .abilities[0]
                    .supported);
}

TEST(ScriptSupport, UnsupportedTriggerShapesNameTheirReason)
{
    auto reasons = [](const QString &line, const QString &svar = "DB$ Draw | NumCards$ 1") {
        return supportForTrigger(line, svar).abilities[0].reasons;
    };
    EXPECT_EQ(reasons("Mode$ Clash | Execute$ TrigDraw"), QStringList{"trigger:Clash"});
    EXPECT_EQ(reasons("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature.Unreadable | "
                      "Execute$ TrigDraw"),
              QStringList{"valid:Unreadable"});
    // The indexed kicker is read from the recorded kick count (T6U-CAST-FLAGS), so it names no reason.
    EXPECT_TRUE(reasons("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self+kicked 2 | "
                        "Execute$ TrigDraw")
                    .isEmpty());
    EXPECT_EQ(reasons("Mode$ ChangesZone | Origin$ Ante | Destination$ Battlefield | ValidCard$ Card.Self | "
                      "Execute$ TrigDraw"),
              QStringList{"trigger-zone:Origin.Ante"});
    EXPECT_EQ(reasons("Mode$ ChangesZone | ValidCard$ Card.Self | Execute$ TrigDraw"),
              QStringList{"trigger-zone:Destination.(none)"});
    // Leaving the battlefield for Exile or any zone is supported; a zone no leaver can be judged against is not.
    EXPECT_TRUE(reasons("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Exile | ValidCard$ Card.Self | "
                        "Execute$ TrigDraw")
                    .isEmpty());
    EXPECT_TRUE(reasons("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | "
                        "Execute$ TrigDraw")
                    .isEmpty());
    EXPECT_EQ(reasons("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Stack | ValidCard$ Card.Self | "
                      "Execute$ TrigDraw"),
              QStringList{"trigger-zone:Destination.Stack"});
    EXPECT_EQ(reasons("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Ante | ValidCard$ Card.Self | "
                      "Execute$ TrigDraw"),
              QStringList{"trigger-zone:Destination.Ante"});
    EXPECT_EQ(reasons("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                      "ValidCard$ Creature.Unreadable | Execute$ TrigDraw"),
              QStringList{"valid:Unreadable"});
    // M1-2: `Static$ True` with a chain that asks nothing runs at the end of the command; anything but True stays
    // manual.
    EXPECT_TRUE(reasons("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw | "
                        "Static$ True")
                    .isEmpty());
    EXPECT_EQ(reasons("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw | "
                      "Static$ False"),
              QStringList{"trigger-param:ChangesZone.Static"});
    EXPECT_EQ(reasons("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw | "
                      "CheckSVar$ X"),
              QStringList{"trigger-param:ChangesZone.CheckSVar"});
    EXPECT_EQ(reasons("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw | "
                      "OptionalDecider$ Opponent"),
              QStringList{"trigger-param:ChangesZone.OptionalDecider"});
    // ACTIVATION-LIMIT: a whole-number limit is counted per turn by the server (TRIGGER-GATES-3); any other stays
    // manual.
    EXPECT_TRUE(reasons("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw | "
                        "ActivationLimit$ 1")
                    .isEmpty());
    EXPECT_EQ(reasons("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw | "
                      "ActivationLimit$ lots"),
              QStringList{"trigger-param:ChangesZone.ActivationLimit"});
    EXPECT_EQ(reasons("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw | "
                      "SorcerySpeed$ True"),
              QStringList{"trigger-param:ChangesZone.SorcerySpeed"});
    // OptionalDecider$ TriggeredCardController: the controller of the card that moved decides, which is you for
    // the watcher itself or for a card you control; for any creature, it is another player.
    EXPECT_TRUE(reasons("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                        "Execute$ TrigDraw | OptionalDecider$ TriggeredCardController")
                    .isEmpty());
    EXPECT_TRUE(
        reasons("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.YouCtrl | "
                "Execute$ TrigDraw | OptionalDecider$ TriggeredCardController")
            .isEmpty());
    // For any creature the decider is another player: the reason stays until the offer can go to that player.
    EXPECT_EQ(reasons("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature | "
                      "Execute$ TrigDraw | OptionalDecider$ TriggeredCardController"),
              QStringList{"trigger-param:ChangesZone.OptionalDecider"});
    // Other decider words are unchanged: `You` is the watcher whatever the card filter.
    EXPECT_TRUE(reasons("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature | "
                        "Execute$ TrigDraw | OptionalDecider$ You")
                    .isEmpty());
    // ActivationLimit$ reaches the spec of every mode, and TriggerZones$ Graveyard is judged for SpellCast and Attacks.
    EXPECT_EQ(TriggerSpec::parse(ScriptAbility::parse("Mode$ ChangesZoneAll | ValidCards$ Card.token+YouCtrl | "
                                                      "Destination$ Battlefield | ActivationLimit$ 2 | Execute$ X"))
                  .activationLimit,
              2);
    EXPECT_TRUE(reasons("Mode$ ChangesZoneAll | ValidCards$ Card.token+YouCtrl | Destination$ Battlefield | "
                        "ActivationLimit$ 1 | Execute$ TrigDraw")
                    .isEmpty());
    EXPECT_TRUE(reasons("Mode$ SpellCast | ValidCard$ Card.MultiColor | ValidActivatingPlayer$ You | "
                        "TriggerZones$ Graveyard | OptionalDecider$ You | Execute$ TrigDraw")
                    .isEmpty());
    EXPECT_TRUE(reasons("Mode$ Attacks | ValidCard$ Card.IsCommander+YouOwn | TriggerZones$ Graveyard | "
                        "Execute$ TrigDraw")
                    .isEmpty());
    EXPECT_EQ(reasons("Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Ante | Execute$ TrigDraw"),
              QStringList{"trigger-zone:TriggerZones.Ante"});
    EXPECT_EQ(reasons("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ Nope"),
              QStringList{"svar-missing:Nope"});
    EXPECT_EQ(reasons(kSelfEtb, "DB$ Subgame"), QStringList{"api:Subgame"});
    EXPECT_EQ(reasons(kSelfEtb, "DB$ Destroy | ValidTgts$ Creature | SubAbility$ TrigDraw2"),
              QStringList{"svar-missing:TrigDraw2"});
}

// P5e: trigger modes batch B (LosesGame, FacesDilemma, ChangesController, TurnBegin, Shuffled, DayTimeChanges) and
// the parameters they share (OptionalDecider$, TriggerController$, FirstCombat$, FirstTime$).
TEST(ScriptSupport, TriggerModesBatchBAndTheirParams)
{
    auto spec = [](const QString &line) { return TriggerSpec::parse(ScriptAbility::parse(line)); };
    auto reasons = [](const QString &line) { return supportForTrigger(line).abilities[0].reasons; };
    // A player lost the game: ValidPlayer$ names who.
    const TriggerSpec loses = spec("Mode$ LosesGame | ValidPlayer$ Opponent | Execute$ TrigDraw");
    EXPECT_TRUE(loses.supported()) << loses.unsupported.join(", ").toStdString();
    EXPECT_TRUE(loses.matches(TriggerSpec::Event::LosesGame));
    EXPECT_EQ(loses.player, TriggerSpec::PlayerFilter::Opponent);
    // A dilemma is faced when modes are chosen for a spell or ability.
    EXPECT_TRUE(
        spec("Mode$ FacesDilemma | ValidPlayer$ You | Execute$ TrigDraw").matches(TriggerSpec::Event::FacesDilemma));
    // A turn began: a static reset line runs at its start.
    const TriggerSpec turn = spec("Mode$ TurnBegin | Execute$ TrigDraw | Static$ True");
    EXPECT_TRUE(turn.supported()) << turn.unsupported.join(", ").toStdString();
    EXPECT_EQ(turn.event, TriggerSpec::Event::TurnBegin);
    EXPECT_TRUE(turn.staticRuns);
    // Shuffled, with the optional decider.
    const TriggerSpec shuffled = spec("Mode$ Shuffled | ValidPlayer$ You | OptionalDecider$ You | Execute$ TrigDraw");
    EXPECT_TRUE(shuffled.supported()) << shuffled.unsupported.join(", ").toStdString();
    EXPECT_TRUE(shuffled.optional);
    // DayTimeChanges narrows to one direction; an unknown one stays manual.
    const TriggerSpec day = spec("Mode$ DayTimeChanges | NewDayTime$ Night | Execute$ TrigDraw");
    EXPECT_TRUE(day.supported()) << day.unsupported.join(", ").toStdString();
    EXPECT_EQ(day.newDayTime, 2);
    EXPECT_EQ(reasons("Mode$ DayTimeChanges | NewDayTime$ Twilight | Execute$ TrigDraw"),
              QStringList{"trigger-param:DayTimeChanges.NewDayTime"});
    // ChangesController judges the card as it is now and the controller it had. The default TriggerController$ (the
    // new controller's trigger) and TriggeredOriginalController (the player who lost the permanent) are read.
    const TriggerSpec changed =
        spec("Mode$ ChangesController | ValidCard$ Card.Self | ValidOriginalController$ You | Execute$ TrigDraw");
    EXPECT_TRUE(changed.supported()) << changed.unsupported.join(", ").toStdString();
    EXPECT_TRUE(changed.selfOnly);
    EXPECT_EQ(changed.originalController, TriggerSpec::PlayerFilter::You);
    const TriggerSpec original = spec("Mode$ ChangesController | ValidCard$ Card.Self | "
                                      "TriggerController$ TriggeredOriginalController | Execute$ TrigDraw");
    EXPECT_TRUE(original.supported()) << original.unsupported.join(", ").toStdString();
    EXPECT_EQ(original.triggerController, TriggerSpec::TriggerPlayer::TriggeredOriginalController);
    // OptionalDecider$ You is declining the offer; another decider stays manual.
    EXPECT_TRUE(reasons("Mode$ Shuffled | ValidPlayer$ You | OptionalDecider$ You | Execute$ TrigDraw").isEmpty());
    EXPECT_EQ(reasons("Mode$ Shuffled | ValidPlayer$ You | OptionalDecider$ Opponent | Execute$ TrigDraw"),
              QStringList{"trigger-param:Shuffled.OptionalDecider"});
    // FirstTime$ True is one offer a turn, counted like an activation limit; False is no limit; anything else stays.
    EXPECT_EQ(spec("Mode$ Shuffled | ValidPlayer$ You | FirstTime$ True | Execute$ TrigDraw").activationLimit, 1);
    EXPECT_EQ(spec("Mode$ Shuffled | ValidPlayer$ You | FirstTime$ False | Execute$ TrigDraw").activationLimit, 0);
    EXPECT_EQ(spec("Mode$ Shuffled | ValidPlayer$ You | FirstTime$ Later | Execute$ TrigDraw").unsupported,
              QStringList{"trigger-param:Shuffled.FirstTime"});
    // FirstCombat$ narrows a Phase trigger to the turn's first combat.
    const TriggerSpec first = spec("Mode$ Phase | Phase$ BeginCombat | FirstCombat$ True | Execute$ TrigDraw");
    EXPECT_TRUE(first.supported()) << first.unsupported.join(", ").toStdString();
    EXPECT_TRUE(first.firstCombat);
}

// P5e: Discarded ValidCause$ SpellAbility.OppCtrl reads the controller of the spell or ability that discarded.
TEST(ScriptSupport, DiscardedValidCauseReadsTheDiscardingSpellController)
{
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(
        "Mode$ Discarded | ValidCard$ Card.Self | ValidCause$ SpellAbility.OppCtrl | Execute$ TrigDraw"));
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.validCauseSpellAbility);
    EXPECT_EQ(spec.validCausePlayer, TriggerSpec::PlayerFilter::Opponent);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Discarded);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.facts.isSource = true; // the discarded card is the watcher
    context.facts.youControl = true;
    context.sourceKnown = true;
    context.sourceIsController = false; // an opponent's spell made it discard
    EXPECT_TRUE(rule->matches(spec, context));
    context.sourceIsController = true; // its controller's own spell is not OppCtrl
    EXPECT_FALSE(rule->matches(spec, context));
    context.sourceKnown = false; // an unknown cause never matches
    EXPECT_FALSE(rule->matches(spec, context));
    // A cause form the server cannot judge keeps its reason.
    EXPECT_TRUE(
        TriggerSpec::parse(
            ScriptAbility::parse("Mode$ Discarded | ValidCard$ Card.Self | ValidCause$ Spell | Execute$ TrigDraw"))
            .unsupported.contains(QStringLiteral("trigger-param:Discarded.ValidCause")));
}

TEST(ScriptSupport, DamageToTheActivatorAndManaValueAtMostX)
{
    CardFace sting;
    sting.triggers.append(ScriptAbility::parse("Mode$ SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ "
                                               "Opponent | TriggerZones$ Battlefield | Execute$ TrigDmg"));
    sting.svars.insert("TrigDmg", "DB$ DealDamage | Defined$ TriggeredActivator | NumDmg$ 1");
    EXPECT_TRUE(checkSupport(sting).abilities[0].supported);

    // Only a SpellCast trigger knows who cast; a plain spell has no activator.
    CardFace spell;
    spell.abilities.append(ScriptAbility::parse("SP$ DealDamage | Defined$ TriggeredActivator | NumDmg$ 1"));
    const AbilitySupport spellSupport = checkSupport(spell).abilities[0];
    EXPECT_FALSE(spellSupport.supported);
    EXPECT_TRUE(spellSupport.reasons.contains("defined:DealDamage.TriggeredActivator"));

    // ChangeType$ with cmcLEX reads X from the face's SVar.
    CardFace search;
    search.abilities.append(ScriptAbility::parse(
        "SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Creature.cmcLEX | ChangeNum$ 1"));
    search.svars.insert("X", "Count$xPaid");
    EXPECT_TRUE(checkSupport(search).abilities[0].supported);

    CardFace noX;
    noX.abilities.append(ScriptAbility::parse(
        "SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Creature.cmcLEX | ChangeNum$ 1"));
    EXPECT_TRUE(checkSupport(noX).abilities[0].reasons.contains("valid:cmcLEX"));

    CardFace hand;
    hand.abilities.append(ScriptAbility::parse("SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ "
                                               "Permanent.YouCtrl+cmcLEX | Hidden$ True"));
    hand.svars.insert("X", "Count$xPaid");
    EXPECT_TRUE(checkSupport(hand).abilities[0].supported);
}

TEST(ScriptSupport, TriggerScopeGatesTriggeredPlayersAndLifeAmount)
{
    CardFace untapMill;
    untapMill.triggers.append(
        ScriptAbility::parse("Mode$ Untaps | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigMill"));
    untapMill.svars.insert("TrigMill", "DB$ Mill | Defined$ TriggeredCardController | NumCards$ 1");
    EXPECT_TRUE(checkSupport(untapMill).abilities[0].supported);

    CardFace lifeLostMill;
    lifeLostMill.triggers.append(
        ScriptAbility::parse("Mode$ LifeLost | ValidPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ TrigMill"));
    lifeLostMill.svars.insert("TrigMill", "DB$ Mill | Defined$ TriggeredPlayer | NumCards$ X");
    lifeLostMill.svars.insert("X", "TriggerCount$LifeAmount");
    EXPECT_TRUE(checkSupport(lifeLostMill).abilities[0].supported);

    CardFace ownerLose;
    ownerLose.triggers.append(ScriptAbility::parse("Mode$ ChangesZone | Origin$ Any | Destination$ Graveyard | "
                                                   "ValidCard$ Card.!token+OppOwn | Execute$ TrigLose"));
    ownerLose.svars.insert("TrigLose", "DB$ LoseLife | Defined$ TriggeredCardOwner | LifeAmount$ 1");
    EXPECT_TRUE(checkSupport(ownerLose).abilities[0].supported);

    // Outside matching triggers, triggered players and TriggerCount$LifeAmount stay unsupported.
    CardFace spell;
    spell.abilities.append(ScriptAbility::parse("SP$ Mill | Defined$ TriggeredPlayer | NumCards$ X"));
    spell.svars.insert("X", "TriggerCount$LifeAmount");
    const AbilitySupport spellSupport = checkSupport(spell).abilities[0];
    EXPECT_FALSE(spellSupport.supported);
    EXPECT_TRUE(spellSupport.reasons.contains("defined:Mill.TriggeredPlayer"));
    EXPECT_TRUE(spellSupport.reasons.contains("expr:Mill.NumCards"));

    CardFace untapWrong;
    untapWrong.triggers.append(
        ScriptAbility::parse("Mode$ Untaps | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigMill"));
    untapWrong.svars.insert("TrigMill", "DB$ Mill | Defined$ TriggeredCardOwner | NumCards$ X");
    untapWrong.svars.insert("X", "TriggerCount$LifeAmount");
    const AbilitySupport wrongSupport = checkSupport(untapWrong).abilities[0];
    EXPECT_FALSE(wrongSupport.supported);
    EXPECT_TRUE(wrongSupport.reasons.contains("defined:Mill.TriggeredCardOwner"));
    EXPECT_TRUE(wrongSupport.reasons.contains("expr:Mill.NumCards"));

    // CountExpr evaluates TriggerCount$LifeAmount from BoardView::triggerLifeAmount.
    const CountExpr expr = CountExpr::parseAmount("X", {{"X", "TriggerCount$LifeAmount"}});
    ASSERT_TRUE(expr.isSupported());
    EXPECT_TRUE(expr.usesTriggerLifeAmount());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.triggerLifeAmount = 4;
    EXPECT_EQ(expr.evaluate(board), 4);
}

TEST(ScriptSupport, TriggerScopeGatesDamageAmountAndTriggeredCardProps)
{
    // TRIG-CTX-b: DamageAmount only on DamageDone triggers, TriggeredCard$ props only where the entered card is known.
    CardFace dmg;
    dmg.triggers.append(ScriptAbility::parse(
        "Mode$ DamageDone | ValidSource$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigDraw"));
    dmg.svars.insert("TrigDraw", "DB$ Draw | NumCards$ X");
    dmg.svars.insert("X", "TriggerCount$DamageAmount");
    EXPECT_TRUE(checkSupport(dmg).abilities[0].supported);

    CardFace untapWrong;
    untapWrong.triggers.append(
        ScriptAbility::parse("Mode$ Untaps | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigDraw"));
    untapWrong.svars.insert("TrigDraw", "DB$ Draw | NumCards$ X");
    untapWrong.svars.insert("X", "TriggerCount$DamageAmount");
    EXPECT_FALSE(checkSupport(untapWrong).abilities[0].supported);

    CardFace etb;
    etb.triggers.append(ScriptAbility::parse(
        "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
        "TriggerZones$ Battlefield | Execute$ TrigDraw"));
    etb.svars.insert("TrigDraw", "DB$ Draw | NumCards$ X");
    etb.svars.insert("X", "TriggeredCard$CardPower");
    EXPECT_TRUE(checkSupport(etb).abilities[0].supported);

    CardFace spell;
    spell.abilities.append(ScriptAbility::parse("SP$ Draw | NumCards$ X"));
    spell.svars.insert("X", "TriggeredCard$CardPower");
    EXPECT_FALSE(checkSupport(spell).abilities[0].supported);

    CardFace counters;
    counters.svars.insert("X", "TriggeredCard$CardCounters.P1P1");
    EXPECT_TRUE(
        CountExpr::parseAmount("X", counters.svars).isSupported()); // EXPR-AMOUNTS: read from the event card's counters
    counters.svars.insert("Y", "TriggeredCard$Bogus");
    EXPECT_FALSE(CountExpr::parseAmount("Y", counters.svars).isSupported());

    // EXPR-AMOUNTS: TriggeredSpellAbility$CardManaCostLKI only where a spell set the trigger off (Bounteous Kirin).
    CardFace kirin;
    kirin.triggers.append(ScriptAbility::parse("Mode$ SpellCast | ValidCard$ Spirit,Arcane | ValidActivatingPlayer$ "
                                               "You | TriggerZones$ Battlefield | Execute$ TrigGain"));
    kirin.svars.insert("TrigGain", "DB$ GainLife | Defined$ You | LifeAmount$ X");
    kirin.svars.insert("X", "TriggeredSpellAbility$CardManaCostLKI");
    EXPECT_TRUE(checkSupport(kirin).abilities[0].supported);
    CardFace notSpell = kirin;
    notSpell.triggers.clear();
    notSpell.triggers.append(
        ScriptAbility::parse("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl "
                             "| TriggerZones$ Battlefield | Execute$ TrigGain"));
    EXPECT_FALSE(checkSupport(notSpell).abilities[0].supported);

    const CountExpr power = CountExpr::parseAmount("X", {{"X", "TriggeredCard$CardPower"}});
    ASSERT_TRUE(power.isSupported());
    EXPECT_TRUE(power.usesTriggeredCard());
    BoardView board;
    EXPECT_EQ(power.evaluate(board), std::nullopt);
    CardFacts facts;
    facts.powerKnown = true;
    facts.power = 5;
    board.triggeredCard = facts;
    EXPECT_EQ(power.evaluate(board), 5);

    const CountExpr amount = CountExpr::parseAmount("X", {{"X", "TriggerCount$DamageAmount"}});
    ASSERT_TRUE(amount.usesTriggerDamageAmount());
    EXPECT_EQ(amount.evaluate(board), std::nullopt);
    board.triggerDamageAmount = 3;
    EXPECT_EQ(amount.evaluate(board), 3);
}

TEST(ScriptSupport, TriggerCountDamageAmountNeedsADamageDoneTrigger)
{
    const CountExpr expr = CountExpr::parseAmount("X", {{"X", "TriggerCount$DamageAmount"}});
    ASSERT_TRUE(expr.isSupported());
    EXPECT_TRUE(expr.usesTriggerDamageAmount());
    EXPECT_FALSE(expr.usesTriggerLifeAmount());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.triggerDamageAmount = 3;
    EXPECT_EQ(expr.evaluate(board), 3);

    CardFace dealt;
    dealt.triggers.append(ScriptAbility::parse("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | "
                                               "CombatDamage$ True | TriggerZones$ Battlefield | Execute$ TrigToken"));
    dealt.svars.insert("TrigToken", "DB$ Token | TokenAmount$ X | TokenScript$ w_1_1_soldier | TokenOwner$ You");
    dealt.svars.insert("X", "TriggerCount$DamageAmount");
    EXPECT_TRUE(checkSupport(dealt).abilities[0].supported)
        << checkSupport(dealt).abilities[0].reasons.join(",").toStdString();

    // DamageDoneOnce batches several sources and their total into one offer's DamageAmount.
    CardFace once;
    once.triggers.append(ScriptAbility::parse("Mode$ DamageDoneOnce | ValidSource$ Card.Self | ValidTarget$ Player | "
                                              "CombatDamage$ True | TriggerZones$ Battlefield | Execute$ TrigToken"));
    once.svars = dealt.svars;
    EXPECT_TRUE(checkSupport(once).abilities[0].supported)
        << checkSupport(once).abilities[0].reasons.join(",").toStdString();

    // Outside a DamageDone trigger the amount is unknown.
    CardFace untap;
    untap.triggers.append(
        ScriptAbility::parse("Mode$ Untaps | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigToken"));
    untap.svars = dealt.svars;
    EXPECT_FALSE(checkSupport(untap).abilities[0].supported);
}

TEST(ScriptSupport, TriggerChainsMayHaveSeveralTargetedLinks)
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(kSelfEtb));
    face.svars.insert("TrigDraw", "DB$ Destroy | ValidTgts$ Creature | SubAbility$ DBTwo");
    face.svars.insert("DBTwo", "DB$ Destroy | ValidTgts$ Artifact");
    EXPECT_EQ(checkSupport(face).abilities[0].reasons, QStringList{})
        << "each targeted link gets its own arrows (TGT-LINKS)";
}

TEST(ScriptSupport, VetoingStaticMakesTheTriggerUnsupported)
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(kSelfEtb));
    face.svars.insert("TrigDraw", "DB$ Draw");
    face.replacements.append(ScriptAbility::parse("Event$ Moved | ValidCard$ Card.Self"));
    const FaceSupport s = checkSupport(face);
    EXPECT_TRUE(s.vetoed);
    EXPECT_TRUE(s.abilities[0].reasons.isEmpty());
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_FALSE(s.anythingAutomated(face));
}

TEST(ScriptSupport, CleanupNoRegenAndSingleTargetCountsAreSupported)
{
    CardFace face;
    face.abilities.append(
        ScriptAbility::parse("SP$ DestroyAll | ValidCards$ Creature | NoRegen$ True | SubAbility$ DBCleanup"));
    face.abilities.append(ScriptAbility::parse("SP$ Destroy | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1"));
    face.abilities.append(ScriptAbility::parse("SP$ Destroy | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ X"));
    face.svars.insert("DBCleanup", "DB$ Cleanup | ClearRemembered$ True");
    const FaceSupport s = checkSupport(face);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
    EXPECT_TRUE(s.abilities[1].supported) << s.abilities[1].reasons.join(", ").toStdString();
    EXPECT_EQ(s.abilities[2].reasons, QStringList{"expr:Destroy.TargetMax"});
}

TEST(ScriptSupport, DefinedPlayersAndValidCardsAreChecked)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ Draw | NumCards$ 2 | Defined$ Player"));
    // The controls scan reads a bare permanent word too (`Player.controlsCreature`): any player with a creature.
    face.abilities.append(ScriptAbility::parse("SP$ Draw | NumCards$ 2 | Defined$ Player.controlsCreature"));
    // A property no server reader knows stays refused, named whole.
    face.abilities.append(ScriptAbility::parse("SP$ Draw | NumCards$ 2 | Defined$ Player.attackedBySourceThisCombat"));
    face.abilities.append(ScriptAbility::parse("SP$ DestroyAll | ValidCards$ Creature.Unreadable"));
    const FaceSupport s = checkSupport(face);
    EXPECT_TRUE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[1].supported) << s.abilities[1].reasons.join(", ").toStdString();
    EXPECT_EQ(s.abilities[2].reasons, QStringList{"defined:Draw.Player.attackedBySourceThisCombat"});
    EXPECT_EQ(s.abilities[3].reasons, QStringList{"valid:Unreadable"});
}

// TakeInitiative and BecomeMonarch without Defined$ default to the caster, as in Forge.
TEST(ScriptSupport, SimpleEffectsAreChecked)
{
    CardFace face;
    const char *lines[] = {
        "SP$ Mill | NumCards$ 3 | Defined$ You",
        "SP$ Mill | NumCards$ 2 | ValidTgts$ Player",
        "SP$ Mill | NumCards$ X | Defined$ You",
        "SP$ Mill | NumCards$ 2 | Destination$ Exile",
        "SP$ BecomeMonarch | Defined$ You",
        "SP$ TakeInitiative",
        "SP$ Tap | ValidTgts$ Creature",
        "SP$ Untap | ValidTgts$ Creature.OppCtrl",
        "SP$ Tap | ValidTgts$ Player",
        "SP$ Untap",
        "SP$ Untap | Defined$ Bogus",
    };
    for (const char *line : lines) {
        face.abilities.append(ScriptAbility::parse(QString::fromLatin1(line)));
    }
    const FaceSupport s = checkSupport(face);
    for (int i : {0, 1, 4, 5, 6, 7, 9}) {
        EXPECT_TRUE(s.abilities[i].supported) << i << ": " << s.abilities[i].reasons.join(", ").toStdString();
    }
    EXPECT_EQ(s.abilities[2].reasons, QStringList{"expr:Mill.NumCards"});
    EXPECT_EQ(s.abilities[3].reasons, QStringList{"param:Mill.Destination"});
    EXPECT_EQ(s.abilities[8].reasons, QStringList{"valid:Player"});
    EXPECT_EQ(s.abilities[10].reasons, QStringList{"defined:Untap.Bogus"});
}

TEST(ScriptSupport, SingleTargetEffectsAreChecked)
{
    CardFace face;
    const char *lines[] = {
        "SP$ Destroy | NoRegen$ True",
        "SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBBounce",
        "SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ValidTgts$ Creature",
        "SP$ Destroy | ValidTgts$ Creature.Unreadable",
        "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2",
        "SP$ ChangeZone | Origin$ Battlefield | Destination$ Library | LibraryPosition$ 2 | ValidTgts$ Creature",
        "SP$ ChangeZone | Origin$ Battlefield | Destination$ Library | LibraryPosition$ -1 | ValidTgts$ Creature",
        "SP$ Destroy | ValidTgts$ Creature,Player",
        "SP$ LoseLife | ValidTgts$ Creature | LifeAmount$ 2",
        "SP$ DealDamage | ValidTgts$ Opponent | NumDmg$ 2 | NoPrevention$ True",
        "SP$ DealDamage | ValidTgts$ Opponent",
    };
    for (const char *line : lines) {
        face.abilities.append(ScriptAbility::parse(line));
    }
    face.svars.insert("DBBounce", "DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature");
    const FaceSupport s = checkSupport(face);
    EXPECT_EQ(s.abilities[0].reasons, QStringList{}) << "A1: no subject reads Defined$ Self";
    EXPECT_EQ(s.abilities[1].reasons, QStringList{}) << "two targeted links split the arrows (TGT-LINKS)";
    EXPECT_EQ(s.abilities[2].reasons,
              (QStringList{"zone:ChangeZone.Origin.Hand", "zone:ChangeZone.Destination.Battlefield"}));
    EXPECT_EQ(s.abilities[3].reasons, QStringList{"valid:ValidTgts.Unreadable"});
    EXPECT_TRUE(s.abilities[4].supported) << s.abilities[4].reasons.join(", ").toStdString();
    EXPECT_TRUE(s.abilities[5].supported) << s.abilities[5].reasons.join(", ").toStdString();
    EXPECT_TRUE(s.abilities[6].supported) << s.abilities[6].reasons.join(", ").toStdString();
    EXPECT_EQ(s.abilities[7].reasons, QStringList{"valid:Player"});
    EXPECT_EQ(s.abilities[8].reasons, QStringList{"valid:Creature"});
    EXPECT_TRUE(s.abilities[9].supported) << s.abilities[9].reasons.join(", ").toStdString();
    EXPECT_EQ(s.abilities[10].reasons, QStringList{"expr:DealDamage.NumDmg"}) << "no damage amount";
}

TEST(ScriptSupport, DamageToCreaturesDamageAllAndDefinedDamage)
{
    CardFace face;
    const char *lines[] = {
        "SP$ DamageAll | ValidCards$ Creature | NumDmg$ 2",
        "SP$ DamageAll | ValidCards$ Creature.OppCtrl | ValidPlayers$ Player | NumDmg$ 1 | NoPrevention$ True",
        "SP$ DamageAll | ValidCards$ Creature | NumDmg$ X",
        "SP$ DamageAll | ValidCards$ Creature | ValidPlayers$ Player.cmcGE3 | NumDmg$ 1",
        "SP$ DamageAll | NumDmg$ 1",
        "SP$ DealDamage | Defined$ You | NumDmg$ 2",
        "SP$ DealDamage | Defined$ Targeted | NumDmg$ 2",
        "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | SubAbility$ DBTwo",
    };
    for (const char *line : lines) {
        face.abilities.append(ScriptAbility::parse(line));
    }
    face.svars.insert("DBTwo", "DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 1");
    const FaceSupport s = checkSupport(face);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
    EXPECT_TRUE(s.abilities[1].supported) << s.abilities[1].reasons.join(", ").toStdString();
    EXPECT_TRUE(s.abilities[2].reasons.contains("expr:DamageAll.NumDmg"));
    EXPECT_FALSE(s.abilities[3].supported);
    EXPECT_FALSE(s.abilities[4].supported);
    EXPECT_TRUE(s.abilities[5].supported) << s.abilities[5].reasons.join(", ").toStdString();
    EXPECT_FALSE(s.abilities[6].supported);
    EXPECT_TRUE(s.abilities[7].supported) << s.abilities[7].reasons.join(", ").toStdString();
}

TEST(ScriptSupport, CheckAbilityLinkEvaluatesSingleLink)
{
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ Draw | NumCards$ 1")).isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Subgame")), QStringList{"api:Subgame"});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ GainLife | LifeAmount$ X")),
              QStringList{"expr:GainLife.LifeAmount"});
}

TEST(ScriptSupport, CardEffectsWithoutArrowOrDefinedActOnSelf)
{
    CardFace face;
    const char *lines[] = {
        "AB$ Pump | Cost$ R | NumAtt$ +1",
        "AB$ PutCounter | Cost$ T | CounterType$ P1P1 | CounterNum$ 1",
        "AB$ RemoveCounter | Cost$ T | CounterType$ P1P1 | CounterNum$ 1",
        "SP$ PutCounter | Bolster$ 3",
        "SP$ PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1",
        "SP$ Pump | ValidTgts$ Creature | NumAtt$ +1",
    };
    for (const char *line : lines) {
        face.abilities.append(ScriptAbility::parse(line));
    }
    EXPECT_EQ(face.abilities[0].param("Defined"), "Self");
    EXPECT_FALSE(face.abilities[5].has("Defined"));
    const FaceSupport s = checkSupport(face);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
    EXPECT_TRUE(s.abilities[1].supported) << s.abilities[1].reasons.join(", ").toStdString();
    EXPECT_TRUE(s.abilities[2].supported) << s.abilities[2].reasons.join(", ").toStdString();
    EXPECT_TRUE(s.abilities[3].supported) << "Bolster picks its own subject (BOLSTER)";
    EXPECT_TRUE(s.abilities[4].supported) << "Choices$ picks its own subject (COUNTERS-DEFINED)";
}

TEST(ScriptSupport, ValidTgtsOnEffectsThatActOnAPlayerOrTheirSubjects)
{
    // TGT-VALIDTGTS-ON-UNTARGETED: Investigate and Blight name one player with ValidTgts$; that player makes the
    // token / chooses the creature to blight.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ Investigate | ValidTgts$ Player")).isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ Blight | Num$ 2 | ValidTgts$ Opponent")).isEmpty());
    // A card target, or a Defined$ beside it, is not the same subject.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Investigate | ValidTgts$ Creature")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ Investigate | ValidTgts$ Player | Defined$ You")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ Blight | Num$ 1 | ValidTgts$ Opponent | Defined$ You")).isEmpty());
    // SacrificeAll: Defined$ Targeted and a card ValidTgts$ name the same permanent (its controller sacrifices it).
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ SacrificeAll | Defined$ Targeted | ValidTgts$ Creature")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ SacrificeAll | Defined$ Targeted | ValidTgts$ Player")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ SacrificeAll | Defined$ ParentTarget | ValidTgts$ Creature"))
            .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ SacrificeAll | ValidCards$ Creature | ValidTgts$ Creature"))
                     .isEmpty());
}

TEST(ScriptSupport, ChangeTextBehindATargetedParentReadsItsTarget)
{
    CardFace spray;
    spray.abilities.append(ScriptAbility::parse("SP$ GenericChoice | ValidTgts$ Card | Choices$ ChangeColor"));
    spray.svars.insert("ChangeColor", "DB$ ChangeText | Defined$ ParentTarget | ChangeColorWord$ Choose Choose | "
                                      "Duration$ Permanent");
    const FaceSupport s = checkSupport(spray);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
    // The same link with no targeted parent has nothing to read.
    CardFace orphan;
    orphan.abilities.append(ScriptAbility::parse(
        "SP$ ChangeText | Defined$ ParentTarget | ChangeColorWord$ Choose Choose | Duration$ Permanent"));
    const FaceSupport o = checkSupport(orphan);
    EXPECT_FALSE(o.abilities[0].supported);
    EXPECT_TRUE(o.abilities[0].reasons.contains("defined:ChangeText.ParentTarget-without-target"))
        << o.abilities[0].reasons.join(", ").toStdString();
}

namespace
{
CardFacts known(const QStringList &types, bool youControl = true)
{
    CardFacts c;
    c.typesKnown = true;
    c.types = types;
    c.youControl = youControl;
    return c;
}
} // namespace

TEST(ValidSelector, MatchesTypesAlternativesAndProperties)
{
    const CardFacts bear = known({"Creature", "Bear"});
    const CardFacts land = known({"Basic", "Land", "Island"}, false);
    const CardFacts relic = known({"Artifact"});

    EXPECT_EQ(ValidSelector::parse("Creature").matches(bear), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature").matches(land), Match::No);
    EXPECT_EQ(ValidSelector::parse("Artifact,Enchantment").matches(relic), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Permanent.nonLand").matches(land), Match::No);
    EXPECT_EQ(ValidSelector::parse("Permanent.nonLand").matches(bear), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Land.nonBasic").matches(land), Match::No);
    EXPECT_EQ(ValidSelector::parse("Permanent.nonLand+OppCtrl").matches(bear), Match::No);
    EXPECT_EQ(ValidSelector::parse("Island").matches(land), Match::Yes);

    CardFacts tapped = bear;
    tapped.tapped = true;
    EXPECT_EQ(ValidSelector::parse("Creature.tapped").matches(tapped), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.untapped").matches(tapped), Match::No);
}

TEST(ValidSelector, UnknownTypesGiveUnknownUnlessSettled)
{
    CardFacts token; // no script: the server only knows it has P/T
    token.types = {"Creature"};
    token.youControl = true;
    EXPECT_EQ(ValidSelector::parse("Creature").matches(token), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Goblin").matches(token), Match::Unknown);
    EXPECT_EQ(ValidSelector::parse("Creature.nonArtifact").matches(token), Match::Unknown);
    EXPECT_EQ(ValidSelector::parse("Permanent").matches(token), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.OppCtrl").matches(token), Match::No) << "a settled No wins";
}

TEST(ValidSelector, ReportsWhatItCannotEvaluate)
{
    EXPECT_TRUE(ValidSelector::parse("Permanent.nonLand+OppCtrl").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.powerGE3").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.Green").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Player").isSupported());
}

// MEMORY-REFS: `Remembered.sameName` compares with the remembered cards, read through the reference set the
// resolving caller hands in; a bare `Remembered` base is the remembered cards themselves.
TEST(ValidSelector, MemoryRefsReadTheLinkMemory)
{
    const ValidSelector sameName = ValidSelector::parse("Remembered.sameName");
    EXPECT_TRUE(sameName.isSupported());
    CardFacts card = known({"Creature"});
    card.nameKnown = true;
    card.name = "Spirit";
    EXPECT_EQ(sameName.matches(card), Match::Unknown) << "no remembered reference handed in";
    card.rememberedRef.names.known = true;
    card.rememberedRef.names.names = {"Ghost"};
    EXPECT_EQ(sameName.matches(card), Match::No);
    card.rememberedRef.names.names = {"Spirit", "Ghost"};
    EXPECT_EQ(sameName.matches(card), Match::Yes);
    // The properties after the reference stay on the candidate.
    card.isSource = true;
    EXPECT_EQ(ValidSelector::parse("Remembered.sameName+Other").matches(card), Match::No) << "the source itself";
    card.isSource = false;

    const ValidSelector remembered = ValidSelector::parse("Remembered");
    EXPECT_TRUE(remembered.isSupported());
    EXPECT_EQ(remembered.matches(card), Match::Unknown) << "membership not handed in";
    card.rememberedKnown = true;
    card.isRemembered = true;
    EXPECT_EQ(remembered.matches(card), Match::Yes);
    card.isRemembered = false;
    EXPECT_EQ(remembered.matches(card), Match::No);

    // A Remembered base with properties is the remembered set narrowed by them, as ChangeType$ and ValidCards$ write
    // it (`Remembered.Aura`, `Remembered.Equipment+Attached`).
    EXPECT_TRUE(ValidSelector::parse("Remembered.Equipment+Attached").isSupported());
    const ValidSelector rememberedCreature = ValidSelector::parse("Remembered.Creature");
    EXPECT_TRUE(rememberedCreature.isSupported());
    card.rememberedKnown = true;
    card.isRemembered = true;
    card.typesKnown = true;
    card.types = {"Creature"};
    EXPECT_EQ(rememberedCreature.matches(card), Match::Yes);
    card.types = {"Artifact"};
    EXPECT_EQ(rememberedCreature.matches(card), Match::No);
}

TEST(ValidSelector, TriggeredRefsReadTheTriggerScope)
{
    const ValidSelector sameName = ValidSelector::parse("Triggered.sameName");
    EXPECT_TRUE(sameName.isSupported());
    CardFacts card = known({"Creature"});
    card.nameKnown = true;
    card.name = "Bear";
    EXPECT_EQ(sameName.matches(card), Match::Unknown) << "no trigger card handed in";
    card.triggeredCardNames.known = true;
    card.triggeredCardNames.names = {"Bear"};
    EXPECT_EQ(sameName.matches(card), Match::Yes);

    const ValidSelector sharesColor = ValidSelector::parse("Triggered.SharesColorWith+Creature+Other");
    EXPECT_TRUE(sharesColor.isSupported());
    card.colorsKnown = true;
    card.colors = {"Green"};
    EXPECT_EQ(sharesColor.matches(card), Match::Unknown) << "no trigger card colours handed in";
    card.triggeredCardColorRef.known = true;
    card.triggeredCardColorRef.colors = {"Green"};
    // `Other` under a Triggered base is "not the trigger's card", so the trigger card must be known.
    EXPECT_EQ(sharesColor.matches(card), Match::Unknown) << "no trigger card handed in";
    card.triggeredCardObject.known = true;
    card.triggeredCardObject.isObject = false;
    EXPECT_EQ(sharesColor.matches(card), Match::Yes);
    card.triggeredCardObject.isObject = true;
    EXPECT_EQ(sharesColor.matches(card), Match::No);
}

TEST(ValidSelector, TriggerObjectsAndChosenCardStrict)
{
    CardFacts card = known({"Creature"});
    const ValidSelector notTriggeredCard = ValidSelector::parse("Creature.NotDefinedTriggeredCard");
    EXPECT_TRUE(notTriggeredCard.isSupported());
    EXPECT_EQ(notTriggeredCard.matches(card), Match::Unknown);
    card.triggeredCardObject.known = true;
    EXPECT_EQ(notTriggeredCard.matches(card), Match::Yes);
    card.triggeredCardObject.isObject = true;
    EXPECT_EQ(notTriggeredCard.matches(card), Match::No);

    const ValidSelector notTriggeredTarget = ValidSelector::parse("Creature.NotDefinedTriggeredTarget");
    EXPECT_TRUE(notTriggeredTarget.isSupported());
    EXPECT_EQ(notTriggeredTarget.matches(card), Match::Unknown);
    card.triggeredTargetObject.known = true;
    card.triggeredTargetObject.isObject = true;
    EXPECT_EQ(notTriggeredTarget.matches(card), Match::No);

    const ValidSelector chosen = ValidSelector::parse("Creature.ChosenCardStrict");
    EXPECT_TRUE(chosen.isSupported());
    EXPECT_EQ(chosen.matches(card), Match::Unknown);
    card.chosenCardKnown = true;
    card.isChosenCard = true;
    EXPECT_EQ(chosen.matches(card), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.!ChosenCardStrict").matches(card), Match::No);
}

TEST(ValidSelector, ZoneEdgeAndTurnHistoryProps)
{
    CardFacts card = known({"Creature"});
    card.zoneName = "deck";
    const ValidSelector bottom = ValidSelector::parse("Card.BottomLibrary");
    EXPECT_TRUE(bottom.isSupported());
    EXPECT_EQ(bottom.matches(card), Match::Unknown);
    card.bottomOfZoneKnown = true;
    card.isBottomOfZone = true;
    EXPECT_EQ(bottom.matches(card), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Card.BottomGraveyard").matches(card), Match::No);
    EXPECT_EQ(ValidSelector::parse("Card.BottomLibrary_Creature").matches(card), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Card.BottomLibrary_Land").matches(card), Match::No);

    const ValidSelector discarded = ValidSelector::parse("Card.DiscardedThisTurn");
    EXPECT_TRUE(discarded.isSupported());
    EXPECT_EQ(discarded.matches(card), Match::Unknown);
    card.discardedThisTurnKnown = true;
    card.discardedThisTurn = true;
    EXPECT_EQ(discarded.matches(card), Match::Yes);

    card.zoneName = "table";
    EXPECT_EQ(ValidSelector::parse("Creature.inRealZoneBattlefield").matches(card), Match::Yes);
    card.zoneName = "grave";
    EXPECT_EQ(ValidSelector::parse("Creature.inRealZoneBattlefield").matches(card), Match::No);
    card.zoneName.clear();
    card.offBattlefield = true;
    EXPECT_EQ(ValidSelector::parse("Creature.inRealZoneBattlefield").matches(card), Match::No);
    card.offBattlefield = false;
    EXPECT_EQ(ValidSelector::parse("Creature.inRealZoneBattlefield").matches(card), Match::Yes);
}

TEST(TargetSpec, SplitsPlayersFromCards)
{
    const TargetSpec player = TargetSpec::parse("Player");
    EXPECT_EQ(player.players, TargetSpec::Any);
    EXPECT_FALSE(player.hasCards);
    EXPECT_TRUE(player.isSupported());

    EXPECT_EQ(TargetSpec::parse("Opponent").players, TargetSpec::OpponentsOnly);
    EXPECT_EQ(TargetSpec::parse("Player.Opponent").players, TargetSpec::OpponentsOnly);

    const TargetSpec any = TargetSpec::parse("Any");
    EXPECT_EQ(any.players, TargetSpec::Any);
    EXPECT_TRUE(any.hasCards);
    EXPECT_TRUE(any.isSupported());
    EXPECT_EQ(any.cards.matches(known({"Creature", "Bear"})), Match::Yes);
    EXPECT_EQ(any.cards.matches(known({"Legendary", "Planeswalker"})), Match::Yes);
    EXPECT_EQ(any.cards.matches(known({"Land"})), Match::No);

    const TargetSpec mixed = TargetSpec::parse("Creature,Player");
    EXPECT_EQ(mixed.players, TargetSpec::Any);
    EXPECT_TRUE(mixed.hasCards);
    EXPECT_EQ(mixed.cardTerms, QStringList{"Creature"});
    EXPECT_TRUE(mixed.isSupported());

    const TargetSpec cards = TargetSpec::parse("Creature.OppCtrl");
    EXPECT_EQ(cards.players, TargetSpec::None);
    EXPECT_EQ(cards.cards.matches(known({"Creature"}, false)), Match::Yes);
    EXPECT_EQ(cards.cards.matches(known({"Creature"}, true)), Match::No);

    const TargetSpec anyUnsupported = TargetSpec::parse("Any,Creature.Unreadable");
    EXPECT_FALSE(anyUnsupported.isSupported());
    EXPECT_EQ(anyUnsupported.unsupported, QStringList{"ValidTgts.Unreadable"});

    // `Player.!CardOwner` is a player term the picker enforces (another player than the source's owner).
    EXPECT_TRUE(TargetSpec::parse("Player.!CardOwner").isSupported());
    EXPECT_TRUE(TargetSpec::parse("Player.!CardOwner").notCardOwner);
    EXPECT_EQ(TargetSpec::parse("Creature.Unreadable").unsupported, QStringList{"ValidTgts.Unreadable"});
}

namespace
{
const char *kSoldier =
    "Name:Test Soldier Token\nManaCost:no cost\nColors:white\nTypes:Creature Soldier\nPT:1/1\nOracle:\n";
const char *kRainbow = "Name:Test Rainbow Token\nManaCost:no cost\nColors:red,green\nTypes:Creature Spirit\nPT:2/2\n"
                       "K:Flying\nK:Haste\nOracle:Quick and high.\n";
const char *kRock = "Name:Test Rock\nManaCost:no cost\nTypes:Artifact Rock\nOracle:Just a rock.\n";
const char *kHamlet = "Name:Test Hamlet\nManaCost:no cost\nColors:green\nTypes:Land Forest\nOracle:\n";
} // namespace

TEST(TokenEffectParse, SingleScriptDefaultsToOneUntapped)
{
    const TokenEffect effect =
        TokenEffect::parse(ScriptAbility::parse("SP$ Token | TokenScript$ w_1_1_test | Cost$ 1 W"));
    EXPECT_TRUE(effect.unsupported.isEmpty());
    EXPECT_EQ(effect.scripts, QStringList{"w_1_1_test"});
    EXPECT_EQ(effect.amount, 1);
    EXPECT_FALSE(effect.tapped);
}

TEST(TokenEffectParse, TargetedPlayerOwnerReadsValidTgts)
{
    const TokenEffect effect = TokenEffect::parse(
        ScriptAbility::parse("DB$ Token | ValidTgts$ Opponent | TokenScript$ c_1_1_spirit | TokenOwner$ Targeted"));
    EXPECT_TRUE(effect.unsupported.isEmpty());
    EXPECT_EQ(effect.owner.kind, PlayerSpec::Kind::TargetedPlayer);
    // A players-only ValidTgts with no TokenOwner names the target as the owner ("target player creates a token").
    const TokenEffect bare =
        TokenEffect::parse(ScriptAbility::parse("DB$ Token | ValidTgts$ Opponent | TokenScript$ c_1_1_spirit"));
    EXPECT_TRUE(bare.unsupported.isEmpty());
    EXPECT_EQ(bare.owner.kind, PlayerSpec::Kind::TargetedPlayer);
    // `TokenOwner$ Opponent` with a player target is the targeted opponent (Questing Phelddagrif).
    const TokenEffect opp = TokenEffect::parse(
        ScriptAbility::parse("DB$ Token | ValidTgts$ Opponent | TokenScript$ c_1_1_spirit | TokenOwner$ Opponent"));
    EXPECT_TRUE(opp.unsupported.isEmpty());
    EXPECT_EQ(opp.owner.kind, PlayerSpec::Kind::TargetedPlayer);
    // A card target that only the caster's token reads stays refused.
    const TokenEffect stray =
        TokenEffect::parse(ScriptAbility::parse("DB$ Token | ValidTgts$ Creature | TokenScript$ c_1_1_spirit"));
    EXPECT_TRUE(stray.unsupported.contains(QStringLiteral("token-param:Token.ValidTgts")));
}

TEST(TokenEffectParse, ConditionParamsAreLeftToTheResolveLoop)
{
    const TokenEffect effect = TokenEffect::parse(ScriptAbility::parse(
        "DB$ Token | TokenScript$ bg_1_1_pest_lifegain | ConditionCheckSVar$ X | ConditionSVarCompare$ LE2"));
    EXPECT_TRUE(effect.unsupported.isEmpty());
}

TEST(TokenEffectParse, ListAmountAndTapped)
{
    const TokenEffect effect =
        TokenEffect::parse(ScriptAbility::parse("DB$ Token | TokenScript$ a_1_1_x, b_2_2_y | TokenAmount$ 3 | "
                                                "TokenOwner$ You | TokenTapped$ True | AILogic$ Z"));
    EXPECT_TRUE(effect.unsupported.isEmpty());
    EXPECT_EQ(effect.scripts, (QStringList{"a_1_1_x", "b_2_2_y"}));
    EXPECT_EQ(effect.amount, 3);
    EXPECT_TRUE(effect.tapped);
}

TEST(TokenEffectParse, EndStepAndRememberedTokens)
{
    const QMap<QString, QString> svars = {
        {"Counter", "DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 3 | SubAbility$ Clean"},
        {"Clean", "DB$ Cleanup | ClearRemembered$ True"},
        {"Attach", "DB$ Attach | Defined$ Remembered | SubAbility$ Clean"},
        {"AttachTo", "DB$ Attach | Object$ Remembered | Defined$ Self | SubAbility$ Clean"},
        {"AttachOptional", "DB$ Attach | Defined$ Remembered | Optional$ True | SubAbility$ Clean"},
    };
    auto parse = [&](const char *text) { return TokenEffect::parse(ScriptAbility::parse(text), &svars); };
    EXPECT_EQ(parse("SP$ Token | TokenScript$ a | AtEOT$ Sacrifice").atEot, TokenEffect::EndStep::Sacrifice);
    EXPECT_EQ(parse("SP$ Token | TokenScript$ a | AtEOT$ Exile").atEot, TokenEffect::EndStep::Exile);
    EXPECT_EQ(parse("SP$ Token | TokenScript$ a | AtEOT$ Destroy").atEot, TokenEffect::EndStep::Destroy);
    EXPECT_TRUE(parse("SP$ Token | TokenScript$ a | AtEOT$ Exile").unsupported.isEmpty());
    const TokenEffect counted = parse("DB$ Token | TokenScript$ a | RememberTokens$ True | SubAbility$ Counter");
    EXPECT_TRUE(counted.rememberTokens);
    EXPECT_TRUE(counted.unsupported.isEmpty());
    // TOKEN-TAIL: a plain attach of the new token (either direction) is read; `Optional$` runs too, a card pick does
    // not.
    const TokenEffect attach = parse("DB$ Token | TokenScript$ a | RememberTokens$ True | SubAbility$ Attach");
    EXPECT_TRUE(attach.unsupported.isEmpty());
    EXPECT_TRUE(attach.attachesRemembered);
    EXPECT_TRUE(
        parse("DB$ Token | TokenScript$ a | RememberTokens$ True | SubAbility$ AttachTo").unsupported.isEmpty());
    EXPECT_TRUE(
        parse("DB$ Token | TokenScript$ a | RememberTokens$ True | SubAbility$ AttachOptional").unsupported.isEmpty());
    EXPECT_TRUE(parse("AB$ Token | TokenScript$ a | ActivationZone$ Hand | Cost$ 1").unsupported.isEmpty());
    EXPECT_TRUE(parse("AB$ Token | TokenScript$ a | ActivationZone$ Graveyard,Exile").unsupported.isEmpty());
    // TOKEN-GENERIC-GATES: ActivationZone$ is read by the activation command (every zone the server has), so the
    // token reader leaves it alone.
    EXPECT_TRUE(parse("AB$ Token | TokenScript$ a | ActivationZone$ Library").unsupported.isEmpty());
}

TEST(TokenEffectParse, UnsupportedPartsAreNamed)
{
    auto reasons = [](const char *text) { return TokenEffect::parse(ScriptAbility::parse(text)).unsupported; };
    EXPECT_EQ(reasons("SP$ Token | TokenScript$ a | RememberTokens$ True | SubAbility$ X"),
              QStringList{"token-param:Token.RememberTokens"});
    EXPECT_EQ(reasons("SP$ Token | TokenScript$ a | AtEOT$ Library"), QStringList{"token-param:Token.AtEOT"});
    EXPECT_EQ(reasons("SP$ Token | TokenScript$ a | TokenOwner$ BogusOwner"), QStringList{"token-owner:BogusOwner"});
    EXPECT_EQ(reasons("SP$ Token | TokenScript$ a | TokenAmount$ X"), QStringList{"expr:Token.TokenAmount"});
    EXPECT_EQ(reasons("SP$ Token | TokenScript$ a | TokenAmount$ 0"), QStringList{"expr:Token.TokenAmount"});
    EXPECT_EQ(reasons("SP$ Token | TokenAmount$ 2"), QStringList{"token-script:"});
    EXPECT_EQ(reasons("SP$ Token | TokenScript$ a b!"), QStringList{"token-script:a b!"});
    // EXPR-COUNT-2: integer power and toughness parse; one without the other, or a computed one without SVars, doesn't.
    EXPECT_TRUE(reasons("SP$ Token | TokenScript$ a | TokenPower$ 3 | TokenToughness$ 3").isEmpty());
    // T8-078: one side alone is read; the other stays the token script's printed value.
    EXPECT_TRUE(reasons("SP$ Token | TokenScript$ a | TokenPower$ 3").isEmpty());
    EXPECT_EQ(reasons("SP$ Token | TokenScript$ a | TokenPower$ X | TokenToughness$ X"),
              (QStringList{"token-param:Token.TokenPower", "token-param:Token.TokenToughness"}));
}

TEST(TokenEffectParse, ComputedPowerAndToughness)
{
    // Abzan Monument: "Create an X/X white Spirit creature token, where X is the greatest toughness among creatures you
    // control."
    const QMap<QString, QString> svars{{"X", "Count$Valid Creature.YouCtrl$GreatestCardToughness"},
                                       {"Y", "Count$UnknownThing"}};
    auto parse = [&](const char *text) { return TokenEffect::parse(ScriptAbility::parse(text), &svars); };
    const TokenEffect xx = parse("AB$ Token | Cost$ T | TokenPower$ X | TokenToughness$ X | TokenScript$ w_x_x_spirit");
    EXPECT_TRUE(xx.unsupported.isEmpty()) << xx.unsupported.join(',').toStdString();
    EXPECT_EQ(xx.powerExpr, QStringLiteral("X"));
    EXPECT_EQ(xx.toughnessExpr, QStringLiteral("X"));
    EXPECT_EQ(parse("SP$ Token | TokenPower$ Y | TokenToughness$ X | TokenScript$ a").unsupported,
              QStringList{"token-param:Token.TokenPower"});
    // S4b1: a count of the target parses (one amount for every token); support checks an earlier link took a target.
    EXPECT_TRUE(
        parse("SP$ Token | TokenPower$ Targeted$CardPower | TokenToughness$ 1 | TokenScript$ a").unsupported.isEmpty());
}

TEST(TokenEffectParse, TokenOwnerPlayerSpecFormsAndScope)
{
    EXPECT_EQ(TokenEffect::parse(ScriptAbility::parse("SP$ Token | TokenScript$ a")).owner.kind, PlayerSpec::Kind::You);
    EXPECT_EQ(TokenEffect::parse(ScriptAbility::parse("SP$ Token | TokenScript$ a | TokenOwner$ Opponent")).owner.kind,
              PlayerSpec::Kind::Opponents);
    EXPECT_EQ(TokenEffect::parse(ScriptAbility::parse("SP$ Token | TokenScript$ a | TokenOwner$ Player")).owner.kind,
              PlayerSpec::Kind::Each);
    EXPECT_EQ(
        TokenEffect::parse(ScriptAbility::parse("DB$ Token | TokenScript$ a | TokenOwner$ TriggeredCardController"))
            .owner.kind,
        PlayerSpec::Kind::TriggeredCardController);

    CardFace triggeredFace;
    triggeredFace.triggers.append(ScriptAbility::parse(
        "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigTok"));
    triggeredFace.svars.insert("TrigTok", "DB$ Token | TokenScript$ w_1_1_test | TokenOwner$ TriggeredCardController");
    const FaceSupport trigSupport = checkSupport(triggeredFace);
    ASSERT_EQ(trigSupport.abilities.size(), 1);
    EXPECT_TRUE(trigSupport.abilities[0].supported) << trigSupport.abilities[0].reasons.join(", ").toStdString();

    CardFace spellFace;
    spellFace.abilities.append(
        ScriptAbility::parse("SP$ Token | TokenScript$ w_1_1_test | TokenOwner$ TriggeredCardController"));
    const FaceSupport spellSupport = checkSupport(spellFace);
    ASSERT_EQ(spellSupport.abilities.size(), 1);
    EXPECT_FALSE(spellSupport.abilities[0].supported);
    EXPECT_TRUE(spellSupport.abilities[0].reasons.contains("token-owner:TriggeredCardController"));
}

TEST(ScriptSupport, TokenSpellIsSupportedAloneAndAfterDraw)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ Token | TokenScript$ w_1_1_test | TokenAmount$ 2"));
    face.abilities.append(ScriptAbility::parse("SP$ Draw | NumCards$ 1 | SubAbility$ DBToken"));
    face.abilities.append(ScriptAbility::parse("SP$ Draw | NumCards$ 1 | SubAbility$ DBBad"));
    face.svars.insert("DBToken", "DB$ Token | TokenScript$ w_1_1_test");
    face.svars.insert("DBBad", "DB$ Token | TokenScript$ w_1_1_test | TokenAttacking$ Bogus");
    const FaceSupport s = checkSupport(face);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
    EXPECT_TRUE(s.abilities[1].supported) << s.abilities[1].reasons.join(", ").toStdString();
    EXPECT_EQ(s.abilities[2].reasons, QStringList{"token-param:Token.TokenAttacking"});
}

TEST(ScriptSupport, TokenAttackingFormsAreParsed)
{
    const auto parse = [](const char *text) {
        return TokenEffect::parse(ScriptAbility::parse(QString::fromLatin1(text)));
    };
    using Attacking = TokenEffect::Attacking;
    EXPECT_EQ(parse("DB$ Token | TokenScript$ a | TokenAttacking$ True").attacking, Attacking::Source);
    EXPECT_EQ(parse("DB$ Token | TokenScript$ a | TokenAttacking$ TriggeredAttackedTarget").attacking,
              Attacking::TriggeredTarget);
    EXPECT_EQ(parse("DB$ Token | TokenScript$ a | TokenAttacking$ TriggeredDefender").attacking,
              Attacking::TriggeredDefender);
    const TokenEffect player = parse("DB$ Token | TokenScript$ a | TokenAttacking$ RepeatEachPlayer:3&PW");
    EXPECT_EQ(player.attacking, Attacking::Player);
    EXPECT_EQ(player.attackPlayerId, 3);
    EXPECT_TRUE(player.attackPlaneswalkers);
    EXPECT_TRUE(player.unsupported.isEmpty());
    EXPECT_FALSE(parse("DB$ Token | TokenScript$ a | TokenAttacking$ Remembered").unsupported.isEmpty())
        << "a bare Remembered outside a RepeatEach has no player";
}

TEST(TokenAppearance, ColorsPtAnnotationAndRow)
{
    const CardScript soldier = CardScript::parse(kSoldier);
    TokenAppearance look = tokenAppearance(soldier.faces[0]);
    EXPECT_EQ(look.name, "Test Soldier Token");
    EXPECT_EQ(look.color, "w");
    EXPECT_EQ(look.pt, "1/1");
    EXPECT_TRUE(look.annotation.isEmpty());
    EXPECT_EQ(look.row, 0);

    look = tokenAppearance(CardScript::parse(kRainbow).faces[0]);
    EXPECT_EQ(look.color, "m");
    EXPECT_EQ(look.annotation, "Flying, Haste\nQuick and high.");

    look = tokenAppearance(CardScript::parse(kRock).faces[0]);
    EXPECT_TRUE(look.color.isEmpty());
    EXPECT_TRUE(look.pt.isEmpty());
    EXPECT_EQ(look.row, 1);
    EXPECT_EQ(look.annotation, "Just a rock.");

    EXPECT_EQ(tokenAppearance(CardScript::parse(kHamlet).faces[0]).row, 2);
}

TEST(CardScriptLibrary, FindsTokensByFileNameNotName)
{
    CardScriptLibrary library;
    library.addTokenScript("w_1_1_soldier", kSoldier);
    library.addTokenScript("W_1_1_Soldier_Alt", kSoldier); // same Name:, different file
    EXPECT_EQ(library.tokenCount(), 2);
    ASSERT_TRUE(library.findToken("W_1_1_SOLDIER"));
    EXPECT_EQ(library.findToken("w_1_1_soldier")->faces[0].name, "Test Soldier Token");
    EXPECT_TRUE(library.findToken("w_1_1_soldier_alt"));
    EXPECT_FALSE(library.findToken("Test Soldier Token"));
    EXPECT_FALSE(library.findToken("nothing"));
    EXPECT_FALSE(library.find("Test Soldier Token")); // tokens are not cards
}

TEST(CardScriptLibrary, IndexTokensReadsAFolder)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());
    for (const char *name : {"x_1_1_one.txt", "y_2_2_two.txt"}) {
        QFile file(dir.filePath(name));
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(kSoldier);
    }
    CardScriptLibrary library;
    EXPECT_EQ(library.indexTokens(dir.path()), 2);
    EXPECT_TRUE(library.findToken("x_1_1_one"));
    EXPECT_TRUE(library.findToken("Y_2_2_TWO"));
    EXPECT_FALSE(library.findToken("z"));
    EXPECT_EQ(library.indexTokens(dir.filePath("missing")), 0);
}

TEST(ValidSelector, UnknownPropertyIsUnknownNotIgnored)
{
    CardFacts bear = known({"Creature", "Bear"});
    EXPECT_EQ(ValidSelector::parse("Creature.powerGE4").matches(bear), Match::Unknown);
    EXPECT_EQ(ValidSelector::parse("Land.powerGE4").matches(bear), Match::No) << "the base settles it";
    EXPECT_EQ(ValidSelector::parse("Creature.powerGE4+OppCtrl").matches(bear), Match::No) << "a known property fails";
    bear.youControl = false;
    EXPECT_EQ(ValidSelector::parse("Creature.powerGE4+OppCtrl").matches(bear), Match::Unknown);
}

TEST(ValidSelector, AttachmentPropertiesNeedTheSourceAttached)
{
    CardFacts bear = known({"Creature"});
    EXPECT_EQ(ValidSelector::parse("Creature.EquippedBy").matches(bear), Match::No);
    EXPECT_EQ(ValidSelector::parse("Creature.EnchantedBy").matches(bear), Match::No);
    bear.sourceAttachedTo = true;
    EXPECT_EQ(ValidSelector::parse("Creature.EquippedBy").matches(bear), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.EnchantedBy").matches(bear), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.AttachedBy").matches(bear), Match::Yes);
    EXPECT_TRUE(ValidSelector::parse("Creature.EquippedBy").isSupported());
}

TEST(ValidSelector, SelfMatchesOnlyTheSource)
{
    CardFacts card = known({"Creature"});
    EXPECT_EQ(ValidSelector::parse("Card.Self").matches(card), Match::No);
    card.isSource = true;
    EXPECT_EQ(ValidSelector::parse("Card.Self").matches(card), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.Other").matches(card), Match::No);
}

TEST(PtStaticParse, AdditiveAnthem)
{
    const PtStatic s = PtStatic::parse(ScriptAbility::parse(
        "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ -1 | Description$ x"));
    EXPECT_EQ(s.kind, PtStatic::Additive);
    EXPECT_EQ(s.power.constant, 1);
    EXPECT_EQ(s.toughness.constant, -1);
    EXPECT_EQ(PtStatic::parse(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | AddPower$ 2 | "
                                                   "AffectedZone$ Battlefield"))
                  .kind,
              PtStatic::Additive);
}

TEST(PtStaticParse, UnsupportedWhenTheServerCannotEvaluateIt)
{
    for (const char *line :
         {"Mode$ Continuous | Affected$ Creature | SetPower$ 1 | SetToughness$ 1 | Bogus$ Foo",
          "Mode$ Continuous | Affected$ Creature | SetPower$ 1 | AddPower$ 1",
          "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ X",
          "Mode$ Continuous | Affected$ Creature | AddPower$ 1 | Condition$ TestNeverSupported",
          "Mode$ Continuous | AddPower$ 1", "Mode$ Continuous | Affected$ Creature.Unreadable | AddPower$ 1",
          "Mode$ Continuous | Affected$ Creature | AddPower$ 1 | Bogus$ Foo"}) {
        EXPECT_EQ(PtStatic::parse(ScriptAbility::parse(line)).kind, PtStatic::Unsupported) << line;
    }
}

TEST(PtStaticParse, NoneWhenItDoesNotTouchBattlefieldPT)
{
    EXPECT_EQ(
        PtStatic::parse(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | AddKeyword$ Vigilance")).kind,
        PtStatic::None);
    EXPECT_EQ(PtStatic::parse(
                  ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | AddPower$ 1 | AffectedZone$ Graveyard"))
                  .kind,
              PtStatic::None);
    EXPECT_EQ(PtStatic::parse(ScriptAbility::parse("Mode$ CantBlockBy | Affected$ Creature | AddPower$ 1")).kind,
              PtStatic::None);
}

TEST(PtStaticParse, MissingAffectedAssumesEveryCard)
{
    const PtStatic s = PtStatic::parse(ScriptAbility::parse("Mode$ Continuous | SetPower$ 1"));
    ASSERT_EQ(s.kind, PtStatic::Unsupported);
    EXPECT_EQ(s.affected.matches(known({"Land"})), Match::Yes);
}

TEST(PtStaticParse, CharacteristicDefiningStaticIsScopedToItsOwnCard)
{
    const PtStatic s = PtStatic::parse(ScriptAbility::parse(
        "Mode$ Continuous | CharacteristicDefining$ True | Condition$ PlayerTurn | SetPower$ 4 | SetToughness$ 4"));
    ASSERT_EQ(s.kind, PtStatic::Cda);
    CardFacts self = known({"Creature"});
    self.isSource = true;
    EXPECT_EQ(s.affected.matches(self), Match::Yes);
    EXPECT_EQ(s.affected.matches(known({"Creature"})), Match::No);
    EXPECT_EQ(s.affected.matches(known({"Land"})), Match::No);
}

namespace
{

CardFacts ownedBy(const QStringList &types, bool youOwn)
{
    CardFacts card = known(types, youOwn);
    card.ownerKnown = true;
    card.youOwn = youOwn;
    return card;
}

const QMap<QString, QString> kNoSvars;

std::optional<int> count(const QString &text, const BoardView &board, const QMap<QString, QString> &svars = {})
{
    const CountExpr expr = CountExpr::parse(text, svars);
    EXPECT_TRUE(expr.isSupported()) << text.toStdString() << " " << expr.unsupported.join(",").toStdString();
    return expr.evaluate(board);
}

QStringList reasonsFor(const QString &text, const QMap<QString, QString> &svars = {})
{
    return CountExpr::parse(text, svars).unsupported;
}

} // namespace

TEST(CountExpr, AmountsNameAnSvarOrAreInline)
{
    const QMap<QString, QString> svars = {{"X", "Count$Valid Creature.YouCtrl"},
                                          {"P", "Targeted$CardPower"},
                                          {"Q", "Count$xPaid"},
                                          {"L", "Count$ValidLibrary Land.YouOwn"}};
    BoardView board;
    board.battlefield = {known({"Creature"}), known({"Creature"})};
    EXPECT_EQ(CountExpr::parseAmount("X", svars).evaluate(board), 2);
    EXPECT_EQ(CountExpr::parseAmount("Count$Valid Creature.YouCtrl/Plus.1", svars).evaluate(board), 3);
    const CountExpr power = CountExpr::parseAmount("P", svars);
    ASSERT_TRUE(power.isSupported());
    EXPECT_TRUE(power.usesTarget());
    EXPECT_FALSE(CountExpr::parseAmount("X", svars).usesTarget());
    EXPECT_FALSE(power.evaluate(board).has_value()); // no card target
    board.targetPower = 4;
    EXPECT_EQ(power.evaluate(board), 4);
    EXPECT_TRUE(CountExpr::parseAmount("Q", svars).isSupported()); // X paid: known only once the server charged it
    BoardView noX;
    EXPECT_FALSE(CountExpr::parseAmount("Q", svars).evaluate(noX).has_value());
    noX.xPaid = 4;
    EXPECT_EQ(CountExpr::parseAmount("Q", svars).evaluate(noX), 4);
    // K-TAIL: the mana spent to cast it, known only once the server charged the cost.
    const CountExpr converge = CountExpr::parseAmount("Count$Converge", svars);
    const CountExpr total = CountExpr::parseAmount("Count$CastTotalManaSpent", svars);
    ASSERT_TRUE(converge.isSupported());
    ASSERT_TRUE(total.isSupported());
    EXPECT_FALSE(converge.evaluate(noX).has_value());
    noX.manaSpent = QList<int>({1, 0, 2, 0, 0, 3}); // white, black and colourless
    EXPECT_EQ(converge.evaluate(noX), 2);
    EXPECT_EQ(total.evaluate(noX), 6);
    EXPECT_TRUE(CountExpr::parseAmount("L", svars).isSupported());
    EXPECT_FALSE(CountExpr::parseAmount("L", svars).evaluate(noX).has_value()); // unknown until the library is listed
    EXPECT_TRUE(CountExpr::parseAmount("Count$ValidLibrary Card.YouOwn", svars).isSupported()); // only its size
    EXPECT_FALSE(CountExpr::parseAmount("Missing", svars).isSupported());
}

TEST(CountExpr, ComputedAmountsPassTheLinkCheckOnlyWhenTheServerCanWorkThemOut)
{
    const QMap<QString, QString> svars = {
        {"X", "Count$Valid Creature.YouCtrl"}, {"P", "Targeted$CardPower"}, {"Q", "Count$BogusCount"}};
    const auto check = [&](const char *text) { return checkAbilityLink(ScriptAbility::parse(text), false, &svars); };
    EXPECT_TRUE(check("SP$ DealDamage | ValidTgts$ Any | NumDmg$ X").isEmpty());
    EXPECT_TRUE(check("SP$ GainLife | LifeAmount$ X").isEmpty());
    EXPECT_TRUE(check("SP$ Draw | NumCards$ X").isEmpty());
    EXPECT_TRUE(check("SP$ Pump | ValidTgts$ Creature | NumAtt$ X | NumDef$ X").isEmpty());
    // EXPR-COUNT-2: Bulk Up "double target creature's power".
    EXPECT_TRUE(check("SP$ Pump | ValidTgts$ Creature | NumAtt$ Double").isEmpty());
    EXPECT_TRUE(check("SP$ Pump | Defined$ Self | NumAtt$ Double | NumDef$ Double").isEmpty());
    EXPECT_TRUE(check("SP$ PumpAll | ValidCards$ Creature.YouCtrl | NumAtt$ Double").isEmpty());
    EXPECT_TRUE(check("SP$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X").isEmpty());
    EXPECT_TRUE(check("SP$ DealDamage | ValidTgts$ Creature | NumDmg$ P").isEmpty());
    EXPECT_EQ(check("SP$ DealDamage | Defined$ Player.Opponent | NumDmg$ P"),
              QStringList{"expr:DealDamage.NumDmg"}); // nothing targeted to read
    EXPECT_EQ(check("SP$ DealDamage | ValidTgts$ Any | NumDmg$ Q"), QStringList{"count:BogusCount"});
    // Without the face's SVars only integers pass, as before.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ DealDamage | ValidTgts$ Any | NumDmg$ X")),
              QStringList{"expr:DealDamage.NumDmg"});
    EXPECT_EQ(check("SP$ Mill | ValidTgts$ Player | NumCards$ Q"), QStringList{"count:BogusCount"});
}

TEST(CountExpr, CountsBattlefieldCardsAndAppliesSuffixes)
{
    BoardView board;
    board.battlefield = {known({"Creature"}), known({"Creature"}), known({"Creature"}, false), known({"Land"})};
    EXPECT_EQ(count("Count$Valid Creature.YouCtrl", board), 2);
    EXPECT_EQ(count("Count$ValidBattlefield Creature", board), 3);
    EXPECT_EQ(count("Count$Valid Creature.YouCtrl/Plus.1", board), 3);
    EXPECT_EQ(count("Count$Valid Creature.YouCtrl/Minus.5", board), -3);
    EXPECT_EQ(count("Count$Valid Creature.YouCtrl/Twice", board), 4);
    EXPECT_EQ(count("Count$Valid Creature.YouCtrl/Thrice", board), 6);
    EXPECT_EQ(count("Count$Valid Creature.YouCtrl/Times.3", board), 6);
    EXPECT_EQ(count("Count$Valid Creature.YouCtrl/NMinus.5", board), 3);
    EXPECT_EQ(count("Count$Valid Creature.YouCtrl/LimitMax.1", board), 1);
    EXPECT_EQ(count("Count$Valid Creature.YouCtrl/LimitMin.5", board), 5);
    EXPECT_EQ(count("Count$Valid Creature/HalfUp", board), 2);
    EXPECT_EQ(count("Count$Valid Creature/HalfDown", board), 1);
    EXPECT_EQ(count("Number$4/Minus.1", board), 3);
}

TEST(CountExpr, ASuffixCanNameAnotherSvar)
{
    BoardView board;
    board.battlefield = {known({"Land"}), known({"Land"}), known({"Creature"})};
    const QMap<QString, QString> svars = {
        {"X", "Count$Valid Land.YouCtrl"}, {"Y", "SVar$X/Plus.1"}, {"Z", "Count$Valid Creature.YouCtrl"}};
    EXPECT_EQ(count("SVar$Y/Twice", board, svars), 6);
    EXPECT_EQ(count("SVar$X/Plus.Z", board, svars), 3);
}

TEST(CountExpr, UnknownCardsMakeTheCountUnknownUnlessSettledByAKnownProperty)
{
    BoardView board;
    board.battlefield = {known({"Creature"}), CardFacts{}};
    board.battlefield.last().youControl = true;
    EXPECT_FALSE(count("Count$Valid Creature.YouCtrl", board).has_value());
    EXPECT_EQ(count("Count$Valid Card.YouCtrl", board), 2);
    board.battlefield.last().youControl = false; // an opponent's mystery card is not ours to count
    EXPECT_EQ(count("Count$Valid Creature.YouCtrl", board), 1);
    EXPECT_FALSE(count("Count$Valid Creature.OppCtrl", board).has_value());
}

TEST(CountExpr, GraveyardsAreCountedByOwner)
{
    BoardView board;
    board.yourGraveyard = {ownedBy({"Creature"}, true), ownedBy({"Land"}, true)};
    board.oppGraveyards = {ownedBy({"Creature"}, false)};
    board.battlefield = {known({"Creature"})};
    EXPECT_EQ(count("Count$ValidGraveyard Card.YouOwn", board), 2);
    EXPECT_EQ(count("Count$ValidGraveyard Creature.YouOwn", board), 1);
    EXPECT_EQ(count("Count$ValidGraveyard Creature", board), 2);
    EXPECT_EQ(count("Count$ValidBattlefield,Graveyard Creature", board), 3);
    EXPECT_EQ(count("Count$ValidGraveyard Card.YouOwn/Plus.1", board), 3);

    CardFacts unscripted; // a card the server has no script for
    unscripted.ownerKnown = true;
    unscripted.youOwn = true;
    board.yourGraveyard.append(unscripted);
    EXPECT_EQ(count("Count$ValidGraveyard Card.YouOwn", board), 3);
    EXPECT_FALSE(count("Count$ValidGraveyard Creature.YouOwn", board).has_value());
    EXPECT_EQ(count("Count$ValidGraveyard Land.OppOwn", board), 0);
}

TEST(CountExpr, HandsAreKnownBySizeOnly)
{
    BoardView board;
    board.yourHandSize = 3;
    board.oppHandSizes = {2, 4};
    EXPECT_EQ(count("Count$ValidHand Card.YouOwn", board), 3);
    EXPECT_EQ(count("Count$ValidHand Card.YouCtrl", board), 3);
    EXPECT_EQ(count("Count$ValidHand Card.OppOwn", board), 6);
    EXPECT_EQ(count("Count$NumInAllHands", board), 9);
    EXPECT_TRUE(reasonsFor("Count$ValidHand Creature.YouOwn").isEmpty());
    EXPECT_TRUE(reasonsFor("Count$ValidHand Card.OppCtrl").contains("count:ValidHand"));
}

TEST(CountExpr, DomainCountsDistinctBasicLandTypesYouControl)
{
    BoardView board;
    board.battlefield = {known({"Basic", "Land", "Forest"}), known({"Basic", "Land", "Forest"}),
                         known({"Land", "Island", "Swamp"}), known({"Basic", "Land", "Mountain"}, false),
                         known({"Creature"})};
    EXPECT_EQ(count("Count$Domain", board), 3);
    CardFacts mystery;
    mystery.youControl = true;
    board.battlefield.append(mystery);
    EXPECT_FALSE(count("Count$Domain", board).has_value());

    BoardView mutableBoard;
    CardFacts forest = known({"Land", "Forest"});
    forest.typesMutable = true;
    mutableBoard.battlefield.append(forest);
    EXPECT_FALSE(count("Count$Domain", mutableBoard).has_value());
}

TEST(CountExpr, ReportsWhatItCannotCount)
{
    EXPECT_TRUE(reasonsFor("Count$CardCounters.TEST").isEmpty());
    EXPECT_TRUE(reasonsFor("Count$CardCounters.").contains("count:CardCounters"));
    EXPECT_TRUE(reasonsFor("Count$BogusCount").contains("count:BogusCount"));
    EXPECT_TRUE(reasonsFor("Count$ValidExile Card.YouOwn").isEmpty());
    // P2a: a total of the exiled cards' mana value (power, toughness) is a plain sum; the other suffixes are read
    // by the zone handling (an unknown statistic stays refused).
    EXPECT_TRUE(reasonsFor("Count$ValidExile Card.YouOwn$CardManaCost").isEmpty());
    EXPECT_TRUE(reasonsFor("Count$ValidExile Card.YouOwn$GreatestCardManaCost").isEmpty());
    EXPECT_FALSE(reasonsFor("Count$ValidExile Card.YouOwn$GreatestCardLoyalty").isEmpty());
    EXPECT_TRUE(reasonsFor("Count$Valid Creature.Unreadable").contains("valid:Unreadable"));
    EXPECT_TRUE(reasonsFor("Count$Valid Card.YouCtrl$GreatestCardManaCost").isEmpty());
    EXPECT_TRUE(reasonsFor("Count$Valid Card.YouCtrl$GreatestCardLoyalty").contains("valid:$GreatestCardLoyalty"));
    EXPECT_TRUE(reasonsFor("Count$Valid Creature.YouCtrl/Bogus").contains("count-math:Bogus"));
    EXPECT_TRUE(reasonsFor("Count$Valid Creature.YouCtrl/Plus").contains("count-math:Plus"));
    EXPECT_TRUE(
        reasonsFor("Count$ValidGraveyard Permanent.YouOwn").isEmpty()); // REDUCECOST-X: permanent cards in a graveyard
    // ATTACHED-BY-STATIC (#376): attachment selectors are countable now.
    EXPECT_TRUE(reasonsFor("Count$Valid Creature.EquippedBy").isEmpty());
    EXPECT_TRUE(reasonsFor("SVar$Nope").contains("svar-missing:Nope"));
    EXPECT_TRUE(reasonsFor("Count$Valid Land.YouCtrl/Plus.Nope").contains("svar-missing:Nope"));
    EXPECT_TRUE(reasonsFor("SVar$A", {{"A", "SVar$B"}, {"B", "SVar$A"}}).contains("count:svar-depth"));
    EXPECT_TRUE(reasonsFor("SVar$A", {{"A", "Count$BogusCount"}}).contains("count:BogusCount"));
    EXPECT_FALSE(CountExpr::parse("", {}).isSupported());
}

TEST(ValidSelector, OwnershipNeedsAKnownOwner)
{
    const ValidSelector mine = ValidSelector::parse("Card.YouOwn");
    const ValidSelector theirs = ValidSelector::parse("Card.OppOwn");
    EXPECT_EQ(mine.matches(ownedBy({"Land"}, true)), Match::Yes);
    EXPECT_EQ(mine.matches(ownedBy({"Land"}, false)), Match::No);
    EXPECT_EQ(theirs.matches(ownedBy({"Land"}, false)), Match::Yes);
    EXPECT_EQ(theirs.matches(ownedBy({"Land"}, true)), Match::No);
    EXPECT_EQ(mine.matches(known({"Land"})), Match::Unknown); // the battlefield doesn't track owners
}

TEST(ValidSelector, TypeWordsWorkAsPropertiesButColoursDoNot)
{
    const ValidSelector snow = ValidSelector::parse("Land.Snow+YouCtrl");
    ASSERT_TRUE(snow.isSupported());
    EXPECT_EQ(snow.matches(known({"Snow", "Land"})), Match::Yes);
    EXPECT_EQ(snow.matches(known({"Basic", "Land"})), Match::No);
    EXPECT_TRUE(ValidSelector::parse("Creature.Legendary").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.Red").isSupported());
    EXPECT_EQ(ValidSelector::parse("Creature.Token").unsupported, QStringList{"Token"});
}

TEST(PtStaticParse, CharacteristicDefiningStaticsAreCda)
{
    const QMap<QString, QString> svars = {
        {"X", "Count$Valid Creature.YouCtrl"}, {"Y", "SVar$X/Plus.1"}, {"Z", "Count$ValidHand Card.YouOwn"}};
    const PtStatic both = PtStatic::parse(
        ScriptAbility::parse("Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ Y"), svars);
    ASSERT_EQ(both.kind, PtStatic::Cda);
    EXPECT_TRUE(both.setsPower);
    EXPECT_TRUE(both.setsToughness);
    BoardView board;
    board.battlefield = {known({"Creature"}), known({"Creature"})};
    EXPECT_EQ(both.power.evaluate(board), 2);
    EXPECT_EQ(both.toughness.evaluate(board), 3);

    const PtStatic powerOnly = PtStatic::parse(
        ScriptAbility::parse("Mode$ Continuous | CharacteristicDefining$ True | SetPower$ Z | EffectZone$ All | "
                             "Description$ x"),
        svars);
    ASSERT_EQ(powerOnly.kind, PtStatic::Cda);
    EXPECT_TRUE(powerOnly.setsPower);
    EXPECT_FALSE(powerOnly.setsToughness);

    const PtStatic fixed =
        PtStatic::parse(ScriptAbility::parse("Mode$ Continuous | CharacteristicDefining$ True | Affected$ Card.Self | "
                                             "SetPower$ 3 | SetToughness$ 4 | EffectZone$ Battlefield"),
                        svars);
    ASSERT_EQ(fixed.kind, PtStatic::Cda);
    EXPECT_EQ(fixed.power.evaluate({}), 3);
}

TEST(PtStaticParse, CdaThatTheServerCannotEvaluateIsUnsupportedAndScopedToItself)
{
    const QMap<QString, QString> svars = {{"X", "Count$BogusCount"}, {"Y", "Count$Valid Land.YouCtrl"}};
    for (const char *line :
         {"Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X",
          "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ Missing",
          "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ Y | Condition$ Hellbent | CheckSVar$ Missing",
          "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ Y | EffectZone$ Graveyard",
          "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ Y | Affected$ Creature",
          "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ AffectedX"}) {
        const PtStatic s = PtStatic::parse(ScriptAbility::parse(line), svars);
        EXPECT_EQ(s.kind, PtStatic::Unsupported) << line;
        EXPECT_TRUE(s.defining) << line;
        CardFacts self = known({"Creature"});
        self.isSource = true;
        EXPECT_EQ(s.affected.matches(self), Match::Yes) << line;
        EXPECT_EQ(s.affected.matches(known({"Creature"})), Match::No) << line;
    }
    // CDA-LAYERS: a type grant on the line is another layer's (TypeGrant reads it), so the P/T half is still read.
    const PtStatic typed = PtStatic::parse(
        ScriptAbility::parse("Mode$ Continuous | CharacteristicDefining$ True | SetPower$ Y | AddType$ Artifact"),
        svars);
    EXPECT_EQ(typed.kind, PtStatic::Cda);
    EXPECT_TRUE(typed.defining);
}

TEST(PtStaticParse, AdditiveAmountsMayBeCounts)
{
    const QMap<QString, QString> svars = {{"X", "Count$Valid Land.YouCtrl/Twice"}, {"Y", "Count$BogusCount"}};
    const PtStatic grow =
        PtStatic::parse(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ X"), svars);
    ASSERT_EQ(grow.kind, PtStatic::Additive);
    BoardView board;
    board.battlefield = {known({"Land"}), known({"Land"}), known({"Creature"})};
    EXPECT_EQ(grow.power.evaluate(board), 4);
    EXPECT_EQ(grow.toughness.evaluate(board), 0);

    const PtStatic shrink = PtStatic::parse(
        ScriptAbility::parse("Mode$ Continuous | Affected$ Creature.OppCtrl | AddToughness$ -X"), svars);
    ASSERT_EQ(shrink.kind, PtStatic::Additive);
    EXPECT_EQ(shrink.toughness.evaluate(board), -4);

    const PtStatic counters =
        PtStatic::parse(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ Y"), svars);
    EXPECT_EQ(counters.kind, PtStatic::Unsupported);
    EXPECT_TRUE(counters.reasons.contains("count:BogusCount"));
    EXPECT_EQ(PtStatic::parse(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | AddPower$ X"), {}).kind,
              PtStatic::Unsupported);
}

TEST(CardScriptParse, ParsePtSideReadsOnlyAPlainInteger)
{
    int v = 0;
    EXPECT_TRUE(parsePTSide("3", v));
    EXPECT_EQ(v, 3);
    EXPECT_TRUE(parsePTSide("-1", v));
    EXPECT_EQ(v, -1);
    EXPECT_FALSE(parsePTSide("*", v));
    EXPECT_FALSE(parsePTSide("1+*", v));
    EXPECT_FALSE(parsePTSide("", v));
    QString p;
    QString t;
    EXPECT_TRUE(splitPT("*/1+*", p, t));
    EXPECT_EQ(p, "*");
    EXPECT_EQ(t, "1+*");
    EXPECT_FALSE(splitPT("3", p, t));
}

namespace
{
CardFace cdaFace(const QString &pt, const QStringList &statics, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.pt = pt;
    for (const QString &line : statics) {
        face.statics.append(ScriptAbility::parse(line));
    }
    face.svars = svars;
    return face;
}
} // namespace

TEST(ScriptSupport, CharacteristicDefiningPtIsSupportedWhenTheServerCanCountIt)
{
    const QMap<QString, QString> svars = {{"X", "Count$Valid Creature.YouCtrl"}, {"Y", "Count$BogusCount"}};
    const QString cda = "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X";
    EXPECT_FALSE(checkSupport(cdaFace("*/*", {cda}, svars)).vetoed);
    EXPECT_FALSE(
        checkSupport(cdaFace("*/3", {"Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X"}, svars)).vetoed);
    // none of these is a no-Affected static
    EXPECT_FALSE(checkSupport(cdaFace("*/*", {cda}, svars)).vetoReasons.contains("static:Continuous.no-Affected"));

    const auto reasons = [&](const QString &pt, const QString &line) {
        return checkSupport(cdaFace(pt, {line}, svars)).vetoReasons;
    };
    EXPECT_TRUE(reasons("*/*", "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X")
                    .contains("cda:no-base.toughness"));
    EXPECT_TRUE(reasons("*/1+*", "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X")
                    .contains("cda:no-base.toughness"));
    EXPECT_TRUE(reasons("*/*", "Mode$ Continuous | CharacteristicDefining$ True | SetToughness$ X")
                    .contains("cda:no-base.power"));
    // CDA-CONDITION: a gated CDA reads the same Condition$ an additive static does.
    EXPECT_TRUE(reasons("*/*", cda + " | Condition$ PlayerTurn").isEmpty());
    EXPECT_TRUE(reasons("*/*", cda + " | Condition$ TestNeverSupported").contains("cda:param.Condition"));
    EXPECT_TRUE(reasons("*/*", cda + " | EffectZone$ Graveyard").contains("zone:Continuous.EffectZone.Graveyard"));
    EXPECT_TRUE(reasons("*/*", "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ Y | SetToughness$ Y")
                    .contains("count:BogusCount"));
    EXPECT_TRUE(reasons("*/*", "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ Nope | SetToughness$ 1")
                    .contains("svar-missing:Nope"));
    // not characteristic-defining: setting P/T is layer 7b (SET-PT-STATION); beside a color change it is also supported
    EXPECT_TRUE(reasons("2/2", "Mode$ Continuous | Affected$ Creature | SetPower$ 1 | SetToughness$ 1").isEmpty());
    EXPECT_TRUE(reasons("2/2", "Mode$ Continuous | Affected$ Creature | SetPower$ 1 | SetColor$ Blue").isEmpty());
    EXPECT_TRUE(reasons("2/2", "Mode$ Continuous | Affected$ Creature | SetPower$ 1 | Bogus$ Foo")
                    .contains("static-param:Continuous.SetPower"));
}

TEST(ScriptSupport, AdditiveStaticsWithCountsAreSupported)
{
    const QMap<QString, QString> svars = {{"X", "Count$Valid Land.YouCtrl"}, {"Y", "Count$BogusCount"}};
    EXPECT_FALSE(
        checkSupport(cdaFace("", {"Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ X"}, svars)).vetoed);
    const auto bad = checkSupport(cdaFace("", {"Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ Y"}, svars));
    EXPECT_TRUE(bad.vetoReasons.contains("count:BogusCount"));
    EXPECT_TRUE(checkSupport(cdaFace("", {"Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ Q"}, svars))
                    .vetoReasons.contains("svar-missing:Q"));
}

TEST(ScriptSupport, ContinuousStaticReasons)
{
    CardFace face;
    face.statics.append(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature.Unreadable | AddPower$ 1"));
    face.statics.append(
        ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | AddPower$ 1 | AffectedZone$ Hand"));
    face.statics.append(ScriptAbility::parse("Mode$ Continuous | AddPower$ 1"));
    face.statics.append(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | SetPower$ 1 | Bogus$ Foo"));
    const FaceSupport s = checkSupport(face);
    EXPECT_TRUE(s.vetoReasons.contains("valid:Unreadable"));
    EXPECT_TRUE(s.vetoReasons.contains("zone:Continuous.AffectedZone.Hand"));
    EXPECT_TRUE(s.vetoReasons.contains("static:Continuous.no-Affected"));
    EXPECT_TRUE(s.vetoReasons.contains("static-param:Continuous.SetPower"));

    CardFace fine;
    fine.statics.append(ScriptAbility::parse(
        "Mode$ Continuous | Affected$ Creature.EquippedBy | AddPower$ 2 | AffectedZone$ Battlefield"));
    EXPECT_FALSE(checkSupport(fine).vetoed);
}

TEST(CardScriptParse, ParsePtReadsOnlyTwoIntegers)
{
    int p = 0;
    int t = 0;
    EXPECT_TRUE(parsePT("2/2", p, t));
    EXPECT_EQ(p, 2);
    EXPECT_EQ(t, 2);
    EXPECT_TRUE(parsePT("-1/3", p, t));
    EXPECT_EQ(p, -1);
    EXPECT_EQ(t, 3);
    EXPECT_FALSE(parsePT("*/2", p, t));
    EXPECT_FALSE(parsePT("", p, t));
    EXPECT_FALSE(parsePT("3", p, t));
}

TEST(ValidSelector, NegatedWordsMustBeTypesNotColoursOrTokens)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.nonLand").isSupported());
    EXPECT_EQ(ValidSelector::parse("Creature.nonPurple").unsupported, QStringList{"nonPurple"});
    EXPECT_TRUE(ValidSelector::parse("Permanent.nonBlack").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Permanent.nonColorless").isSupported()); // J5d
    EXPECT_EQ(ValidSelector::parse("Permanent.nonPurple").unsupported, QStringList{"nonPurple"});
    EXPECT_TRUE(ValidSelector::parse("Card.nonToken").isSupported());
}

TEST(ValidSelector, ChangelingMatchesCreatureSubtypesOnly)
{
    CardFacts morpher = known({"Creature", "Shapeshifter"});
    morpher.changeling = true;
    EXPECT_EQ(ValidSelector::parse("Elf").matches(morpher), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Goblin.YouCtrl").matches(morpher), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.nonLand").matches(morpher), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Land.nonCreature").matches(morpher), Match::No);
    EXPECT_EQ(ValidSelector::parse("Land").matches(morpher), Match::No);
    EXPECT_EQ(ValidSelector::parse("Creature.Snow").matches(morpher), Match::No);
    EXPECT_EQ(ValidSelector::parse("Equipment").matches(morpher), Match::No);
    EXPECT_EQ(ValidSelector::parse("Token").matches(morpher), Match::Unknown);
    // an ordinary creature is still only what its type line says
    EXPECT_EQ(ValidSelector::parse("Elf").matches(known({"Creature", "Bear"})), Match::No);
}

TEST(ValidSelector, TypeTestsAreUnknownWhenStaticsMayChangeTypes)
{
    CardFacts bear = known({"Creature", "Bear"});
    bear.typesMutable = true;
    EXPECT_EQ(ValidSelector::parse("Creature").matches(bear), Match::Unknown);
    EXPECT_EQ(ValidSelector::parse("Card.nonLand").matches(bear), Match::Unknown);
    EXPECT_EQ(ValidSelector::parse("Card.YouCtrl").matches(bear), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Permanent").matches(bear), Match::Yes);
}

TEST(ScriptSupport, TypeChangingStaticsAreRecognised)
{
    EXPECT_TRUE(changesTypes(ScriptAbility::parse("Mode$ Continuous | Affected$ Land | AddType$ Creature")));
    EXPECT_TRUE(changesTypes(ScriptAbility::parse("Mode$ Continuous | Affected$ Land | RemoveCardTypes$ True")));
    EXPECT_TRUE(
        changesTypes(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | AddAllCreatureTypes$ True")));
    EXPECT_TRUE(changesTypes(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | SetType$ Artifact")));
    EXPECT_FALSE(changesTypes(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | AddPower$ 1")));
}

TEST(ScriptSupport, CdaThatAlsoAddsOrIsDuplicatedIsUnsupported)
{
    const QMap<QString, QString> svars = {{"X", "Count$Valid Creature.YouCtrl"}};
    const QString cda = "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X";
    EXPECT_TRUE(checkSupport(cdaFace("*/*", {cda + " | AddPower$ 1"}, svars)).vetoed);
    EXPECT_TRUE(checkSupport(cdaFace("*/*", {cda + " | AddToughness$ 1"}, svars)).vetoed);
    EXPECT_TRUE(
        checkSupport(cdaFace("*/*", {cda, "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X"}, svars))
            .vetoed);
    EXPECT_TRUE(checkSupport(cdaFace("*/3",
                                     {"Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X",
                                      "Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X"},
                                     svars))
                    .vetoed);
    EXPECT_FALSE(checkSupport(cdaFace("*/*", {cda}, svars)).vetoed);
    EXPECT_FALSE(
        checkSupport(cdaFace("*/3", {"Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X"}, svars)).vetoed);
}

TEST(CountExpr, ChainedMathSuffixesAreUnsupported)
{
    EXPECT_TRUE(reasonsFor("Count$Valid Creature.YouCtrl/Plus.1/Twice").contains("count-math:chained"));
    EXPECT_TRUE(CountExpr::parse("Count$Valid Creature.YouCtrl/Twice", {}).isSupported());
}

TEST(PtStaticParse, AffectedDefinedSelfIsASelfPump)
{
    const QMap<QString, QString> svars = {{"X", "Count$Valid Creature.Other+YouCtrl"}};
    const PtStatic self = PtStatic::parse(
        ScriptAbility::parse("Mode$ Continuous | AffectedDefined$ Self | AddPower$ X | AddToughness$ X"), svars);
    ASSERT_EQ(self.kind, PtStatic::Additive);
    CardFacts source = known({"Creature"});
    source.isSource = true;
    EXPECT_EQ(self.affected.matches(source), Match::Yes);
    EXPECT_EQ(self.affected.matches(known({"Creature"})), Match::No);
    EXPECT_FALSE(
        checkSupport(cdaFace("1/1", {"Mode$ Continuous | AffectedDefined$ Self | AddPower$ X"}, svars)).vetoed);

    // Self narrowed by Affected$ reads as that filter on the source itself (CONT-S1).
    EXPECT_EQ(
        PtStatic::parse(
            ScriptAbility::parse("Mode$ Continuous | AffectedDefined$ Self | Affected$ Creature | AddPower$ 1"), svars)
            .kind,
        PtStatic::Additive);
    for (const char *line : {"Mode$ Continuous | AffectedDefined$ Remembered | AddPower$ 1"}) {
        EXPECT_EQ(PtStatic::parse(ScriptAbility::parse(line), svars).kind, PtStatic::Unsupported) << line;
        EXPECT_TRUE(checkSupport(cdaFace("1/1", {line}, svars)).vetoed) << line;
    }
}

TEST(PtStaticParse, EnchantedAndEquippedAreSupported)
{
    for (const char *line : {"Mode$ Continuous | AffectedDefined$ Enchanted | AddPower$ 1",
                             "Mode$ Continuous | AffectedDefined$ Equipped | AddPower$ 1 | AddKeyword$ Flying"}) {
        EXPECT_EQ(PtStatic::parse(ScriptAbility::parse(line)).kind, PtStatic::Additive) << line;
        EXPECT_FALSE(checkSupport(cdaFace("1/1", {line}, {})).vetoed) << line;
    }
}

TEST(ScriptSupport, CounterEffectsAcceptIntegerCountsAndRefuseThePlayerAndExpressionForms)
{
    auto reasons = [](const char *text) { return checkAbilityLink(ScriptAbility::parse(text), false); };
    EXPECT_TRUE(reasons("SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 2").isEmpty());
    EXPECT_TRUE(reasons("AB$ PutCounter | Defined$ Self | CounterType$ LORE").isEmpty());
    EXPECT_TRUE(reasons("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1").isEmpty());
    EXPECT_TRUE(reasons("SP$ PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1").isEmpty());
    // DEFINED-GAPS (#378): player counter kinds go on the players Defined$ names; card kinds still need a card.
    EXPECT_TRUE(reasons("SP$ PutCounter | Defined$ You | CounterType$ POISON").isEmpty());
    EXPECT_TRUE(reasons("SP$ PutCounter | Defined$ You | CounterType$ P1P1").contains("defined:PutCounter.You"));
    EXPECT_TRUE(reasons("SP$ PutCounter | ValidTgts$ Any | CounterType$ P1P1").contains("valid:Player"));
    EXPECT_TRUE(reasons("SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ X")
                    .contains("expr:PutCounter.CounterNum"));
    EXPECT_TRUE(reasons("SP$ PutCounter | ValidTgts$ Creature | CounterNum$ 1").contains("counter:PutCounter.type"));
    EXPECT_TRUE(reasons("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ Any").isEmpty());
    EXPECT_TRUE(
        reasons("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ All").contains("counter:RemoveCounter.type"));
    EXPECT_TRUE(reasons("SP$ PutCounter | CounterType$ P1P1").isEmpty())
        << "no Defined$ and no arrow: Forge defaults to Self";
    // ACTOR-PARAMS: the placer is the server's counter actor only when it is the controller.
    EXPECT_TRUE(reasons("SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | Placer$ You").isEmpty());
    EXPECT_TRUE(reasons("SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | Placer$ Controller").isEmpty());
    EXPECT_TRUE(reasons("SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | Placer$ TriggeredPlayer")
                    .contains("param:PutCounter.Placer"));
}

TEST(EtbCounter, ReadsSVarCountsAndCheckSVarConditions)
{
    const QMap<QString, QString> svars{
        {"X", "Count$Valid Creature.YouCtrl"}, {"WasKicked", "Count$Kicked.1.0"}, {"Y", "Count$xPaid"}};
    const rules::EtbCounter amount = rules::EtbCounter::parse("etbCounter:P1P1:X", svars);
    EXPECT_TRUE(amount.isValid());
    EXPECT_EQ(amount.countExpr, QString("X"));
    const rules::EtbCounter kicked =
        rules::EtbCounter::parse("etbCounter:P1P1:2:CheckSVar$ WasKicked:If kicked, two counters.", svars);
    EXPECT_TRUE(kicked.isValid());
    EXPECT_EQ(kicked.count, 2);
    EXPECT_EQ(kicked.checkSvar, QString("WasKicked"));
    EXPECT_TRUE(kicked.compareHolds(1));
    EXPECT_FALSE(kicked.compareHolds(0));
    const rules::EtbCounter compared =
        rules::EtbCounter::parse("etbCounter:P1P1:1:CheckSVar$ X | SVarCompare$ LT2:fewer than two.", svars);
    EXPECT_TRUE(compared.isValid());
    EXPECT_TRUE(compared.compareHolds(1));
    EXPECT_FALSE(compared.compareHolds(2));
    // An unknown SVar, another condition kind or an unreadable count keeps the keyword manual.
    EXPECT_TRUE(rules::EtbCounter::parse("etbCounter:P1P1:Q", svars).unsupported.contains("keyword:etbCounter.count"));
    EXPECT_TRUE(rules::EtbCounter::parse("etbCounter:P1P1:1:CheckSVar$ Missing:x", svars)
                    .unsupported.contains("keyword:etbCounter.condition"));
    EXPECT_EQ(rules::EtbCounter::parse("etbCounter:P1P1:1:Adamant$ Red:x", svars).adamant, QString("R"));
    EXPECT_EQ(rules::EtbCounter::parse("etbCounter:P1P1:1:Adamant$ Any:x", svars).adamant, QString("*"));
    EXPECT_TRUE(rules::EtbCounter::parse("etbCounter:P1P1:1:Adamant$ Purple:x", svars)
                    .unsupported.contains("keyword:etbCounter.condition"));
    EXPECT_TRUE(rules::EtbCounter::parse("etbCounter:P1P1:1:ValidCard$ Card.Self+foo:x", svars)
                    .unsupported.contains("keyword:etbCounter.condition"));
}

TEST(EtbCounter, ReadsRevoltIsPresentAndCastHistoryConditions)
{
    const rules::EtbCounter revolt = rules::EtbCounter::parse("etbCounter:P1P1:1:Revolt$ True:x");
    EXPECT_TRUE(revolt.isValid());
    EXPECT_EQ(revolt.checkSvar, QString("Count$Revolt.1.0"));
    const rules::EtbCounter present =
        rules::EtbCounter::parse("etbCounter:P1P1:1:IsPresent$ Permanent.YouCtrl+cmcGE4 | PresentCompare$ GE2:x");
    EXPECT_TRUE(present.isValid());
    EXPECT_EQ(present.checkSvar, QString("Count$Valid Permanent.YouCtrl+cmcGE4"));
    EXPECT_FALSE(present.compareHolds(1));
    EXPECT_TRUE(present.compareHolds(2));
    const rules::EtbCounter cast =
        rules::EtbCounter::parse("etbCounter:P1P1:2:ValidCard$ Card.Self+escaped+!wasCastFromYourHandByYou:x");
    EXPECT_TRUE(cast.isValid());
    EXPECT_EQ(cast.selfProps, QStringList({"escaped", "!wasCastFromYourHandByYou"}));
    const QMap<QString, QString> svars{{"H", "Count$wasCastFromYourHandByYou.1.0"}};
    EXPECT_TRUE(rules::EtbCounter::parse("etbCounter:P1P1:2:CheckSVar$ H:x", svars).isValid());
}

TEST(EtbCounter, ParsesOnlyTheUnconditionalFixedCountForm)
{
    const EtbCounter plain = EtbCounter::parse("etbCounter:P1P1:2");
    EXPECT_TRUE(plain.isValid());
    EXPECT_EQ(plain.type, QStringLiteral("P1P1"));
    EXPECT_EQ(plain.count, 2);
    EXPECT_TRUE(EtbCounter::parse("etbCounter:OIL:3:no Condition:It enters with oil.").isValid());
    EXPECT_TRUE(EtbCounter::parse("etbCounter:P1P1:2:CheckSVar$ WasKicked:Kicked.")
                    .unsupported.contains("keyword:etbCounter.condition"));
    EXPECT_TRUE(EtbCounter::parse("etbCounter:P1P1:X:no Condition:X").unsupported.contains("keyword:etbCounter.count"));
    EXPECT_TRUE(EtbCounter::parse("etbCounter:EACH P1P1,Flying:1:no Condition:x")
                    .unsupported.contains("keyword:etbCounter.type"));
    const EtbCounter other = EtbCounter::parse("Flying");
    EXPECT_FALSE(other.isValid());
    EXPECT_TRUE(other.unsupported.isEmpty());
}

TEST(ReplacementClassTest, SelfEnterStateLinesAreSupportedAndOthersAreNot)
{
    auto face = [](const QString &r, const QString &svar) {
        CardFace f;
        f.replacements.append(ScriptAbility::parse(r));
        if (!svar.isEmpty()) {
            f.svars.insert("ETBTapped", svar);
        }
        return f;
    };
    const QString moved =
        "Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
        "ReplaceWith$ ETBTapped | Description$ CARDNAME enters tapped.";
    CardFace tapped = face(moved, "DB$ Tap | Defined$ Self | ETB$ True");
    EXPECT_EQ(ReplacementSpec::parse(tapped, tapped.replacements[0]).kind, ReplacementSpec::SelfEntersTapped);
    EXPECT_FALSE(checkSupport(tapped).vetoed);
    CardFace sub = face(moved, "DB$ Tap | Defined$ Self | ETB$ True | SubAbility$ X");
    EXPECT_EQ(ReplacementSpec::parse(sub, sub.replacements[0]).kind, ReplacementSpec::Unsupported);
    CardFace cond = face(moved, "DB$ Tap | Defined$ Self | ETB$ True | ConditionPresent$ Land.YouCtrl");
    EXPECT_EQ(ReplacementSpec::parse(cond, cond.replacements[0]).kind, ReplacementSpec::SelfEntersTapped);
    EXPECT_FALSE(checkSupport(cond).vetoed);
    CardFace badCond = face(moved, "DB$ Tap | Defined$ Self | ETB$ True | ConditionPresent$ Creature.Unreadable");
    EXPECT_EQ(ReplacementSpec::parse(badCond, badCond.replacements[0]).kind, ReplacementSpec::Unsupported);
    EXPECT_TRUE(checkSupport(badCond).vetoed);
    CardFace unless = face(moved, "DB$ Tap | Defined$ Self | ETB$ True | UnlessCost$ PayLife<2> | UnlessPayer$ You");
    EXPECT_EQ(ReplacementSpec::parse(unless, unless.replacements[0]).kind, ReplacementSpec::SelfEntersTapped);
    EXPECT_FALSE(checkSupport(unless).vetoed);
    CardFace reveal =
        face(moved, "DB$ Tap | Defined$ Self | ETB$ True | UnlessCost$ Reveal<1/Island> | UnlessPayer$ You");
    EXPECT_EQ(ReplacementSpec::parse(reveal, reveal.replacements[0]).kind, ReplacementSpec::SelfEntersTapped);
    EXPECT_FALSE(checkSupport(reveal).vetoed);
    CardFace behold =
        face(moved, "DB$ Tap | Defined$ Self | ETB$ True | UnlessCost$ Behold<1/Jace> | UnlessPayer$ You");
    EXPECT_EQ(ReplacementSpec::parse(behold, behold.replacements[0]).kind, ReplacementSpec::SelfEntersTapped);
    EXPECT_EQ(ReplacementSpec::parse(behold, behold.replacements[0]).enterTapped().mode,
              ReplacementSpec::EnterTapped::UnlessRevealOrControl);
    EXPECT_FALSE(checkSupport(behold).vetoed);
    EXPECT_TRUE(ReplacementSpec::parse(tapped, tapped.replacements[0]).isApplied());
    // S2a2: a global enter-tapped line is applied from the battlefield (or an Effect) with or without ActiveZones$.
    CardFace global =
        face("Event$ Moved | ValidCard$ Creature.OppCtrl | Destination$ Battlefield | ReplaceWith$ ETBTapped",
             "DB$ Tap | Defined$ ReplacedCard | ETB$ True");
    EXPECT_EQ(ReplacementSpec::parse(global, global.replacements[0]).kind, ReplacementSpec::EntersTappedLine);
    EXPECT_FALSE(checkSupport(global).vetoed);
    CardFace untap =
        face("Event$ Untap | ValidCard$ Card.Self | ValidStepTurnToController$ You | Layer$ CantHappen", {});
    EXPECT_EQ(ReplacementSpec::parse(untap, untap.replacements[0]).kind, ReplacementSpec::SelfDoesntUntap);
    CardFace others = face("Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Creature.EnchantedBy | "
                           "ValidStepTurnToController$ You | Layer$ CantHappen",
                           {});
    EXPECT_FALSE(checkSupport(others).vetoed); // REPL-UNTAP-PREVENT: an aura's untap line is applied
    EXPECT_EQ(ReplacementSpec::parse(others, others.replacements[0]).kind, ReplacementSpec::UntapPrevention);
}

TEST(PanharmoniconStaticTest, ReadsTheSupportedForms)
{
    const PanharmoniconStatic st = PanharmoniconStatic::parse(ScriptAbility::parse(
        "Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
        "ValidCause$ Artifact,Creature | Destination$ Battlefield | Description$ x"));
    EXPECT_TRUE(st.isSupported());
    EXPECT_EQ(st.cause, PanharmoniconStatic::Cause::Moved);
    EXPECT_EQ(st.destinationZones, QStringList{"table"});
    // Every trigger mode the offer path knows can be doubled, with the cause its ValidCause$ is judged against.
    for (const char *line :
         {"Mode$ Panharmonicon | ValidMode$ Attacks,AttackersDeclared | ValidCard$ Permanent.YouCtrl | ValidCause$ "
          "Creature",
          "Mode$ Panharmonicon | ValidMode$ ChangesZone | ValidCard$ Permanent.YouCtrl | ValidCause$ Creature | "
          "Origin$ Battlefield | Destination$ Graveyard",
          "Mode$ Panharmonicon | ValidMode$ ChangesZone | ValidCard$ Permanent.YouCtrl | Origin$ Battlefield",
          "Mode$ Panharmonicon | ValidMode$ Drawn | ValidCard$ Permanent.YouCtrl",
          "Mode$ Panharmonicon | ValidMode$ LifeGained | ValidPlayer$ You | ValidCard$ Permanent.YouCtrl",
          "Mode$ Panharmonicon | ValidMode$ SpellCast,SpellCastOrCopy | ValidCause$ Instant,Sorcery | ValidActivator$ "
          "You | ValidCard$ Permanent.YouCtrl",
          "Mode$ Panharmonicon | ValidMode$ Discarded,Sacrificed,CounterAdded | ValidCard$ Permanent.YouCtrl",
          "Mode$ Panharmonicon | ValidMode$ TurnFaceUp | ValidCard$ Permanent.YouCtrl",
          // A StaticCondition gate the server can measure.
          "Mode$ Panharmonicon | ValidCard$ Permanent.YouCtrl | IsPresent$ Artifact.YouCtrl | PresentCompare$ GE3",
          // Secondary$ True only marks a repeated rules-text line.
          "Mode$ Panharmonicon | ValidMode$ Attacks | ValidCard$ Permanent.YouCtrl | ValidCause$ Creature | Secondary$ "
          "True",
          "Mode$ Panharmonicon | ValidCard$ Creature.YouCtrl+powerLE2",
          // Condition$ EnduringStory is a named gate the server accepts (Unknown, so it applies).
          "Mode$ Panharmonicon | ValidCard$ Dwarf.YouCtrl | Condition$ EnduringStory",
          "Mode$ Panharmonicon | ValidMode$ ChangesZone | ValidCard$ Permanent.YouCtrl | ValidCause$ Land | "
          "Destination$ Battlefield | Condition$ EnduringStory",
          // ValidZone$ Command: a watcher in the command zone (a dungeon) is covered.
          "Mode$ Panharmonicon | ValidCard$ Permanent.YouCtrl | ValidZone$ Command",
          // RoomEntered: the room ability of a dungeon in the command zone.
          "Mode$ Panharmonicon | ValidMode$ RoomEntered | ValidCard$ Dungeon.YouOwn | ValidZone$ Command"}) {
        EXPECT_TRUE(PanharmoniconStatic::parse(ScriptAbility::parse(line)).isSupported()) << line;
    }
    // Modes with no event, mixed mode families, stray params and unreadable conditions stay manual.
    for (const char *line :
         {"Mode$ Panharmonicon | ValidMode$ RoomEntered | ValidCard$ Dungeon.YouOwn", // no ValidZone$ Command
          "Mode$ Panharmonicon | ValidMode$ RoomEntered | ValidCard$ Dungeon.YouOwn | ValidZone$ "
          "Command | IsPresent$ Artifact.YouCtrl | PresentCompare$ GE3",
          "Mode$ Panharmonicon | ValidMode$ Drawn,LifeGained | ValidCard$ Permanent.YouCtrl",
          "Mode$ Panharmonicon | ValidCard$ Permanent.YouCtrl | ValidCause$ Land",
          "Mode$ Panharmonicon | ValidMode$ Drawn | ValidCard$ Permanent.YouCtrl | ValidPlayer$ You",
          "Mode$ Panharmonicon | ValidCard$ Permanent.YouCtrl | ValidZone$ Hand"}) {
        EXPECT_FALSE(PanharmoniconStatic::parse(ScriptAbility::parse(line)).isSupported()) << line;
    }
    const CardScript panha = CardScript::parse(
        "Name:Test Panha\nManaCost:4\nTypes:Artifact\n"
        "S:Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
        "ValidCause$ Artifact,Creature | Destination$ Battlefield | Description$ x\n");
    EXPECT_FALSE(checkSupport(panha.faces[0]).vetoed);
}

TEST(HandSizeStaticTest, ParsesSupportedAndRejectsUnsupported)
{
    const HandSizeStatic unlimited = HandSizeStatic::parse(
        ScriptAbility::parse("Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited | Description$ x"));
    EXPECT_TRUE(unlimited.isSupported());
    EXPECT_EQ(unlimited.kind, HandSizeStatic::SetUnlimited);
    EXPECT_EQ(unlimited.target, HandSizeStatic::You);

    const HandSizeStatic global = HandSizeStatic::parse(ScriptAbility::parse(
        "Mode$ Continuous | EffectZone$ Battlefield | Affected$ Player | SetMaxHandSize$ Unlimited"));
    EXPECT_TRUE(global.isSupported());
    EXPECT_EQ(global.target, HandSizeStatic::Player);

    const HandSizeStatic fixed =
        HandSizeStatic::parse(ScriptAbility::parse("Mode$ Continuous | Affected$ You | SetMaxHandSize$ 10"));
    EXPECT_TRUE(fixed.isSupported());
    EXPECT_EQ(fixed.kind, HandSizeStatic::SetFixed);
    EXPECT_EQ(fixed.value, 10);

    const HandSizeStatic raise =
        HandSizeStatic::parse(ScriptAbility::parse("Mode$ Continuous | Affected$ Opponent | RaiseMaxHandSize$ -3"));
    EXPECT_TRUE(raise.isSupported());
    EXPECT_EQ(raise.kind, HandSizeStatic::Raise);
    EXPECT_EQ(raise.target, HandSizeStatic::Opponent);
    EXPECT_EQ(raise.value, -3);

    // Unsupported forms remain rejected.
    EXPECT_FALSE(
        HandSizeStatic::parse(
            ScriptAbility::parse("Mode$ Continuous | Condition$ Bogus | Affected$ Opponent | SetMaxHandSize$ 4"))
            .isSupported());
    EXPECT_FALSE(HandSizeStatic::parse(ScriptAbility::parse("Mode$ Continuous | Affected$ You | SetMaxHandSize$ X"))
                     .isSupported());
    // T8-157: the player the permanent chose as it entered is read (Cursed Rack).
    EXPECT_TRUE(
        HandSizeStatic::parse(ScriptAbility::parse("Mode$ Continuous | Affected$ Player.Chosen | SetMaxHandSize$ 4"))
            .isSupported());
    EXPECT_FALSE(
        HandSizeStatic::parse(ScriptAbility::parse("Mode$ Continuous | Affected$ Player.Other | SetMaxHandSize$ 4"))
            .isSupported());

    // Synthetic cards with SetMaxHandSize$ Unlimited or CantAttackUnless Target$ You are not vetoed.
    const CardScript tower =
        CardScript::parse("Name:Test Tower\nManaCost:no cost\nTypes:Land\n"
                          "S:Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited | Description$ x\n"
                          "A:AB$ Mana | Cost$ T | Produced$ C\n");
    ASSERT_EQ(tower.faces.size(), 1);
    EXPECT_FALSE(checkSupport(tower.faces[0]).vetoed);

    const CardScript prison =
        CardScript::parse("Name:Test Prison\nManaCost:2 W\nTypes:Enchantment\n"
                          "S:Mode$ CantAttackUnless | ValidCard$ Creature | Target$ You | Cost$ 2 | Description$ x\n");
    ASSERT_EQ(prison.faces.size(), 1);
    EXPECT_FALSE(checkSupport(prison.faces[0]).vetoed);
}

TEST(ScriptSupport, CombinedCombatRestrictionKeepsItsOtherModesManual)
{
    // COMBAT-RESTRICT-2 + CAST-RESTRICT: Arrest's CantBeActivated (Activated.!ManaAbility) is now supported,
    // so Test Arrest is no longer vetoed, while an unsupported combined mode still stays manual.
    const CardScript arrest =
        CardScript::parse("Name:Test Arrest\nManaCost:2 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                          "A:SP$ Attach | Cost$ 2 W | ValidTgts$ Creature | AILogic$ Curse\n"
                          "S:Mode$ CantAttack,CantBlock,CantBeActivated | ValidCard$ Card.EnchantedBy | ValidSA$ "
                          "Activated.!ManaAbility | "
                          "Description$ x\n");
    ASSERT_EQ(arrest.faces.size(), 1);
    const FaceSupport arrestSupport = checkSupport(arrest.faces[0]);
    EXPECT_FALSE(arrestSupport.vetoed) << arrestSupport.vetoReasons.join(", ").toStdString();

    const CardScript unsupported = CardScript::parse(
        "Name:Test Pin\nManaCost:2 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
        "A:SP$ Attach | Cost$ 2 W | ValidTgts$ Creature | AILogic$ Curse\n"
        "S:Mode$ CantAttack,CantBlock,CantBeActivated | ValidCard$ Card.EnchantedBy | ValidSA$ Activated.Equip | "
        "Description$ x\n");
    ASSERT_EQ(unsupported.faces.size(), 1);
    const FaceSupport s = checkSupport(unsupported.faces[0]);
    EXPECT_TRUE(s.vetoed);
    EXPECT_TRUE(s.vetoReasons.contains(QStringLiteral("static:mode.CantBeActivated")))
        << s.vetoReasons.join(", ").toStdString();
}

TEST(ImmediateTriggerAndPlaySupport, ReflexiveSpellCastChainIsSupported)
{
    const CardScript script = CardScript::parse(
        "Name:Test Mill Sage\n"
        "ManaCost:2 W U B\n"
        "Types:Creature Wizard\n"
        "PT:4/5\n"
        "T:Mode$ SpellCast | ValidCard$ Card.YouCtrl | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
        "Execute$ TrigMill\n"
        "SVar:TrigMill:DB$ Mill | Defined$ Opponent | NumCards$ 2 | RememberMilled$ True | SubAbility$ DBImm\n"
        "SVar:DBImm:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
        "RememberObjects$ TriggeredCardLKICopy | Execute$ TrigExile | SubAbility$ DBCleanup\n"
        "SVar:TrigExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | "
        "ValidTgts$ Enchantment.OppOwn+cmcLEX,Instant.OppOwn+cmcLEX,Sorcery.OppOwn+cmcLEX | RememberChanged$ True | "
        "SubAbility$ DBPlay\n"
        "SVar:DBPlay:DB$ Play | Valid$ Card.IsRemembered | ValidZone$ Exile | Controller$ You | CopyCard$ True | "
        "WithoutManaCost$ True | ValidSA$ Spell | Optional$ True | Amount$ All | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
        "SVar:X:TriggerRemembered$CardManaCost\n");
    ASSERT_EQ(script.faces.size(), 1);
    const FaceSupport support = checkSupport(script.faces[0]);
    EXPECT_FALSE(support.vetoed);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << support.abilities[0].reasons.join(", ").toStdString();
}

TEST(ImmediateTriggerAndPlaySupport, RejectsMissingRememberedOrInvalidContext)
{
    // ConditionDefined$ Remembered without a prior RememberMilled$/RememberChanged$ is rejected.
    const CardScript noRem = CardScript::parse(
        "Name:Test No Rem\nManaCost:U\nTypes:Sorcery\n"
        "A:SP$ Mill | Defined$ Opponent | NumCards$ 2 | SubAbility$ DBImm\n"
        "SVar:DBImm:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | Execute$ DBGain\n"
        "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\n");
    ASSERT_EQ(noRem.faces.size(), 1);
    EXPECT_FALSE(checkSupport(noRem.faces[0]).abilities[0].supported);

    // RememberObjects$ TriggeredCardLKICopy where the trigger offers no event card is rejected (a draw trigger).
    const CardScript notSpellCast =
        CardScript::parse("Name:Test Not SpellCast\nManaCost:U\nTypes:Creature\nPT:1/1\n"
                          "T:Mode$ Drawn | ValidCard$ Card.YouCtrl | Execute$ DBImm\n"
                          "SVar:DBImm:DB$ ImmediateTrigger | RememberObjects$ TriggeredCardLKICopy | Execute$ DBGain\n"
                          "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\n");
    ASSERT_EQ(notSpellCast.faces.size(), 1);
    EXPECT_FALSE(checkSupport(notSpellCast.faces[0]).abilities[0].supported);

    // TriggerRemembered$CardManaCost in a plain spell (without ImmediateTrigger carrying TriggeredCardLKICopy) is
    // rejected.
    const CardScript bareCmcX = CardScript::parse(
        "Name:Test Bare CmcX\nManaCost:U\nTypes:Sorcery\n"
        "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Instant.OppOwn+cmcLEX\n"
        "SVar:X:TriggerRemembered$CardManaCost\n");
    ASSERT_EQ(bareCmcX.faces.size(), 1);
    EXPECT_FALSE(checkSupport(bareCmcX.faces[0]).abilities[0].supported);

    // Play that keeps its mana cost (PLAY-PAY) is automated: the caster pays by hand.
    const CardScript playNoFree =
        CardScript::parse("Name:Test Play Paid\nManaCost:U\nTypes:Sorcery\n"
                          "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Instant.YouOwn | "
                          "RememberChanged$ True | SubAbility$ DBPlay\n"
                          "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidZone$ Exile\n");
    ASSERT_EQ(playNoFree.faces.size(), 1);
    EXPECT_TRUE(checkSupport(playNoFree.faces[0]).abilities[0].supported);

    const CardScript playNoRem = CardScript::parse("Name:Test Play NoRem\nManaCost:U\nTypes:Sorcery\n"
                                                   "A:SP$ Play | Defined$ Remembered | WithoutManaCost$ True\n");
    ASSERT_EQ(playNoRem.faces.size(), 1);
    EXPECT_FALSE(checkSupport(playNoRem.faces[0]).abilities[0].supported);
}

TEST(ScriptSupport, PutCounterAmountFromAnEarlierLinksTarget)
{
    // PUTCOUNTER-NUM: Exile target permanent; put X +1/+1 counters on target creature you control, X its mana value.
    CardFace spell;
    spell.abilities.append(ScriptAbility::parse(
        "SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Artifact | SubAbility$ DBPut"));
    spell.svars.insert("DBPut", "DB$ PutCounter | ValidTgts$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ X");
    spell.svars.insert("X", "ParentTargeted$CardManaCost");
    EXPECT_TRUE(checkSupport(spell).abilities[0].supported);

    // Alone, the link has no earlier target: its own arrow is not the parent's.
    CardFace alone;
    alone.abilities.append(
        ScriptAbility::parse("SP$ PutCounter | ValidTgts$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ X"));
    alone.svars.insert("X", "ParentTargeted$CardManaCost");
    EXPECT_TRUE(checkSupport(alone).abilities[0].reasons.contains("expr:PutCounter.CounterNum"));

    // Choices$ (counter family) with the exiled creature's power read from the earlier target.
    CardFace choose;
    choose.abilities.append(ScriptAbility::parse(
        "SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | SubAbility$ DBPut"));
    choose.svars.insert("DBPut", "DB$ PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ X");
    choose.svars.insert("X", "Targeted$CardPower");
    EXPECT_TRUE(checkSupport(choose).abilities[0].supported);
}

TEST(ScriptSupport, PutCounterAmountRealScripts)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    CardScriptLibrary library;
    ASSERT_GT(library.index(folder), 0);
    for (const char *name : {"Ruinous Intrusion", "Astarion's Thirst", "Railway Brawler"}) {
        const auto found = library.find(QString::fromUtf8(name));
        ASSERT_TRUE(found) << name;
        const FaceSupport support = checkSupport(found.script->faces[0]);
        EXPECT_FALSE(support.abilities.isEmpty()) << name;
        for (const AbilitySupport &a : support.abilities) {
            EXPECT_FALSE(a.reasons.contains("expr:PutCounter.CounterNum")) << name;
        }
    }
}

TEST(ScriptSupport, TargetedControllerChainedAndStandaloneGating)
{
    // Exile target creature; its controller gains life equal to its power (Targeted$CardPower across a subability).
    CardFace plow;
    plow.abilities.append(ScriptAbility::parse(
        "SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | SubAbility$ DBGain"));
    plow.svars.insert("DBGain", "DB$ GainLife | Defined$ TargetedController | LifeAmount$ X");
    plow.svars.insert("X", "Targeted$CardPower");
    EXPECT_TRUE(checkSupport(plow).abilities[0].supported);

    // Counter target noncreature spell; its controller creates 2 tokens.
    CardFace offer;
    offer.abilities.append(
        ScriptAbility::parse("SP$ Counter | TargetType$ Spell | ValidTgts$ Card.nonCreature | SubAbility$ DBToken"));
    offer.svars.insert("DBToken",
                       "DB$ Token | TokenAmount$ 2 | TokenScript$ c_a_rock_test | TokenOwner$ TargetedController");
    EXPECT_TRUE(checkSupport(offer).abilities[0].supported);

    // Exile target creature; its controller may search for a basic land onto the battlefield tapped.
    CardFace path;
    path.abilities.append(ScriptAbility::parse(
        "SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | SubAbility$ DBSearch"));
    path.svars.insert("DBSearch",
                      "DB$ ChangeZone | Optional$ True | Origin$ Library | Destination$ Battlefield | Tapped$ True | "
                      "ChangeType$ Land.Basic | DefinedPlayer$ TargetedController | ShuffleNonMandatory$ True");
    EXPECT_TRUE(checkSupport(path).abilities[0].supported);

    // Standalone links with no prior target stay unsupported.
    CardFace noTargetGain;
    noTargetGain.abilities.append(ScriptAbility::parse("SP$ GainLife | Defined$ TargetedController | LifeAmount$ X"));
    noTargetGain.svars.insert("X", "Targeted$CardPower");
    const AbilitySupport gainSup = checkSupport(noTargetGain).abilities[0];
    EXPECT_FALSE(gainSup.supported);
    EXPECT_TRUE(gainSup.reasons.contains("defined:GainLife.TargetedController"));
    EXPECT_TRUE(gainSup.reasons.contains("expr:GainLife.LifeAmount"));

    CardFace noTargetToken;
    noTargetToken.abilities.append(ScriptAbility::parse(
        "SP$ Token | TokenAmount$ 1 | TokenScript$ c_a_rock_test | TokenOwner$ TargetedController"));
    EXPECT_TRUE(checkSupport(noTargetToken).abilities[0].reasons.contains("token-owner:TargetedController"));

    CardFace noTargetSearch;
    noTargetSearch.abilities.append(
        ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land.Basic | "
                             "DefinedPlayer$ TargetedController | ShuffleNonMandatory$ True"));
    EXPECT_TRUE(checkSupport(noTargetSearch).abilities[0].reasons.contains("param:ChangeZone.DefinedPlayer"));

    // ChangeZoneAll GainControl$ True is supported for Graveyard -> Battlefield, not for non-Battlefield destinations.
    CardFace rise;
    rise.abilities.append(ScriptAbility::parse(
        "SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Graveyard | Destination$ Battlefield | GainControl$ True"));
    EXPECT_TRUE(checkSupport(rise).abilities[0].supported);

    CardFace badRise;
    badRise.abilities.append(ScriptAbility::parse(
        "SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Graveyard | Destination$ Exile | GainControl$ True"));
    EXPECT_TRUE(checkSupport(badRise).abilities[0].reasons.contains("param:ChangeZoneAll.GainControl"));
}

TEST(ScriptSupport, ContinuousLayersAddTypeConditionAddAbility)
{
    const auto reasons = [](const char *line) {
        CardFace face;
        face.statics.append(ScriptAbility::parse(QString::fromLatin1(line)));
        return checkSupport(face);
    };
    // A plain type grant, alone or with P/T and keywords, and a named condition on a grant, are supported.
    for (const char *line :
         {"Mode$ Continuous | Affected$ Land | AddType$ Swamp",
          "Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 4 | AddToughness$ 4 | "
          "AddKeyword$ Flying | AddType$ Angel",
          "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying | Condition$ PlayerTurn",
          "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1 | Condition$ Threshold"}) {
        EXPECT_FALSE(reasons(line).vetoedByStatic) << line;
    }
    // A type the server cannot read, or one behind a condition it cannot read, stays manual and says why.
    EXPECT_TRUE(reasons("Mode$ Continuous | Affected$ Creature | AddType$ ChosenType2")
                    .vetoReasons.contains("type:ChosenType2"));
    EXPECT_TRUE(reasons("Mode$ Continuous | Affected$ Creature | AddType$ Angel | Condition$ TestNeverSupported")
                    .vetoReasons.contains("static-param:Continuous.Condition"));
    EXPECT_TRUE(reasons("Mode$ Continuous | Affected$ Creature | AddKeyword$ Flying | Condition$ TestNeverSupported")
                    .vetoedByStatic);
    // A granted ability is not run: the reason names its kind when the SVar is there.
    CardFace face;
    face.svars.insert("Ping", "AB$ Damage | Cost$ T | NumDmg$ 1");
    face.statics.append(ScriptAbility::parse("Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Ping"));
    EXPECT_TRUE(checkSupport(face).vetoReasons.contains("static-param:Continuous.AddAbility.Damage"));
}

// LIB-UNKNOWN: the deck-file names that didn't reach a script.
TEST(CardScriptLibrary, JoinedNameOfATwoFacedCardIsItsFrontFace)
{
    CardScriptLibrary library;
    library.addScript("adventure",
                      "Name:Test Knight\nManaCost:1 G\nTypes:Creature Human Knight\nPT:2/2\n"
                      "AlternateMode:Adventure\nALTERNATE\nName:Test Errand\nManaCost:G\nTypes:Sorcery Adventure\n");
    library.addScript("omen", "Name:Test Dragon\nManaCost:4 U\nTypes:Creature Dragon\nPT:5/5\n"
                              "AlternateMode:Omen\nALTERNATE\nName:Test Coil\nManaCost:1 U\nTypes:Instant Omen\n");
    for (const char *name : {"Test Knight // Test Errand", "test dragon // test coil"}) {
        const auto lookup = library.find(name);
        ASSERT_TRUE(lookup) << name;
        EXPECT_EQ(lookup.face, 0) << name; // the front face, not the joined split form
        EXPECT_TRUE(lookup.script->faces[0].types.startsWith("Creature")) << name;
    }
}

TEST(CardScriptLibrary, JoinedNameUsesCopyFaceFromForAnUnnamedBackFace)
{
    CardScriptLibrary library;
    library.addScript("spell", "Name:Test Return\nManaCost:3 W W\nTypes:Sorcery\n");
    library.addScript("prepare", "Name:Test Fox\nManaCost:2 W\nTypes:Creature Fox\nPT:2/3\nAlternateMode:Prepare\n"
                                 "\nALTERNATE\n\nCopyFaceFrom:Test Return\n");
    const auto lookup = library.find("Test Fox // Test Return");
    ASSERT_TRUE(lookup);
    EXPECT_EQ(lookup.face, 0);
    EXPECT_EQ(lookup.script->faces[0].name, "Test Fox");
    // The copied card keeps its own script.
    const auto own = library.find("Test Return");
    ASSERT_TRUE(own);
    EXPECT_EQ(own.script->faces[0].name, "Test Return");
}

// #4302: a printing's alternate title reaches the card's script.
TEST(CardScriptLibrary, AlternateNamesFindTheRealCard)
{
    CardScriptLibrary library;
    library.addScript("bride", "Name:Test Bride\nManaCost:4 B R\nTypes:Legendary Creature Vampire\nPT:3/4\n");
    library.addScript("groom", "Name:Test Groom\nManaCost:2 W B\nTypes:Creature Vampire\nPT:4/4\n"
                               "AlternateMode:DoubleFaced\nALTERNATE\nName:Test Coffin\nTypes:Artifact\n");
    library.addScript("a-bride", "Name:A-Test Bride\nManaCost:3 B R\nTypes:Legendary Creature Vampire\nPT:3/3\n");
    library.addScript("hunter", "Name:Test Hunter\nVariant:UniversesWithin:FlavorName:Test Stalker\nManaCost:1 B\n"
                                "Types:Creature Human\nPT:2/2\n");
    EXPECT_FALSE(library.find("Test Sisters"));
    library.addEdition("[cards]\n"
                       "12 R Test Hunter @Some Artist\n"
                       "343 M Test Bride @Some Artist ${\"flavorName\": \"Test Sisters\"}\n"
                       "341★ R Test Groom @Some Artist ${\"flavorName\": \"Test Count // Test Casket\"}\n"
                       "5 C Test Bride @Some Artist ${\"flavorName\": \"Test Shared\"}\n"
                       "6 C Test Hunter @Some Artist ${\"flavorName\": \"Test Shared\"}\n"
                       "7 C Test Hunter @Some Artist ${\"flavorName\": \"Test Bride\"}\n"
                       "9 M Test Bride @Some Artist ${\"flavorName\": \"Test Normal First\"}\n"
                       "10 M A-Test Bride @Some Artist ${\"flavorName\": \"Test Normal First\"}\n"
                       "11 M A-Test Bride @Some Artist ${\"flavorName\": \"Test Alchemy First\"}\n"
                       "12 M Test Bride @Some Artist ${\"flavorName\": \"Test Alchemy First\"}\n"
                       "13 M Test Bride @Some Artist ${\"flavorName\": \"Test Three\"}\n"
                       "14 M A-Test Bride @Some Artist ${\"flavorName\": \"Test Three\"}\n"
                       "15 M Test Hunter @Some Artist ${\"flavorName\": \"Test Three\"}\n"
                       "8 C Test Missing @Some Artist ${\"flavorName\": \"Test Nobody\"}\n");
    const auto nameOf = [&library](const char *name) {
        const auto lookup = library.find(name);
        return lookup && lookup.face >= 0 ? lookup.script->faces[lookup.face].name : QString();
    };
    EXPECT_EQ(nameOf("test sisters"), "Test Bride");
    EXPECT_EQ(nameOf("Test Stalker"), "Test Hunter"); // from the script's own Variant line
    EXPECT_EQ(nameOf("Test Count // Test Casket"), "Test Groom");
    EXPECT_EQ(nameOf("Test Count"), "Test Groom");
    EXPECT_EQ(nameOf("Test Casket"), "Test Coffin");
    EXPECT_EQ(nameOf("Test Bride"), "Test Bride");        // a card's own name always wins
    EXPECT_FALSE(library.find("Test Shared"));            // two cards share it
    EXPECT_EQ(nameOf("Test Normal First"), "Test Bride"); // shared only with its rebalanced version
    EXPECT_EQ(nameOf("Test Alchemy First"), "Test Bride");
    EXPECT_FALSE(library.find("Test Three"));
    EXPECT_FALSE(library.find("Test Nobody"));
    EXPECT_EQ(library.realName("Test Sisters"), "Test Bride");
    EXPECT_EQ(library.realName("Test Bride"), "Test Bride");
    EXPECT_EQ(library.realName("Test Shared"), "Test Shared");
}

// A script with an alternate name on each face is also found by the two joined.
TEST(CardScriptLibrary, AlternateNamesOfBothFacesAlsoWorkJoined)
{
    CardScriptLibrary library;
    library.addScript("lab", "Name:Test Laboratory\nVariant:UniversesWithin:FlavorName:Test Workshop\nManaCost:2\n"
                             "Types:Artifact\nAlternateMode:DoubleFaced\nALTERNATE\nName:Test Mirror World\n"
                             "Variant:UniversesWithin:FlavorName:Test Mystery\nTypes:Land\n");
    library.addScript("split", "Name:Test Left\nVariant:UniversesWithin:FlavorName:Test Port\nManaCost:R\n"
                               "Types:Instant\nAlternateMode:Split\nALTERNATE\nName:Test Right\n"
                               "Variant:UniversesWithin:FlavorName:Test Starboard\nManaCost:G\nTypes:Instant\n");
    const auto expectFace = [&library](const char *name, int face, const char *realName) {
        const auto lookup = library.find(name);
        ASSERT_TRUE(lookup) << name;
        EXPECT_EQ(lookup.face, face) << name;
        EXPECT_EQ(library.realName(name), realName) << name;
    };
    expectFace("Test Workshop // Test Mystery", 0, "Test Laboratory");
    expectFace("Test Workshop", 0, "Test Laboratory");
    expectFace("Test Mystery", 1, "Test Mirror World");
    expectFace("Test Port // Test Starboard", -1, "Test Left // Test Right");
    expectFace("Test Port", 0, "Test Left");
    expectFace("Test Starboard", 1, "Test Right");
}

TEST(CardScriptLibrary, JoinedNameNeverReplacesASplitCardOrAnotherCard)
{
    CardScriptLibrary library;
    library.addScript("split", "Name:Test Left\nManaCost:R\nTypes:Instant\nAlternateMode:Split\nALTERNATE\n"
                               "Name:Test Right\nManaCost:G\nTypes:Instant\n");
    EXPECT_EQ(library.find("Test Left // Test Right").face, -1);
    library.addScript("named", "Name:Test Front // Test Back\nManaCost:1\nTypes:Artifact\n");
    library.addScript("dfc", "Name:Test Front\nManaCost:2\nTypes:Artifact\nAlternateMode:DoubleFaced\nALTERNATE\n"
                             "Name:Test Back\nTypes:Land\n");
    const auto lookup = library.find("Test Front // Test Back");
    ASSERT_TRUE(lookup);
    EXPECT_EQ(lookup.script->faces[0].manaCost, "1");
}

TEST(CardScriptLibrary, FoldedNamesFindAccentsQuotesAndSlashSpacing)
{
    CardScriptLibrary library;
    library.addScript("accent", QString::fromUtf8("Name:Test Lim-D\u00fbl's Hoard\nManaCost:2 B\nTypes:Enchantment\n"));
    library.addScript("plain", "Name:Test Cloud's Edge\nManaCost:1\nTypes:Artifact\n");
    library.addScript("split", "Name:Test Up\nManaCost:R\nTypes:Instant\nAlternateMode:Split\nALTERNATE\n"
                               "Name:Test Down\nManaCost:G\nTypes:Instant\n");
    EXPECT_TRUE(library.find("Test Lim-Dul's Hoard"));
    EXPECT_TRUE(library.find(QString::fromUtf8("test lim-d\u00fbl\u2019s hoard")));
    EXPECT_TRUE(library.find(QString::fromUtf8("Test Cloud\u2019s Edge")));
    EXPECT_TRUE(library.find("Test Up//Test Down"));
    EXPECT_FALSE(library.find("Test Clouds Edge"));
    EXPECT_EQ(CardScriptLibrary::foldName(QString::fromUtf8("  \u00c6ther  Vial ")), QString::fromUtf8("aether vial"));
}

TEST(ManualTokenTypes, ParseTypeLineNormalizesDashesTokenAndCase)
{
    EXPECT_EQ(parseTypeLine(QString::fromUtf8("Token Artifact \u2014 Heartwood")),
              (QStringList{"Artifact", "Heartwood"}));
    EXPECT_EQ(parseTypeLine("token enchantment creature - soldier"),
              (QStringList{"Enchantment", "Creature", "Soldier"}));
    EXPECT_EQ(parseTypeLine(QString::fromUtf8("Artifact Creature \u2013 Assembly-Worker")),
              (QStringList{"Artifact", "Creature", "Assembly-Worker"}));
    EXPECT_EQ(parseTypeLine("Creature creature Soldier - Token"), (QStringList{"Creature", "Soldier"}));
    EXPECT_TRUE(parseTypeLine(QString::fromUtf8(" - -- \u2014 \u2013 token ")).isEmpty());
}

TEST(ManualTokenTypes, MatchManualTokenResolvesUniqueAgreedDisambiguatedAndFallback)
{
    CardScriptLibrary library;
    library.addTokenScript("rg_a_heartwood",
                           "Name:Heartwood\nManaCost:no cost\nColors:red,green\nTypes:Artifact Heartwood\n");
    library.addTokenScript("c_a_treasure", "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\n");
    library.addTokenScript("r_1_1_goblin",
                           "Name:Goblin\nManaCost:no cost\nColors:red\nTypes:Creature Goblin\nPT:1/1\n");
    library.addTokenScript("r_1_1_goblin_haste",
                           "Name:Goblin Token\nManaCost:no cost\nColors:red\nTypes:Creature Goblin\nPT:1/1\nK:Haste\n");
    library.addTokenScript("w_1_1_soldier",
                           "Name:Soldier Token\nManaCost:no cost\nColors:white\nTypes:Creature Soldier\nPT:1/1\n");
    library.addTokenScript(
        "w_1_1_e_soldier",
        "Name:Soldier Token\nManaCost:no cost\nColors:white\nTypes:Enchantment Creature Soldier\nPT:1/1\n");

    // Unique exact match
    const auto heartwood = library.matchManualToken("Heartwood", "m", "");
    EXPECT_EQ(heartwood.scriptKey, "rg_a_heartwood");
    EXPECT_EQ(heartwood.agreedTypes, (QStringList{"Artifact", "Heartwood"}));

    // "Token" suffix stripped in both directions
    const auto heartwoodToken = library.matchManualToken("Heartwood Token", "rg", "");
    EXPECT_EQ(heartwoodToken.scriptKey, "rg_a_heartwood");
    const auto treasure = library.matchManualToken("Treasure", "", "");
    EXPECT_EQ(treasure.scriptKey, "c_a_treasure");
    EXPECT_EQ(treasure.agreedTypes, (QStringList{"Artifact", "Treasure"}));

    // Multiple scripts with identical types but differing keywords/abilities -> agreedTypes only, no scriptKey
    const auto goblin = library.matchManualToken("Goblin", "r", "1/1");
    EXPECT_TRUE(goblin.scriptKey.isEmpty());
    EXPECT_EQ(goblin.agreedTypes, (QStringList{"Creature", "Goblin"}));

    // Ambiguous types: conservative without explicitTypes, exact scriptKey when explicitTypes narrows to 1
    const auto ambigSoldier = library.matchManualToken("Soldier", "w", "1/1");
    EXPECT_FALSE(ambigSoldier);
    const auto enchSoldier = library.matchManualToken("Soldier", "w", "1/1", {"Enchantment", "Creature", "Soldier"});
    EXPECT_EQ(enchSoldier.scriptKey, "w_1_1_e_soldier");
    EXPECT_EQ(enchSoldier.agreedTypes, (QStringList{"Enchantment", "Creature", "Soldier"}));

    // Color-mismatch fallback -> agreedTypes only, no scriptKey
    const auto wrongColorHeartwood = library.matchManualToken("Heartwood", "w", "");
    EXPECT_TRUE(wrongColorHeartwood.scriptKey.isEmpty());
    EXPECT_EQ(wrongColorHeartwood.agreedTypes, (QStringList{"Artifact", "Heartwood"}));
}

// CONT-BECOMES: a line that turns a permanent into another kind of permanent (types, colour, no abilities, and a
// granted ability) runs when each layer's reader runs.
TEST(CardScriptParse, CombinedBecomesStaticRunsWhenEachLayerRuns)
{
    const auto veto = [](const char *script) {
        const QString text = QStringLiteral("Name:Test\nTypes:Enchantment\n") + QString::fromLatin1(script);
        return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
    };
    const char *const runs[] = {
        // A land with a new land type and an added mana ability.
        "S:Mode$ Continuous | Affected$ Land.nonBasic | AddType$ Mountain | RemoveLandTypes$ True\n",
        // "Enchanted permanent is a colorless Forest land."
        "S:Mode$ Continuous | AffectedDefined$ Enchanted | SetColor$ Colorless | AddType$ Land & Forest | "
        "RemoveCardTypes$ True | RemoveLandTypes$ True\n",
        // "Enchanted permanent is a colorless land with '{T}: Add {C}' and loses all other card types and abilities."
        "S:Mode$ Continuous | AffectedDefined$ Enchanted | SetColor$ Colorless | AddType$ Land | "
        "RemoveCardTypes$ True | RemoveAllAbilities$ True | AddAbility$ ABMana\n"
        "SVar:ABMana:AB$ Mana | Cost$ T | Produced$ C\n",
        // The Clue, Food and Treasure shapes: a new artifact type, no old types or abilities, a granted ability.
        "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Permanent | SetColor$ Colorless | AddType$ Clue & "
        "Artifact | RemoveCardTypes$ True | RemoveAllAbilities$ True | AddAbility$ ClueSac\n"
        "SVar:ClueSac:AB$ Draw | Cost$ 2 Sac<1/CARDNAME> | NumCards$ 1\n",
        "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Permanent | SetColor$ Colorless | AddType$ Food & "
        "Artifact | RemoveCardTypes$ True | RemoveAllAbilities$ True | AddAbility$ FoodSac\n"
        "SVar:FoodSac:AB$ GainLife | Cost$ 2 T Sac<1/CARDNAME> | LifeAmount$ 3\n",
        "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Permanent | AddType$ Artifact & Treasure | "
        "RemoveCardTypes$ True | RemoveArtifactTypes$ True | AddAbility$ TreasureSac | RemoveAllAbilities$ True\n"
        "SVar:TreasureSac:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ Any\n",
        // A land that loses its land types and abilities and gains two mana abilities.
        "S:Mode$ Continuous | Affected$ Land.nonBasic+OppCtrl | RemoveAllAbilities$ True | RemoveLandTypes$ True | "
        "AddAbility$ ABMana\nSVar:ABMana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1\n",
        "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Land | RemoveLandTypes$ True | "
        "RemoveAllAbilities$ True | AddAbility$ ABManaC & ABManaAny\n"
        "SVar:ABManaC:AB$ Mana | Cost$ T | Produced$ C\n"
        "SVar:ABManaAny:AB$ Mana | Cost$ T PayLife<1> | Produced$ Any\n",
    };
    for (const char *script : runs) {
        const QStringList reasons = veto(script);
        EXPECT_TRUE(reasons.isEmpty()) << script << ": " << reasons.join(',').toStdString();
    }
    // A name change has no server reader: the line stays manual and names that key.
    const QStringList named =
        veto("S:Mode$ Continuous | AffectedDefined$ Enchanted | AddType$ Citizen | SetName$ Humble Merchant\n");
    EXPECT_TRUE(named.contains(QStringLiteral("static-param:Continuous.SetName"))) << named.join(',').toStdString();
}

// RemoveLandTypes$ is applied by the server apart from TypeGrant's added/removed types, so a line with only that
// removal still runs (and can carry granted mana abilities).
TEST(CardScriptParse, LandTypeRemovalAloneRunsWithoutAddedTypes)
{
    const QString text = QStringLiteral("Name:Test\nTypes:Enchantment\n"
                                        "S:Mode$ Continuous | Affected$ Land.nonBasic+OppCtrl | "
                                        "RemoveAllAbilities$ True | RemoveLandTypes$ True | AddAbility$ ABMana\n"
                                        "SVar:ABMana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1\n");
    const CardFace face = CardScript::parse(text).faces[0];
    ASSERT_EQ(face.statics.size(), 1);
    EXPECT_TRUE(TypeGrant::isOn(face.statics[0]));
    EXPECT_TRUE(TypeGrant::removesLandTypesOf(face.statics[0]));
    TypeGrant types = TypeGrant::parse(face.statics[0], face.svars);
    EXPECT_TRUE(types.unsupported.contains(QStringLiteral("param:Continuous.RemoveLandTypes")))
        << types.unsupported.join(',').toStdString();
    types.unsupported.removeAll(QStringLiteral("param:Continuous.RemoveLandTypes"));
    EXPECT_TRUE(types.unsupported.isEmpty()) << types.unsupported.join(',').toStdString();
    EXPECT_FALSE(types.supported()); // nothing for TypeGrant itself: the removal rides the server's flag
    const AbilityGrant grant = AbilityGrant::parse(face.statics[0], face);
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(',').toStdString();
    EXPECT_TRUE(grant.manaOnly) << grant.manaAbilities.size() << "/" << grant.abilities.size();
}

// The long tail of Pillar 05: counts that only needed a form the parser didn't read yet.
TEST(CountExprTail, AdamantAcceptsColorlessAndAnyMinimum)
{
    BoardView board;
    board.manaSpent = QList<int>{0, 0, 0, 0, 0, 3}; // WUBRGC: three colourless
    const CountExpr colorless = CountExpr::parseAmount("Count$Adamant.Colorless.1.0", {});
    ASSERT_TRUE(colorless.isSupported()) << colorless.unsupported.join(',').toStdString();
    EXPECT_EQ(colorless.evaluate(board), 1);
    board.manaSpent = QList<int>{0, 0, 0, 2, 0, 0};
    EXPECT_EQ(colorless.evaluate(board), 0);

    // Adamant_<N> is "at least N mana of the colour", outside `CastSA>` too.
    board.manaSpent = QList<int>{0, 0, 0, 6, 0, 0};
    const CountExpr sevenRed = CountExpr::parseAmount("Count$Adamant_7.Red.1.0", {});
    ASSERT_TRUE(sevenRed.isSupported()) << sevenRed.unsupported.join(',').toStdString();
    EXPECT_EQ(sevenRed.evaluate(board), 0);
    board.manaSpent = QList<int>{0, 0, 0, 7, 0, 0};
    EXPECT_EQ(sevenRed.evaluate(board), 1);
    board.manaSpent.reset(); // a manual cast records nothing
    EXPECT_EQ(sevenRed.evaluate(board), std::nullopt);
}

TEST(CountExprTail, CompareTakesAnSvarOnTheRight)
{
    const QMap<QString, QString> svars{
        {"Opp", "PlayerCountOpponents$HighestCardsInHand"},
        {"Me", "Count$CardsInYourHand"},
        {"MePlus", "SVar$Me/Plus.4"},
    };
    const CountExpr expr = CountExpr::parseAmount("Count$Compare Opp GEMePlus.3.2", svars);
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(',').toStdString();
    BoardView board;
    board.yourHandSize = 2; // Count$CardsInYourHand
    PlayerStats you;
    you.you = true;
    you.hand = 2;
    PlayerStats opp;
    opp.hand = 6;
    board.playerStats = {you, opp};
    EXPECT_EQ(expr.evaluate(board), 3) << "an opponent has at least four more cards than you";
    board.playerStats[1].hand = 5;
    EXPECT_EQ(expr.evaluate(board), 2);
    board.playerStats.clear(); // no public numbers: unknown, never a guess
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
}

TEST(CountExprTail, GraveyardAndExileAreCountedTogether)
{
    BoardView board;
    board.exileKnown = true;
    CardFacts instant;
    instant.typesKnown = true;
    instant.types = {"Instant"};
    instant.ownerKnown = true;
    instant.youOwn = true;
    board.yourGraveyard.append(instant);
    board.yourExile.append(instant);
    CardFacts opponentSorcery = instant;
    opponentSorcery.types = {"Sorcery"};
    opponentSorcery.youOwn = false;
    board.oppExiles.append(opponentSorcery);
    for (const char *text :
         {"Count$ValidGraveyard,Exile Instant.YouOwn", "Count$ValidExile,Graveyard Instant.YouOwn"}) {
        const CountExpr expr = CountExpr::parseAmount(text, {});
        ASSERT_TRUE(expr.isSupported()) << text << ": " << expr.unsupported.join(',').toStdString();
        EXPECT_EQ(expr.evaluate(board), 2) << text;
    }
    board.exileKnown = false; // the server didn't list exile: a count would be a guess
    EXPECT_EQ(CountExpr::parseAmount("Count$ValidGraveyard,Exile Instant.YouOwn", {}).evaluate(board), std::nullopt);
}

TEST(CountExprTail, StartingPlayerAndNightPickTheirResult)
{
    BoardView board;
    const CountExpr starting = CountExpr::parseAmount("Count$StartingPlayer.2.0", {});
    ASSERT_TRUE(starting.isSupported()) << starting.unsupported.join(',').toStdString();
    EXPECT_EQ(starting.evaluate(board), std::nullopt) << "the game hasn't said who started";
    board.startingPlayer = true;
    EXPECT_EQ(starting.evaluate(board), 2);
    board.startingPlayer = false;
    EXPECT_EQ(starting.evaluate(board), 0);

    const CountExpr night = CountExpr::parseAmount("Count$Night.2.0", {});
    ASSERT_TRUE(night.isSupported()) << night.unsupported.join(',').toStdString();
    EXPECT_EQ(night.evaluate(board), std::nullopt);
    board.isNight = true;
    EXPECT_EQ(night.evaluate(board), 2);
    board.isNight = false;
    EXPECT_EQ(night.evaluate(board), 0);
}

TEST(CountExprTail, OppGreatestLifeAndOwnMainPhase)
{
    BoardView board;
    const CountExpr oppGreatest = CountExpr::parseAmount("Count$OppGreatestLifeTotal", {});
    ASSERT_TRUE(oppGreatest.isSupported()) << oppGreatest.unsupported.join(',').toStdString();
    PlayerStats you;
    you.you = true;
    you.life = 3;
    PlayerStats opp1;
    opp1.life = 7;
    PlayerStats opp2;
    opp2.life = 5;
    board.playerStats = {you, opp1, opp2};
    EXPECT_EQ(oppGreatest.evaluate(board), 7) << "only the opponents are read";
    board.playerStats[1].life.reset(); // one unknown number makes the greatest unknown
    EXPECT_EQ(oppGreatest.evaluate(board), std::nullopt);

    const CountExpr mainPhase = CountExpr::parseAmount("Count$InOwnMainPhase.0.1", {});
    ASSERT_TRUE(mainPhase.isSupported()) << mainPhase.unsupported.join(',').toStdString();
    EXPECT_EQ(mainPhase.evaluate(board), std::nullopt);
    board.inOwnMainPhase = true;
    EXPECT_EQ(mainPhase.evaluate(board), 0);
    board.inOwnMainPhase = false;
    EXPECT_EQ(mainPhase.evaluate(board), 1);
}

TEST(CountExprTail, YourTurnsReadsTheTurnCount)
{
    BoardView board;
    const CountExpr turns = CountExpr::parseAmount("Count$YourTurns", {});
    ASSERT_TRUE(turns.isSupported()) << turns.unsupported.join(',').toStdString();
    EXPECT_EQ(turns.evaluate(board), std::nullopt);
    board.yourTurns = 6;
    EXPECT_EQ(turns.evaluate(board), 6);
    EXPECT_EQ(CountExpr::parseAmount("Count$YourTurns/Twice", {}).evaluate(board), 12);
}

// T5A-COUNT-GAME-STATE-MISC: the operands that read the running game's cast record and RNG.
TEST(CountExprGameState, RandomRollsBetweenItsTwoOperands)
{
    BoardView board;
    const CountExpr roll = CountExpr::parseAmount("Count$Random.0.4", {});
    ASSERT_TRUE(roll.isSupported()) << roll.unsupported.join(',').toStdString();
    EXPECT_EQ(roll.evaluate(board), std::nullopt) << "no game RNG: the amount stays manual";

    int low = -1;
    int high = -1;
    board.randomBetween = [&](int min, int max) {
        low = min;
        high = max;
        return 3;
    };
    EXPECT_EQ(roll.evaluate(board), 3);
    EXPECT_EQ(low, 0);
    EXPECT_EQ(high, 4);

    // The operands are expressions themselves: an SVar may read X.
    board.xPaid = 7;
    const CountExpr dynamic = CountExpr::parseAmount("Count$Random.0.X", {{"X", "Count$xPaid"}});
    ASSERT_TRUE(dynamic.isSupported()) << dynamic.unsupported.join(',').toStdString();
    EXPECT_EQ(dynamic.evaluate(board), 3);
    EXPECT_EQ(low, 0);
    EXPECT_EQ(high, 7);

    // A suffix applies to the rolled number.
    EXPECT_EQ(CountExpr::parseAmount("Count$Random.0.4/Twice", {}).evaluate(board), 6);

    // A backwards range is no roll, and never reaches the RNG.
    low = high = -1;
    const CountExpr backwards = CountExpr::parseAmount("Count$Random.4.0", {});
    ASSERT_TRUE(backwards.isSupported()) << backwards.unsupported.join(',').toStdString();
    EXPECT_EQ(backwards.evaluate(board), std::nullopt);
    EXPECT_EQ(low, -1);

    // A wrong arity keeps the named reason.
    const CountExpr bad = CountExpr::parseAmount("Count$Random.0", {});
    EXPECT_FALSE(bad.isSupported());
    EXPECT_EQ(bad.unsupported, QStringList{"count:Random"});
}

TEST(CountExprGameState, MadnessPicksItsResultFromTheCastRecord)
{
    BoardView board;
    board.xPaid = 5;
    const CountExpr madness = CountExpr::parseAmount("Count$Madness.X.2", {{"X", "Count$xPaid"}});
    ASSERT_TRUE(madness.isSupported()) << madness.unsupported.join(',').toStdString();
    EXPECT_EQ(madness.evaluate(board), std::nullopt) << "the cast record has not said";
    board.madnessCast = true;
    EXPECT_EQ(madness.evaluate(board), 5);
    board.madnessCast = false;
    EXPECT_EQ(madness.evaluate(board), 2);

    // A wrong arity keeps the named reason.
    const CountExpr bad = CountExpr::parseAmount("Count$Madness.X", {{"X", "Count$xPaid"}});
    EXPECT_FALSE(bad.isSupported());
    EXPECT_EQ(bad.unsupported, QStringList{"count:Madness"});
}

namespace
{
CardFacts triggeredCard(int power, int toughness, int cmc, const QStringList &types = {})
{
    CardFacts card;
    card.powerKnown = true;
    card.power = power;
    card.toughness = toughness;
    card.cmcKnown = true;
    card.cmc = cmc;
    card.typesKnown = true;
    card.types = types;
    return card;
}
} // namespace

// T5A-COUNT-TRIGGERED: the card objects a trigger carries (blocker, damage source, last-known card, spell) read
// the same card properties.
TEST(CountExprTriggeredOperands, BlockerAndSourceReadTheirEventCard)
{
    const CountExpr blockerPower = CountExpr::parseAmount("TriggeredBlocker$CardPower", {});
    const CountExpr sourceToughness = CountExpr::parseAmount("TriggeredSource$CardToughness", {});
    ASSERT_TRUE(blockerPower.isSupported()) << blockerPower.unsupported.join(',').toStdString();
    ASSERT_TRUE(sourceToughness.isSupported()) << sourceToughness.unsupported.join(',').toStdString();
    EXPECT_TRUE(blockerPower.usesTriggeredObjects().contains("TriggeredBlocker"));
    BoardView board;
    EXPECT_EQ(blockerPower.evaluate(board), std::nullopt);
    board.triggeredBlocker = triggeredCard(3, 2, 1);
    EXPECT_EQ(blockerPower.evaluate(board), 3);
    board.triggeredSource = triggeredCard(1, 4, 2);
    EXPECT_EQ(sourceToughness.evaluate(board), 4);
}

TEST(CountExprTriggeredOperands, BlockerCountNeedsABlockTrigger)
{
    CardFace block;
    block.triggers.append(ScriptAbility::parse("Mode$ AttackerBlockedByCreature | ValidCard$ Creature | "
                                               "TriggerZones$ Battlefield | Execute$ TrigPump"));
    block.svars.insert("TrigPump", "DB$ Pump | Defined$ TriggeredBlockerLKICopy | NumAtt$ X");
    block.svars.insert("X", "TriggeredBlocker$CardPower");
    EXPECT_TRUE(checkSupport(block).abilities[0].supported)
        << checkSupport(block).abilities[0].reasons.join(',').toStdString();

    CardFace etb;
    etb.triggers.append(ScriptAbility::parse("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                             "ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | "
                                             "Execute$ TrigPump"));
    etb.svars.insert("TrigPump", "DB$ Pump | Defined$ Self | NumAtt$ X");
    etb.svars.insert("X", "TriggeredBlocker$CardPower");
    EXPECT_FALSE(checkSupport(etb).abilities[0].supported); // no blocker in an enters trigger
}

TEST(CountExprTriggeredOperands, LastKnownAndSpellObjectsShareTheEventCard)
{
    BoardView board;
    board.triggeredCard = triggeredCard(4, 5, 6);
    const CountExpr lkiCmc = CountExpr::parseAmount("TriggeredCardLKI$CardManaCost", {});
    const CountExpr spellPower = CountExpr::parseAmount("TriggeredSpellAbility$CardPower", {});
    const CountExpr objectColors = CountExpr::parseAmount("TriggeredObject$CardNumColors", {});
    ASSERT_TRUE(lkiCmc.isSupported()) << lkiCmc.unsupported.join(',').toStdString();
    ASSERT_TRUE(spellPower.isSupported()) << spellPower.unsupported.join(',').toStdString();
    ASSERT_TRUE(objectColors.isSupported()) << objectColors.unsupported.join(',').toStdString();
    EXPECT_TRUE(spellPower.usesTriggeredSpell());
    EXPECT_TRUE(objectColors.usesTriggeredObjects().contains("TriggeredObject"));
    EXPECT_EQ(lkiCmc.evaluate(board), 6);
    EXPECT_EQ(spellPower.evaluate(board), 4);
    board.triggeredCard->colorsKnown = true;
    board.triggeredCard->colors = QStringList{"R"};
    EXPECT_EQ(objectColors.evaluate(board), 1); // the event card
    board.targetedCard = triggeredCard(4, 5, 6);
    board.triggeredCard.reset();
    EXPECT_EQ(objectColors.evaluate(board), std::nullopt); // never the targeted card
}

TEST(CountExprTriggeredOperands, TriggeredObjectNeedsAnEventCard)
{
    CardFace counter;
    counter.triggers.append(ScriptAbility::parse("Mode$ CounterPlayerAddedAll | ValidObject$ Creature | "
                                                 "ValidSource$ You | TriggerZones$ Battlefield | Execute$ TrigPump"));
    counter.svars.insert("TrigPump", "DB$ Pump | Defined$ Self | NumAtt$ X");
    counter.svars.insert("X", "TriggeredObject$Valid Creature");
    EXPECT_TRUE(checkSupport(counter).abilities[0].supported)
        << checkSupport(counter).abilities[0].reasons.join(',').toStdString();

    CardFace phase;
    phase.triggers.append(ScriptAbility::parse("Mode$ Phase | Phase$ Upkeep | Execute$ TrigPump"));
    phase.svars.insert("TrigPump", "DB$ Pump | Defined$ Self | NumAtt$ X");
    phase.svars.insert("X", "TriggeredObject$Valid Creature");
    EXPECT_FALSE(checkSupport(phase).abilities[0].supported); // a phase event carries no card
}

TEST(CountExprTriggeredOperands, BatchCardsReadTypesAndGreatestManaCost)
{
    const CountExpr types = CountExpr::parseAmount("TriggerObjectsCards$CardTypes", {});
    const CountExpr greatest = CountExpr::parseAmount("TriggerObjectsCards$GreatestCardManaCost", {});
    ASSERT_TRUE(types.isSupported() && greatest.isSupported());
    EXPECT_TRUE(types.usesTriggeredObjects().contains("TriggerObjectsCards"));
    BoardView board;
    EXPECT_EQ(types.evaluate(board), std::nullopt);
    board.triggeredObjectsCards =
        QList<CardFacts>{triggeredCard(1, 1, 2, {"Creature"}), triggeredCard(1, 1, 5, {"Artifact"})};
    EXPECT_EQ(types.evaluate(board), 2);
    EXPECT_EQ(greatest.evaluate(board), 5);
}

TEST(CountExprTriggeredOperands, CurrentCastSpellsCountTheStack)
{
    const CountExpr instants = CountExpr::parseAmount("TriggerObjectsCurrentCastSpells$Valid Sorcery,Instant", {});
    ASSERT_TRUE(instants.isSupported()) << instants.unsupported.join(',').toStdString();
    BoardView board;
    EXPECT_EQ(instants.evaluate(board), 0); // an empty stack is a real zero
    board.stackCards = QList<CardFacts>{triggeredCard(1, 1, 1, {"Instant"}), triggeredCard(2, 2, 2, {"Creature"})};
    EXPECT_EQ(instants.evaluate(board), 1);
}

TEST(CountExprTriggeredOperands, AttackerCountersAndSelector)
{
    const CountExpr counters = CountExpr::parseAmount("TriggeredAttacker$CardCounters.ALL", {});
    const CountExpr small = CountExpr::parseAmount("TriggeredAttacker$Valid Card.powerLE2", {});
    ASSERT_TRUE(counters.isSupported() && small.isSupported());
    BoardView board;
    EXPECT_EQ(counters.evaluate(board), std::nullopt);
    CardFacts attacker = triggeredCard(2, 2, 3);
    attacker.countersKnown = true;
    attacker.counters.insert("P1P1", 2);
    board.triggeredAttacker = attacker;
    EXPECT_EQ(counters.evaluate(board), 2);
    EXPECT_EQ(small.evaluate(board), 1);
}

TEST(CountExprTriggeredOperands, TriggerRememberedLastKnownManaCost)
{
    const CountExpr cmc = CountExpr::parseAmount("TriggerRemembered$CardManaCostLKI", {});
    ASSERT_TRUE(cmc.isSupported()) << cmc.unsupported.join(',').toStdString();
    BoardView board;
    EXPECT_EQ(cmc.evaluate(board), std::nullopt);
    board.triggerRememberedCards = QList<CardFacts>{triggeredCard(1, 1, 3), triggeredCard(1, 1, 4)};
    EXPECT_EQ(cmc.evaluate(board), 7);
}

TEST(CountExprTriggeredOperands, ManaCostDevotionReadsTheTriggeringCard)
{
    const CountExpr red = CountExpr::parseAmount("TriggeredManaCostDevotion.Red", {});
    ASSERT_TRUE(red.isSupported()) << red.unsupported.join(',').toStdString();
    BoardView board;
    EXPECT_EQ(red.evaluate(board), std::nullopt);
    CardFacts card = triggeredCard(1, 1, 3);
    card.manaCostKnown = true;
    card.manaCost = "1 R R";
    board.triggeredCard = card;
    EXPECT_EQ(red.evaluate(board), 2);
}

TEST(CountExprTriggeredOperands, PlayerObjectsReadTheirPublicNumbers)
{
    BoardView board;
    board.viewerId = 1;
    BoardView::TriggeredPlayerView defender;
    defender.id = 2;
    defender.life = 17;
    defender.library = 20;
    defender.counters.insert("poison", 3);
    board.triggeredDefender = defender;
    BoardView::TriggeredPlayerView target;
    target.id = 3;
    target.counters.insert("poison", 2);
    board.triggeredTargetPlayer = target;
    BoardView::TriggeredPlayerView activator;
    activator.id = 1;
    activator.hand = 4;
    board.triggeredActivator = activator;

    const CountExpr life = CountExpr::parseAmount("TriggeredDefendingPlayer$LifeTotal", {});
    const CountExpr library = CountExpr::parseAmount("TriggeredDefendingPlayer$CardsInLibrary", {});
    const CountExpr poison = CountExpr::parseAmount("TriggeredTarget$Counters.Poison", {});
    const CountExpr hand = CountExpr::parseAmount("TriggeredActivator$CardsInHand", {});
    ASSERT_TRUE(life.isSupported() && library.isSupported() && poison.isSupported() && hand.isSupported());
    EXPECT_EQ(life.evaluate(board), 17);
    EXPECT_EQ(library.evaluate(board), 20);
    EXPECT_EQ(poison.evaluate(board), 2);
    EXPECT_EQ(hand.evaluate(board), 4);
    board.triggeredDefender->counters.insert("poison", 1);
    EXPECT_EQ(CountExpr::parseAmount("TriggeredDefendingPlayer$Counters.Poison", {}).evaluate(board), 1);
}

TEST(CountExprTriggeredOperands, ControllerSelectorIsJudgedFromThatPlayersSide)
{
    BoardView board;
    board.viewerId = 1;
    BoardView::TriggeredPlayerView controller;
    controller.id = 2;
    board.triggeredCardController = controller;
    board.battlefieldControllers = QList<int>{2, 2, 1};
    board.battlefield = QList<CardFacts>{triggeredCard(1, 1, 1, {"Creature"}), triggeredCard(1, 1, 1, {"Land"}),
                                         triggeredCard(1, 1, 1, {"Creature"})};
    const CountExpr creatures = CountExpr::parseAmount("TriggeredCardController$ValidBattlefield Creature.YouCtrl", {});
    ASSERT_TRUE(creatures.isSupported()) << creatures.unsupported.join(',').toStdString();
    EXPECT_EQ(creatures.evaluate(board), 1);
    board.triggeredCardController.reset();
    EXPECT_EQ(creatures.evaluate(board), std::nullopt);
}

// T5A-EXPR-BUILTIN-AMOUNTS: the built-in APIs whose amounts the server reads through effectsupport::amountOf. A
// supported count is accepted; one the server can't read is attributed to the count or selector it really names,
// not to the API that happened to ask for it.
namespace
{
QStringList faceReasons(const QString &spell, const QStringList &svarLines = {})
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse(spell));
    for (const QString &line : svarLines) {
        const qsizetype colon = line.indexOf(QLatin1Char(':'));
        face.svars.insert(line.left(colon), line.mid(colon + 1));
    }
    const FaceSupport support = checkSupport(face);
    return support.abilities.isEmpty() ? QStringList{QStringLiteral("none")} : support.abilities[0].reasons;
}
} // namespace

TEST(ScriptSupport, BuiltinAmountsFromSupportedCountsAreAccepted)
{
    // The reasons of this slice's report entries no longer block these: each amount reads a Count$ the server
    // evaluates (the same X is used everywhere so one SVar serves every link).
    for (const char *spell : {"SP$ Draw | NumCards$ X", "SP$ GainLife | LifeAmount$ X", "SP$ LoseLife | LifeAmount$ X",
                              "SP$ Discard | Mode$ TgtChoose | Defined$ You | NumCards$ X",
                              "SP$ Pump | ValidTgts$ Creature | NumAtt$ X | NumDef$ X",
                              "SP$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X",
                              "SP$ Token | TokenScript$ a | TokenAmount$ X"}) {
        EXPECT_TRUE(faceReasons(QString::fromLatin1(spell), {"X:Count$Valid Creature.YouCtrl"}).isEmpty()) << spell;
    }
    // Monstrosity's amount is an SVar the counter family can read.
    EXPECT_TRUE(faceReasons("SP$ PutCounter | Monstrosity$ X", {"X:Count$xPaid"}).isEmpty());
    // T5A-COUNT-GAME-STATE-MISC: turn-history and game-state operands are counts the server evaluates.
    EXPECT_TRUE(faceReasons("SP$ Token | TokenScript$ a | TokenAmount$ X", {"X:Count$Madness.1.3"}).isEmpty());
    EXPECT_TRUE(faceReasons("SP$ Token | TokenScript$ a | TokenAmount$ X", {"X:Count$Random.0.4"}).isEmpty());
}

TEST(ScriptSupport, BuiltinAmountBlockersAreAttributedToTheCountReader)
{
    // Token reads TokenAmount through the same amountOf as the others: an unread count head is the blocker.
    EXPECT_EQ(faceReasons("SP$ Token | TokenScript$ a | TokenAmount$ X", {"X:Count$Emerged.T.1"}),
              QStringList{"count:Emerged"});
    EXPECT_EQ(faceReasons("SP$ Token | TokenScript$ a | TokenAmount$ X", {"X:Count$Madness.X"}),
              QStringList{"count:Madness"});
    EXPECT_EQ(faceReasons("SP$ Token | TokenScript$ a | TokenAmount$ X",
                          {"X:Count$ValidExile Creature.IsRemembered$GreatestCardLoyalty"}),
              QStringList{"valid:$GreatestCardLoyalty"});
    // The other built-in amounts name the same reader instead of expr:<api>.<key>.
    EXPECT_EQ(faceReasons("SP$ Draw | NumCards$ X", {"X:Count$NoSuchCount"}), QStringList{"count:NoSuchCount"});
    EXPECT_EQ(faceReasons("SP$ GainLife | LifeAmount$ X", {"X:Count$NoSuchCount"}), QStringList{"count:NoSuchCount"});
    EXPECT_EQ(faceReasons("SP$ LoseLife | LifeAmount$ X", {"X:Count$NoSuchCount"}), QStringList{"count:NoSuchCount"});
    EXPECT_EQ(faceReasons("SP$ Pump | ValidTgts$ Creature | NumAtt$ X | NumDef$ X", {"X:Count$NoSuchCount"}),
              QStringList{"count:NoSuchCount"});
    EXPECT_EQ(
        faceReasons("SP$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X", {"X:Count$NoSuchCount"}),
        QStringList{"count:NoSuchCount"});
    EXPECT_EQ(faceReasons("SP$ Discard | Mode$ TgtChoose | Defined$ You | NumCards$ X", {"X:Count$NoSuchCount"}),
              QStringList{"count:NoSuchCount"});
    // Monstrosity is the counter family's own amount: without any SVar it still names the API.
    EXPECT_EQ(faceReasons("SP$ PutCounter | Monstrosity$ X"), QStringList{"expr:PutCounter.Monstrosity"});
}

TEST(ScriptSupport, TokenAmountWithoutAReadableValueKeepsItsOwnReason)
{
    // A missing SVar is not a count reader: the amount itself is still the named blocker (as for every API).
    EXPECT_EQ(faceReasons("SP$ Token | TokenScript$ a | TokenAmount$ X"), QStringList{"expr:Token.TokenAmount"});
    // So is a count of a trigger value when the trigger carries none.
    EXPECT_EQ(faceReasons("SP$ Token | TokenScript$ a | TokenAmount$ X", {"X:TriggerCount$DamageAmount"}),
              QStringList{"expr:Token.TokenAmount"});
    // A zero amount makes no tokens.
    EXPECT_EQ(faceReasons("SP$ Token | TokenScript$ a | TokenAmount$ 0"), QStringList{"expr:Token.TokenAmount"});
}

TEST(ScriptSupport, TokenAmountReadingATarget)
{
    // Its own arrow is not a target the token amount may read (the token handler runs a targeted link only for the
    // owner's target reads); a target an earlier link took is.
    EXPECT_EQ(faceReasons("SP$ Token | ValidTgts$ Player | TokenOwner$ TargetedPlayer | TokenScript$ a | "
                          "TokenAmount$ TargetedPlayer$CardsInHand"),
              QStringList{"expr:Token.TokenAmount"});
    CardFace chain;
    chain.abilities.append(ScriptAbility::parse("SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBToken"));
    chain.svars.insert("DBToken", "DB$ Token | TokenScript$ a | TokenAmount$ Targeted$CardPower");
    EXPECT_TRUE(checkSupport(chain).abilities[0].supported);
}

// STORE-SVAR: a later amount reads the SVar an earlier link stores; the handler keeps it for the rest of the plan.
TEST(ScriptSupport, StoredSVarFeedsALaterAmount)
{
    CardFace face;
    face.abilities.append(
        ScriptAbility::parse("SP$ StoreSVar | SVar$ X | Type$ Number | Expression$ 2 | SubAbility$ DBDraw"));
    face.svars.insert("DBDraw", "DB$ Draw | NumCards$ X");
    EXPECT_TRUE(checkSupport(face).abilities[0].supported);

    // Nothing stores it: the amount still names the API.
    CardFace missing;
    missing.abilities.append(ScriptAbility::parse("SP$ Draw | NumCards$ X"));
    EXPECT_EQ(checkSupport(missing).abilities[0].reasons, QStringList{"expr:Draw.NumCards"});
}

// T5b handler events: Mode$ Exiled rides the zone-change event the server already notes for every move.
TEST(ScriptSupport, ExiledModeReadsTheZoneChangeEvent)
{
    auto spec = [](const QString &line) { return TriggerSpec::parse(ScriptAbility::parse(line)); };
    const QString line = "Mode$ Exiled | Origin$ Battlefield | ValidCard$ Creature.Other | Execute$ TrigDraw";
    const TriggerSpec exiled = spec(line);
    EXPECT_TRUE(exiled.supported()) << exiled.unsupported.join(", ").toStdString();
    EXPECT_TRUE(supportForTrigger(line).abilities[0].supported);
    EXPECT_TRUE(exiled.matches(TriggerSpec::Event::ZoneChanged));
    EXPECT_FALSE(exiled.matches(TriggerSpec::Event::Dies));
    EXPECT_EQ(exiled.originZones, QStringList{"table"});
    EXPECT_EQ(exiled.destinationZones, QStringList{"rfg"});
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::ZoneChanged);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.originZone = "table";
    context.destinationZone = "rfg";
    context.facts.typesKnown = true;
    context.facts.types = {"Creature"};
    context.facts.youControl = false;
    context.facts.isSource = false;
    EXPECT_TRUE(rule->matches(exiled, context));
    // A move to another zone is not an exile, and another card type is not the selector.
    context.destinationZone = "grave";
    EXPECT_FALSE(rule->matches(exiled, context));
    context.destinationZone = "rfg";
    context.facts.types = {"Land"};
    EXPECT_FALSE(rule->matches(exiled, context));
    // A zone the server cannot place keeps its reason.
    EXPECT_EQ(spec("Mode$ Exiled | Origin$ Ante | Execute$ TrigDraw").unsupported,
              QStringList{"trigger-zone:Origin.Ante"});
}

// T5b handler events: the phasing modes read the phasing handler's events; `phasedOutSelf/Other` become the ordinary
// Self/Other selector words.
TEST(ScriptSupport, PhasingModesReadPhaseInOutEvents)
{
    auto spec = [](const QString &line) { return TriggerSpec::parse(ScriptAbility::parse(line)); };
    const TriggerSpec in = spec("Mode$ PhaseIn | ValidCard$ Card.Self | Execute$ TrigDraw");
    EXPECT_TRUE(in.supported()) << in.unsupported.join(", ").toStdString();
    EXPECT_TRUE(in.matches(TriggerSpec::Event::PhaseIn));
    EXPECT_FALSE(in.matches(TriggerSpec::Event::PhaseOut));
    EXPECT_TRUE(in.selfOnly);
    const TriggerSpec out = spec("Mode$ PhaseOut | ValidCard$ Card.phasedOutSelf | Execute$ TrigDraw");
    EXPECT_TRUE(out.supported()) << out.unsupported.join(", ").toStdString();
    EXPECT_TRUE(out.matches(TriggerSpec::Event::PhaseOut));
    EXPECT_EQ(out.unsupported, QStringList());
    const TriggerSpec all = spec("Mode$ PhaseOutAll | ValidCards$ Permanent.phasedOutOther | Execute$ TrigDraw");
    EXPECT_TRUE(all.supported()) << all.unsupported.join(", ").toStdString();
    EXPECT_TRUE(all.matches(TriggerSpec::Event::PhaseOutAll));

    // The events are matched against the permanent that phased, as the watcher sees it.
    const TriggerEventRule *inRule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::PhaseIn);
    ASSERT_NE(inRule, nullptr);
    TriggerContext context;
    context.facts.typesKnown = true;
    context.facts.types = {"Creature"};
    context.facts.isSource = true;
    EXPECT_TRUE(inRule->matches(in, context));
    context.facts.isSource = false;
    EXPECT_FALSE(inRule->matches(in, context)); // Card.Self, and it is another permanent

    // PhaseOutAll fires once per watcher for a batch that has a matching card.
    const TriggerEventRule *allRule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::PhaseOutAll);
    ASSERT_NE(allRule, nullptr);
    EXPECT_EQ(allRule->once, TriggerEventRule::Once::PerWatcher);
    TriggerContext batch;
    CardFacts other;
    other.typesKnown = true;
    other.types = {"Artifact"};
    other.isSource = false;
    batch.batch = {other};
    EXPECT_TRUE(allRule->matches(all, batch));
    other.isSource = true;
    batch.batch = {other};
    EXPECT_FALSE(allRule->matches(all, batch)); // `.phasedOutOther` excludes the watcher itself
    // An unknown parameter keeps its mode's reason.
    EXPECT_EQ(spec("Mode$ PhaseIn | ValidCard$ Card.Self | Origin$ Battlefield | Execute$ TrigDraw").unsupported,
              QStringList{"trigger-param:PhaseIn.Origin"});
}

// T5b handler events: Fight/FightOnce, Connives, Investigated and Discover are noted by the handler that already
// performs the action; the mode reads its parameters.
TEST(ScriptSupport, HandlerEventModesReadTheirEvents)
{
    auto spec = [](const QString &line) { return TriggerSpec::parse(ScriptAbility::parse(line)); };
    const TriggerSpec fight = spec("Mode$ Fight | ValidCard$ Creature.YouCtrl | Execute$ TrigDraw");
    EXPECT_TRUE(fight.supported()) << fight.unsupported.join(", ").toStdString();
    EXPECT_TRUE(fight.matches(TriggerSpec::Event::Fight));
    EXPECT_FALSE(fight.matches(TriggerSpec::Event::FightOnce));
    const TriggerSpec fightOnce = spec("Mode$ FightOnce | ValidCard$ Creature.YouCtrl | Execute$ TrigDraw");
    EXPECT_TRUE(fightOnce.supported()) << fightOnce.unsupported.join(", ").toStdString();
    EXPECT_TRUE(fightOnce.matches(TriggerSpec::Event::FightOnce));
    const TriggerEventRule *fightOnceRule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::FightOnce);
    ASSERT_NE(fightOnceRule, nullptr);
    EXPECT_EQ(fightOnceRule->once, TriggerEventRule::Once::PerWatcher);

    const TriggerSpec connive = spec("Mode$ Connives | ValidCard$ Creature.YouCtrl | Execute$ TrigDraw");
    EXPECT_TRUE(connive.supported()) << connive.unsupported.join(", ").toStdString();
    EXPECT_TRUE(connive.matches(TriggerSpec::Event::Connives));

    const TriggerSpec investigated =
        spec("Mode$ Investigated | ValidPlayer$ You | FirstTime$ True | Execute$ TrigDraw");
    EXPECT_TRUE(investigated.supported()) << investigated.unsupported.join(", ").toStdString();
    EXPECT_TRUE(investigated.matches(TriggerSpec::Event::Investigated));
    EXPECT_EQ(investigated.player, TriggerSpec::PlayerFilter::You);
    EXPECT_EQ(investigated.activationLimit, 1); // FirstTime$ is one offer a turn
    const TriggerSpec discover = spec("Mode$ Discover | ValidPlayer$ You | ActivationLimit$ 1 | Execute$ TrigDraw");
    EXPECT_TRUE(discover.supported()) << discover.unsupported.join(", ").toStdString();
    EXPECT_TRUE(discover.matches(TriggerSpec::Event::Discover));
    EXPECT_EQ(discover.activationLimit, 1);

    // FlippedCoinOnce is the batch form of FlippedCoin: one offer for a command's flips.
    const TriggerSpec flipped = spec("Mode$ FlippedCoinOnce | ValidPlayer$ You | Execute$ TrigDraw");
    EXPECT_TRUE(flipped.supported()) << flipped.unsupported.join(", ").toStdString();
    EXPECT_TRUE(flipped.matches(TriggerSpec::Event::FlippedCoin));
    const TriggerEventRule *flippedRule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::FlippedCoin);
    ASSERT_NE(flippedRule, nullptr);
    EXPECT_EQ(flippedRule->once, TriggerEventRule::Once::Never); // FlippedCoin itself is per flip
}

// T5b handler events: Countered judges the countering cause, the countered object (ValidSA$) and card (ValidCard$).
TEST(ScriptSupport, CounteredModeReadsCauseAndCounteredSpell)
{
    const QString line = "Mode$ Countered | ValidCause$ SpellAbility.YouCtrl | ValidSA$ Spell | "
                         "TriggerZones$ Battlefield | Execute$ TrigDraw";
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::Countered));
    EXPECT_TRUE(spec.validCauseSpellAbility);
    EXPECT_EQ(spec.validCausePlayer, TriggerSpec::PlayerFilter::You);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Countered);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.spell.card.typesKnown = true;
    context.spell.card.types = {"Creature"};
    context.spell.card.onStackZone = true; // the countered thing is a spell
    context.sourceKnown = true;
    context.sourceIsController = true;
    EXPECT_TRUE(rule->matches(spec, context));
    context.sourceIsController = false;
    EXPECT_FALSE(rule->matches(spec, context)); // ValidCause$ SpellAbility.YouCtrl
    context.sourceIsController = true;
    context.sourceKnown = false;
    EXPECT_FALSE(rule->matches(spec, context)); // an unknown countering player never matches
    // ValidCard$ judges the countered card: Card.wasCastByYou reads the caster's facts.
    const TriggerSpec cast = TriggerSpec::parse(
        ScriptAbility::parse("Mode$ Countered | ValidCard$ Card.wasCastByYou | ValidSA$ Spell | Execute$ TrigDraw"));
    EXPECT_TRUE(cast.supported()) << cast.unsupported.join(", ").toStdString();
    context.sourceKnown = true;
    context.spell.card.youControl = true;
    context.spell.card.castFromKnown = true;
    EXPECT_TRUE(rule->matches(cast, context));
    context.spell.card.youControl = false;
    EXPECT_FALSE(rule->matches(cast, context));
    // Only the two SpellAbility cause forms are read.
    EXPECT_EQ(TriggerSpec::parse(ScriptAbility::parse("Mode$ Countered | ValidCause$ Card.YouCtrl | "
                                                      "Execute$ TrigDraw"))
                  .unsupported,
              QStringList{"trigger-param:Countered.ValidCause"});
}

// T5b handler events: Unattached judges the attachment (subject) and the permanent it left (ValidObject$).
TEST(ScriptSupport, UnattachedModeReadsAttachmentAndObject)
{
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(
        "Mode$ Unattached | ValidAttachment$ Card.Self | ValidObject$ Permanent | Execute$ TrigDraw"));
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::Unattached));
    EXPECT_FALSE(spec.anyAttachment);
    EXPECT_FALSE(spec.anyObject);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Unattached);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.facts.typesKnown = true;
    context.facts.types = {"Artifact"};
    context.facts.isSource = true; // the attachment is the watcher
    context.attachedTarget.typesKnown = true;
    context.attachedTarget.types = {"Creature"};
    EXPECT_TRUE(rule->matches(spec, context));
    context.facts.isSource = false; // another card detached: not Card.Self
    EXPECT_FALSE(rule->matches(spec, context));
    context.facts.isSource = true;
    context.attachedTarget.types = {"Instant"}; // a spell in a graveyard: not a permanent
    context.attachedTarget.offBattlefield = true;
    EXPECT_FALSE(rule->matches(spec, context));
    // An unknown parameter keeps its reason.
    EXPECT_EQ(TriggerSpec::parse(ScriptAbility::parse("Mode$ Unattached | ValidAttachment$ Card.Self | "
                                                      "Origin$ Battlefield | Execute$ TrigDraw"))
                  .unsupported,
              QStringList{"trigger-param:Unattached.Origin"});
}

// T6 handler events: AttackerUnblockedOnce is the batch form of AttackerUnblocked; ValidDefenders$ is the plural
// spelling of ValidDefender$ and ValidAttackingPlayer$ judges whose attacker it was.
TEST(ScriptSupport, AttackerUnblockedOnceReadsTheBatchAndAttackingPlayer)
{
    auto spec = [](const QString &line) { return TriggerSpec::parse(ScriptAbility::parse(line)); };
    const QString line = "Mode$ AttackerUnblockedOnce | ValidAttackingPlayer$ Player.Opponent | ValidDefenders$ You | "
                         "TriggerZones$ Battlefield | Execute$ TrigDraw";
    const TriggerSpec once = spec(line);
    EXPECT_TRUE(once.supported()) << once.unsupported.join(", ").toStdString();
    EXPECT_TRUE(supportForTrigger(line).abilities[0].supported);
    EXPECT_TRUE(once.matches(TriggerSpec::Event::AttackerUnblocked));
    EXPECT_EQ(once.batchScope, TriggerSpec::BatchScope::Watcher);
    EXPECT_EQ(once.attackingPlayer, TriggerSpec::PlayerFilter::Opponent);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::AttackerUnblocked);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.facts.typesKnown = true;
    context.facts.types = {"Creature"};
    context.attackerIsController = false; // an opponent's attacker
    context.attackedKnown = true;
    context.attackedYours = true;
    EXPECT_TRUE(rule->matches(once, context));
    context.attackerIsController = true;
    EXPECT_FALSE(rule->matches(once, context)); // ValidAttackingPlayer$ Player.Opponent
    context.attackerIsController = false;
    context.attackedYours = false;
    EXPECT_FALSE(rule->matches(once, context)); // ValidDefenders$ You
    // The base mode keeps its per-attacker offer and reads ValidDefender$ only.
    const TriggerSpec base = spec("Mode$ AttackerUnblocked | ValidCard$ Creature.YouCtrl | Execute$ TrigDraw");
    EXPECT_TRUE(base.supported()) << base.unsupported.join(", ").toStdString();
    EXPECT_EQ(base.batchScope, TriggerSpec::BatchScope::None);
    // A player word the server can't answer keeps its reason.
    EXPECT_EQ(spec("Mode$ AttackerUnblockedOnce | ValidAttackingPlayer$ Player.Team | Execute$ TrigDraw").unsupported,
              QStringList{"trigger-param:AttackerUnblockedOnce.ValidAttackingPlayer"});
}

// T6 handler events: BlockersDeclared rides the blocked-attacker event as a batch, one offer per watcher.
TEST(ScriptSupport, BlockersDeclaredRidesTheBlockedAttackerEvent)
{
    const TriggerSpec spec = TriggerSpec::parse(
        ScriptAbility::parse("Mode$ BlockersDeclared | TriggerZones$ Battlefield | Execute$ TrigDraw"));
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::AttackerBlocked));
    EXPECT_EQ(spec.batchScope, TriggerSpec::BatchScope::Watcher);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::AttackerBlocked);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.facts.typesKnown = true;
    context.facts.types = {"Creature"};
    context.blocker.typesKnown = true;
    context.blocker.types = {"Creature"};
    EXPECT_TRUE(rule->matches(spec, context));
    // ValidCard$ narrows the batch to the attackers it accepts.
    const TriggerSpec narrowed = TriggerSpec::parse(
        ScriptAbility::parse("Mode$ BlockersDeclared | ValidCard$ Creature.YouCtrl | Execute$ TrigDraw"));
    EXPECT_TRUE(narrowed.supported()) << narrowed.unsupported.join(", ").toStdString();
    context.facts.youControl = true;
    EXPECT_TRUE(rule->matches(narrowed, context));
    context.facts.youControl = false;
    EXPECT_FALSE(rule->matches(narrowed, context));
    // An unknown parameter keeps its reason.
    EXPECT_EQ(TriggerSpec::parse(ScriptAbility::parse("Mode$ BlockersDeclared | Origin$ Battlefield | "
                                                      "Execute$ TrigDraw"))
                  .unsupported,
              QStringList{"trigger-param:BlockersDeclared.Origin"});
}

// T6 handler events: SpellAbilityCopy is SpellCopy's other spelling; IsSingleTarget$ asks for a one-target copy.
TEST(ScriptSupport, SpellAbilityCopyReadsSingleTargetCopies)
{
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(
        "Mode$ SpellAbilityCopy | IsSingleTarget$ True | TriggerZones$ Battlefield | Execute$ TrigDraw"));
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::SpellCopy));
    EXPECT_TRUE(spec.singleTarget);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::SpellCopy);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.spell.card.typesKnown = true;
    context.spell.card.types = {"Instant"};
    context.spell.card.onStackZone = true; // a spell on the stack
    context.casterIsController = true;
    context.spellOnlyTarget = false;
    EXPECT_FALSE(rule->matches(spec, context));
    context.spellOnlyTarget = true;
    EXPECT_TRUE(rule->matches(spec, context));
    // Any other value of IsSingleTarget$ keeps its reason.
    EXPECT_EQ(TriggerSpec::parse(ScriptAbility::parse("Mode$ SpellAbilityCopy | IsSingleTarget$ Maybe | "
                                                      "Execute$ TrigDraw"))
                  .unsupported,
              QStringList{"trigger-param:SpellAbilityCopy.IsSingleTarget"});
}

// T6 handler events: Destroyed rides the Dies event the server already notes for every card leaving a battlefield.
TEST(ScriptSupport, DestroyedModeRidesTheDiesEvent)
{
    const QString line = "Mode$ Destroyed | ValidCard$ Permanent.nonCreature+YouCtrl | Execute$ TrigDraw";
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(supportForTrigger(line).abilities[0].supported);
    EXPECT_TRUE(spec.matches(TriggerSpec::Event::Dies));
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Dies);
    ASSERT_NE(rule, nullptr);
    // A destroyed permanent goes to the graveyard: the mode narrows the Dies event to that destination.
    EXPECT_EQ(spec.destinationZones, QStringList{"grave"});
    TriggerContext context;
    context.facts.typesKnown = true;
    context.facts.types = {"Artifact"};
    context.facts.youControl = true;
    context.destinationZone = "grave";
    EXPECT_FALSE(rule->matches(spec, context)) << "#2269: sacrificed, zero toughness or the legend rule";
    context.destroyed = true; // a Destroy effect, lethal damage or deathtouch
    EXPECT_TRUE(rule->matches(spec, context));
    context.destinationZone = "hand"; // bounced, exiled or put into the command zone: not destroyed
    EXPECT_FALSE(rule->matches(spec, context));
    context.destinationZone = "rfg";
    EXPECT_FALSE(rule->matches(spec, context));
    context.destinationZone = "grave";
    context.facts.youControl = false;
    EXPECT_FALSE(rule->matches(spec, context));
    // ValidCauser$ Player.Opponent / Player.You is read (T8-738); any other causer word keeps its reason.
    EXPECT_TRUE(TriggerSpec::parse(ScriptAbility::parse("Mode$ Destroyed | ValidCauser$ Player.Opponent | "
                                                        "Execute$ TrigDraw"))
                    .unsupported.isEmpty());
    EXPECT_EQ(TriggerSpec::parse(ScriptAbility::parse("Mode$ Destroyed | ValidCauser$ Card.Other | "
                                                      "Execute$ TrigDraw"))
                  .unsupported,
              QStringList{"trigger-param:Destroyed.ValidCauser"});
    context.facts.youControl = true;
    TriggerSpec byOpponent = spec;
    byOpponent.causer = TriggerSpec::Causer::Opponent;
    EXPECT_FALSE(rule->matches(byOpponent, context)) << "no causer known";
    context.causerKnown = true;
    EXPECT_TRUE(rule->matches(byOpponent, context));
    context.causerIsYou = true;
    EXPECT_FALSE(rule->matches(byOpponent, context));
}

// T6 handler events: ManifestDread and SearchedLibrary are noted by the handler that performs the action.
TEST(ScriptSupport, ManifestDreadAndSearchedLibraryReadTheirEvents)
{
    auto spec = [](const QString &line) { return TriggerSpec::parse(ScriptAbility::parse(line)); };
    const TriggerSpec dread = spec("Mode$ ManifestDread | ValidPlayer$ You | Execute$ TrigDraw");
    EXPECT_TRUE(dread.supported()) << dread.unsupported.join(", ").toStdString();
    EXPECT_TRUE(dread.matches(TriggerSpec::Event::ManifestDread));
    EXPECT_EQ(dread.player, TriggerSpec::PlayerFilter::You);
    const TriggerSpec search = spec("Mode$ SearchedLibrary | ValidPlayer$ Player.Opponent | "
                                    "SearchOwnLibrary$ True | Execute$ TrigDraw");
    EXPECT_TRUE(search.supported()) << search.unsupported.join(", ").toStdString();
    EXPECT_TRUE(search.matches(TriggerSpec::Event::SearchedLibrary));
    EXPECT_EQ(search.player, TriggerSpec::PlayerFilter::Opponent);
    // SearchOwnLibrary$ False names a search of someone else's library: not read.
    EXPECT_EQ(spec("Mode$ SearchedLibrary | SearchOwnLibrary$ False | Execute$ TrigDraw").unsupported,
              QStringList{"trigger-param:SearchedLibrary.SearchOwnLibrary"});
}

// T6 handler events: ManaAdded is TapsForMana's other spelling, with Forge's names for the same parts.
TEST(ScriptSupport, ManaAddedReadsTheTapForManaEvent)
{
    const TriggerSpec added = TriggerSpec::parse(ScriptAbility::parse(
        "Mode$ ManaAdded | ValidSource$ Land | ValidSA$ SpellAbility.ManaAbility | Produced$ ChosenColor | "
        "Player$ You | Static$ True | Execute$ TrigMana"));
    EXPECT_TRUE(added.supported()) << added.unsupported.join(", ").toStdString();
    EXPECT_TRUE(added.matches(TriggerSpec::Event::TapsForMana));
    EXPECT_TRUE(added.staticMana);
    EXPECT_TRUE(added.producedChosen);
    EXPECT_EQ(added.player, TriggerSpec::PlayerFilter::You);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::TapsForMana);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.facts.typesKnown = true;
    context.facts.types = {"Land"};
    context.facts.youControl = true;
    context.produced = "G";
    context.sourceChosenColor = "Green";
    context.sourceChosenKnown = true;
    EXPECT_FALSE(rule->matches(added, context)); // Static$ True: added by the mana path, never offered
    const TriggerSpec any = TriggerSpec::parse(
        ScriptAbility::parse("Mode$ ManaAdded | ValidSource$ Land | Player$ You | Produced$ G | Execute$ TrigMana"));
    EXPECT_TRUE(any.supported()) << any.unsupported.join(", ").toStdString();
    EXPECT_TRUE(rule->matches(any, context));
    context.facts.youControl = false;
    EXPECT_FALSE(rule->matches(any, context)); // Player$ You
    context.facts.youControl = true;
    context.produced = "R";
    EXPECT_FALSE(rule->matches(any, context)); // Produced$ G
    // A non-mana ability that resolves a Mana effect is noted too (Caged Sun's second trigger); any other ValidSA$ is
    // not.
    EXPECT_TRUE(TriggerSpec::parse(ScriptAbility::parse("Mode$ ManaAdded | ValidSA$ SpellAbility.!ManaAbility | "
                                                        "Execute$ TrigMana"))
                    .supported());
    EXPECT_EQ(
        TriggerSpec::parse(ScriptAbility::parse("Mode$ ManaAdded | ValidSA$ Spell | Execute$ TrigMana")).unsupported,
        QStringList{"trigger-param:ManaAdded.ValidSA"});
}
