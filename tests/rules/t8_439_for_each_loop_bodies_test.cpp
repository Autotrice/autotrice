/** @file t8_439_for_each_loop_bodies_test.cpp
 *  @brief T8-439: a RepeatEach loop body whose amount names the iteration's subject is left to the resolver, which
 *         reads it while the pass runs (the pass frame supplies the remembered player or card), instead of being
 *         refused when the plan cannot bake it. Covers Baki's Curse, Builder's Bane, Searing Rays and Olórin's Searing
 *         Light, and the shapes that stay manual.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

/// Every blocking reason of one card script, read through the same support check the coverage report uses.
QStringList reasonsOf(const QString &script)
{
    rules::CardScriptLibrary library;
    library.addScript(QStringLiteral("probe"), script);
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

/// The real scripts, trimmed to the lines the rules reader needs.
const QList<QPair<QString, QString>> &cards()
{
    static const QList<QPair<QString, QString>> all = {
        {QStringLiteral("Baki's Curse"),
         QStringLiteral("Name:Baki's Curse\nManaCost:2 U U\nTypes:Sorcery\n"
                        "A:SP$ RepeatEach | RepeatCards$ Creature | Zone$ Battlefield | RepeatSubAbility$ DBDmg | "
                        "DamageMap$ True | SpellDescription$ CARDNAME deals 2 damage to each creature for each Aura "
                        "attached to that creature.\n"
                        "SVar:DBDmg:DB$ DealDamage | Defined$ Remembered | NumDmg$ X\n"
                        "SVar:X:Count$Valid Aura.AttachedTo Creature.IsRemembered/Times.2\n")},
        {QStringLiteral("Builder's Bane"),
         QStringLiteral(
             "Name:Builder's Bane\nManaCost:X X R\nTypes:Sorcery\n"
             "A:SP$ Destroy | ValidTgts$ Artifact | TargetMin$ 0 | TargetMax$ MaxTgt | RememberTargets$ True | "
             "SubAbility$ DBRepeat | StackDescription$ SpellDescription | SpellDescription$ Destroy X target "
             "artifacts. CARDNAME deals damage to each player equal to the number of artifacts they controlled "
             "that were put into a graveyard this way.\n"
             "SVar:MaxTgt:Count$Valid Artifact\n"
             "SVar:X:TargetedObjects$Amount\n"
             "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDmg | SubAbility$ "
             "DBCleanup | DamageMap$ True\n"
             "SVar:DBDmg:DB$ DealDamage | Defined$ Player.IsRemembered | NumDmg$ Y\n"
             "SVar:Y:Count$ValidGraveyard Artifact.IsRemembered+RememberedPlayerCtrl\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")},
        {QStringLiteral("Ezuri's Predation"),
         QStringLiteral(
             "Name:Ezuri's Predation\nManaCost:5 G G G\nTypes:Sorcery\n"
             "A:SP$ RepeatEach | RepeatCards$ Creature.OppCtrl | ChooseOrder$ True | UseImprinted$ True | "
             "RepeatSubAbility$ DBToken | ChangeZoneTable$ True | SpellDescription$ For each creature your "
             "opponents control, create a 4/4 green Phyrexian Beast creature token. Each of those Beasts fights "
             "a different one of those creatures.\n"
             "SVar:DBToken:DB$ Token | TokenScript$ g_4_4_phyrexian_beast | TokenOwner$ You | RememberTokens$ True "
             "| SubAbility$ DBFight\n"
             "SVar:DBFight:DB$ Fight | Defined$ Imprinted & Remembered | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")},
        {QStringLiteral("Grothama, All-Devouring"),
         QStringLiteral(
             "Name:Grothama, All-Devouring\nManaCost:3 G G\nTypes:Legendary Creature Wurm\nPT:10/8\n"
             "S:Mode$ Continuous | Affected$ Creature.Other | AddTrigger$ GrothamaAttack | AddSVar$ HasAttackEffect "
             "| Description$ Other creatures have \"Whenever this creature attacks, you may have it fight "
             "CARDNAME.\"\n"
             "SVar:GrothamaAttack:Mode$ Attacks | ValidCard$ Card.Self | Execute$ GrothamaFight | OptionalDecider$ "
             "You | TriggerDescription$ Whenever this creature attacks, ABILITY.\n"
             "SVar:GrothamaFight:DB$ Fight | Defined$ TriggeredAttackerLKICopy & OriginalHost | AILogic$ Grothama | "
             "SpellDescription$ You may have it fight ORIGINALHOST.\n"
             "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ "
             "TrigRepeat | TriggerDescription$ When NICKNAME leaves the battlefield, each player draws cards "
             "equal to the amount of damage dealt to NICKNAME this turn by sources they controlled.\n"
             "SVar:TrigRepeat:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ TrigDraw\n"
             "SVar:TrigDraw:DB$ Draw | Defined$ Remembered | NumCards$ X\n"
             "SVar:X:TriggeredCard$TotalDamageThisTurn Card.RememberedPlayerCtrl\n"
             "SVar:HasAttackEffect:TRUE\n")},
        {QStringLiteral("Olórin's Searing Light"),
         QStringLiteral(
             "Name:Olórin's Searing Light\nManaCost:2 R W\nTypes:Instant\n"
             "A:SP$ RepeatEach | RepeatPlayers$ Player.Opponent | RepeatSubAbility$ DBChooseCard | SubAbility$ "
             "DBExile | SpellDescription$ Each opponent exiles a creature with the greatest power among creatures "
             "that player controls. Spell mastery — If there are two or more instant and/or sorcery cards in your "
             "graveyard, CARDNAME deals damage to each opponent equal to the power of the creature they exiled.\n"
             "SVar:DBChooseCard:DB$ ChooseCard | Defined$ Player.IsRemembered | Choices$ "
             "Creature.greatestPowerControlledByRemembered | ChoiceTitle$ Choose a creature you control with the "
             "greatest power | Mandatory$ True | RememberChosen$ True\n"
             "SVar:DBExile:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Battlefield | Destination$ "
             "Exile | ForgetOtherRemembered$ True | RememberLKI$ True | SubAbility$ RepeatBis | StackDescription$ "
             "Each opponent exiles a creature with the greatest power among creatures that player controls.\n"
             "SVar:RepeatBis:DB$ RepeatEach | RepeatPlayers$ Player.Opponent | DamageMap$ True | RepeatSubAbility$ "
             "DBDamage | ConditionZone$ Graveyard | ConditionPresent$ Instant.YouOwn,Sorcery.YouOwn | "
             "ConditionCompare$ GE2 | SubAbility$ DBCleanup\n"
             "SVar:DBDamage:DB$ DealDamage | Defined$ Player.IsRemembered | NumDmg$ X\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
             "SVar:X:RememberedLKI$Valid Card.RememberedPlayerCtrl$CardPower\n")},
        {QStringLiteral("Searing Rays"),
         QStringLiteral("Name:Searing Rays\nManaCost:2 R\nTypes:Sorcery\n"
                        "A:SP$ ChooseColor | Defined$ You | SubAbility$ DBDmgEach | AILogic$ "
                        "MostProminentHumanCreatures | SpellDescription$ Choose a color. CARDNAME deals damage to "
                        "each player equal to the number of creatures of that color that player controls.\n"
                        "SVar:DBDmgEach:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDmg | "
                        "DamageMap$ True\n"
                        "SVar:DBDmg:DB$ DealDamage | Defined$ Remembered | NumDmg$ X\n"
                        "SVar:X:Count$Valid Creature.RememberedPlayerCtrl+ChosenColor\n")},
    };
    return all;
}

QString reasonsForCard(const QString &name)
{
    for (const auto &[card, script] : cards()) {
        if (card == name) {
            return reasonsOf(script).join(QLatin1Char(','));
        }
    }
    return QStringLiteral("<no such card>");
}

} // namespace

TEST(T8_439ForEachLoopBodies, RealCardsClearTheLoopBodyReasons)
{
    // The cards whose amount is read while the pass runs: no reason is left.
    for (const char *name : {"Baki's Curse", "Builder's Bane", "Searing Rays"}) {
        EXPECT_EQ(reasonsForCard(QString::fromUtf8(name)), QString()) << name;
    }
}

TEST(T8_439ForEachLoopBodies, ACardPassCountOfTheIterationCardIsLeftToTheResolver)
{
    // Baki's Curse: the count is of the Auras attached to the creature the pass is on. The pass frames that card as
    // the remembered one while its links run, so the plan keeps `NumDmg$ X` instead of baking a number it cannot know.
    const rules::RepeatEachPlan plan =
        planFor(QStringLiteral("DB$ RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBA"),
                {{QStringLiteral("DBA"), QStringLiteral("DB$ DealDamage | Defined$ Remembered | NumDmg$ X")},
                 {QStringLiteral("X"), QStringLiteral("Count$Valid Aura.AttachedTo Creature.IsRemembered/Times.2")}});
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.amounts.isEmpty()) << "nothing is baked: the count is read per pass";
    const auto chain = plan.instantiateCard(2);
    EXPECT_EQ(chain.first().param(QStringLiteral("NumDmg")), QStringLiteral("X"));
}

TEST(T8_439ForEachLoopBodies, APlayerPassCountOfTheFrameIsLeftToTheResolver)
{
    // Searing Rays reads the colour chosen earlier in the chain: it exists only once that link has run, so the amount
    // is read at resolve time, with the pass player framed.
    rules::RepeatEachPlan plan =
        planFor(QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA"),
                {{QStringLiteral("DBA"), QStringLiteral("DB$ DealDamage | Defined$ Remembered | NumDmg$ X")},
                 {QStringLiteral("X"), QStringLiteral("Count$Valid Creature.RememberedPlayerCtrl+ChosenColor")}});
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.amounts.isEmpty());
    EXPECT_EQ(plan.instantiate(1, [](const QString &) { return 0; }).first().param(QStringLiteral("NumDmg")),
              QStringLiteral("X"));

    // Builder's Bane counts the artifacts an earlier link of the same chain put into graveyards: they are
    // remembered only after it runs.
    plan = planFor(
        QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA"),
        {{QStringLiteral("DBA"), QStringLiteral("DB$ DealDamage | Defined$ Player.IsRemembered | NumDmg$ Y")},
         {QStringLiteral("Y"), QStringLiteral("Count$ValidGraveyard Artifact.IsRemembered+RememberedPlayerCtrl")}});
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.amounts.isEmpty());
}

TEST(T8_439ForEachLoopBodies, ShapesStillManual)
{
    // Ezuri's Predation: the Fight reads the token the previous link made, and the chain is planned before it runs.
    EXPECT_EQ(reasonsForCard(QStringLiteral("Ezuri's Predation")), QStringLiteral("repeat:Fight.Defined"));
    // Grothama: the amount is this turn's damage on the triggering card per damage source's controller, which the
    // amount reader doesn't track.
    EXPECT_EQ(reasonsForCard(QStringLiteral("Grothama, All-Devouring")), QStringLiteral("repeat:Draw.NumCards.expr"));
    // #2779 reads a property summed over a filtered remembered list (Olórin's Searing Light), so that card is no
    // longer listed here. A property, or a filter, that nobody can read still keeps the amount manual.
    for (const char *amount : {"RememberedLKI$Valid Card.RememberedPlayerCtrl$NoSuchProperty",
                               "RememberedLKI$Valid Card.noSuchFilter$CardPower"}) {
        const rules::RepeatEachPlan plan = planFor(
            QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player.Opponent | RepeatSubAbility$ DBDmg"),
            {{QStringLiteral("DBDmg"), QStringLiteral("DB$ DealDamage | Defined$ Player.IsRemembered | NumDmg$ X")},
             {QStringLiteral("X"), QString::fromUtf8(amount)}});
        EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:DealDamage.NumDmg.expr")))
            << amount << ": " << plan.reasons.join(",").toStdString();
    }
}
