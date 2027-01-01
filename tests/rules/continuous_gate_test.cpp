/** @file continuous_gate_test.cpp
 *  @brief checkContinuous only calls a parser when the line carries that parser's key; the skipped call would have
 *         returned an empty result, so the gated path matches the ungated one.
 *  @ingroup Tests
 */

#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/block_count_grant.h>
#include <libcockatrice/rules/cant_target.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/goad_static.h>
#include <libcockatrice/rules/hand_size_static.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/lose_abilities.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/statics/static_checks.h>
#include <libcockatrice/rules/untap_other_static.h>
#include <libcockatrice/rules/vote_static.h>

using namespace rules;

namespace
{

QStringList reasonsFor(const QString &line)
{
    CardFace face;
    QStringList reasons;
    statics::checkContinuous(face, ScriptAbility::parse(line), reasons);
    return reasons;
}

const QStringList kLines = {
    "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1",
    "Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying",
    "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddKeyword$ Trample",
    "Mode$ Continuous | Affected$ Creature | RemoveKeyword$ Trample",
    "Mode$ Continuous | Affected$ Land | AddType$ Swamp | RemoveLandTypes$ True",
    "Mode$ Continuous | Affected$ Card.Self | SetColor$ Red",
    "Mode$ Continuous | Affected$ Card.Self | SetName$ Foo",
    "Mode$ Continuous | Affected$ You | SetMaxHandSize$ Unlimited",
    "Mode$ Continuous | Affected$ You | AdditionalVote$ 1",
    "Mode$ Continuous | Affected$ Creature | Goad$ True",
    "Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True",
    "Mode$ Continuous | Affected$ Creature.Self | CanBlockAmount$ 2",
    "Mode$ Continuous | Affected$ Creature.Self | DontUntap$ True",
    "Mode$ Continuous | Affected$ Card.Self | AddHiddenKeyword$ CARDNAME doesn't untap during your next untap step.",
    "Mode$ Continuous | Affected$ Creature | GainsAbilitiesOf$ Creature.Other",
    "Mode$ Continuous | Affected$ Creature | Bogus$ x",
    "Mode$ Continuous | Affected$ Card.Self | Description$ Nothing here.",
    "Mode$ Continuous | AffectedDefined$ Enchanted | GainControl$ You",
};

bool hasAny(const ScriptAbility &line, std::initializer_list<const char *> keys)
{
    for (const char *key : keys) {
        if (line.has(QLatin1String(key))) {
            return true;
        }
    }
    return false;
}

} // namespace

// Every parser the gate covers returns an empty result for a line without its key: skipping it changes nothing.
TEST(ContinuousGate, SkippedParsersWouldHaveReturnedNothing)
{
    const QMap<QString, QString> svars;
    for (const QString &text : kLines) {
        const ScriptAbility line = ScriptAbility::parse(text);
        SCOPED_TRACE(text.toStdString());
        if (!hasAny(line, {"AddPower", "AddToughness", "SetPower", "SetToughness"})) {
            const PtStatic pt = PtStatic::parse(line, svars);
            EXPECT_EQ(pt.kind, PtStatic::None);
            EXPECT_TRUE(pt.reasons.isEmpty());
        }
        if (!line.has(QStringLiteral("SetColor"))) {
            EXPECT_FALSE(ColorStatic::parse(line, svars).present);
        }
        if (!line.has(QStringLiteral("AddKeyword"))) {
            EXPECT_FALSE(KeywordGrant::parse(line, svars, true).present);
            EXPECT_FALSE(PlayerKeywordStatic::parse(line).present);
            EXPECT_FALSE(PlayerUntapAdjust::parse(line).present);
            EXPECT_FALSE(LibraryPlotGrant::parse(line).present);
            if (!line.has(QStringLiteral("AddHiddenKeyword"))) {
                EXPECT_FALSE(ZoneKeywordGrant::parse(line, svars).present);
            }
        }
        if (!hasAny(line, {"AddHiddenKeyword", "DontUntap"})) {
            EXPECT_FALSE(UntapHoldStatic::parse(line, svars).present);
        }
        if (!hasAny(line, {"SetMaxHandSize", "RaiseMaxHandSize"})) {
            EXPECT_EQ(HandSizeStatic::parse(line, svars).kind, HandSizeStatic::None);
        }
        if (!hasAny(line, {"AdditionalVote", "AdditionalOptionalVote"})) {
            EXPECT_FALSE(VoteStatic::parse(line).present);
        }
        if (!line.has(QStringLiteral("SetName"))) {
            EXPECT_FALSE(NameStatic::parse(line).present);
        }
        if (!hasAny(line, {"RemoveKeyword", "CantHaveKeyword"})) {
            EXPECT_FALSE(KeywordRemoval::parse(line).present);
        }
        if (!line.has(QStringLiteral("Goad"))) {
            EXPECT_FALSE(GoadStatic::parse(line, svars).present);
        }
        if (!line.has(QStringLiteral("RemoveAllAbilities"))) {
            EXPECT_FALSE(LoseAbilitiesStatic::parse(line, svars, true).present);
        }
        if (!hasAny(line, {"CanBlockAmount", "CanBlockAny"})) {
            EXPECT_FALSE(BlockCountGrant::parse(line, svars).present);
        }
        if (!hasAny(line, {"GainsAbilitiesOf", "GainsAbilitiesOfDefined", "GainsTriggerAbsOf"})) {
            EXPECT_FALSE(GainedAbilities::parse(line, CardFace{}).present);
        }
        if (!TypeGrant::isOn(line)) {
            EXPECT_FALSE(TypeGrant::parse(line, svars).present);
        }
    }
}

