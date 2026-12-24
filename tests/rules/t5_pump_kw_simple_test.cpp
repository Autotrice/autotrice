// T5A-PUMP-KW-SIMPLE: a Pump's `KW$` may be a plain keyword nothing reads, a parameterised family the server reads
// (Protection, landwalk, Ward, can't attack/block) or a numbered family shown on the card whose trigger stays with the
// players. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/protection_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
/// `pumpKeywords` reads @p kw with no refusal.
QStringList granted(const char *kw)
{
    QStringList refused;
    const QStringList got = pumpKeywords(QString::fromLatin1(kw), &refused);
    EXPECT_TRUE(refused.isEmpty()) << kw << " refused: " << refused.join(',').toStdString();
    return got;
}

/// The unsupported reasons of a whole `SP$ Pump` link.
QStringList pumpReasons(const char *kw)
{
    return checkAbilityLink(
        ScriptAbility::parse(QStringLiteral("SP$ Pump | ValidTgts$ Creature | KW$ ") + QString::fromLatin1(kw)));
}
} // namespace

TEST(T5PumpKwSimple, PlainKeywordsAreGrantedWithNoReader)
{
    // The pumped card shows them and the trigger each stands for stays with the players, as for the printed keyword.
    for (const char *kw : {"Double team", "Battle cry", "Melee", "Exalted", "Flanking", "Prowess"}) {
        EXPECT_EQ(granted(kw), QStringList{QString::fromLatin1(kw)}) << kw;
        EXPECT_TRUE(pumpReasons(kw).isEmpty()) << kw << pumpReasons(kw).join(',').toStdString();
    }
}

TEST(T5PumpKwSimple, DefenderIsReadByTheAttackCheck)
{
    EXPECT_EQ(granted("Defender"), QStringList{QStringLiteral("Defender")});
    EXPECT_TRUE(pumpReasons("Defender").isEmpty());
}

TEST(T5PumpKwSimple, PileMarkersAreKept)
{
    EXPECT_EQ(granted("\"Left\" pile"), QStringList{QStringLiteral("\"Left\" pile")});
    EXPECT_EQ(granted("\"Right\" pile"), QStringList{QStringLiteral("\"Right\" pile")});
    EXPECT_TRUE(pumpReasons("\"Left\" pile & Flying").isEmpty());
}

TEST(T5PumpKwSimple, HiddenRestrictionsBecomeTheMarkersCombatReads)
{
    EXPECT_EQ(granted("HIDDEN CARDNAME can't attack."), QStringList{QString::fromLatin1(kPumpCantAttack)});
    EXPECT_EQ(granted("CARDNAME can't attack."), QStringList{QString::fromLatin1(kPumpCantAttack)});
    EXPECT_EQ(granted("CARDNAME can't block."), QStringList{QString::fromLatin1(kPumpCantBlock)});
    EXPECT_EQ(granted("HIDDEN CARDNAME can't attack or block."),
              (QStringList{QString::fromLatin1(kPumpCantBlock), QString::fromLatin1(kPumpCantAttack)}));
    // No reader for the redirection shield: it is shown as written.
    EXPECT_EQ(granted("HIDDEN Damage that would be dealt to CARDNAME can't be redirected."),
              QStringList{QStringLiteral("Damage that would be dealt to CARDNAME can't be redirected.")});
    for (const char *kw : {"HIDDEN CARDNAME can't attack.", "CARDNAME can't block."}) {
        EXPECT_TRUE(pumpReasons(kw).isEmpty()) << kw;
    }
}

