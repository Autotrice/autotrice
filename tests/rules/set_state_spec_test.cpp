// Fixtures are made-up cards written in Forge script syntax.

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QMap>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/set_state_spec.h>

using namespace rules;

namespace
{
SetStateSpec parseLine(const QString &text)
{
    SetStateSpec spec;
    EXPECT_TRUE(SetStateSpec::parseAbility(nullptr, ScriptAbility::parse(text), spec));
    return spec;
}

const char *kTransformCard = "Name:Test Scout\n"
                             "ManaCost:1 W\n"
                             "Types:Creature Human Scout\n"
                             "PT:2/2\n"
                             "A:AB$ SetState | Cost$ 2 W | Defined$ Self | Mode$ Transform | SorcerySpeed$ True | "
                             "SpellDescription$ Transform CARDNAME.\n"
                             "AlternateMode:DoubleFaced\n"
                             "\n"
                             "ALTERNATE\n"
                             "\n"
                             "Name:Test Beast\n"
                             "ManaCost:no cost\n"
                             "Types:Creature Beast\n"
                             "PT:4/4\n"
                             "K:Trample\n";
} // namespace

TEST(SetStateSpec, ActivatedTransformSelf)
{
    const SetStateSpec s =
        parseLine("AB$ SetState | Cost$ 3 G | Defined$ Self | Mode$ Transform | SorcerySpeed$ True | "
                  "AILogic$ Always | SpellDescription$ Transform CARDNAME.");
    EXPECT_EQ(s.mode, SetStateSpec::Transform);
    EXPECT_EQ(s.target, SetStateSpec::Self);
    EXPECT_EQ(s.kind, "AB");
    EXPECT_TRUE(s.sorcerySpeed);
    EXPECT_EQ(s.cost.mana.manaValue(), 4);
    EXPECT_TRUE(s.isSupported()) << s.reasons.join(",").toStdString();
}

TEST(SetStateSpec, CostWithTapAndSacrifice)
{
    const SetStateSpec s = parseLine("AB$ SetState | Cost$ 5 T Sac<2/Creature> | Defined$ Self | Mode$ Transform");
    EXPECT_TRUE(s.cost.tap);
    ASSERT_NE(s.cost.part("Sac"), nullptr);
    EXPECT_TRUE(s.isSupported());
    EXPECT_FALSE(s.cost.isSupported()); // paying a Sac cost is a later slice; the spec itself is fine
}

TEST(SetStateSpec, DefinedDefaultsToSelf)
{
    const SetStateSpec s = parseLine("AB$ SetState | Cost$ U | Mode$ Transform");
    EXPECT_EQ(s.target, SetStateSpec::Self);
    EXPECT_TRUE(s.isSupported());
}

TEST(SetStateSpec, SubAbilityDbForm)
{
    const SetStateSpec s = parseLine("DB$ SetState | Defined$ Self | Mode$ Flip | SubAbility$ DBTap");
    EXPECT_EQ(s.kind, "DB");
    EXPECT_EQ(s.mode, SetStateSpec::Flip);
    EXPECT_EQ(s.subAbility, "DBTap");
    EXPECT_TRUE(s.cost.empty);
    EXPECT_TRUE(s.isSupported());
}

TEST(SetStateSpec, TargetedByDefinedAndValidTgts)
{
    const SetStateSpec a = parseLine("DB$ SetState | Defined$ Targeted | Mode$ TurnFaceUp");
    EXPECT_EQ(a.target, SetStateSpec::Targeted);
    EXPECT_EQ(a.mode, SetStateSpec::TurnFaceUp);
    EXPECT_TRUE(a.isSupported());
    const SetStateSpec b = parseLine("AB$ SetState | Cost$ T | ValidTgts$ Creature.YouCtrl | TgtPrompt$ Pick | "
                                     "Mode$ TurnFaceDown");
    EXPECT_EQ(b.target, SetStateSpec::Targeted);
    EXPECT_EQ(b.mode, SetStateSpec::TurnFaceDown);
    EXPECT_TRUE(b.isSupported()) << b.reasons.join(",").toStdString();
}

