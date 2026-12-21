// Static lines below are `S:` values as they appear in Forge scripts; the cards are not copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CombatRestriction parse(const char *line)
{
    return CombatRestriction::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}

CardFacts creature(bool you = false)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = {"Creature"};
    facts.youControl = you;
    return facts;
}
} // namespace

TEST(CombatRestriction, CantBlockByUnconditional)
{
    const CombatRestriction r = parse("Mode$ CantBlockBy | ValidAttacker$ Card.Self | ValidBlocker$ Creature");
    EXPECT_EQ(r.kind, CombatRestriction::CantBeBlocked);
    EXPECT_TRUE(r.isSupported());
    EXPECT_EQ(r.blocker.matches(creature()), Match::Yes);
}

TEST(CombatRestriction, CantBlockByWithPresenceConditionIsSupported)
{
    const CombatRestriction r =
        parse("Mode$ CantBlockBy | ValidAttacker$ Card.EnchantedBy | IsPresent$ Gate.YouCtrl | "
              "Description$ Enchanted creature can't be blocked as long as you control a Gate.");
    EXPECT_EQ(r.kind, CombatRestriction::CantBeBlocked);
    EXPECT_TRUE(r.isSupported());
    EXPECT_TRUE(r.condition.conditional);
    EXPECT_TRUE(r.condition.hasPresence);
}

TEST(CombatRestriction, CantBlockByDefenderCtrlPresenceIsSupported)
{
    const CombatRestriction r =
        parse("Mode$ CantBlockBy | ValidAttacker$ Card.Self | IsPresent$ Artifact.DefenderCtrl | "
              "PresentCompare$ GE3 | Description$ x");
    EXPECT_TRUE(r.isSupported());
    EXPECT_TRUE(r.condition.presentSelector.usesDefender());
}

TEST(CombatRestriction, CantBlockByCheckSVarIsSupported)
{
    const CombatRestriction r = parse("Mode$ CantBlockBy | ValidAttacker$ Card.Self | CheckSVar$ JoinedParty | "
                                      "Description$ CARDNAME can't be blocked if you had another Cleric enter.");
    EXPECT_TRUE(r.isSupported());
    EXPECT_TRUE(r.condition.hasSVarCheck);
}

TEST(CombatRestriction, CantBlockByUnsupportedSelector)
{
    const CombatRestriction r =
        parse("Mode$ CantBlockBy | EffectZone$ Command | ValidBlocker$ Creature.withCounterP1P1 | "
              "Secondary$ True | Description$ Creatures with +1/+1 counters can't block.");
    EXPECT_EQ(r.kind, CombatRestriction::CantBeBlocked);
    EXPECT_FALSE(r.isSupported());
    EXPECT_TRUE(r.reasons.contains("selector:withCounterP1P1"));
}

TEST(CombatRestriction, CantAttackSimple)
{
    const CombatRestriction r = parse("Mode$ CantAttack | ValidCard$ Creature.ControlledBy You | Description$ x");
    EXPECT_EQ(r.kind, CombatRestriction::CantAttack);
    // `ControlledBy` is a selector the server knows, so this form is supported.
    EXPECT_TRUE(r.isSupported());
    const CombatRestriction self = parse("Mode$ CantAttack | ValidCard$ Creature.YouCtrl | Description$ x");
    EXPECT_TRUE(self.isSupported());
    EXPECT_EQ(self.attacker.matches(creature(true)), Match::Yes);
    EXPECT_EQ(self.attacker.matches(creature(false)), Match::No);
}

TEST(CombatRestriction, CantAttackWithDefenderFilterIsUnsupported)
{
    const CombatRestriction r = parse("Mode$ CantAttack | ValidCard$ Card.Self | Target$ Player.CardOwner | "
                                      "Description$ CARDNAME can't attack its owner.");
    EXPECT_EQ(r.kind, CombatRestriction::CantAttack);
    EXPECT_EQ(r.defender, "Player.CardOwner");
    EXPECT_FALSE(r.isSupported());
}

