// t5a-repeateach-own-params: the RepeatEach header parameters that don't change what the repeat runs are read,
// and the ones that pick a different loop set stay manual with their reason. Scripts are made-up cards unless
// they are the real shapes quoted from Forge.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

RepeatEachPlan planFor(const QString &header, const QMap<QString, QString> &svars = {})
{
    QMap<QString, QString> all{{"DBA", "DB$ Draw | Defined$ You | NumCards$ 1"}};
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        all.insert(it.key(), it.value());
    }
    return RepeatEachPlan::parse(
        ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | %1 | RepeatSubAbility$ DBA").arg(header)), all);
}

bool reasonContains(const QStringList &reasons, const QString &part)
{
    for (const QString &reason : reasons) {
        if (reason.contains(part)) {
            return true;
        }
    }
    return false;
}

FaceSupport supportOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

} // namespace

TEST(RepeatEachOwnParams, RepeatCardsReadsTheLibraryAndExile)
{
    // Zone$ names server zones: the resolver looks the zone up on each player, so Library and Exile are ordinary
    // zones once they are spelled as the server names them.
    const RepeatEachPlan library = planFor(QStringLiteral("RepeatCards$ Creature | Zone$ Library"));
    EXPECT_TRUE(library.isSupported()) << library.reasons.join(",").toStdString();
    EXPECT_EQ(library.zones, QStringList{QStringLiteral("deck")});
    const RepeatEachPlan exile = planFor(QStringLiteral("RepeatCards$ Creature | Zone$ Exile"));
    EXPECT_TRUE(exile.isSupported()) << exile.reasons.join(",").toStdString();
    EXPECT_EQ(exile.zones, QStringList{QStringLiteral("rfg")});
    const RepeatEachPlan battlefield = planFor(QStringLiteral("RepeatCards$ Creature"));
    EXPECT_TRUE(battlefield.isSupported());
    EXPECT_EQ(battlefield.zones, QStringList{QStringLiteral("table")});
}

TEST(RepeatEachOwnParams, UnknownRepeatZoneStaysManual)
{
    for (const char *zone : {"Ante", "Nonsense", "Graveyard,Nonsense"}) {
        const RepeatEachPlan plan =
            planFor(QStringLiteral("RepeatCards$ Creature | Zone$ %1").arg(QLatin1String(zone)));
        EXPECT_FALSE(plan.isSupported()) << zone;
        EXPECT_EQ(plan.reasons, QStringList{QStringLiteral("param:RepeatEach.Zone:%1").arg(QLatin1String(zone))});
    }
    // The sideboard is a zone the server has, so it is read (#2580).
    const RepeatEachPlan sideboard = planFor(QStringLiteral("RepeatCards$ Creature | Zone$ Sideboard"));
    EXPECT_TRUE(sideboard.isSupported()) << sideboard.reasons.join(",").toStdString();
    EXPECT_EQ(sideboard.zones, QStringList{QStringLiteral("sb")});
}

TEST(RepeatEachOwnParams, SeveralZonesAtOnceScanEachZone)
{
    // Forge reads a comma separated zone list: the resolver scans each zone in turn (Scythe Specter's discard).
    const RepeatEachPlan plan =
        planFor(QStringLiteral("RepeatCards$ Creature | Zone$ Battlefield,Graveyard,Exile,Library,Hand"));
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_EQ(plan.zones, (QStringList{QStringLiteral("table"), QStringLiteral("grave"), QStringLiteral("rfg"),
                                       QStringLiteral("deck"), QStringLiteral("hand")}));
    // The zones don't hide a selector nothing reads: that alone keeps the loop manual.
    const RepeatEachPlan noted = planFor(QStringLiteral("RepeatCards$ Card.Noted | Zone$ Battlefield,Graveyard"));
    EXPECT_FALSE(noted.isSupported());
    EXPECT_EQ(noted.reasons, QStringList{QStringLiteral("valid:Noted")});
}