TEST(SetStateSpec, DefinedFormsTheResolverReadsAreSupported)
{
    const SetStateSpec s = parseLine("DB$ SetState | Defined$ Remembered | Mode$ Transform");
    EXPECT_EQ(s.target, SetStateSpec::Other);
    EXPECT_TRUE(s.isSupported());
    const SetStateSpec t = parseLine("DB$ SetState | Defined$ TriggeredCard | Mode$ Transform");
    EXPECT_EQ(t.target, SetStateSpec::Other);
    EXPECT_TRUE(t.isSupported());
}

TEST(SetStateSpec, OtherDefinedIsUnsupported)
{
    // Imprinted is readable since CHOSEN-STATE (#232); an unread form (You) stands in.
    const SetStateSpec s = parseLine("DB$ SetState | Defined$ You | Mode$ Transform");
    EXPECT_EQ(s.target, SetStateSpec::Other);
    EXPECT_FALSE(s.isSupported());
    EXPECT_TRUE(s.reasons.contains("defined:You"));
}

TEST(SetStateSpec, UnknownModeIsUnsupported)
{
    const SetStateSpec s = parseLine("DB$ SetState | Defined$ Self | Mode$ Fold");
    EXPECT_EQ(s.mode, SetStateSpec::UnknownMode);
    EXPECT_TRUE(s.reasons.contains("mode:Fold"));
    EXPECT_TRUE(parseLine("DB$ SetState | Defined$ Self").reasons.contains("mode:missing"));
}

TEST(SetStateSpec, PresentConditionSupported)
{
    const SetStateSpec s = parseLine("DB$ SetState | Defined$ Self | Mode$ Transform | "
                                     "ConditionPresent$ Creature.YouCtrl | ConditionCompare$ GE3");
    EXPECT_EQ(s.condition.present, "Creature.YouCtrl");
    EXPECT_EQ(s.condition.compare, "GE3");
    EXPECT_TRUE(s.isSupported()) << s.reasons.join(",").toStdString();
}

TEST(SetStateSpec, SvarConditionUnsupported)
{
    const SetStateSpec s = parseLine("DB$ SetState | Defined$ Self | Mode$ Transform | ConditionCheckSVar$ X | "
                                     "ConditionSVarCompare$ GE4");
    EXPECT_FALSE(s.isSupported());
    EXPECT_TRUE(s.reasons.contains("condition:CheckSVar"));
}

TEST(SetStateSpec, ZoneAndDefinedConditionsUnsupported)
{
    const SetStateSpec s = parseLine("DB$ SetState | Defined$ Self | Mode$ Transform | ConditionDefined$ Remembered | "
                                     "ConditionPresent$ Card | ConditionZone$ Graveyard");
    EXPECT_TRUE(s.reasons.contains("condition:Defined.Remembered"));
    EXPECT_TRUE(s.reasons.contains("condition:Zone.Graveyard"));
}

TEST(SetStateSpec, UnknownParamIsUnsupported)
{
    const SetStateSpec s = parseLine("DB$ SetState | Defined$ Self | Mode$ TurnFaceDown | FaceDownPower$ 2");
    EXPECT_TRUE(s.reasons.contains("param:SetState.FaceDownPower"));
}

TEST(SetStateSpec, SeveralTargetsAreReadWhenTheFaceCanCountThem)
{
    // t8-474: the handler turns every arrowed permanent over, so an integer bound is read.
    const SetStateSpec s = parseLine("AB$ SetState | Cost$ T | ValidTgts$ Creature | TargetMax$ 3 | Mode$ Transform");
    EXPECT_TRUE(s.isSupported()) << s.reasons.join(",").toStdString();
    // An amount is judged with the face's SVars: a count the server can read is fine ...
    CardFace face;
    face.svars.insert(QStringLiteral("X"), QStringLiteral("Count$Valid Creature"));
    SetStateSpec counted;
    EXPECT_TRUE(SetStateSpec::parseAbility(
        &face,
        ScriptAbility::parse("DB$ SetState | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ X | Mode$ TurnFaceDown"),
        counted));
    EXPECT_TRUE(counted.isSupported()) << counted.reasons.join(",").toStdString();
    // ... one it can't stays named.
    face.svars.insert(QStringLiteral("X"), QStringLiteral("Bad"));
    SetStateSpec bad;
    EXPECT_TRUE(SetStateSpec::parseAbility(
        &face, ScriptAbility::parse("DB$ SetState | ValidTgts$ Creature | TargetMax$ X | Mode$ TurnFaceDown"), bad));
    EXPECT_FALSE(bad.isSupported());
}

