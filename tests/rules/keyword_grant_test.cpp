// Lines below are real `S:` lines from Forge's cardsfolder (card named in each comment); the cards are not copied.

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/statics/static_checks.h>

using namespace rules;

namespace
{
KeywordGrant grant(const char *line)
{
    return KeywordGrant::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

CardFacts creature(bool youControl = true)
{
    CardFacts c;
    c.typesKnown = true;
    c.types = {"Creature"};
    c.youControl = youControl;
    return c;
}
} // namespace

TEST(KeywordGrant, ControlledCreatures)
{
    // Samut, Haztoret's Champion
    const KeywordGrant g = grant("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Haste | "
                                 "Description$ Creatures you control have haste.");
    EXPECT_TRUE(g.supported());
    EXPECT_EQ(g.keywords, QStringList({"Haste"}));
    EXPECT_EQ(g.affected.matches(creature(true)), Match::Yes);
    EXPECT_EQ(g.affected.matches(creature(false)), Match::No);
}

TEST(KeywordGrant, EnchantedCreature)
{
    // Air Bladder
    const KeywordGrant g = grant("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
                                 "AddKeyword$ Flying | Description$ Enchanted creature has flying.");
    EXPECT_TRUE(g.supported());
    CardFacts c = creature();
    EXPECT_EQ(g.affected.matches(c), Match::No);
    c.sourceAttachedTo = true;
    EXPECT_EQ(g.affected.matches(c), Match::Yes);
}

TEST(KeywordGrant, EquippedCreatureWithPowerBonus)
{
    // Aegis of the Legion
    const KeywordGrant g = grant("Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | "
                                 "AddPower$ 1 | AddToughness$ 1 | AddKeyword$ Mentor | "
                                 "Description$ Equipped creature gets +1/+1 and has mentor.");
    EXPECT_TRUE(g.supported());
    EXPECT_EQ(g.keywords, QStringList({"Mentor"}));
    CardFacts c = creature();
    c.sourceAttachedTo = true;
    EXPECT_EQ(g.affected.matches(c), Match::Yes);
}

TEST(KeywordGrant, EquippedByInSelector)
{
    const KeywordGrant g = grant("Mode$ Continuous | Affected$ Creature.EquippedBy | AddKeyword$ Flying");
    EXPECT_TRUE(g.supported());
    CardFacts c = creature();
    EXPECT_EQ(g.affected.matches(c), Match::No);
    c.sourceAttachedTo = true;
    EXPECT_EQ(g.affected.matches(c), Match::Yes);
}

TEST(KeywordGrant, SelfWithoutCondition)
{
    const KeywordGrant g = grant("Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying");
    EXPECT_TRUE(g.supported());
    CardFacts c = creature();
    EXPECT_EQ(g.affected.matches(c), Match::No);
    c.isSource = true;
    EXPECT_EQ(g.affected.matches(c), Match::Yes);
}

TEST(KeywordGrant, SeveralKeywords)
{
    // Akroma's Memorial
    const KeywordGrant g = grant("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying & First Strike & "
                                 "Vigilance & Trample & Haste & Protection from black & Protection from red | "
                                 "Description$ Creatures you control have flying, first strike, and more.");
    EXPECT_EQ(g.keywords.size(), 7);
    EXPECT_EQ(g.keywords.at(1), QString("First Strike"));
    EXPECT_FALSE(g.supported()); // protection needs its colour enforced
    EXPECT_TRUE(g.unsupported.contains("keyword:Protection from black"));
}

TEST(KeywordGrant, PresenceGateIsSupportedAndKept)
{
    // Bladewing's Thrall
    const KeywordGrant g = grant("Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying | "
                                 "IsPresent$ Dragon.YouCtrl | Description$ CARDNAME has flying as long as you "
                                 "control a Dragon.");
    EXPECT_TRUE(g.present);
    EXPECT_TRUE(g.supported());
    EXPECT_TRUE(g.condition.conditional);
    EXPECT_TRUE(g.condition.hasPresence);
}

TEST(KeywordGrant, SVarGateNeedsAMeasurableSVar)
{
    // Tom Bombadil
    const char *line = "Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Hexproof & Indestructible | "
                       "CheckSVar$ X | SVarCompare$ GE4 | Description$ x";
    const QMap<QString, QString> svars{{"X", "Count$Valid Saga.YouCtrl$CardCounters.LORE"}};
    const KeywordGrant known = KeywordGrant::parse(ScriptAbility::parse(QString::fromLatin1(line)), svars);
    EXPECT_TRUE(known.supported());
    EXPECT_TRUE(known.condition.hasSVarCheck);
    const KeywordGrant missing = KeywordGrant::parse(ScriptAbility::parse(QString::fromLatin1(line)));
    EXPECT_FALSE(missing.supported());
    EXPECT_TRUE(missing.unsupported.contains("svar-missing:X"));
}

TEST(KeywordGrant, OtherConditionsKeepItManual)
{
    const KeywordGrant g = grant("Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying | "
                                 "Condition$ TestNeverSupported | Description$ x");
    EXPECT_TRUE(g.present);
    EXPECT_FALSE(g.supported());
    EXPECT_TRUE(g.unsupported.contains("param:Continuous.Condition"));
    const KeywordGrant compare = grant("Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying | "
                                       "IsPresent$ Dragon.YouCtrl | PresentCompare$ XX1");
    EXPECT_FALSE(compare.supported());
}

TEST(KeywordGrant, UnsupportedSelectorOrAffected)
{
    // Angelic Cub
    const KeywordGrant g =
        grant("Mode$ Continuous | AffectedDefined$ Remembered | AddKeyword$ Flying | Description$ x");
    EXPECT_FALSE(g.supported());
    EXPECT_FALSE(grant("Mode$ Continuous | AddKeyword$ Flying").supported());
}

TEST(KeywordGrant, NotAKeywordStatic)
{
    EXPECT_FALSE(grant("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1").present);
    EXPECT_FALSE(grant("Mode$ CantBlockBy | AddKeyword$ Flying").present);
    EXPECT_FALSE(grant("SP$ Draw | AddKeyword$ Flying").present);
    EXPECT_FALSE(KeywordGrant::parse(ScriptAbility()).present);
}

TEST(KeywordGrant, FixedWardIsAcceptedOthersAreNot)
{
    EXPECT_TRUE(grant("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Ward:2").supported());
    EXPECT_TRUE(grant("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Ward:{1}{U}").supported());
    EXPECT_FALSE(grant("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Ward:Pay 3 life").supported());
}

TEST(PtStaticAffectedDefined, EnchantedAndEquippedReadAsAttachedTo)
{
    for (const char *line : {"Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 2 | "
                             "AddToughness$ 2 | AddKeyword$ Flying",
                             "Mode$ Continuous | AffectedDefined$ Equipped | AddPower$ 1"}) {
        const PtStatic pt = PtStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
        EXPECT_EQ(pt.kind, PtStatic::Additive) << line;
        CardFacts c = creature();
        EXPECT_EQ(pt.affected.matches(c), Match::No) << line;
        c.sourceAttachedTo = true;
        EXPECT_EQ(pt.affected.matches(c), Match::Yes) << line;
    }
    const PtStatic remembered =
        PtStatic::parse(ScriptAbility::parse("Mode$ Continuous | AffectedDefined$ Remembered | AddPower$ 1"));
    EXPECT_NE(remembered.kind, PtStatic::Additive);
}

TEST(KeywordGrant, SelfWhileAttackingReadsTheFilter)
{
    // Ainok Artillerist style: AffectedDefined$ Self narrowed by Affected$
    const KeywordGrant g =
        grant("Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.attacking | AddKeyword$ Trample");
    EXPECT_TRUE(g.supported());
    CardFacts self = creature();
    self.isSource = true;
    EXPECT_EQ(g.affected.matches(self), Match::No);
    self.attacking = true;
    EXPECT_EQ(g.affected.matches(self), Match::Yes);
    CardFacts other = creature();
    other.attacking = true;
    EXPECT_EQ(g.affected.matches(other), Match::No);
}

TEST(KeywordGrant, SelfWithCounterThreshold)
{
    const KeywordGrant g =
        grant("Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.counters_GE1_P1P1 | AddKeyword$ Reach");
    EXPECT_TRUE(g.supported());
    CardFacts self = creature();
    self.isSource = true;
    EXPECT_EQ(g.affected.matches(self), Match::Unknown); // unnamed counters may exist
    self.countersKnown = true;
    EXPECT_EQ(g.affected.matches(self), Match::No);
    self.counters["P1P1"] = 1;
    EXPECT_EQ(g.affected.matches(self), Match::Yes);
}

TEST(KeywordGrant, AttachedBySelfIsTheAttachedCard)
{
    const KeywordGrant g = grant("Mode$ Continuous | AffectedDefined$ AttachedBy Self | AddKeyword$ Flying");
    EXPECT_TRUE(g.supported());
    CardFacts c = creature();
    c.sourceAttachedTo = true;
    EXPECT_EQ(g.affected.matches(c), Match::Yes);
    EXPECT_EQ(g.affected.matches(creature()), Match::No);
}

TEST(KeywordGrant, TribalSubtypeFilter)
{
    // Banding Sliver
    const KeywordGrant g = grant("Mode$ Continuous | Affected$ Permanent.Sliver | AddKeyword$ Banding");
    EXPECT_TRUE(g.affected.isSupported());
    CardFacts sliver = creature();
    sliver.types = {"Creature", "Sliver"};
    EXPECT_EQ(g.affected.matches(sliver), Match::Yes);
    EXPECT_EQ(g.affected.matches(creature()), Match::No);
    EXPECT_FALSE(ValidSelector::parse("Card.Unreadable").isSupported()); // a property that only looks like a type
}

TEST(KeywordGrant, NamedConditionAndAddTypeShareTheLine)
{
    const KeywordGrant gated = grant("Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying | "
                                     "Condition$ PlayerTurn | Description$ x");
    EXPECT_TRUE(gated.supported());
    EXPECT_EQ(gated.condition.named, "PlayerTurn");
    const KeywordGrant typed = grant("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
                                     "AddPower$ 4 | AddToughness$ 4 | AddKeyword$ Flying | AddType$ Angel");
    EXPECT_TRUE(typed.supported());
    const TypeGrant types = TypeGrant::parse(ScriptAbility::parse(QStringLiteral(
        "Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 4 | AddToughness$ 4 | "
        "AddKeyword$ Flying | AddType$ Angel")));
    EXPECT_TRUE(types.supported());
    EXPECT_EQ(types.types, QStringList{"Angel"});
}

namespace
{
/// Reads a real script from FORGE_CARDSFOLDER (by file name under its letter folder); false when unavailable.
bool realFace(const char *file, CardFace &face)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        return false;
    }
    const QString name = QString::fromLatin1(file);
    QFile f(folder + QLatin1Char('/') + name.at(0) + QLatin1Char('/') + name);
    if (!f.open(QIODevice::ReadOnly)) {
        return false;
    }
    const CardScript script = CardScript::parse(QString::fromUtf8(f.readAll()));
    if (script.faces.isEmpty()) {
        return false;
    }
    face = script.faces.first();
    return true;
}
} // namespace

