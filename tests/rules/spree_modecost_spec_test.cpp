// W22-15: Spree ModeCost$ parsing, validation, cost planning, and support checks.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *text)
{
    const FaceSupport s = supportOf(QString::fromLatin1(text));
    return !s.vetoed && s.abilities.size() == 1 && s.abilities[0].supported;
}

ManaPool pool(int w, int u, int b, int r, int g, int c)
{
    ManaPool p;
    p.w = w;
    p.u = u;
    p.b = b;
    p.r = r;
    p.g = g;
    p.c = c;
    return p;
}
} // namespace

TEST(SpreeModecostSpecTest, ModeCostSpecParsesValidCosts)
{
    const ScriptAbility none = ScriptAbility::parse("DB$ Draw | NumCards$ 1");
    const ModeCostSpec absent = ModeCostSpec::parse(none);
    EXPECT_FALSE(absent.present);
    EXPECT_TRUE(absent.valid);

    for (const char *expr : {"0", "1", "3", "5 U", "B B", "PayLife<2>", "2 PayLife<3>"}) {
        const ScriptAbility link = ScriptAbility::parse(
            QStringLiteral("DB$ Draw | ModeCost$ %1 | NumCards$ 1").arg(QString::fromLatin1(expr)));
        const ModeCostSpec spec = ModeCostSpec::parse(link);
        EXPECT_TRUE(spec.present) << expr;
        EXPECT_TRUE(spec.valid) << expr << ": " << spec.reasons.join(',').toStdString();
        EXPECT_TRUE(spec.reasons.isEmpty()) << expr;
    }

    const ScriptAbility link = ScriptAbility::parse("DB$ Draw | ModeCost$ 1 U | NumCards$ 1");
    const ScriptAbility stripped = stripModeCost(link);
    EXPECT_FALSE(stripped.has("ModeCost"));
    EXPECT_EQ(stripped.param("NumCards"), "1");
}

TEST(SpreeModecostSpecTest, ModeCostSpecRejectsInvalidCosts)
{
    for (const char *expr : {"", "X", "Sac<1/Creature>", "T", "Q", "no cost", "garbage", "SubCounter<1/LOYALTY>"}) {
        const ScriptAbility link = ScriptAbility::parse(
            QStringLiteral("DB$ Draw | ModeCost$ %1 | NumCards$ 1").arg(QString::fromLatin1(expr)));
        const ModeCostSpec spec = ModeCostSpec::parse(link);
        EXPECT_TRUE(spec.present) << expr;
        EXPECT_FALSE(spec.valid) << expr;
        EXPECT_FALSE(spec.reasons.isEmpty()) << expr;
    }
}

TEST(SpreeModecostSpecTest, AddModeCostsAndPlanPayment)
{
    const CardScript spree = CardScript::parse("Name:Test Spree\nManaCost:1 G\nTypes:Sorcery\nK:Spree\n"
                                               "A:SP$ Charm | Choices$ DBRamp,DBToken | MinCharmNum$ 1 | CharmNum$ 2\n"
                                               "SVar:DBRamp:DB$ ChangeZone | ModeCost$ 1 | Origin$ Library | "
                                               "Destination$ Battlefield | ChangeType$ Land.Basic\n"
                                               "SVar:DBToken:DB$ Draw | ModeCost$ 3 | NumCards$ 2\n");
    const CardFace &face = spree.faces[0];
    const ScriptAbility &charm = face.abilities[0];
    const Cost base = Cost::forSpell(face, charm);

    EXPECT_TRUE(charmHasModeCosts(face, charm));

    // One mode: 1 G + 1 = 2 G
    QStringList reasons;
    const Cost oneMode = addModeCosts(base, face, charm, {"DBRamp"}, &reasons);
    EXPECT_TRUE(reasons.isEmpty());
    EXPECT_EQ(oneMode.mana.genericAmount(), 2);
    EXPECT_EQ(oneMode.mana.coloredCount('G'), 1);
    EXPECT_EQ(planPayment(oneMode, pool(0, 0, 0, 0, 2, 0), 0).status, PaymentPlan::Insufficient);
    const PaymentPlan oneForced = planPayment(oneMode, pool(1, 0, 0, 0, 2, 0), 0);
    ASSERT_EQ(oneForced.status, PaymentPlan::Forced);
    EXPECT_EQ(oneForced.payment.spend, pool(1, 0, 0, 0, 2, 0));

    // Two modes: 1 G + 1 + 3 = 5 G
    const Cost bothModes = addModeCosts(base, face, charm, {"DBRamp", "DBToken"}, &reasons);
    EXPECT_TRUE(reasons.isEmpty());
    EXPECT_EQ(bothModes.mana.genericAmount(), 5);
    EXPECT_EQ(bothModes.mana.coloredCount('G'), 1);
    const PaymentPlan bothForced = planPayment(bothModes, pool(5, 0, 0, 0, 1, 0), 0);
    ASSERT_EQ(bothForced.status, PaymentPlan::Forced);
    EXPECT_EQ(bothForced.payment.spend, pool(5, 0, 0, 0, 1, 0));

    // Duplicate mode is rejected when CanRepeatModes$ is absent.
    QStringList dupReasons;
    (void)addModeCosts(base, face, charm, {"DBRamp", "DBRamp"}, &dupReasons);
    EXPECT_FALSE(dupReasons.isEmpty());

    // Unknown mode is rejected.
    QStringList unknownReasons;
    (void)addModeCosts(base, face, charm, {"DBMissing"}, &unknownReasons);
    EXPECT_FALSE(unknownReasons.isEmpty());
}