TEST(SetStateSpec, MeldAbility)
{
    const SetStateSpec s = parseLine("DB$ Meld | Name$ Test Colossus | Primary$ Test Left | Secondary$ Test Right");
    EXPECT_EQ(s.mode, SetStateSpec::Meld);
    EXPECT_EQ(s.meldName, "Test Colossus");
    EXPECT_EQ(s.meldPrimary, "Test Left");
    EXPECT_EQ(s.meldSecondary, "Test Right");
    EXPECT_TRUE(s.isSupported()) << s.reasons.join(",").toStdString();
    EXPECT_FALSE(parseLine("DB$ Meld | Name$ Only").isSupported());
}

TEST(SetStateSpec, OtherApiNotParsed)
{
    SetStateSpec s;
    EXPECT_FALSE(SetStateSpec::parseAbility(nullptr, ScriptAbility::parse("AB$ Draw | Cost$ T"), s));
    EXPECT_FALSE(SetStateSpec::parseAbility(nullptr, ScriptAbility(), s));
}

TEST(SetStateSpec, DayNightKeywords)
{
    CardFace f;
    f.keywords = {"Flying", "Daybound"};
    const DayNightKeywords k = DayNightKeywords::parse(f);
    EXPECT_TRUE(k.daybound);
    EXPECT_FALSE(k.nightbound);
    EXPECT_TRUE(k.any());
    f.keywords = {"Nightbound"};
    EXPECT_TRUE(DayNightKeywords::parse(f).nightbound);
    f.keywords = {"Flying"};
    EXPECT_FALSE(DayNightKeywords::parse(f).any());
}

TEST(CardStateChanges, TransformCardUsesFaceModel)
{
    const CardScript script = CardScript::parse(kTransformCard);
    const CardStateChanges c = CardStateChanges::parse(script);
    EXPECT_TRUE(c.layout.doubleFaced);
    EXPECT_EQ(c.layout.faceNames, (QStringList{"Test Scout", "Test Beast"}));
    ASSERT_EQ(c.abilities.size(), 1);
    EXPECT_EQ(c.faceIndex.at(0), 0);
    EXPECT_TRUE(c.isSupported()) << c.reasons().join(",").toStdString();
}

TEST(CardStateChanges, TriggerSvarAndDayNight)
{
    const CardScript script = CardScript::parse(
        "Name:Test Wolf\nTypes:Creature Wolf\nK:Daybound\nT:Mode$ Phase | Phase$ Upkeep | Execute$ TrigFlip\n"
        "SVar:TrigFlip:DB$ SetState | Defined$ Self | Mode$ Transform\nAlternateMode:DoubleFaced\n"
        "ALTERNATE\nName:Test Howler\nTypes:Creature Werewolf\nK:Nightbound\n");
    const CardStateChanges c = CardStateChanges::parse(script);
    EXPECT_TRUE(c.layout.daybound);
    EXPECT_TRUE(c.layout.nightbound);
    ASSERT_EQ(c.dayNight.size(), 2);
    EXPECT_TRUE(c.dayNight.at(0).daybound);
    EXPECT_TRUE(c.dayNight.at(1).nightbound);
    ASSERT_EQ(c.abilities.size(), 1);
    EXPECT_EQ(c.abilities.at(0).kind, "DB");
    EXPECT_TRUE(c.isSupported()) << c.reasons().join(",").toStdString();
}

TEST(CardStateChanges, ModalDoubleFacedCardTransforms)
{
    const CardScript script = CardScript::parse(
        "Name:Test Masked Hero\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
        "A:AB$ SetState | Cost$ 2 | Defined$ Self | Mode$ Transform\n"
        "AlternateMode:Modal\n\nALTERNATE\n\nName:Test Unmasked Hero\nManaCost:2 G\nTypes:Creature Spider\nPT:4/3\n");
    const CardStateChanges c = CardStateChanges::parse(script);
    EXPECT_TRUE(c.layout.doubleFaced);
    ASSERT_EQ(c.abilities.size(), 1);
    EXPECT_TRUE(c.isSupported()) << c.reasons().join(",").toStdString();
}