TEST(RepeatEachOwnParams, IsCurseAndPrecostDescAreText)
{
    // Forge's RepeatEachEffect reads neither: IsCurse is a marker on the card and PrecostDesc is the cost's display
    // text. They change nothing about the loop.
    const RepeatEachPlan plan =
        planFor(QStringLiteral("RepeatPlayers$ Player | IsCurse$ True | PrecostDesc$ Formidable -"));
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(RepeatEachOwnParams, RepeatOptionalMessageAloneIsText)
{
    const RepeatEachPlan text = planFor(QStringLiteral("RepeatPlayers$ Player | RepeatOptionalMessage$ Pick?"));
    EXPECT_TRUE(text.isSupported()) << text.reasons.join(",").toStdString();
    // On a player loop, the flag asks each player in turn (#2700).
    const RepeatEachPlan optional =
        planFor(QStringLiteral("RepeatPlayers$ Player | RepeatOptionalForEachPlayer$ True | "
                               "RepeatOptionalMessage$ Pick?"));
    EXPECT_TRUE(optional.isSupported()) << optional.reasons.join(",").toStdString();
    EXPECT_TRUE(optional.optionalForEachPlayer);
    // On a card loop or with an unrecognized value, RepeatOptionalForEachPlayer stays manual.
    const RepeatEachPlan cardLoop =
        planFor(QStringLiteral("RepeatCards$ Creature | RepeatOptionalForEachPlayer$ True"));
    EXPECT_FALSE(cardLoop.isSupported());
    EXPECT_TRUE(reasonContains(cardLoop.reasons, QStringLiteral("param:RepeatEach.RepeatOptionalForEachPlayer")))
        << cardLoop.reasons.join(",").toStdString();
    const RepeatEachPlan bogus = planFor(QStringLiteral("RepeatPlayers$ Player | RepeatOptionalForEachPlayer$ Bogus"));
    EXPECT_FALSE(bogus.isSupported());
    EXPECT_TRUE(reasonContains(bogus.reasons, QStringLiteral("param:RepeatEach.RepeatOptionalForEachPlayer:Bogus")))
        << bogus.reasons.join(",").toStdString();
}

TEST(RepeatEachOwnParams, PrecostDescIsTheOnlyBlockerOfTheShamanScript)
{
    // The real card: the gate is a plain CheckSVar and the chain counts each iteration player's creatures.
    const FaceSupport s =
        supportOf("AB$ RepeatEach | Cost$ 9 G G T | PrecostDesc$ Formidable - | CheckSVar$ FormidableTest | "
                  "SVarCompare$ GE8 | RepeatPlayers$ Player | RepeatSubAbility$ DBSetLife",
                  "SVar:FormidableTest:Count$Valid Creature.YouCtrl$CardPower\n"
                  "SVar:DBSetLife:DB$ SetLife | Defined$ Player.IsRemembered | LifeAmount$ X\n"
                  "SVar:X:Count$Valid Creature.RememberedPlayerCtrl\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(RepeatEachOwnParams, AReadableGateDoesNotHideAnUnreadableBody)
{
    // The gate is read by the shared pass; the chain the loop runs is still checked and keeps the line manual.
    const FaceSupport s = supportOf("AB$ RepeatEach | Cost$ T | CheckSVar$ X | SVarCompare$ GE8 | "
                                    "RepeatPlayers$ Player | RepeatSubAbility$ DBBad",
                                    "SVar:X:Count$Valid Creature.YouCtrl\n"
                                    "SVar:DBBad:DB$ NoSuchEffect | Defined$ You\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_FALSE(s.abilities[0].reasons.contains(QStringLiteral("param:RepeatEach.CheckSVar")))
        << s.abilities[0].reasons.join(",").toStdString();
}

TEST(RepeatEachOwnParams, RepeatPlayersFormsOutsideTheTwoGroupsStayManual)
{
    // Forge reads RepeatPlayers through its generic defined-player reader; the resolver here repeats over the
    // table's players (Player), the caster's opponents (Opponent), the caster (You) and the few forms of the next test
    // only, so every other form names a set the rules layer can't hand it. `LTX` needs the face's X, missing here.
    // (The targeted forms are read since #3799, the imprinted cards' owners since #4321.)
    for (const char *form : {"RememberedController", "ImprintedController", ".Chosen", "Player.HasCardsInHand_Card_LTX",
                             "OppNonRememberedController", "TriggeredAttackedTarget"}) {
        const RepeatEachPlan plan = planFor(QStringLiteral("RepeatPlayers$ %1").arg(QString::fromLatin1(form)));
        EXPECT_FALSE(plan.isSupported()) << form;
        EXPECT_TRUE(reasonContains(plan.reasons, QStringLiteral("param:RepeatEach.RepeatPlayers:")))
            << form << ": " << plan.reasons.join(",").toStdString();
    }
}

TEST(RepeatEachOwnParams, ImprintedOwnerWaitsForTheImprintingLinks)
{
    const RepeatEachPlan plan = planFor(QStringLiteral("RepeatPlayers$ ImprintedOwner"));
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.deferred);
    EXPECT_TRUE(plan.fromImprintedOwners);
}

TEST(RepeatEachOwnParams, AlliesOtherDefendersLostLifeAndYourTeamAreRead)
{
    const QList<QPair<const char *, RepeatEachPlan::Who>> forms = {
        {"Player.Allies", RepeatEachPlan::Who::Allies},
        {"OppNonTriggeredDefender", RepeatEachPlan::Who::OpponentsExceptDefender},
        {"Opponent.LostLifeThisTurn", RepeatEachPlan::Who::Spec},
        {"Player.YourTeam", RepeatEachPlan::Who::You}, // no teams: the caster alone
        {"NonOpponent", RepeatEachPlan::Who::You},     // Organ Harvest: no teams, the caster alone
    };
    for (const auto &[form, who] : forms) {
        const RepeatEachPlan plan = planFor(QStringLiteral("RepeatPlayers$ %1").arg(QString::fromLatin1(form)));
        EXPECT_FALSE(reasonContains(plan.reasons, QStringLiteral("param:RepeatEach.RepeatPlayers:")))
            << form << ": " << plan.reasons.join(",").toStdString();
        EXPECT_EQ(plan.who, who) << form;
    }
}

TEST(RepeatEachOwnParams, RepeatPlayersYouIsOnePassForTheCaster)
{
    // Mob Verdict: "For each vote you received, draw a card."
    const RepeatEachPlan plan = planFor(QStringLiteral("RepeatPlayers$ You"));
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_EQ(plan.over, RepeatEachPlan::Over::Players);
    EXPECT_EQ(plan.who, RepeatEachPlan::Who::You);
}

TEST(RepeatEachOwnParams, AmountFromVotesOverPlayersNeedsAnEarlierVoteForPlayers)
{
    const RepeatEachPlan plan = planFor(QStringLiteral("RepeatPlayers$ Player | AmountFromVotes$ True"));
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.amountFromVotes);

    const char *loop = "SVar:R:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ P | AmountFromVotes$ True\n"
                       "SVar:P:DB$ Draw | Defined$ Remembered | NumCards$ Votes\n";
    const FaceSupport voted =
        supportOf("SP$ Vote | Defined$ Player | VotePlayer$ Player | StoreVoteNum$ True | SubAbility$ R", loop);
    ASSERT_FALSE(voted.abilities.isEmpty());
    EXPECT_TRUE(voted.abilities[0].supported) << voted.abilities[0].reasons.join(",").toStdString();
    // Nothing voted for players before this loop, so there are no counts to read.
    const FaceSupport unvoted = supportOf("SP$ Draw | SubAbility$ R", loop);
    ASSERT_FALSE(unvoted.abilities.isEmpty());
    EXPECT_TRUE(unvoted.abilities[0].reasons.contains(QStringLiteral("param:RepeatEach.AmountFromVotes")))
        << unvoted.abilities[0].reasons.join(",").toStdString();
}

TEST(RepeatEachOwnParams, MissingRepeatPlayersStaysManual)
{
    // #2514: RepeatTypesFrom$ is its own loop source, so no player group is missing; a pool it cannot read keeps the
    // link manual with that pool's reason.
    const RepeatEachPlan plan = planFor(QStringLiteral("RepeatTypesFrom$ Card"));
    EXPECT_FALSE(plan.isSupported());
    EXPECT_FALSE(reasonContains(plan.reasons, QStringLiteral("param:RepeatEach.RepeatPlayers:missing")))
        << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("param:RepeatEach.RepeatTypesFrom:Card")))
        << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(reasonContains(plan.reasons, QStringLiteral("param:RepeatEach.RepeatTypesFrom")))
        << plan.reasons.join(",").toStdString();
}