TEST(SpreeModecostSpecTest, TieredZeroCostAndRepeatableModes)
{
    const CardScript tiered =
        CardScript::parse("Name:Test Tiered\nManaCost:1 U\nTypes:Instant\nK:Tiered\n"
                          "A:SP$ Charm | Choices$ DBA,DBB\n"
                          "SVar:DBA:DB$ Draw | PrecostDesc$ Mild | ModeCost$ 0 | NumCards$ 1\n"
                          "SVar:DBB:DB$ Draw | PrecostDesc$ Heavy | ModeCost$ 4 U | NumCards$ 3\n");
    const CardFace &tFace = tiered.faces[0];
    const ScriptAbility &tCharm = tFace.abilities[0];
    const Cost tBase = Cost::forSpell(tFace, tCharm);
    EXPECT_TRUE(charmHasModeCosts(tFace, tCharm));

    QStringList reasons;
    const Cost zeroMode = addModeCosts(tBase, tFace, tCharm, {"DBA"}, &reasons);
    EXPECT_TRUE(reasons.isEmpty());
    EXPECT_EQ(zeroMode.mana.genericAmount(), 1);
    EXPECT_EQ(zeroMode.mana.coloredCount('U'), 1);
    EXPECT_EQ(zeroMode.mana.shards.size(), 2); // no stray 0 shard

    const Cost heavyMode = addModeCosts(tBase, tFace, tCharm, {"DBB"}, &reasons);
    EXPECT_TRUE(reasons.isEmpty());
    EXPECT_EQ(heavyMode.mana.genericAmount(), 5);
    EXPECT_EQ(heavyMode.mana.coloredCount('U'), 2);

    // Repeatable Charm adds ModeCost$ once per selection.
    const CardScript repeat =
        CardScript::parse("Name:Test Repeat\nManaCost:R\nTypes:Sorcery\nK:Spree\n"
                          "A:SP$ Charm | Choices$ DBPing | MinCharmNum$ 1 | CharmNum$ 2 | CanRepeatModes$ True\n"
                          "SVar:DBPing:DB$ DealDamage | ModeCost$ 1 | ValidTgts$ Player | NumDmg$ 2\n");
    const CardFace &rFace = repeat.faces[0];
    const ScriptAbility &rCharm = rFace.abilities[0];
    const Cost twice = addModeCosts(Cost::forSpell(rFace, rCharm), rFace, rCharm, {"DBPing", "DBPing"}, &reasons);
    EXPECT_TRUE(reasons.isEmpty());
    EXPECT_EQ(twice.mana.genericAmount(), 2);
    EXPECT_EQ(twice.mana.coloredCount('R'), 1);
}

