// T8-013-REPLACEMENT-BODIES-DAMAGEDONE-PART-2: the replacement body allowlist is one event-keyed table, and a
// refused body is labelled by the first body API the event's reader does not plan. Made-up cards only (Forge's
// syntax, no real card scripts).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
struct Parsed
{
    CardFace face;
    ReplacementSpec spec;
};

Parsed parseCard(const QString &line, const QMap<QString, QString> &svars)
{
    Parsed p;
    p.face.replacements.append(ScriptAbility::parse(line));
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        p.face.svars.insert(it.key(), it.value());
    }
    p.spec = ReplacementSpec::parse(p.face, p.face.replacements[0]);
    return p;
}
} // namespace

TEST(T8_013ReplacementBodiesDamageDone, ADrawKeepsTheLinksItsGatePlans)
{
    // The Draw row of the table is the draw gate's links, so a life-gain link is supported there.
    const Parsed p = parseCard(QStringLiteral("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | "
                                             "ReplaceWith$ Body"),
                               {{QStringLiteral("Body"), QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ 1")}});
    ASSERT_TRUE(p.spec.runChain.has_value());
    EXPECT_TRUE(p.spec.bodySupported(p.face));
}

TEST(T8_013ReplacementBodiesDamageDone, AnotherEventDoesNotGetTheDrawLinks)
{
    // The same body on a Moved line: the common row has no GainLife, so it is refused and named by its API.
    const Parsed p = parseCard(QStringLiteral("Event$ Moved | ActiveZones$ Battlefield | ReplaceWith$ Body"),
                               {{QStringLiteral("Body"), QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ 1")}});
    EXPECT_EQ(p.spec.kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(p.spec.label, QStringLiteral("Moved.GainLife"));
}

TEST(T8_013ReplacementBodiesDamageDone, ADamageDoneChainStillRunsItsLinks)
{
    // The DamageDone row keeps the links the damage chain reader plans (here a life gain of the damage amount).
    const Parsed p = parseCard(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                             "ReplaceWith$ Body"),
                               {{QStringLiteral("Body"), QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ X")},
                                {QStringLiteral("X"), QStringLiteral("ReplaceCount$DamageAmount")}});
    EXPECT_EQ(p.spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_TRUE(p.spec.bodySupported(p.face));
}

TEST(T8_013ReplacementBodiesDamageDone, AnUnplannedLinkIsNamedByItsApi)
{
    // A ReplaceEffect link the chain reader has no branch for groups every card that needs it under one label.
    const Parsed p = parseCard(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                             "ReplaceWith$ Body"),
                               {{QStringLiteral("Body"),
                                 QStringLiteral("DB$ ReplaceEffect | VarName$ Amount | VarValue$ 3")}});
    EXPECT_EQ(p.spec.kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(p.spec.label, QStringLiteral("DamageDone.body:ReplaceEffect"));
}

TEST(T8_013ReplacementBodiesDamageDone, TheFirstUnplannedLinkNamesTheRefusal)
{
    // The first link is planned, the second is not: the label names the second one, not the body's SVar.
    const Parsed p = parseCard(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                             "ReplaceWith$ Body"),
                               {{QStringLiteral("Body"),
                                 QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ Next")},
                                {QStringLiteral("Next"), QStringLiteral("DB$ LoseLife | Defined$ You | LifeAmount$ 1")}});
    EXPECT_EQ(p.spec.kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(p.spec.label, QStringLiteral("DamageDone.body:LoseLife"));
}

TEST(T8_013ReplacementBodiesDamageDone, ADrawLabelsTheFailingLink)
{
    // The draw row names the first link it cannot plan, not the body's SVar, wherever it sits in the chain.
    const Parsed p = parseCard(QStringLiteral("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | "
                                             "ReplaceWith$ Body"),
                               {{QStringLiteral("Body"),
                                 QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ Next")},
                                {QStringLiteral("Next"), QStringLiteral("DB$ MadeUpApi | Defined$ You")}});
    EXPECT_EQ(p.spec.kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(p.spec.label, QStringLiteral("Draw.MadeUpApi"));
}

TEST(T8_013ReplacementBodiesDamageDone, AFailureInsideAPlannedLinkKeepsTheBodyName)
{
    // GainLife is planned by the damage chain, but an amount it can't work out is a link-level failure: the label
    // stays the body's name so the mechanism's group is not split by one card's SVar.
    const Parsed p = parseCard(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                             "ReplaceWith$ Body"),
                               {{QStringLiteral("Body"),
                                 QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ NoSuchSVar")}});
    EXPECT_NE(p.spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(p.spec.label, QStringLiteral("DamageDone.Body"));
}