TEST(RepeatEachOwnParams, LoopChangingHeaderParamsStayManual)
{
    for (const char *header :
         {"RepeatPlayers$ Player | RepeatTypesFrom$ Card", "RepeatPlayers$ Player | RepeatTargeted$ True",
          "RepeatCards$ Creature | AmountFromVotes$ True", "RepeatPlayers$ Player | NextTurnForEachPlayer$ True",
          "RepeatPlayers$ Player | LoseLifeMap$ True", "RepeatPlayers$ Player | RepeatSpellAbilities$ Spell.OppCtrl"}) {
        const RepeatEachPlan plan = planFor(QString::fromLatin1(header));
        EXPECT_FALSE(plan.isSupported()) << header;
    }
    // One question to the caster before the first pass is read since #3168.
    const RepeatEachPlan may =
        planFor(QStringLiteral("RepeatPlayers$ Player | Optional$ True | OptionPrompt$ Clone them?"));
    EXPECT_TRUE(may.isSupported()) << may.reasons.join(",").toStdString();
}

TEST(RepeatEachOwnParams, NestedRepeatEachStaysManual)
{
    const RepeatEachPlan plan = RepeatEachPlan::parse(
        ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBNest")),
        {{QStringLiteral("DBNest"),
          QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDraw")},
         {QStringLiteral("DBDraw"), QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 1")}});
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("param:RepeatEach.nested")))
        << plan.reasons.join(",").toStdString();
}

TEST(RepeatEachOwnParams, DefinedCardsFormsTheIterationCanNotNameStayManual)
{
    // #2173 plans DefinedCards$ ChosenCard over the cards an earlier ChooseCard of the chain chose.
    const RepeatEachPlan chosen = planFor(QStringLiteral("DefinedCards$ ChosenCard"));
    EXPECT_TRUE(chosen.isSupported()) << chosen.reasons.join(",").toStdString();
    EXPECT_TRUE(chosen.fromChosen);
    // Remembered cards as they last were, and those of a type, are read since #3223.
    for (const char *defined : {"RememberedLKI", "Remembered.Plains"}) {
        const RepeatEachPlan plan = planFor(QStringLiteral("DefinedCards$ %1").arg(QString::fromLatin1(defined)));
        EXPECT_TRUE(plan.isSupported()) << defined << ": " << plan.reasons.join(",").toStdString();
    }
    for (const char *defined : {"RememberedCard", "DirectRemembered.Land"}) {
        const RepeatEachPlan plan = planFor(QStringLiteral("DefinedCards$ %1").arg(QString::fromLatin1(defined)));
        EXPECT_FALSE(plan.isSupported()) << defined;
        EXPECT_TRUE(reasonContains(plan.reasons, QStringLiteral("param:RepeatEach.DefinedCards:")))
            << defined << ": " << plan.reasons.join(",").toStdString();
    }
}

TEST(RepeatEachOwnParams, FlowSpecDoesNotRejectFlowNeutralHeaderParams)
{
    // UseImprinted changes what the sub-ability reads, and RepeatOptionalMessage is its question's text: neither
    // changes which sub-abilities run, which is all FlowSpec models.
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:Test\nTypes:Sorcery\n"
                                         "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDraw | "
                                         "UseImprinted$ True | RepeatOptionalMessage$ Pick?\n"
                                         "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"))
            .faces[0];
    FlowSpec spec;
    ASSERT_TRUE(FlowSpec::parse(face, face.abilities.value(0), spec));
    EXPECT_EQ(spec.kind, FlowSpec::Kind::RepeatEach);
    EXPECT_TRUE(spec.isSupported()) << spec.reasons.join(",").toStdString();
}
