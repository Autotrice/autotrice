// t6-cost-trigger: the second pass over trigger root `Cost$` shapes (UnlessSpec::fromTriggerCost): X mana the payer
// announces, a variable counter amount, and the plural triggered-source sacrifice. Scripts are made-up cards in
// Forge syntax unless a comment names the real shape.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>

using namespace rules;

namespace
{
const char *kEnters = "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | "
                      "Execute$ TrigX | TriggerDescription$ x\n";
const char *kAttacks = "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigX | TriggerDescription$ x\n";
const char *kDamage = "T:Mode$ DamageDoneOnce | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | TriggerZones$ "
                      "Battlefield | Execute$ TrigX | TriggerDescription$ x\n";

QStringList reasonsOf(const char *trigger, const QString &execute, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") +
                         QString::fromLatin1(trigger) + QStringLiteral("SVar:TrigX:") + execute + QLatin1Char('\n') +
                         QString::fromLatin1(extra);
    const CardFace face = CardScript::parse(text).faces[0];
    return face.triggers.isEmpty() ? QStringList{QStringLiteral("(no trigger)")}
                                   : checkTriggerLine(face, face.triggers[0]);
}

QStringList costReasons(const char *trigger, const QString &cost, const char *extra = "")
{
    return reasonsOf(trigger, QStringLiteral("AB$ Draw | NumCards$ 1 | Cost$ ") + cost, extra);
}

bool costSupported(const char *trigger, const QString &cost, const char *extra = "")
{
    return costReasons(trigger, cost, extra).isEmpty();
}

QMap<QString, QString> svarsOf(const char *extra)
{
    QMap<QString, QString> svars;
    for (const QString &line : QString::fromLatin1(extra).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString body = line.mid(QStringLiteral("SVar:").size());
        const int colon = body.indexOf(QLatin1Char(':'));
        svars.insert(body.left(colon), body.mid(colon + 1));
    }
    return svars;
}

UnlessSpec specOf(const QString &cost, const char *extra = "")
{
    const QMap<QString, QString> svars = svarsOf(extra);
    const ScriptAbility link =
        UnlessSpec::fromTriggerCost(ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ ") + cost));
    return UnlessSpec::parse(link, &svars);
}

const char *kXPaid = "SVar:X:Count$xPaid\n";
} // namespace

TEST(T6CostTrigger, XManaIsAnnouncedByThePayer)
{
    // Flameblast Dragon / Numa: `Cost$ X R` with `SVar:X:Count$xPaid`: the payer announces X, the pool charges it.
    const UnlessSpec single = specOf("X R", kXPaid);
    EXPECT_TRUE(single.isSupported()) << single.unsupported.join(",").toStdString();
    EXPECT_TRUE(single.manaX);
    EXPECT_EQ(single.xText, QStringLiteral("X"));
    EXPECT_EQ(single.cost.mana.xCount(), 1);
    EXPECT_EQ(single.cost.mana.coloredCount(QLatin1Char('R')), 1);
    EXPECT_TRUE(costSupported(kAttacks, QStringLiteral("X R"), kXPaid));
    // `X X` is the same announced X twice (`SVar:X:Count$xPaid`).
    EXPECT_TRUE(costSupported(kAttacks, QStringLiteral("X X"), kXPaid));
    // Azor (`X W U U`) and Elenda and Azor (`X W U B`).
    EXPECT_TRUE(costSupported(kAttacks, QStringLiteral("X W U U"), kXPaid));
    EXPECT_TRUE(costSupported(kAttacks, QStringLiteral("X W U B"), kXPaid));
}

TEST(T6CostTrigger, XManaTheCardCannotReadStaysManual)
{
    // No SVar X: the X of the cost has no value to price, so the cost stays refused rather than running free.
    EXPECT_FALSE(specOf("X R").isSupported());
    EXPECT_FALSE(costSupported(kAttacks, QStringLiteral("X R")));
    // An X read from elsewhere (Tomakul Phoenix: the card's power) is not the announced X yet.
    EXPECT_FALSE(specOf("X R", "SVar:X:Count$CardPower\n").isSupported());
    // An X outside a trigger root cost is the activation's own: unchanged.
    const UnlessSpec plain = UnlessSpec::parse(ScriptAbility::parse(QStringLiteral("AB$ Draw | UnlessCost$ X R")));
    EXPECT_FALSE(plain.isSupported());
}

TEST(T6CostTrigger, SubCounterAmountMayBeAnSVar)
{
    // Magnanimous Magistrate: `SubCounter<X/REPR>` with `SVar:X:TriggeredCard$CardManaCost`: remove that many.
    const UnlessSpec mag = specOf("SubCounter<X/REPR>", "SVar:X:TriggeredCard$CardManaCost\n");
    EXPECT_TRUE(mag.isSupported()) << mag.unsupported.join(",").toStdString();
    ASSERT_TRUE(mag.hasPart);
    EXPECT_EQ(mag.part.kind, QStringLiteral("SubCounter"));
    const ScriptAbility pay = mag.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("RemoveCounter"));
    EXPECT_EQ(pay.param(QStringLiteral("CounterType")), QStringLiteral("REPR"));
    EXPECT_TRUE(costSupported(kDamage, QStringLiteral("SubCounter<X/REPR>"), "SVar:X:TriggeredCard$CardManaCost\n"));
    // Tetravus: the paid X, asked like a free X.
    const UnlessSpec paid = specOf("SubCounter<X/P1P1>", kXPaid);
    EXPECT_TRUE(paid.isSupported()) << paid.unsupported.join(",").toStdString();
    EXPECT_EQ(paid.xText, QStringLiteral("X"));
    // A loyalty amount is still a planeswalker cost, not an unless cost.
    EXPECT_FALSE(specOf("SubCounter<X/LOYALTY>", kXPaid).isSupported());
}

TEST(T6CostTrigger, PluralTriggeredSourcesAreOnePickAsASacrifice)
{
    // Descendants' Fury: `Sac<1/Card.TriggeredSources>`: sacrifice one of the sources the event names. t8-763: the
    // Sacrifice link's Amount$ makes the payer pick it.
    const UnlessSpec one = specOf("Sac<1/Card.TriggeredSources>");
    ASSERT_TRUE(one.isSupported()) << one.unsupported.join(",").toStdString();
    EXPECT_EQ(one.paymentLink().param(QStringLiteral("Defined")), QStringLiteral("TriggeredSources"));
    EXPECT_EQ(one.paymentLink().param(QStringLiteral("Amount")), QStringLiteral("1"));
    EXPECT_TRUE(costSupported(kDamage, QStringLiteral("Sac<1/Card.TriggeredSources>")));
    // Two of them is not offered.
    EXPECT_FALSE(specOf("Sac<2/Card.TriggeredSources>").isSupported());
    EXPECT_FALSE(costSupported(kDamage, QStringLiteral("Sac<2/Card.TriggeredSources>")));
    // The singular form names the one object.
    EXPECT_TRUE(specOf("Sac<1/Card.TriggeredSource>").isSupported());
    // Returning them returns every one, so nothing is picked.
    EXPECT_TRUE(costSupported(kDamage, QStringLiteral("Return<1/Card.TriggeredSources>")));
}