TEST(KeywordGrantRealCards, DisplayedKeywordGrantsAreNoLongerRefused)
{
    for (const char *file : {"rhythm_of_the_wild.txt", "cybermen_squadron.txt"}) {
        CardFace face;
        if (!realFace(file, face)) {
            GTEST_SKIP() << "set FORGE_CARDSFOLDER to a Forge cardsfolder";
        }
        const FaceSupport support = checkSupport(face);
        EXPECT_FALSE(support.vetoReasons.contains(QStringLiteral("static-param:Continuous.AddKeyword"))) << file;
        EXPECT_FALSE(support.vetoReasons.join(QLatin1Char(',')).contains(QStringLiteral("keyword:"))) << file;
    }
}

// #3598: the server reads the commanders' colour identity, so Commander's Plate is no longer refused.
TEST(KeywordGrantRealCards, ProtectionFromColorsOutsideTheCommanderIdentityIsRead)
{
    CardFace face;
    if (!realFace("commanders_plate.txt", face)) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to a Forge cardsfolder";
    }
    const FaceSupport support = checkSupport(face);
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(QLatin1Char(',')).toStdString();
}

// J2a: made-up faces. Plain and parameterised keywords the server only shows (or keeps manual) are now grantable.
namespace
{
QStringList j2aReasons(const char *line)
{
    CardFace face;
    QStringList reasons;
    QStringList manualReasons;
    statics::checkContinuous(face, ScriptAbility::parse(QString::fromLatin1(line)), reasons, &manualReasons);
    reasons += manualReasons;
    return reasons;
}
} // namespace

