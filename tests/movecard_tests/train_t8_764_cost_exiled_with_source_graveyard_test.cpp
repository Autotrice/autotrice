// t8-764: a trigger Cost$ `ExiledMoveToGrave<N/Card.ExiledWithSource/...>` moves the cards this source exiled from
// exile into their owners' graveyards. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/unless_spec.h>

using namespace rules;

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
const char *kEnters = "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | "
                      "Execute$ TrigX | TriggerDescription$ x\n";

QStringList costReasons(const QString &cost)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") +
                         QString::fromLatin1(kEnters) + QStringLiteral("SVar:TrigX:AB$ Draw | NumCards$ 1 | Cost$ ") +
                         cost + QLatin1Char('\n');
    const CardFace face = CardScript::parse(text).faces[0];
    return face.triggers.isEmpty() ? QStringList{QStringLiteral("(no trigger)")}
                                   : checkTriggerLine(face, face.triggers[0]);
}

UnlessSpec specOf(const QString &cost)
{
    const ScriptAbility link =
        UnlessSpec::fromTriggerCost(ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ ") + cost));
    return UnlessSpec::parse(link, nullptr);
}
} // namespace

TEST(T8CostExiledWithSourceGraveyard, ExiledWithSourcePicksTheSourcesExiledCards)
{
    const QString cost = QStringLiteral("ExiledMoveToGrave<1/Card.ExiledWithSource/card exiled with CARDNAME>");
    const UnlessSpec spec = specOf(cost);
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    ASSERT_TRUE(spec.hasPart);
    const ScriptAbility pay = spec.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(pay.param(QStringLiteral("Origin")), QStringLiteral("Exile"));
    EXPECT_EQ(pay.param(QStringLiteral("Destination")), QStringLiteral("Graveyard"));
    EXPECT_EQ(pay.param(QStringLiteral("ChangeType")), QStringLiteral("Card.ExiledWithSource"));
    EXPECT_TRUE(costReasons(cost).isEmpty()) << costReasons(cost).join(",").toStdString();
}

TEST(T8CostExiledWithSourceGraveyard, OtherSelectorsStayRefused)
{
    EXPECT_FALSE(specOf(QStringLiteral("ExiledMoveToGrave<1/Card.YouOwn/card>")).isSupported());
    EXPECT_FALSE(specOf(QStringLiteral("ExiledMoveToGrave<1/Card.ExiledWithSource+YouOwn/card>")).isSupported());
    EXPECT_FALSE(specOf(QStringLiteral("ExiledMoveToGrave<X/Card.ExiledWithSource/card>")).isSupported());
}