TEST(CombatRestriction, CantAttackDirectionRuleIsUnsupported)
{
    const CombatRestriction r =
        parse("Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True | Description$ x");
    EXPECT_EQ(r.kind, CombatRestriction::CantAttack);
    EXPECT_FALSE(r.isSupported());
    EXPECT_TRUE(r.reasons.contains("param:CantAttack.DefenderNotNearestToYouInChosenDirection"));
}

TEST(CombatRestriction, CantBlockSelf)
{
    const CombatRestriction r = parse("Mode$ CantBlock | ValidCard$ Card.Self | Description$ CARDNAME can't block.");
    EXPECT_EQ(r.kind, CombatRestriction::CantBlock);
    EXPECT_TRUE(r.isSupported());
    CardFacts self = creature();
    self.isSource = true;
    EXPECT_EQ(r.blocker.matches(self), Match::Yes);
    EXPECT_EQ(r.blocker.matches(creature()), Match::No);
}

TEST(CombatRestriction, CantBlockWithNamedConditionIsSupported)
{
    const CombatRestriction r =
        parse("Mode$ CantBlock | ValidCard$ Card.Self | Condition$ Threshold | Secondary$ True | Description$ x");
    EXPECT_EQ(r.kind, CombatRestriction::CantBlock);
    EXPECT_TRUE(r.isSupported());
    EXPECT_EQ(r.condition.named, QString("Threshold"));
}

TEST(CombatRestriction, UnknownConditionStaysUnsupported)
{
    const CombatRestriction r = parse("Mode$ CantBlock | ValidCard$ Card.Self | Condition$ TestNeverSupported");
    EXPECT_FALSE(r.isSupported());
    EXPECT_TRUE(r.reasons.contains("param:CantBlock.Condition"));
    EXPECT_FALSE(parse("Mode$ CantAttack | ValidCard$ Creature | IsPresent2$ Creature").isSupported());
}

TEST(CombatRestriction, UnlessDefenderParses)
{
    const CombatRestriction r = parse("Mode$ CantAttack | ValidCard$ Card.Self | UnlessDefender$ controlsIsland");
    EXPECT_TRUE(r.isSupported());
    ASSERT_EQ(r.unlessDefender.size(), 1);
    EXPECT_EQ(r.unlessDefender[0].test, CombatRestriction::DefenderTest::Controls);
    const CombatRestriction n =
        parse("Mode$ CantAttack | ValidCard$ Card.Self | UnlessDefender$ !controlsCreature.untapped+powerGE3");
    EXPECT_TRUE(n.isSupported());
    EXPECT_TRUE(n.unlessDefender[0].negate);
    for (const char *text :
         {"isMonarch", "IsPoisoned", "hasFewerCreaturesInPlayThanYou", "hasFewerLandsInPlayThanYou"}) {
        EXPECT_TRUE(parse((QByteArray("Mode$ CantAttack | ValidCard$ Card.Self | UnlessDefender$ ") + text).constData())
                        .isSupported())
            << text;
    }
    const CombatRestriction bad =
        parse("Mode$ CantAttack | ValidCard$ Card.Self | UnlessDefender$ HasCardsInGraveyard_Land_GE7");
    EXPECT_FALSE(bad.isSupported());
}

TEST(CombatRestriction, MustAttackUsesValidCreature)
{
    const CombatRestriction r = parse("Mode$ MustAttack | ValidCreature$ Creature.OppCtrl | Description$ Creatures "
                                      "your opponents control attack each combat if able.");
    EXPECT_EQ(r.kind, CombatRestriction::MustAttack);
    EXPECT_TRUE(r.isSupported());
    EXPECT_EQ(r.attacker.matches(creature(false)), Match::Yes);
    EXPECT_EQ(r.attacker.matches(creature(true)), Match::No);
}

TEST(CombatRestriction, MustAttackSecondaryIsIgnored)
{
    const CombatRestriction r = parse("Mode$ MustAttack | ValidCreature$ Creature | Secondary$ True");
    EXPECT_TRUE(r.isSupported());
}

TEST(CombatRestriction, CantAttackUnlessPaysCost)
{
    const CombatRestriction r = parse("Mode$ CantAttackUnless | ValidCard$ Card.Self | Cost$ 2 | Description$ CARDNAME "
                                      "can't attack or block unless you pay {2}.");
    EXPECT_EQ(r.kind, CombatRestriction::AttackCost);
    EXPECT_TRUE(r.hasCost);
    EXPECT_EQ(r.cost.mana.manaValue(), 2);
    EXPECT_TRUE(r.isSupported());
}