TEST(CardStateChanges, RealSpiderManModalTransformsAreSupported)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *file : {"g/gwen_stacy_ghost_spider.txt", "m/miles_morales_ultimate_spider_man.txt"}) {
        QFile f(folder + QLatin1Char('/') + QString::fromLatin1(file));
        ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << file;
        const CardStateChanges c = CardStateChanges::parse(CardScript::parse(QString::fromUtf8(f.readAll())));
        EXPECT_TRUE(c.layout.doubleFaced) << file;
        EXPECT_TRUE(c.isSupported()) << file << ": " << c.reasons().join(",").toStdString();
    }
}

TEST(CardStateChanges, TransformOnSingleFaceCardUnsupported)
{
    const CardScript script = CardScript::parse("Name:Test Oddity\nTypes:Creature\n"
                                                "A:AB$ SetState | Cost$ T | Defined$ Self | Mode$ Transform\n");
    const CardStateChanges c = CardStateChanges::parse(script);
    EXPECT_FALSE(c.isSupported());
    EXPECT_TRUE(c.reasons().contains("face:Transform.noDoubleFace"));
}

TEST(CardStateChanges, DayNightWithoutBackFaceUnsupported)
{
    const CardScript script = CardScript::parse("Name:Test Lone\nTypes:Creature\nK:Daybound\n");
    EXPECT_FALSE(CardStateChanges::parse(script).isSupported());
}

TEST(CardStateChanges, FlipCardLayout)
{
    const CardScript script = CardScript::parse(
        "Name:Test Monk\nTypes:Creature\nT:Mode$ DamageDone | Execute$ TrigFlip\n"
        "SVar:TrigFlip:DB$ SetState | Defined$ Self | Mode$ Flip\nAlternateMode:Flip\nALTERNATE\nName:Test Master\n");
    const CardStateChanges c = CardStateChanges::parse(script);
    EXPECT_TRUE(c.layout.flip);
    EXPECT_TRUE(c.isSupported());
}

TEST(CardStateChanges, MeldNeedsMeldLayout)
{
    const CardScript good = CardScript::parse("Name:Test Left\nTypes:Creature\n"
                                              "A:AB$ Meld | Cost$ 3 | Name$ Test Big | Primary$ Test Left | "
                                              "Secondary$ Test Right\nAlternateMode:Meld\n");
    EXPECT_TRUE(CardStateChanges::parse(good).isSupported());
    const CardScript bad = CardScript::parse("Name:Test Left\nTypes:Creature\n"
                                             "A:AB$ Meld | Cost$ 3 | Name$ Test Big | Primary$ Test Left | "
                                             "Secondary$ Test Right\n");
    EXPECT_TRUE(CardStateChanges::parse(bad).reasons().contains("face:Meld.noMeldFace"));
}

// Counts how many real scripts parse fully, per mode. Skipped without FORGE_CARDSFOLDER.
TEST(SetStateSpecCorpus, CountsPerMode)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to count real scripts";
    }
    QMap<QString, int> full, partial;
    QMap<QString, int> reasons;
    QDirIterator it(folder, {"*.txt"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile f(it.next());
        if (!f.open(QIODevice::ReadOnly)) {
            continue;
        }
        const CardStateChanges c = CardStateChanges::parse(CardScript::parse(QString::fromUtf8(f.readAll())));
        if (c.isEmpty()) {
            continue;
        }
        QSet<QString> modes;
        for (const SetStateSpec &a : c.abilities) {
            modes.insert(SetStateSpec::modeName(a.mode));
        }
        if (c.layout.daybound || c.layout.nightbound) {
            modes.insert("DayNight");
        }
        const bool ok = c.isSupported();
        for (const QString &m : modes) {
            (ok ? full : partial)[m]++;
        }
        for (const QString &r : c.reasons()) {
            reasons[r]++;
        }
    }
    for (const QString &m : QStringList(full.keys() + partial.keys())) {
        std::cout << m.toStdString() << ": full=" << full.value(m) << " unsupported=" << partial.value(m) << "\n";
    }
    for (auto r = reasons.begin(); r != reasons.end(); ++r) {
        std::cout << "  reason " << r.key().toStdString() << " x" << r.value() << "\n";
    }
}