TEST(KeywordGrantJ2a, HostExceptionOnProtectionIsReadAndOtherExceptionsStayRefused)
{
    for (const char *kw : {"Protection:Card.Black:black:Card.CardUID_HostCardUID",
                           "Protection:Card.ChosenColor:chosenColor:Card.CardUID_HostCardUID",
                           "Protection:Enchantment:enchantments:Card.CardUID_HostCardUID"}) {
        const QString line =
            QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | AddKeyword$ ") + QString::fromLatin1(kw);
        const KeywordGrant g = KeywordGrant::parse(ScriptAbility::parse(line), {}, true);
        EXPECT_TRUE(g.supported()) << kw << ' ' << g.unsupported.join(',').toStdString();
        EXPECT_TRUE(j2aReasons(line.toLatin1().constData()).isEmpty()) << kw;
    }
    const QString other = QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | AddKeyword$ "
                                         "Protection:Card.Black:black:Aura.YouCtrl");
    EXPECT_TRUE(KeywordGrant::parse(ScriptAbility::parse(other), {}, true).supported());
    EXPECT_TRUE(j2aReasons(other.toLatin1().constData()).isEmpty());
    const QString five = QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | AddKeyword$ "
                                        "Protection:Card.Black:black:Card.CardUID_HostCardUID:extra");
    EXPECT_FALSE(KeywordGrant::parse(ScriptAbility::parse(five), {}, true).supported());
}