TEST(CombatRestriction, CantAttackUnlessXCostIsUnsupported)
{
    const CombatRestriction r = parse("Mode$ CantAttackUnless | ValidCard$ Card.Self | Cost$ Y | Description$ x");
    EXPECT_EQ(r.kind, CombatRestriction::AttackCost);
    EXPECT_FALSE(r.isSupported());
}

TEST(CombatRestriction, PropagandaStyleWithConditionIsSupported)
{
    const CombatRestriction r = parse("Mode$ CantAttackUnless | IsPresent$ Card.Self+untapped | ValidCard$ Creature | "
                                      "Target$ You,Planeswalker.YouCtrl | Cost$ 1 | Description$ x");
    EXPECT_EQ(r.kind, CombatRestriction::AttackCost);
    EXPECT_EQ(r.defender, "You,Planeswalker.YouCtrl");
    EXPECT_TRUE(r.isSupported());
    EXPECT_TRUE(r.condition.hasPresence);
}

TEST(CombatRestriction, MinMaxBlockerMax)
{
    const CombatRestriction r = parse("Mode$ MinMaxBlocker | ValidCard$ Card.Self | Max$ 1 | Description$ CARDNAME "
                                      "can't be blocked by more than one creature.");
    EXPECT_EQ(r.kind, CombatRestriction::BlockerCount);
    EXPECT_TRUE(r.hasMax);
    EXPECT_FALSE(r.hasMin);
    EXPECT_EQ(r.maxBlockers, 1);
    EXPECT_TRUE(r.isSupported());
}

TEST(CombatRestriction, MinMaxBlockerWithPresenceIsSupported)
{
    const CombatRestriction r =
        parse("Mode$ MinMaxBlocker | ValidCard$ Card.Self | Max$ 1 | IsPresent$ Permanent.YouOwn | "
              "PresentZone$ Graveyard | PresentCompare$ GE8 | Secondary$ True | Description$ Descend 8");
    EXPECT_TRUE(r.isSupported());
    EXPECT_EQ(r.condition.presentZone, QString("Graveyard"));
}

TEST(CombatRestriction, MinMaxBlockerNeedsACount)
{
    EXPECT_FALSE(parse("Mode$ MinMaxBlocker | ValidCard$ Card.Self").isSupported());
}

TEST(CombatRestriction, CanAttackDefender)
{
    const CombatRestriction r = parse("Mode$ CanAttackDefender | ValidCard$ Card.EnchantedBy | Description$ Enchanted "
                                      "Wall can attack as though it didn't have defender.");
    EXPECT_EQ(r.kind, CombatRestriction::IgnoreDefender);
    EXPECT_TRUE(r.isSupported());
    const CombatRestriction conditional =
        parse("Mode$ CanAttackDefender | ValidCard$ Card.Self | CheckSVar$ X | Description$ x");
    EXPECT_TRUE(conditional.isSupported());
    EXPECT_TRUE(conditional.condition.hasSVarCheck);
}

TEST(CombatRestriction, OtherLinesAreNone)
{
    EXPECT_EQ(parse("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1").kind, CombatRestriction::None);
    EXPECT_EQ(parse("Mode$ CantTarget | ValidCard$ Card.Self").kind, CombatRestriction::None);
    EXPECT_EQ(parse("AB$ Draw | Cost$ T").kind, CombatRestriction::None);
    EXPECT_EQ(parse("Count$Valid Creature.YouCtrl").kind, CombatRestriction::None);
    EXPECT_FALSE(CombatRestriction().isSupported());
}

