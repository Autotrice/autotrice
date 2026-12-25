/** @file t8_123_for_each_loop_bodies_validcards_test.cpp
 *  @brief T8-123: a RepeatEach loop body reads ValidCards$ (and the Separator$) that name the iteration's player or
 *         card instead of refusing the whole link. A pass over players frames its player as the remembered one, so
 *         `RememberedPlayerCtrl` / `RememberedPlayerOwn` / `Player.IsRemembered` are that player; a pass over cards
 *         frames its card as the remembered one (or, with UseImprinted$, the imprinted one), so `blockingRemembered`
 *         and `Imprinted` read it. Forms that read some other player or card of the chain stay manual.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

/// Every blocking reason of one made-up card, read through the same support check the coverage report uses.
QStringList reasonsOf(const QString &script)
{
    rules::CardScriptLibrary library;
    library.addScript(QStringLiteral("probe"), QStringLiteral("Name:Test Probe\nTypes:Sorcery\n") + script);
    const auto loaded = library.load(QStringLiteral("probe"));
    if (!loaded || loaded->faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    QStringList reasons;
    const rules::FaceSupport support = rules::checkSupport(loaded->faces.first());
    reasons.append(support.vetoReasons);
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.removeDuplicates();
    return reasons;
}

rules::RepeatEachPlan planFor(const QString &repeat, const QMap<QString, QString> &svars)
{
    return rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(repeat), svars);
}

const char *kPlayerPass = "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA\n";

QString playerPassBody(const QString &body)
{
    return QString::fromLatin1(kPlayerPass) + QStringLiteral("SVar:DBA:") + body + QLatin1Char('\n');
}

const char *kCardPass = "A:SP$ RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBA\n";

QString cardPassBody(const QString &body)
{
    return QString::fromLatin1(kCardPass) + QStringLiteral("SVar:DBA:") + body + QLatin1Char('\n');
}

} // namespace

TEST(T8_123ForEachLoopBodiesValidCards, PlayerPassReadsValidCardsOfTheIterationPlayer)
{
    // One form per API the mechanism covers: each handler matches ValidCards$ itself.
    const char *bodies[] = {
        "DB$ PumpAll | ValidCards$ Creature.RememberedPlayerCtrl | NumAtt$ 1 | NumDef$ 1",
        "DB$ DamageAll | ValidCards$ Creature.RememberedPlayerCtrl | NumDmg$ 2",
        "DB$ PutCounterAll | ValidCards$ Creature.RememberedPlayerCtrl | CounterType$ P1P1 | CounterNum$ 1",
        "DB$ SacrificeAll | ValidCards$ Creature.!IsRemembered",
        "DB$ TapAll | ValidCards$ Creature.RememberedPlayerCtrl",
        "DB$ ProtectionAll | ValidCards$ Creature.RememberedPlayerCtrl | Gains$ ChosenColor",
    };
    for (const char *body : bodies) {
        const QStringList reasons = reasonsOf(playerPassBody(QString::fromLatin1(body)));
        EXPECT_TRUE(reasons.isEmpty()) << body << ": " << reasons.join(",").toStdString();
    }
}

TEST(T8_123ForEachLoopBodiesValidCards, PlayerPassReadsTheSeparatorAsTheIterationPlayer)
{
    // The carried rule from T8-011: `Separator$ Remembered` is the player the pass is on.
    const auto plan = planFor(
        QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA"),
        {{QStringLiteral("DBA"), QStringLiteral("DB$ TwoPiles | Defined$ Remembered | Separator$ Remembered")}});
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_EQ(plan.chain.first().param(QStringLiteral("Separator")), QString::fromLatin1(rules::kRememberedPlayer));
}

TEST(T8_123ForEachLoopBodiesValidCards, TwoPilesValidCardsIsReadByTheHandler)
{
    // The TwoPiles handler reads ValidCards$ + Zone$ (T8-666), so Make an Example's and Stand or Fall's loop stands.
    for (const char *selector : {"Creature.RememberedPlayerCtrl", "Creature"}) {
        const QStringList reasons = reasonsOf(playerPassBody(
            QStringLiteral("DB$ TwoPiles | Defined$ Remembered | Separator$ Remembered | ValidCards$ %1 | Zone$ "
                           "Battlefield")
                .arg(QLatin1String(selector))));
        EXPECT_FALSE(reasons.contains(QStringLiteral("repeat:TwoPiles.ValidCards")))
            << selector << ": " << reasons.join(",").toStdString();
    }
}

TEST(T8_123ForEachLoopBodiesValidCards, CardPassReadsBlockingRemembered)
{
    // Tidal Flats: "creatures you control blocking that creature". The pass frames its card as the remembered one.
    const QStringList reasons =
        reasonsOf(cardPassBody(QStringLiteral("DB$ PumpAll | ValidCards$ Creature.blockingRemembered+YouCtrl | KW$ "
                                              "First Strike")));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8_123ForEachLoopBodiesValidCards, ImprintedValidCardsStaysManualUntilTheSelectorReadsIt)
{
    // Maelstrom Archangel Avatar: a random card with the mana cost of the imprinted (iteration) card. The pass frames
    // its own card (repeat_each.cpp), but the NameCard's own check still does not read `ManaCost=<reference>` in a
    // selector.
    const QStringList reasons = reasonsOf(QStringLiteral(
        "A:SP$ RepeatEach | RepeatCards$ Creature | UseImprinted$ True | RepeatSubAbility$ DBA\n"
        "SVar:DBA:DB$ NameCard | Defined$ You | AtRandom$ True | ValidCards$ Card.ManaCost=Imprinted\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("choose:name-validcards"))) << reasons.join(",").toStdString();
}

TEST(T8_123ForEachLoopBodiesValidCards, OtherChainStateInASelectorStaysManual)
{
    // A selector naming something the pass does not frame is not read: the reason keeps the link manual.
    const auto plan =
        planFor(QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA"),
                {{QStringLiteral("DBA"), QStringLiteral("DB$ PumpAll | ValidCards$ Creature.RememberedSourceCtrl")}});
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:PumpAll.ValidCards")))
        << plan.reasons.join(",").toStdString();
}

TEST(T8_123ForEachLoopBodiesValidCards, PlayerIsRememberedIsThePassPlayer)
{
    // Promise of Loyalty: `ControlledBy Player.IsRemembered` names the player the pass is on, which the body reader
    // writes as the `Remembered` controller reference ValidSelector reads (the resolver frames that player).
    const auto plan =
        planFor(QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA"),
                {{QStringLiteral("DBA"), QStringLiteral("DB$ SacrificeAll | ValidCards$ "
                                                        "Creature.!IsRemembered+ControlledBy Player.IsRemembered")}});
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_FALSE(plan.reasons.contains(QStringLiteral("repeat:SacrificeAll.ValidCards")))
        << plan.reasons.join(",").toStdString();
}

TEST(T8_123ForEachLoopBodiesValidCards, RememberWriteThatCopiesTheSetStaysManual)
{
    // Accepting a selector must not accept a write that copies the remembered set into the source.
    const auto plan = planFor(QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA"),
                              {{QStringLiteral("DBA"), QStringLiteral("DB$ Effect | RememberObjects$ Remembered")}});
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:Effect.RememberObjects")))
        << plan.reasons.join(",").toStdString();
}

TEST(T8_123ForEachLoopBodiesValidCards, InciteRebellionDealsDamagePerPlayer)
{
    // The real card, script and SVars as written: the player pass frames its player for both the selector and the
    // count.
    const QStringList reasons = reasonsOf(
        QStringLiteral("A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DmgEach | DamageMap$ True\n"
                       "SVar:DmgEach:DB$ DamageAll | ValidPlayers$ Remembered | ValidCards$ "
                       "Creature.RememberedPlayerCtrl | NumDmg$ X\n"
                       "SVar:X:Count$Valid Creature.RememberedPlayerCtrl\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8_123ForEachLoopBodiesValidCards, PhyresisOutbreakCountsPoisonGivenByItsOwnFirstLink)
{
    // The real card. The pump amount is worked out before the Poison link gives its counter, so an opponent at 0 poison
    // would get -0/-0 instead of -1/-1: it stays manual.
    const QStringList reasons = reasonsOf(
        QStringLiteral("A:SP$ Poison | Defined$ Opponent | Num$ 1 | SubAbility$ RepeatPlayers\n"
                       "SVar:RepeatPlayers:DB$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBDebuff\n"
                       "SVar:DBDebuff:DB$ PumpAll | ValidCards$ Creature.RememberedPlayerCtrl | NumAtt$ -X | NumDef$ "
                       "-X\n"
                       "SVar:X:PlayerCountRemembered$Counters.Poison\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("repeat:PumpAll.NumAtt.expr"))) << reasons.join(",").toStdString();
    EXPECT_TRUE(reasons.contains(QStringLiteral("repeat:PumpAll.NumDef.expr"))) << reasons.join(",").toStdString();
}