TEST(SpreeModecostSpecTest, CheckSupportCoversSpreeAndTieredAndRejectsStrayModeCost)
{
    const char *spreeRampToken =
        "Name:Test Spree Wild\nManaCost:1 G\nTypes:Sorcery\nK:Spree\n"
        "A:SP$ Charm | Choices$ DBRamp,DBToken | MinCharmNum$ 1 | CharmNum$ 2\n"
        "SVar:DBRamp:DB$ ChangeZone | ModeCost$ 1 | Origin$ Library | Destination$ Battlefield | "
        "ChangeType$ Land.Basic | ChangeNum$ 1\n"
        "SVar:DBToken:DB$ Token | ModeCost$ 3 | TokenScript$ g_x_x_elemental | TokenPower$ X | "
        "TokenToughness$ X | TokenOwner$ You\n"
        "SVar:X:Count$Valid Land.YouCtrl\n";
    const FaceSupport spreeSupport = supportOf(spreeRampToken);
    EXPECT_FALSE(spreeSupport.vetoed);
    ASSERT_EQ(spreeSupport.abilities.size(), 1);
    EXPECT_TRUE(spreeSupport.abilities[0].supported) << spreeSupport.abilities[0].reasons.join(',').toStdString();
    ASSERT_EQ(spreeSupport.keywordLines.size(), 1);
    EXPECT_TRUE(spreeSupport.keywordLines[0].recognised);
    EXPECT_TRUE(spreeSupport.keywordLines[0].parsed);

    const char *tieredCard =
        "Name:Test Tiered Ice\nManaCost:1 U\nTypes:Instant\nK:Tiered\n"
        "A:SP$ Charm | Choices$ DBBlizzard,DBBlizzaga\n"
        "SVar:DBBlizzard:DB$ ChangeZone | PrecostDesc$ Blizzard | ModeCost$ 0 | ValidTgts$ Creature | "
        "Origin$ Battlefield | Destination$ Hand\n"
        "SVar:DBBlizzaga:DB$ ChangeZone | PrecostDesc$ Blizzaga | ModeCost$ 5 U | ValidTgts$ Creature | "
        "Origin$ Battlefield | Destination$ Library | LibraryPosition$ 0 | Shuffle$ True\n";
    const FaceSupport tieredSupport = supportOf(tieredCard);
    EXPECT_FALSE(tieredSupport.vetoed);
    ASSERT_EQ(tieredSupport.abilities.size(), 1);
    EXPECT_TRUE(tieredSupport.abilities[0].supported) << tieredSupport.abilities[0].reasons.join(',').toStdString();
    ASSERT_EQ(tieredSupport.keywordLines.size(), 1);
    EXPECT_TRUE(tieredSupport.keywordLines[0].recognised);
    EXPECT_TRUE(tieredSupport.keywordLines[0].parsed);

    EXPECT_TRUE(supported(
        "Name:Test Spree Draw Destroy Pump\nManaCost:B\nTypes:Sorcery\nK:Spree\n"
        "A:SP$ Charm | Choices$ DBDraw,DBDestroy,DBPump,DBPumpAll | MinCharmNum$ 1 | CharmNum$ 4\n"
        "SVar:DBDraw:DB$ Draw | ModeCost$ B B | NumCards$ 3 | ValidTgts$ Player | SubAbility$ DBLose\n"
        "SVar:DBLose:DB$ LoseLife | LifeAmount$ 3 | Defined$ Targeted\n"
        "SVar:DBDestroy:DB$ Destroy | ModeCost$ 2 | ValidTgts$ Creature\n"
        "SVar:DBPump:DB$ Pump | ModeCost$ 1 | ValidTgts$ Creature | NumAtt$ +2 | NumDef$ +2\n"
        "SVar:DBPumpAll:DB$ PumpAll | ModeCost$ 2 | ValidCards$ Creature.YouCtrl | NumAtt$ +1 | NumDef$ +1\n"));

    // Invalid ModeCost$ on a Charm mode stays unsupported.
    EXPECT_FALSE(supported("Name:Test Bad ModeCost\nManaCost:1\nTypes:Sorcery\nK:Spree\n"
                           "A:SP$ Charm | Choices$ DBBad | MinCharmNum$ 1 | CharmNum$ 1\n"
                           "SVar:DBBad:DB$ Draw | ModeCost$ X | NumCards$ 1\n"));
    EXPECT_FALSE(supported("Name:Test Sac ModeCost\nManaCost:1\nTypes:Sorcery\nK:Spree\n"
                           "A:SP$ Charm | Choices$ DBBad | MinCharmNum$ 1 | CharmNum$ 1\n"
                           "SVar:DBBad:DB$ Draw | ModeCost$ Sac<1/Creature> | NumCards$ 1\n"));

    // Stray ModeCost$ outside a SP$ Charm mode stays unsupported.
    EXPECT_FALSE(supported("Name:Test Stray\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | ModeCost$ 1 | NumCards$ 1\n"));
    EXPECT_FALSE(supported("Name:Test Sub Stray\nManaCost:1\nTypes:Sorcery\nK:Spree\n"
                           "A:SP$ Charm | Choices$ DBDraw | MinCharmNum$ 1 | CharmNum$ 1\n"
                           "SVar:DBDraw:DB$ Draw | ModeCost$ 1 | NumCards$ 1 | SubAbility$ DBLose\n"
                           "SVar:DBLose:DB$ LoseLife | ModeCost$ 1 | LifeAmount$ 1 | Defined$ You\n"));
    EXPECT_FALSE(supported("Name:Test AB Charm\nTypes:Artifact\n"
                           "A:AB$ Charm | Cost$ T | Choices$ DBDraw\n"
                           "SVar:DBDraw:DB$ Draw | ModeCost$ 1 | NumCards$ 1\n"));
}