TEST(T5PumpKwSimple, ProtectionFamilyKeepsItsQuality)
{
    for (const char *kw :
         {"Protection", "Protection:Creature", "Protection:Creature.OppCtrl:creatures your opponents control",
          "Protection:Creature.nonHuman:non-Human creatures.", "Protection:Spell.Instant",
          "Protection:Player.PlayerUID_ChosenPlayerUID:ChosenPlayerName",
          "Protection:Player.OpponentOf PlayerUID_ChosenPlayerUID:all opponents of ChosenPlayerName"}) {
        EXPECT_EQ(granted(kw), QStringList{QString::fromLatin1(kw)}) << kw;
        EXPECT_TRUE(pumpReasons(kw).isEmpty()) << kw << pumpReasons(kw).join(',').toStdString();
    }
    // A quality the selector can read protects for real; one it can't is kept as Unknown, so the players decide.
    const ProtectionSpec known = ProtectionSpec::parse(QStringLiteral("Protection:Creature"));
    EXPECT_TRUE(known.present);
    EXPECT_TRUE(known.selector.isSupported());
    // The Spell base is read by every selector since #2170, so protection from instants is a known quality.
    const ProtectionSpec spell = ProtectionSpec::parse(QStringLiteral("Protection:Spell.Instant"));
    EXPECT_TRUE(spell.present);
    EXPECT_TRUE(spell.selector.isSupported());
    const ProtectionSpec bogus = ProtectionSpec::parse(QStringLiteral("Protection:Creature.bogusWord"));
    EXPECT_TRUE(bogus.present);
    EXPECT_FALSE(bogus.selector.isSupported());
    const QList<ProtectionSpec> unreadable = ProtectionSpec::allIn({QStringLiteral("Protection")});
    ASSERT_EQ(unreadable.size(), 1);
    EXPECT_TRUE(unreadable[0].unreadable);
}

TEST(T5PumpKwSimple, LandwalkFamilyKeepsTheTypeText)
{
    for (const char *kw : {"Landwalk", "Landwalk:Land", "Landwalk:ChosenType",
                           "Landwalk:ChosenType.Snow:Snow ChosenType", "Landwalk:Forest"}) {
        EXPECT_EQ(granted(kw), QStringList{QString::fromLatin1(kw)}) << kw;
    }
    QStringList refused;
    EXPECT_TRUE(pumpKeywords(QStringLiteral("Landwalk:"), &refused).isEmpty());
    EXPECT_EQ(refused, QStringList{QStringLiteral("Landwalk:")});
}

TEST(T5PumpKwSimple, NumberedFamiliesAndFixedWardAreGranted)
{
    for (const char *kw : {"Rampage:2", "Rampage:3", "Annihilator:1", "Firebending:2", "Firebending:4", "Firebending:5",
                           "Mobilize:1", "Ward:1"}) {
        EXPECT_EQ(granted(kw), QStringList{QString::fromLatin1(kw)}) << kw;
        EXPECT_TRUE(pumpReasons(kw).isEmpty()) << kw << pumpReasons(kw).join(',').toStdString();
    }
    QStringList refused;
    EXPECT_TRUE(pumpKeywords(QStringLiteral("Rampage:0"), &refused).isEmpty());
    EXPECT_FALSE(refused.isEmpty());
    EXPECT_TRUE(pumpKeywords(QStringLiteral("Ward:"), &refused).isEmpty());
}

TEST(T5PumpKwSimple, MixedListGrantsEveryPart)
{
    EXPECT_EQ(granted("Protection:Creature & Ward:1 & Rampage:2 & Exalted & HIDDEN CARDNAME can't attack."),
              (QStringList{QStringLiteral("Protection:Creature"), QStringLiteral("Ward:1"), QStringLiteral("Rampage:2"),
                           QStringLiteral("Exalted"), QString::fromLatin1(kPumpCantAttack)}));
}

TEST(T5PumpKwSimple, UnlistedKeywordsStillRefuse)
{
    for (const char *kw : {"Frobnicate", "Rampage", "Ward:CardManaCost ExileFromGrave<2/Card.Other/other>"}) {
        QStringList refused;
        EXPECT_TRUE(pumpKeywords(QString::fromLatin1(kw), &refused).isEmpty()) << kw;
        EXPECT_FALSE(refused.isEmpty()) << kw;
        EXPECT_FALSE(pumpReasons(kw).isEmpty()) << kw;
    }
}