TEST(CombatRestriction, TargetYouAndPlaneswalkerAreSupported)
{
    const CombatRestriction prison = parse("Mode$ CantAttackUnless | ValidCard$ Creature | Target$ You | Cost$ 2");
    EXPECT_EQ(prison.kind, CombatRestriction::AttackCost);
    EXPECT_TRUE(prison.isSupported());
    EXPECT_EQ(prison.defenderMask, CombatRestriction::ControllerPlayer);

    const CombatRestriction annex =
        parse("Mode$ CantAttackUnless | ValidCard$ Creature | Target$ You,Planeswalker.YouCtrl | Cost$ 2");
    EXPECT_EQ(annex.kind, CombatRestriction::AttackCost);
    EXPECT_TRUE(annex.isSupported());
    EXPECT_EQ(annex.defenderMask, CombatRestriction::ControllerPlayer);
    ASSERT_EQ(annex.defenderSelectors.size(), 1);
    EXPECT_EQ(annex.defenderSelectors[0].matches(creature(true)), Match::No); // a Creature isn't a Planeswalker

    const CombatRestriction perm = parse("Mode$ CantAttack | ValidCard$ Creature | Target$ You,Permanent.YouCtrl");
    EXPECT_EQ(perm.kind, CombatRestriction::CantAttack);
    EXPECT_TRUE(perm.isSupported());
    EXPECT_EQ(perm.defenderMask, CombatRestriction::ControllerPlayer);
    ASSERT_EQ(perm.defenderSelectors.size(), 1);
    EXPECT_EQ(perm.defenderSelectors[0].matches(creature(true)), Match::Yes);
    EXPECT_EQ(perm.defenderSelectors[0].matches(creature(false)), Match::No);

    // JACE-TARGET: a planeswalker subtype selector (Forge's `Jace.YouCtrl`-style Target$) parses like any other
    // permanent/planeswalker/battle ValidCard$ alternative; the server judges it against the attacked card's facts.
    const CombatRestriction jace = parse("Mode$ CantAttack | ValidCard$ Creature | Target$ Jace.YouCtrl");
    EXPECT_TRUE(jace.isSupported());
    EXPECT_EQ(jace.defenderMask, CombatRestriction::AnyDefender);
    ASSERT_EQ(jace.defenderSelectors.size(), 1);
    CardFacts jaceWalker;
    jaceWalker.typesKnown = true;
    jaceWalker.types = {"Legendary", "Planeswalker", "Jace"};
    jaceWalker.youControl = true;
    EXPECT_EQ(jace.defenderSelectors[0].matches(jaceWalker), Match::Yes);
    jaceWalker.youControl = false;
    EXPECT_EQ(jace.defenderSelectors[0].matches(jaceWalker), Match::No);

    const CombatRestriction remembered =
        parse("Mode$ CantAttackUnless | ValidCard$ Creature | Target$ You,Player.IsRemembered | Cost$ 2");
    // `Player.IsRemembered` is the player the Effect remembered (combat_restriction.h DefenderBit), so the
    // defender filter is supported and keeps no reason.
    EXPECT_TRUE(remembered.isSupported());
    EXPECT_TRUE((remembered.defenderMask & CombatRestriction::RememberedPlayer) != 0);
    EXPECT_FALSE(remembered.reasons.contains("defender:Player.IsRemembered"));
}

// ---- COMBAT-RESTRICT-2: combined modes ----

TEST(CombatRestriction, CantAttackCantBlockCombined)
{
    const CombatRestriction r = parse("Mode$ CantAttack,CantBlock | ValidCard$ Creature.EnchantedBy | Description$ x");
    EXPECT_EQ(r.kind, CombatRestriction::CantAttack);
    EXPECT_TRUE(r.alsoCantBlock);
    EXPECT_TRUE(r.manualModes.isEmpty());
    EXPECT_TRUE(r.isSupported());
}

TEST(CombatRestriction, CombinedWithCantBeActivatedKeepsActivationManual)
{
    const CombatRestriction r = parse("Mode$ CantAttack,CantBlock,CantBeActivated | ValidCard$ Card.EnchantedBy | "
                                      "ValidSA$ Activated.!ManaAbility | Description$ x");
    EXPECT_TRUE(r.alsoCantBlock);
    EXPECT_EQ(r.manualModes, QStringList{"CantBeActivated"});
    EXPECT_TRUE(r.isSupported());
}

TEST(CombatRestriction, CombinedWithUnknownModeIsUnsupported)
{
    const CombatRestriction r = parse("Mode$ CantAttack,CantBlock,Frobnicate | ValidCard$ Creature");
    EXPECT_FALSE(r.isSupported());
    EXPECT_TRUE(r.reasons.contains("mode:Frobnicate"));
}

