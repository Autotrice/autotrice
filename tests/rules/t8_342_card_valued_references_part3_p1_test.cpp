/** @file t8_342_card_valued_references_part3_p1_test.cpp
 *  @brief T8-342 card-valued references, smaller keys (part 3, p1): player-subject Pump with protection from a
 *         chosen or targeted player, PutCounter on the tapped cost creature, Pump on a targeted spell's source.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList cardReasons(const QString &text)
{
    const CardScript script = CardScript::parse(text);
    QStringList all;
    for (const CardFace &face : script.faces) {
        const FaceSupport support = checkSupport(face);
        all += support.vetoReasons;
        for (const AbilitySupport &a : support.abilities) {
            all += a.reasons;
        }
    }
    return all;
}

QString joined(const QStringList &r)
{
    return r.join(QLatin1Char(','));
}

const char *kEon = R"(Name:Eon Frolicker
ManaCost:2 U U
Types:Creature Elemental Otter
PT:5/5
K:Flying
T:Mode$ ChangesZone | ValidCard$ Card.wasCastByYou+Self | Destination$ Battlefield | Execute$ DBAddTurn | TriggerDescription$ x
SVar:DBAddTurn:DB$ AddTurn | ValidTgts$ Opponent | NumTurns$ 1 | SubAbility$ DBPump
SVar:DBPump:DB$ Pump | Defined$ You | KW$ Protection:Player.PlayerUID_ChosenPlayerUID:ChosenPlayerName | DefinedKW$ TargetedPlayer | Duration$ UntilYourNextTurn | SubAbility$ DBPumpWalkers
SVar:DBPumpWalkers:DB$ Pump | Defined$ Valid Planeswalker.YouCtrl | KW$ Protection:Player.PlayerUID_ChosenPlayerUID:ChosenPlayerName | DefinedKW$ TargetedPlayer | Duration$ UntilYourNextTurn
)";

const char *kArchon = R"(Name:Guardian Archon
ManaCost:4 W W
Types:Creature Archon
PT:5/5
K:Flying
K:ETBReplacement:Other:ChooseP
SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Opponent | ChoiceTitle$ Choose an opponent | Secretly$ True
A:AB$ Pump | Cost$ RevealChosen<Player> | ValidTgts$ Permanent.YouCtrl | KW$ Protection:Player.PlayerUID_ChosenPlayerUID:ChosenPlayerName | DefinedKW$ ChosenPlayer | GameActivationLimit$ 1 | SubAbility$ DBPump
SVar:DBPump:DB$ Pump | Defined$ You | KW$ Protection:Player.PlayerUID_ChosenPlayerUID:ChosenPlayerName | DefinedKW$ ChosenPlayer | StackDescription$ None
)";

const char *kSwallow = R"(Name:Swallow Whole
ManaCost:W
Types:Sorcery
A:SP$ ChangeZone | Cost$ W tapXType<1/Creature> | ValidTgts$ Creature.tapped | Origin$ Battlefield | Destination$ Exile | SubAbility$ DBPutCounter
SVar:DBPutCounter:DB$ PutCounter | Defined$ Tapped | CounterType$ P1P1
)";

const char *kUnder = R"(Name:Undersimplify
ManaCost:1 U
Types:Instant
A:SP$ TargetOnly | TargetType$ Spell | TgtZone$ Stack | ValidTgts$ Card | SubAbility$ DBEffect
SVar:DBEffect:DB$ Pump | ConditionDefined$ Targeted | ConditionPresent$ Spell.Creature | ConditionZone$ Stack | Defined$ TargetedSource | PumpZone$ Stack | NumAtt$ -2 | Duration$ Perpetual | SubAbility$ DBCounter
SVar:DBCounter:DB$ Counter | Defined$ Targeted | UnlessCost$ 2 | UnlessPayer$ TargetedController
)";

} // namespace

TEST(T8_342CardValuedP1, EonFrolickerReadsClean)
{
    EXPECT_EQ(joined(cardReasons(QString::fromLatin1(kEon))).toStdString(), std::string());
}
TEST(T8_342CardValuedP1, GuardianArchonReadsClean)
{
    EXPECT_EQ(joined(cardReasons(QString::fromLatin1(kArchon))).toStdString(), std::string());
}
TEST(T8_342CardValuedP1, SwallowWholeReadsClean)
{
    EXPECT_EQ(joined(cardReasons(QString::fromLatin1(kSwallow))).toStdString(), std::string());
}
TEST(T8_342CardValuedP1, UndersimplifyReadsClean)
{
    EXPECT_EQ(joined(cardReasons(QString::fromLatin1(kUnder))).toStdString(), std::string());
}

TEST(T8_342CardValuedP1, PlayerPumpNeedsAPlayerNamingHint)
{
    EXPECT_TRUE(isPlayerKeywordPump(ScriptAbility::parse(
        QStringLiteral("DB$ Pump | Defined$ You | KW$ Protection:Player.PlayerUID_ChosenPlayerUID:ChosenPlayerName | "
                       "DefinedKW$ ChosenPlayer"))));
    // Without DefinedKW$ nobody is named, so the pump stays manual.
    EXPECT_FALSE(isPlayerKeywordPump(ScriptAbility::parse(
        QStringLiteral("DB$ Pump | Defined$ You | KW$ Protection:Player.PlayerUID_ChosenPlayerUID:ChosenPlayerName"))));
}

TEST(T8_342CardValuedP1, TappedAndTargetedSourceAreReadOnlyWhereTheServerActs)
{
    const DefinedSpec tapped = DefinedSpec::parse(QStringLiteral("Tapped"));
    EXPECT_EQ(tapped.kind, DefinedSpec::PaidTapped);
    EXPECT_TRUE(tapped.reasons(QStringLiteral("PutCounter"), false).isEmpty());
    EXPECT_FALSE(tapped.reasons(QStringLiteral("Draw"), false).isEmpty());
    const DefinedSpec source = DefinedSpec::parse(QStringLiteral("TargetedSource"));
    EXPECT_EQ(source.kind, DefinedSpec::Targeted);
    EXPECT_TRUE(source.reasons(QStringLiteral("Pump"), false).isEmpty());
    EXPECT_FALSE(source.reasons(QStringLiteral("Destroy"), false).isEmpty());
}