TEST(KeywordGrantJ2a, ShownKeywordsAreGrantableAndManualFamiliesReportTheirReason)
{
    for (const char *kw : {"Banding", "Phasing", "Flanking", "Provoke", "Unleash", "Extort", "Renown:1", "Exploit",
                           "Living Weapon", "Umbra armor", "Bands with other:Creature.Legendary:legendary creatures"}) {
        const QByteArray line = QByteArray("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ ") + kw;
        EXPECT_TRUE(j2aReasons(line.constData()).isEmpty())
            << kw << ' ' << j2aReasons(line.constData()).join(',').toStdString();
    }
    // GRANTED-KW-MANUAL: these triggered families used to pass as informational and silently did nothing; the static
    // now reports the family by name so the support badge tells the player to apply the trigger by hand.
    for (const char *kw : {"Annihilator:2", "Afflict:3", "Modular:1", "Afterlife:1", "Poisonous:3", "Absorb:1"}) {
        const QByteArray line = QByteArray("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ ") + kw;
        const QStringList reasons = j2aReasons(line.constData());
        const QString family = QString::fromLatin1(kw).section(QLatin1Char(':'), 0, 0);
        EXPECT_TRUE(reasons.contains(QStringLiteral("granted-kw-manual:") + family))
            << kw << ' ' << reasons.join(',').toStdString();
    }
    // A variable amount and keywords with their own machinery stay refused.
    for (const char *kw : {"Annihilator:X", "Afflict:0", "Bands with other"}) {
        const QByteArray line = QByteArray("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ ") + kw;
        EXPECT_FALSE(j2aReasons(line.constData()).isEmpty()) << kw;
    }
}

// L7: Pump KW$ grants the server reads from the granted list (made-up lines).
TEST(KeywordGrantL7, PumpGrantsOfColourProtectionBandingAndDamagePreventionAreRead)
{
    for (const char *kw :
         {"Banding", "Protection from red", "Protection from black", "Protection from green", "Protection from blue",
          "Protection from white", "Prevent all damage that would be dealt to CARDNAME.",
          "Prevent all damage that would be dealt by CARDNAME.",
          "Prevent all damage that would be dealt to and dealt by CARDNAME.",
          "Prevent all combat damage that would be dealt to CARDNAME.",
          "Prevent all combat damage that would be dealt by CARDNAME.",
          "Prevent all combat damage that would be dealt to and dealt by CARDNAME."}) {
        QStringList unsupported;
        EXPECT_EQ(pumpKeywords(QString::fromLatin1(kw), &unsupported), QStringList{QString::fromLatin1(kw)}) << kw;
        EXPECT_TRUE(unsupported.isEmpty()) << kw;
    }
}

TEST(KeywordGrantL7, SuspendAndOtherProtectionFormsStayRefusedWithAReason)
{
    for (const char *kw : {"Protection from everything", "Protection from red and from blue",
                           "Prevent all damage that would be dealt to you."}) {
        QStringList unsupported;
        EXPECT_TRUE(pumpKeywords(QString::fromLatin1(kw), &unsupported).isEmpty()) << kw;
        EXPECT_EQ(unsupported, QStringList{QString::fromLatin1(kw)}) << kw;
    }
}