TEST(CombatRestriction, CombinedWithConditionIsSupported)
{
    const CombatRestriction r =
        parse("Mode$ CantAttack,CantBlock | ValidCard$ Card.Self | CheckSVar$ X | SVarCompare$ GE2");
    EXPECT_TRUE(r.isSupported());
    EXPECT_TRUE(r.condition.hasSVarCheck);
}

// HIDDEN-KW: `AddHiddenKeyword$ CARDNAME can't block.` on a Continuous static is a CantBlock restriction.
TEST(CombatRestriction, HiddenKeywordCantBlock)
{
    const CombatRestriction r =
        parse("Mode$ Continuous | AffectedZone$ Battlefield | Affected$ Creature.withoutFlying | "
              "AddHiddenKeyword$ CARDNAME can't block. | Description$ Creatures without flying can't block this turn.");
    EXPECT_EQ(r.kind, CombatRestriction::CantBlock);
    EXPECT_TRUE(r.isSupported());
    CardFacts ground = creature();
    ground.keywordsKnown = true;
    EXPECT_EQ(r.blocker.matches(ground), Match::Yes);
    CardFacts flier = ground;
    flier.keywords = {"Flying"};
    EXPECT_EQ(r.blocker.matches(flier), Match::No);
}

TEST(CombatRestriction, HiddenKeywordCantAttackAndBoth)
{
    const CombatRestriction a =
        parse("Mode$ Continuous | Affected$ Creature | AddHiddenKeyword$ CARDNAME can't attack.");
    EXPECT_EQ(a.kind, CombatRestriction::CantAttack);
    EXPECT_FALSE(a.alsoCantBlock);
    EXPECT_TRUE(a.isSupported());
    const CombatRestriction both = parse("Mode$ Continuous | Affected$ Creature.cmcEQChosen | "
                                         "AddHiddenKeyword$ CARDNAME can't attack or block.");
    EXPECT_EQ(both.kind, CombatRestriction::CantAttack);
    EXPECT_TRUE(both.alsoCantBlock);
}

TEST(CombatRestriction, HiddenKeywordOtherStaticsStayNone)
{
    EXPECT_EQ(parse("Mode$ Continuous | Affected$ Creature | AddHiddenKeyword$ CARDNAME can't be blocked.").kind,
              CombatRestriction::None);
    // Additive P/T beside the hidden keyword is read by PtStatic; a base-P/T set is not.
    EXPECT_EQ(
        parse("Mode$ Continuous | Affected$ Creature | AddPower$ 1 | AddHiddenKeyword$ CARDNAME can't block.").kind,
        CombatRestriction::CantBlock);
    EXPECT_EQ(
        parse("Mode$ Continuous | Affected$ Creature | SetPower$ 1 | AddHiddenKeyword$ CARDNAME can't block.").kind,
        CombatRestriction::None);
    EXPECT_FALSE(
        parse("Mode$ Continuous | Affected$ Creature | AddHiddenKeyword$ CARDNAME can't block. | IsPresent3$ Gate")
            .isSupported());
}

TEST(CombatRestriction, HiddenKeywordReusableByPump)
{
    const CombatRestriction r =
        CombatRestriction::fromHiddenKeyword(QStringLiteral("CARDNAME can't block."), ValidSelector::parse("Card"));
    EXPECT_EQ(r.kind, CombatRestriction::CantBlock);
    EXPECT_EQ(CombatRestriction::fromHiddenKeyword(QStringLiteral("Shroud"), ValidSelector::parse("Card")).kind,
              CombatRestriction::None);
}

TEST(CombatRestriction, EffectWithHiddenKeywordStaticIsSupported)
{
    QMap<QString, QString> svars;
    svars["KWPump"] = "Mode$ Continuous | AffectedZone$ Battlefield | Affected$ Creature.withoutFlying | "
                      "AddHiddenKeyword$ CARDNAME can't block. | Description$ x";
    const EffectStaticSpec spec =
        EffectStaticSpec::parse(ScriptAbility::parse("DB$ Effect | StaticAbilities$ KWPump | AILogic$ Evasion"), svars);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
}

