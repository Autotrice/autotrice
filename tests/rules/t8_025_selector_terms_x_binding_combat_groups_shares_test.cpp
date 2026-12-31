/** @file t8_025_selector_terms_x_binding_combat_groups_shares_test.cpp
 *  @brief T8-025: the shared selector reader behind X binding, the combat-group handlers and the shares-with
 *         reference sets. The combat-state properties stay behind the caller's combat flag, the group handlers
 *         that fill the combat relations read them, and one reference set feeds every shares-with test.
 *         Made-up scripts only.
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text, const QMap<QString, QString> *svars = nullptr)
{
    return checkAbilityLink(ScriptAbility::parse(text), false, svars);
}

QMap<QString, QString> xSvar(const QString &value = QStringLiteral("Number$3"))
{
    return {{QStringLiteral("X"), value}};
}

CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    return f;
}

/// Every card property the shared reader keeps behind the caller's combat flag.
const char *kCombatProps[] = {"blockingSource",
                              "blockedBySource",
                              "blockedBySourceLKI",
                              "blockingTriggeredAttacker",
                              "blockingRemembered",
                              "blockedRemembered",
                              "blockedByRemembered",
                              "isBlockedByRemembered",
                              "blockingSelf",
                              "blockingCreatureYouCtrl",
                              "blockingEnchanted",
                              "blockingEquipped",
                              "IsGoaded",
                              "enlisted",
                              "enlistedThisCombat",
                              "attackersBandedWith",
                              "attackingAlone",
                              "blockingAlone",
                              "hadToAttackThisCombat",
                              "TriggeredAttackers",
                              "NotDefinedTriggeredAttackers",
                              "attackingSame",
                              "attackingYouOrYourPW",
                              "blockedBySourceThisTurn",
                              "blockedByThisTurn",
                              "gotBlockedThisTurn",
                              "attackedYouThisTurn",
                              "attackedBattleThisTurn"};
} // namespace

// COMBAT-REFS: a combat-state property is refused unless the caller reads the combat state, and accepted when it
// does. This is the shared allowlist the Valid group, ValidTgts and the static readers all go through.
TEST(T8_025SelectorTerms, CombatPropsNeedTheCombatContext)
{
    for (const char *prop : kCombatProps) {
        const QString text = QStringLiteral("Creature.") + QLatin1String(prop);
        EXPECT_FALSE(ValidSelector::parse(text).isSupported()) << prop;
        EXPECT_TRUE(ValidSelector::parse(text, {.allowCombatRefs = true}).isSupported()) << prop;
    }
}

// The accepted properties answer from the facts the callers fill, and only Unknown when a fact is missing.
TEST(T8_025SelectorTerms, CombatPropsAnswerFromFilledFacts)
{
    CardFacts f = creature();
    EXPECT_EQ(ValidSelector::parse("Creature.blockingSource", {.allowCombatRefs = true}).matches(f), Match::Unknown);
    f.blockingSourceKnown = true;
    f.blockingSource = true;
    EXPECT_EQ(ValidSelector::parse("Creature.blockingSource", {.allowCombatRefs = true}).matches(f), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.blockingSelf", {.allowCombatRefs = true}).matches(f), Match::Yes);

    f.blockedBySourceKnown = true;
    f.blockedBySource = false;
    EXPECT_EQ(ValidSelector::parse("Creature.blockedBySource", {.allowCombatRefs = true}).matches(f), Match::No);
    EXPECT_EQ(ValidSelector::parse("Creature.blockedBySourceLKI", {.allowCombatRefs = true}).matches(f), Match::No);

    f.blockedThisTurnKnown = true;
    f.blockedThisTurn = true;
    EXPECT_EQ(ValidSelector::parse("Creature.blockedThisTurn", {.allowCombatRefs = true}).matches(f), Match::Yes);

    f.blockingRememberedKnown = true;
    f.blockingRemembered = true;
    EXPECT_EQ(ValidSelector::parse("Creature.blockingRemembered", {.allowCombatRefs = true}).matches(f), Match::Yes);
    f.blockedByRememberedKnown = true;
    f.blockedByRemembered = true;
    EXPECT_EQ(ValidSelector::parse("Creature.isBlockedByRemembered", {.allowCombatRefs = true}).matches(f), Match::Yes);
}

// COMBAT-REFS: `attacking <player spec>` reads the attack's defender. TriggeredAttackedTarget parses as the
// trigger's defending player, so it answers like TriggeredDefendingPlayer.
TEST(T8_025SelectorTerms, AttackingPlayerFormsReadTheFacts)
{
    CardFacts f = creature();
    f.attacking = true;
    f.attackingYouKnown = true;
    f.attackingYou = true;
    f.ownedBy.triggeredDefender = 7;
    f.combat.attackingDefenderKnown = true;
    f.combat.attackingDefenderId = 7;
    for (const char *form : {"Creature.attacking You", "Creature.attacking TriggeredAttackedTarget",
                             "Creature.attacking TriggeredDefendingPlayer"}) {
        const QString text = QString::fromLatin1(form);
        EXPECT_TRUE(ValidSelector::parse(text, {.allowCombatRefs = true}).isSupported()) << form;
        EXPECT_EQ(ValidSelector::parse(text, {.allowCombatRefs = true}).matches(f), Match::Yes) << form;
    }
    EXPECT_EQ(ValidSelector::parse("Creature.!attacking You", {.allowCombatRefs = true}).matches(f), Match::No);
    // `attacking Opponent` is the negation of the same fact.
    f.attackingYou = false;
    EXPECT_EQ(ValidSelector::parse("Creature.attacking Opponent", {.allowCombatRefs = true}).matches(f), Match::Yes);
    // Without the defender fact the form is Unknown, never No.
    f.combat.attackingDefenderKnown = false;
    EXPECT_EQ(ValidSelector::parse("Creature.attacking TriggeredAttackedTarget", {.allowCombatRefs = true}).matches(f),
              Match::Unknown);
}

// COMBAT-GROUPS: the group handlers that call fillCombatRelations for every permanent they scan may read the
// combat-state properties; the allowlist names every one of them.
TEST(T8_025SelectorTerms, GroupHandlersReadCombatState)
{
    for (const char *text :
         {"SP$ DestroyAll | ValidCards$ Creature.blockingSource",
          "SP$ PumpAll | ValidCards$ Creature.blockingSource | NumAtt$ +1",
          "SP$ DamageAll | ValidCards$ Creature.blockingSource | NumDmg$ 1",
          "SP$ PutCounterAll | ValidCards$ Creature.blockingSource | CounterType$ P1P1 | "
          "CounterNum$ 1",
          "SP$ TapAll | ValidCards$ Creature.blockingSource", "SP$ UntapAll | ValidCards$ Creature.blockingSource",
          "SP$ TapOrUntapAll | ValidCards$ Creature.blockingSource",
          "SP$ TaporUntapAll | ValidCards$ Creature.blockingSource"}) {
        EXPECT_EQ(reasonsOf(QString::fromLatin1(text)), QStringList{}) << text;
    }
}

// SELX: every key whose resolve binds the selector's X (or Y/named) SVar is read with that SVar; without it the
// stat test stays manual.
TEST(T8_025SelectorTerms, GroupKeysBindXFromSVars)
{
    const QMap<QString, QString> svars = xSvar();
    for (const char *text :
         {"SP$ DestroyAll | ValidCards$ Creature.powerLTX",
          "SP$ Discard | Mode$ TgtChoose | DiscardValid$ Creature.powerLTX",
          "SP$ Sacrifice | SacValid$ Creature.powerLTX", "SP$ Sacrifice | ValidCard$ Creature.powerLTX",
          "SP$ PumpAll | ValidCards$ Creature.powerLTX | NumAtt$ +1",
          "SP$ DamageAll | ValidCards$ Creature.powerLTX | NumDmg$ 1",
          "SP$ PutCounterAll | ValidCards$ Creature | ValidCards2$ Creature.powerLTX | "
          "CounterType$ P1P1 | CounterNum$ 1 | CounterType2$ P1P1 | CounterNum2$ 1",
          "SP$ TapAll | ValidCards$ Creature.powerLTX", "SP$ UntapAll | ValidCards$ Creature.powerLTX",
          "SP$ TapOrUntapAll | ValidCards$ Creature.powerLTX", "SP$ TaporUntapAll | ValidCards$ Creature.powerLTX"}) {
        const QString link = QString::fromLatin1(text);
        EXPECT_EQ(reasonsOf(link, &svars), QStringList{}) << text;
        EXPECT_TRUE(reasonsOf(link).contains(QStringLiteral("valid:powerLTX"))) << text;
    }
    // The same key with an SVar the count parser cannot read stays manual.
    const QMap<QString, QString> bad = xSvar(QStringLiteral("Madeup$Thing"));
    EXPECT_TRUE(reasonsOf(QStringLiteral("SP$ TapAll | ValidCards$ Creature.powerLTX"), &bad)
                    .contains(QStringLiteral("valid:powerLTX")));
}

// SHARES-REFS: one reference set feeds every shares-with test; the name test also reads the zone sets, and a
// reference the facts do not carry is refused rather than accepted as Unknown forever.
TEST(T8_025SelectorTerms, SharesRefsAreOneSharedSet)
{
    for (const char *ref : {"Self", "Enchanted", "Equipped", "ChosenCard", "Imprinted", "Targeted", "TriggeredCard",
                            "TriggeredCardLKICopy", "TriggeredAttacker", "TriggeredAttackerLKICopy", "TriggeredCards",
                            "Remembered", "Sacrificed", "Exiled", "Discarded"}) {
        for (const char *form :
             {"Creature.sharesNameWith ", "Creature.sharesCreatureTypeWith ", "Creature.sharesCardTypeWith ",
              "Creature.sharesColorWith ", "Creature.sharesLandTypeWith ", "Creature.sharesCMCWith "}) {
            const QString text = QString::fromLatin1(form) + QLatin1String(ref);
            // #2288: the colour test reads only the references the facts carry colours for (`Sacrificed` since #3822).
            const bool colorOfASet =
                QLatin1String(form) == QLatin1String("Creature.sharesColorWith ") &&
                QSet<QString>{"TriggeredAttacker", "TriggeredAttackerLKICopy", "TriggeredCards", "Remembered", "Exiled",
                              "Discarded"}
                    .contains(QLatin1String(ref));
            EXPECT_EQ(ValidSelector::parse(text).isSupported(), !colorOfASet) << text.toStdString();
        }
    }
    for (const char *ref :
         {"YourGraveyard", "Graveyard", "Battlefield", "NonToken", "OtherYourBattlefield", "Room.YouCtrl"}) {
        const QString name = QStringLiteral("Creature.sharesNameWith ") + QLatin1String(ref);
        const QString type = QStringLiteral("Creature.sharesCreatureTypeWith ") + QLatin1String(ref);
        EXPECT_TRUE(ValidSelector::parse(name).isSupported()) << ref;
        EXPECT_FALSE(ValidSelector::parse(type).isSupported()) << ref;
    }
    EXPECT_FALSE(ValidSelector::parse("Creature.sharesCreatureTypeWith Valid").isSupported());
}

// The shares tests answer from the reference sets the facts carry.
TEST(T8_025SelectorTerms, SharesMatchFromFacts)
{
    CardFacts f = creature();
    f.types.append(QStringLiteral("Elf"));
    f.nameKnown = true;
    f.name = QStringLiteral("Test Elf");
    f.rememberedRef.names.known = true;
    f.rememberedRef.names.names = {QStringLiteral("Test Elf")};
    f.rememberedRef.types.known = true;
    f.rememberedRef.types.types = {QStringLiteral("Creature"), QStringLiteral("Elf")};
    EXPECT_EQ(ValidSelector::parse("Creature.sharesNameWith Remembered").matches(f), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Creature.sharesCreatureTypeWith Remembered").matches(f), Match::Yes);
    f.rememberedRef.names.names = {QStringLiteral("Other")};
    f.rememberedRef.types.types = {QStringLiteral("Goblin")};
    EXPECT_EQ(ValidSelector::parse("Creature.sharesNameWith Remembered").matches(f), Match::No);
    EXPECT_EQ(ValidSelector::parse("Creature.sharesCreatureTypeWith Remembered").matches(f), Match::No);
    EXPECT_EQ(ValidSelector::parse("Creature.doesNotShareNameWith Remembered").matches(f), Match::Yes);
    // A reference the caller did not supply is Unknown, not a match.
    EXPECT_EQ(ValidSelector::parse("Creature.sharesCreatureTypeWith TriggeredAttacker").matches(f), Match::Unknown);
}