// The supported lines stay supported and a line with an unread key still names it, through the gated path.
TEST(ContinuousGate, MixedLinesKeepTheirVerdict)
{
    EXPECT_TRUE(reasonsFor(kLines[0]).isEmpty());
    EXPECT_TRUE(reasonsFor(kLines[1]).isEmpty()) << reasonsFor(kLines[1]).join(',').toStdString();
    EXPECT_TRUE(reasonsFor(kLines[3]).isEmpty()) << reasonsFor(kLines[3]).join(',').toStdString();
    EXPECT_TRUE(reasonsFor(kLines[5]).isEmpty()) << reasonsFor(kLines[5]).join(',').toStdString();
    EXPECT_TRUE(reasonsFor(kLines[9]).isEmpty()) << reasonsFor(kLines[9]).join(',').toStdString();
    EXPECT_TRUE(reasonsFor(kLines[10]).isEmpty()) << reasonsFor(kLines[10]).join(',').toStdString();
    EXPECT_TRUE(reasonsFor(kLines[16]).isEmpty()) << reasonsFor(kLines[16]).join(',').toStdString();
    EXPECT_FALSE(reasonsFor(kLines[15]).isEmpty());
    EXPECT_TRUE(reasonsFor(kLines[15]).join(',').contains(QStringLiteral("Bogus")));
}

// Real card scripts: Glorious Anthem (P/T), Blood Moon (type grant).
TEST(ContinuousGate, RealCardSpotCheck)
{
    const QString anthem = QStringLiteral(
        "Name:Glorious Anthem\nManaCost:1 W W\nTypes:Enchantment\n"
        "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1 | Description$ Creatures you "
        "control get +1/+1.\n");
    EXPECT_TRUE(checkSupport(CardScript::parse(anthem).faces[0]).vetoReasons.isEmpty());

    const QString bloodMoon = QStringLiteral(
        "Name:Blood Moon\nManaCost:2 R\nTypes:Enchantment\n"
        "S:Mode$ Continuous | Affected$ Land.nonBasic | RemoveLandTypes$ True | AddType$ Mountain | Description$ "
        "Nonbasic lands are Mountains.\n");
    const QStringList blood = checkSupport(CardScript::parse(bloodMoon).faces[0]).vetoReasons;
    EXPECT_TRUE(blood.isEmpty()) << blood.join(',').toStdString();
}

// Unsupported values still reach their parser through the gate and are named exactly as before.
TEST(ContinuousGate, UnsupportedValuesStillNamedByTheirParser)
{
    const QList<QPair<QString, QString>> golden = {
        {"Goad$ False", "static-param:Continuous.Goad"},
        {"RemoveAllAbilities$ Bogus", "static-param:Continuous.RemoveAllAbilities"},
        {"SetColor$ Bogus", "color:Bogus"},
        {"CanBlockAmount$ Bogus", "static-param:Continuous.CanBlockAmount"},
        {"SetMaxHandSize$ Bogus", "hand-size:amount.Bogus,affected:Creature"},
        {"AdditionalVote$ Bogus", "static-param:Continuous.AdditionalVote,affected:Creature"},
        {"RemoveKeyword$ Bogus", "keyword:Bogus,static-param:Continuous.RemoveKeyword"},
        {"AddKeyword$ Bogus", "keyword:Bogus"},
    };
    for (const auto &[extra, expected] : golden) {
        const QString line = QStringLiteral("Mode$ Continuous | Affected$ Creature | ") + extra;
        EXPECT_EQ(reasonsFor(line).join(','), expected) << extra.toStdString();
    }
}