TEST(CombatRestriction, CantBlockByPowerLessThanVariableIsSupportedWhenItReadsOwnPower)
{
    const CombatRestriction r =
        parse("Mode$ CantBlockBy | ValidAttacker$ Creature.Self | ValidBlocker$ Creature.powerLTX");
    EXPECT_TRUE(r.isSupported());
    EXPECT_TRUE(r.blocker.usesX());
    EXPECT_TRUE(r.unreadableX({{"X", "Count$CardPower"}}).isEmpty());
    EXPECT_TRUE(r.unreadableX({{"X", "Count$Valid Island.YouCtrl"}}).isEmpty());
    EXPECT_FALSE(r.unreadableX({{"X", "Count$xPaid"}}).isEmpty());
    EXPECT_FALSE(r.unreadableX({}).isEmpty());
}

TEST(CombatRestriction, CantBlockByValidBlockerPropertiesAndAttackerRelative)
{
    const CombatRestriction byBlocker =
        parse("Mode$ CantBlockBy | ValidAttacker$ Creature.Self | "
              "ValidBlocker$ Creature.noName+ControlledBy Player.isMonarch+!ControlledBy EnchantedOwner");
    EXPECT_TRUE(byBlocker.isSupported()) << byBlocker.reasons.join(",").toStdString();
    ASSERT_EQ(byBlocker.blockerTests.size(), 3);
    EXPECT_EQ(byBlocker.blockerTests[0].test, CombatRestriction::CardTest::NoName);
    EXPECT_FALSE(byBlocker.blockerTests[0].negate);
    EXPECT_EQ(byBlocker.blockerTests[1].test, CombatRestriction::CardTest::ControllerIsMonarch);
    EXPECT_FALSE(byBlocker.blockerTests[1].negate);
    EXPECT_EQ(byBlocker.blockerTests[2].test, CombatRestriction::CardTest::ControlledByEnchantedOwner);
    EXPECT_TRUE(byBlocker.blockerTests[2].negate);

    const CombatRestriction nonBlocker = parse("Mode$ CantBlock | ValidCard$ Creature.noName");
    EXPECT_FALSE(nonBlocker.isSupported());
    EXPECT_TRUE(nonBlocker.cardTests.isEmpty());

    const CombatRestriction rel = parse("Mode$ CantBlockBy | ValidAttackerRelative$ Creature.powerGEX");
    EXPECT_TRUE(rel.isSupported()) << rel.reasons.join(",").toStdString();
    EXPECT_EQ(rel.relativeStat, QLatin1String("power"));
    EXPECT_EQ(rel.relativeOp, QLatin1String("GE"));
    EXPECT_EQ(rel.relativeVar, QLatin1String("X"));
    EXPECT_TRUE(rel.unreadableX({{"X", "Count$CardPower"}}).isEmpty());
    EXPECT_TRUE(rel.unreadableX({{"X", "Count$CardToughness"}}).isEmpty());
    EXPECT_FALSE(rel.unreadableX({{"X", "Count$Valid Island.YouCtrl"}}).isEmpty());
    EXPECT_FALSE(rel.unreadableX({}).isEmpty());

    EXPECT_FALSE(parse("Mode$ CantBlockBy | ValidAttacker$ Creature.Self | ValidAttackerRelative$ Creature.powerGEX")
                     .isSupported());
    EXPECT_FALSE(parse("Mode$ CantBlockBy | ValidAttackerRelative$ Card.Self").isSupported());
}

// COMBAT-STATICS: a Pump grants evasion keywords (Fear, Intimidate, ...); unknown keywords stay unsupported.
TEST(CombatStatics, PumpGrantsEvasionKeywords)
{
    QStringList bad;
    EXPECT_EQ(pumpKeywords(QStringLiteral("Fear"), &bad), QStringList{QStringLiteral("Fear")});
    EXPECT_TRUE(bad.isEmpty());
    EXPECT_EQ(pumpKeywords(QStringLiteral("Intimidate & Skulk"), &bad),
              (QStringList{QStringLiteral("Intimidate"), QStringLiteral("Skulk")}));
    EXPECT_TRUE(bad.isEmpty());
    pumpKeywords(QStringLiteral("Annihilator"), &bad);
    EXPECT_FALSE(bad.isEmpty());
}
