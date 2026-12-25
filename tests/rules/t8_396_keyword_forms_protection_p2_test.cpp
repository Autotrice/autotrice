// T8-396: Protection keyword forms (part 2). Protection from the holder's own colours (`cardColors`) and from the
// colours of the permanents its "you" controls (`colorsYouCtrl`, `Card.ColorsYouCtrl` with the host exception) are
// read by ProtectionSpec against facts of the holder; without the holder they answer Unknown. Scripts are the real
// card shapes, not card names.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/protection_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &body)
{
    const CardScript script =
        CardScript::parse(QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n") + body);
    return checkSupport(script.faces[0]).vetoReasons;
}

CardFacts coloured(const QStringList &colors)
{
    CardFacts facts;
    facts.colorsKnown = true;
    facts.colors = colors;
    return facts;
}

ProtectionHolder holder(const QStringList &own, const QStringList &you)
{
    ProtectionHolder h;
    h.colorsKnown = h.youColorsKnown = true;
    h.colors = own;
    h.youColors = you;
    return h;
}
} // namespace

TEST(T8_396ProtectionP2, OwnColoursAreGrantable)
{
    EXPECT_TRUE(isGrantableParamKeyword(QStringLiteral("Protection from cardColors")));
    const QStringList reasons = reasonsOf(
        QStringLiteral("S:Mode$ Continuous | Affected$ Creature | AddKeyword$ Protection from cardColors\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8_396ProtectionP2, ColoursYouControlAreGrantable)
{
    EXPECT_TRUE(isGrantableParamKeyword(QStringLiteral("Protection from colorsYouCtrl")));
    EXPECT_TRUE(reasonsOf(QStringLiteral(
                              "S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Protection from colorsYouCtrl\n"))
                    .isEmpty());
    EXPECT_TRUE(isGrantableParamKeyword(
        QStringLiteral("Protection:Card.ColorsYouCtrl:colorsYouCtrl:Card.CardUID_HostCardUID")));
}

TEST(T8_396ProtectionP2, OwnColoursMatchOnlySourcesSharingAColour)
{
    const ProtectionSpec spec = ProtectionSpec::parse(QStringLiteral("Protection from cardColors"));
    ASSERT_TRUE(spec.present);
    const ProtectionHolder h = holder({QStringLiteral("Red")}, {});
    EXPECT_EQ(spec.matches(coloured({QStringLiteral("Red"), QStringLiteral("Blue")}), &h), Match::Yes);
    EXPECT_EQ(spec.matches(coloured({QStringLiteral("Blue")}), &h), Match::No);
    EXPECT_EQ(spec.matches(coloured({}), &h), Match::No);
    EXPECT_EQ(spec.matches(CardFacts(), &h), Match::Unknown);
    EXPECT_EQ(spec.matches(coloured({QStringLiteral("Red")}), nullptr), Match::Unknown);
}

TEST(T8_396ProtectionP2, YouCtrlColoursReadTheControlledColours)
{
    const ProtectionSpec spec = ProtectionSpec::parse(QStringLiteral("Protection from colorsYouCtrl"));
    ASSERT_TRUE(spec.present);
    const ProtectionHolder h = holder({}, {QStringLiteral("Green"), QStringLiteral("White")});
    EXPECT_EQ(spec.matches(coloured({QStringLiteral("White")}), &h), Match::Yes);
    EXPECT_EQ(spec.matches(coloured({QStringLiteral("Black")}), &h), Match::No);
    ProtectionHolder unknown = h;
    unknown.youColorsKnown = false;
    EXPECT_EQ(spec.matches(coloured({QStringLiteral("White")}), &unknown), Match::Unknown);
}

TEST(T8_396ProtectionP2, HostExceptionExemptsTheGrantingAura)
{
    const ProtectionSpec spec = ProtectionSpec::parse(
        QStringLiteral("Protection:Card.ColorsYouCtrl:colorsYouCtrl:Card.CardUID_HostCardUID"));
    ASSERT_TRUE(spec.present);
    EXPECT_TRUE(spec.hostException);
    const ProtectionHolder h = holder({}, {QStringLiteral("White")});
    CardFacts aura = coloured({QStringLiteral("White")});
    EXPECT_EQ(spec.matches(aura, &h), Match::Yes);
    aura.isSource = true;
    EXPECT_EQ(spec.matches(aura, &h), Match::No);
}

TEST(T8_396ProtectionP2, UnreadDefinedQualitiesStayManual)
{
    for (const char *k : {"Protection from NotCommanderColorID", "Protection from EachCMCAmongDefined",
                          "Protection:Creature.NotedType"}) {
        EXPECT_FALSE(isGrantableParamKeyword(QString::fromLatin1(k))) << k;
    }
}
