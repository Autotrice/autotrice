/** @file t5_delayed_objects_test.cpp
 *  @brief DELAYED-PARTS, DELAYED-REFS and DELAYED-CONDITION: a delayed trigger's `RememberObjects$` is a `&` list of
 *         card and player parts, its Execute chain may read the carried set through the shared handlers, and its
 *         `Mode$` is judged as the trigger it creates. Made-up lines in Forge's script syntax.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
DelayedTriggerSpec parse(const QString &line, const QMap<QString, QString> &extra = {})
{
    QMap<QString, QString> svars = extra;
    svars.insert(QStringLiteral("Delay"), line);
    if (!svars.contains(QStringLiteral("Act"))) {
        svars.insert(QStringLiteral("Act"), QStringLiteral("DB$ Pump | Defined$ Remembered | NumAtt$ 1"));
    }
    return DelayedTriggerSpec::parse(ScriptAbility::parse(line), svars);
}

QStringList partForms(const DelayedTriggerSpec &spec)
{
    QStringList forms;
    for (const DelayedTriggerSpec::RememberPart &part : spec.rememberParts) {
        forms << part.form;
    }
    return forms;
}

const QString kEndStep = QStringLiteral("Mode$ Phase | Phase$ End of Turn");
} // namespace

TEST(DelayedObjects, CombinedCardFormsAreReadAsParts)
{
    const DelayedTriggerSpec spec = parse(
        QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | RememberObjects$ Self & Targeted").arg(kEndStep));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(partForms(spec), (QStringList{"Self", "Targeted"}));
    EXPECT_TRUE(spec.remembersCards());
    EXPECT_FALSE(spec.remembersPlayers());
    EXPECT_EQ(spec.rememberObjects, QString("Self & Targeted"));
}

TEST(DelayedObjects, TargetedAndSacrificedCardsCarriesBothParts)
{
    const DelayedTriggerSpec spec = parse(QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | "
                                                         "RememberObjects$ Targeted & SacrificedCards")
                                              .arg(kEndStep));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(partForms(spec), (QStringList{"Targeted", "SacrificedCards"}));
}

TEST(DelayedObjects, PlayerPartsAreKeptBesideCardParts)
{
    const DelayedTriggerSpec players = parse(QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | "
                                                            "RememberObjects$ TargetedOwner & ChosenPlayer")
                                                 .arg(kEndStep));
    EXPECT_TRUE(players.supported()) << players.reasons.join(",").toStdString();
    EXPECT_TRUE(players.remembersPlayers());
    EXPECT_FALSE(players.remembersCards());

    const DelayedTriggerSpec mixed = parse(QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | "
                                                          "RememberObjects$ TargetedOwner & RememberedLKI")
                                               .arg(kEndStep));
    EXPECT_TRUE(mixed.supported()) << mixed.reasons.join(",").toStdString();
    EXPECT_TRUE(mixed.remembersPlayers());
    EXPECT_TRUE(mixed.remembersCards());
}

TEST(DelayedObjects, AFormNeitherSideReadsStaysManual)
{
    const DelayedTriggerSpec spec = parse(QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | "
                                                         "RememberObjects$ Remembered & ExiledCards")
                                              .arg(kEndStep));
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("delayed:RememberObjects.Remembered & ExiledCards")))
        << spec.reasons.join(",").toStdString();
}

TEST(DelayedObjects, AnUnreadableTargetOrValidFilterStaysManual)
{
    const DelayedTriggerSpec targeted = parse(
        QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | RememberObjects$ Targeted.Creature.blockingSource")
            .arg(kEndStep));
    EXPECT_FALSE(targeted.supported());
    EXPECT_TRUE(targeted.reasons.contains(QStringLiteral("delayed:RememberObjects.Targeted.Creature.blockingSource")))
        << targeted.reasons.join(",").toStdString();
    const DelayedTriggerSpec valid =
        parse(QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | RememberObjects$ Valid Creature.blockingSource")
                  .arg(kEndStep));
    EXPECT_FALSE(valid.supported());
}

TEST(DelayedObjects, EventCardFormsAreRead)
{
    const DelayedTriggerSpec spec =
        parse(QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | RememberObjects$ TriggeredCard").arg(kEndStep));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(spec.triggeredObject, DelayedTriggerSpec::TriggeredObject::Card);

    const DelayedTriggerSpec attacker = parse(
        QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | RememberObjects$ TriggeredAttacker").arg(kEndStep));
    EXPECT_TRUE(attacker.supported()) << attacker.reasons.join(",").toStdString();
    EXPECT_EQ(attacker.triggeredObject, DelayedTriggerSpec::TriggeredObject::Attacker);

    const DelayedTriggerSpec mixed =
        parse(QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | "
                             "RememberObjects$ TriggeredNewCardLKICopy & TriggeredCardOwner")
                  .arg(kEndStep));
    EXPECT_TRUE(mixed.supported()) << mixed.reasons.join(",").toStdString();
    EXPECT_TRUE(mixed.remembersCards());
    EXPECT_TRUE(mixed.remembersPlayers());
}

TEST(DelayedObjects, EventCardFormsNeedAPhaseTrigger)
{
    const DelayedTriggerSpec spec =
        parse(QStringLiteral("DB$ DelayedTrigger | Mode$ SpellCast | ValidCard$ Instant | Execute$ Act | "
                             "RememberObjects$ TriggeredCard"));
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("delayed:RememberObjects.TriggeredCard.SpellCast")))
        << spec.reasons.join(",").toStdString();
}

TEST(DelayedObjects, SpawnerFormsReadTheSpawnersEvent)
{
    // SPAWNER-REF: the card form after `Spawner>` names the event of the trigger that spawned this delayed one.
    const DelayedTriggerSpec spec = parse(QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | "
                                                         "RememberObjects$ Spawner>TriggeredAttacker")
                                              .arg(kEndStep));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(spec.triggeredObject, DelayedTriggerSpec::TriggeredObject::Attacker);
    EXPECT_EQ(spec.rememberObjects, QStringLiteral("Spawner>TriggeredAttacker"));
}

TEST(DelayedObjects, ChangesControllerModeIsJudgedAsItsTrigger)
{
    const DelayedTriggerSpec spec =
        parse(QStringLiteral("DB$ DelayedTrigger | Mode$ ChangesController | ValidCard$ Card.IsTriggerRemembered | "
                             "ValidOriginalController$ You | RememberObjects$ Targeted | Execute$ Act"));
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("delayed:mode.ChangesController")))
        << spec.reasons.join(",").toStdString();
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("param:DelayedTrigger.ValidOriginalController")))
        << spec.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
}

TEST(DelayedObjects, SpellAbilityCastModeReadsItsSpellShape)
{
    const DelayedTriggerSpec spec =
        parse(QStringLiteral("DB$ DelayedTrigger | Mode$ SpellAbilityCast | ValidSA$ Activated.Loyalty | "
                             "ValidActivatingPlayer$ You | ThisTurn$ True | Execute$ Act"));
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("delayed:mode.SpellAbilityCast")))
        << spec.reasons.join(",").toStdString();
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("param:DelayedTrigger.ValidSA")))
        << spec.reasons.join(",").toStdString();
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("param:DelayedTrigger.ValidActivatingPlayer")))
        << spec.reasons.join(",").toStdString();
}

TEST(DelayedObjects, AbilityCastAndAttackersDeclaredModesAreJudgedAsTheirTriggers)
{
    const DelayedTriggerSpec ability =
        parse(QStringLiteral("DB$ DelayedTrigger | Mode$ AbilityCast | ValidSA$ Activated.Exhaust+!ManaAbility | "
                             "ValidActivatingPlayer$ You | ThisTurn$ True | Execute$ Act"));
    EXPECT_FALSE(ability.reasons.contains(QStringLiteral("delayed:mode.AbilityCast")))
        << ability.reasons.join(",").toStdString();
    EXPECT_FALSE(ability.reasons.contains(QStringLiteral("param:DelayedTrigger.ValidActivatingPlayer")))
        << ability.reasons.join(",").toStdString();

    const DelayedTriggerSpec attackers =
        parse(QStringLiteral("DB$ DelayedTrigger | Mode$ AttackersDeclared | AttackingPlayer$ You | "
                             "TriggerZones$ Battlefield | ThisTurn$ True | Execute$ Act"));
    EXPECT_FALSE(attackers.reasons.contains(QStringLiteral("delayed:mode.AttackersDeclared")))
        << attackers.reasons.join(",").toStdString();
    EXPECT_FALSE(attackers.reasons.contains(QStringLiteral("param:DelayedTrigger.AttackingPlayer")))
        << attackers.reasons.join(",").toStdString();
}

TEST(DelayedObjects, DamageDoneModeIsJudgedAsItsTrigger)
{
    const DelayedTriggerSpec spec =
        parse(QStringLiteral("DB$ DelayedTrigger | Mode$ DamageDone | ValidSource$ Card.IsTriggerRemembered | "
                             "ValidTarget$ Creature | Execute$ Act"));
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("delayed:mode.DamageDone")))
        << spec.reasons.join(",").toStdString();
}

TEST(DelayedObjects, ExecuteStepsThatReadTheCarriedSetThroughTheirHandlersAreRun)
{
    const QList<QPair<QString, QString>> steps = {
        {"Pump", "DB$ Pump | Defined$ Remembered | NumAtt$ 1"},
        {"PutCounter", "DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1"},
        {"CopyPermanent", "DB$ CopyPermanent | Defined$ Remembered"},
        {"SacrificeAll", "DB$ SacrificeAll | Defined$ Remembered"},
        {"Token", "DB$ Token | TokenScript$ w_1_1_soldier | ConditionDefined$ Remembered | ConditionPresent$ Card"},
        {"DelayedTrigger",
         "DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ Act | RememberObjects$ RememberedLKI"}};
    for (const auto &step : steps) {
        const DelayedTriggerSpec spec = parse(
            QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Step | RememberObjects$ TriggeredCard").arg(kEndStep),
            {{"Step", step.second}});
        EXPECT_FALSE(spec.reasons.contains(QStringLiteral("delayed:RememberObjects.Execute.") + step.first))
            << step.first.toStdString() << ": " << spec.reasons.join(",").toStdString();
    }
}

TEST(DelayedObjects, AnExecuteStepWithNoSharedReaderStillStaysManual)
{
    const DelayedTriggerSpec spec =
        parse(QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Step | RememberObjects$ TriggeredCard").arg(kEndStep),
              {{"Step", "DB$ Mill | Defined$ Remembered | NumCards$ 1"}});
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("delayed:RememberObjects.Execute.Mill")))
        << spec.reasons.join(",").toStdString();
}

TEST(DelayedObjects, ConditionZoneIsReadForTheCarriedCards)
{
    const DelayedTriggerSpec spec = parse(QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | "
                                                         "RememberObjects$ RememberedLKI | "
                                                         "ConditionDefined$ Remembered | ConditionPresent$ Card | "
                                                         "ConditionZone$ Battlefield")
                                              .arg(kEndStep));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(spec.conditionZone, QString("Battlefield"));
    EXPECT_TRUE(spec.onlyIfRemembered);
}

TEST(DelayedObjects, ConditionDefinedRememberedReadsAnyCarriedCardForm)
{
    const DelayedTriggerSpec spec =
        parse(QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | RememberObjects$ TriggeredCardLKICopy | "
                             "ConditionDefined$ Remembered | ConditionPresent$ Card | ConditionCompare$ GE1")
                  .arg(kEndStep));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.onlyIfRemembered);
}

TEST(DelayedObjects, ABareConditionPresentIsJudgedOnTheBattlefield)
{
    // A bare `ConditionPresent$` is the condition the delayed link judges when it resolves, not the trigger's
    // intervening-if: it is not turned into `IsPresent$`, so it is not judged again when the trigger is offered.
    // With no `ConditionDefined$` it reads the cards in `ConditionZone$` (Battlefield), not the carried cards
    // (#2267: Mana Sculpt's "if you control a Wizard" is not asked of the countered spell).
    const QString line = QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | RememberObjects$ RememberedLKI | "
                                        "ConditionPresent$ Wizard.YouCtrl")
                             .arg(kEndStep);
    const DelayedTriggerSpec spec = parse(line);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(spec.conditionSelector, QString("Wizard.YouCtrl"));
    EXPECT_TRUE(spec.conditionOnZone);
    EXPECT_FALSE(spec.conditionOnChain);
    EXPECT_FALSE(spec.onlyIfRemembered) << "the carried cards don't decide whether it is registered";
    const ScriptAbility trigger = effectTriggerLine(line);
    EXPECT_FALSE(trigger.has(QStringLiteral("IsPresent")));
    EXPECT_FALSE(trigger.has(QStringLiteral("ConditionPresent")));
}

TEST(DelayedObjects, ABareConditionWithNothingCarriedReadsItsZone)
{
    // Neither `ConditionDefined$` nor `RememberObjects$`: the compare reads the cards in `ConditionZone$`.
    const DelayedTriggerSpec spec =
        parse(QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | ConditionPresent$ Card | ConditionCompare$ GE1")
                  .arg(kEndStep));
    // Act reads Remembered, which nothing here produces; only the condition itself is under test.
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("delayed:Condition"))) << spec.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.conditionOnZone);
    EXPECT_TRUE(spec.conditionSelector.isEmpty());
}

TEST(DelayedObjects, ADefinedConditionStillReadsTheCarriedCards)
{
    const DelayedTriggerSpec spec =
        parse(QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | RememberObjects$ RememberedLKI | "
                             "ConditionDefined$ Remembered | ConditionPresent$ Wizard")
                  .arg(kEndStep));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_FALSE(spec.conditionOnZone);
    EXPECT_TRUE(spec.onlyIfRemembered);
}

TEST(DelayedObjects, ATargetedPartMayCarryTheRememberedPlayer)
{
    // `ValidPlayer$ Player.IsTriggerRemembered` reads a remembered player; a Targeted part may be one (the link's
    // target can be a player). Whether it is a card is only known at resolve: the handler refuses then, not here.
    const DelayedTriggerSpec spec =
        parse(QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | RememberObjects$ Targeted | ValidPlayer$ "
                             "Player.IsTriggerRemembered")
                  .arg(kEndStep));
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("delayed:Phase.ValidPlayer")))
        << spec.reasons.join(",").toStdString();
}

TEST(DelayedObjects, APlayerPartLetsThePhaseFilterReadRemembered)
{
    const DelayedTriggerSpec spec =
        parse(QStringLiteral("DB$ DelayedTrigger | %1 | ValidPlayer$ Player.IsTriggerRemembered | Execute$ Act | "
                             "RememberObjects$ ChosenPlayer")
                  .arg(kEndStep));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("delayed:Phase.ValidPlayer")))
        << spec.reasons.join(",").toStdString();
}
