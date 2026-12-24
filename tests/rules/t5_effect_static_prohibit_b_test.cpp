/** @file t5_effect_static_prohibit_b_test.cpp
 *  @brief T5b Effect-hosted restriction statics: CantTarget, CantSacrifice, CantPutCounter, IgnoreLegendRule and
 *         UnspentMana are read (the modes the server has no reader for stay manual). Made-up SVars.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
EffectStaticSpec parse(const QString &link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars);
}

EffectStaticSpec parseOne(const QString &staticLine, const QString &linkExtra = QString())
{
    return parse(QStringLiteral("DB$ Effect | StaticAbilities$ ST | ") + linkExtra,
                 {{QStringLiteral("ST"), staticLine}});
}

QString joined(const EffectStaticSpec &spec)
{
    return spec.reasons.join(QLatin1Char(','));
}

bool hasPrefix(const QStringList &reasons, const QString &prefix)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(prefix)) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST(T5EffectStaticProhibitB, CantTargetOnARememberedCardIsSupported)
{
    // server_cant_target.cpp reads an Effect's CantTarget line beside the board's.
    const EffectStaticSpec spec =
        parseOne(QStringLiteral("Mode$ CantTarget | ValidTarget$ Card.IsRemembered | ValidSA$ Spell"),
                 QStringLiteral("RememberObjects$ Targeted"));
    EXPECT_TRUE(spec.supported()) << joined(spec).toStdString();
    // A param the printed reader can't take keeps its own reason, not the generic mode one.
    const EffectStaticSpec odd =
        parseOne(QStringLiteral("Mode$ CantTarget | ValidTarget$ Card.IsRemembered | Bogus$ 1"),
                 QStringLiteral("RememberObjects$ Targeted"));
    EXPECT_FALSE(odd.supported());
    EXPECT_TRUE(hasPrefix(odd.reasons, QStringLiteral("static:CantTarget:"))) << joined(odd).toStdString();
    // A gate that reads the Effect's source can't be judged later from the table.
    const EffectStaticSpec gated =
        parseOne(QStringLiteral("Mode$ CantTarget | ValidTarget$ Card.IsRemembered | IsPresent$ Creature.Self"),
                 QStringLiteral("RememberObjects$ Targeted"));
    EXPECT_FALSE(gated.supported());
    EXPECT_TRUE(gated.reasons.contains(QStringLiteral("static:CantTarget:condition"))) << joined(gated).toStdString();
}

TEST(T5EffectStaticProhibitB, CantSacrificeIsSupported)
{
    // server_cant_actions.cpp anyStatic visits an Effect's CantSacrifice line beside the board's.
    const EffectStaticSpec plain =
        parseOne(QStringLiteral("Mode$ CantSacrifice | ValidCard$ Card.IsRemembered | ForCost$ True"),
                 QStringLiteral("RememberObjects$ Targeted"));
    EXPECT_TRUE(plain.supported()) << joined(plain).toStdString();
    const EffectStaticSpec odd =
        parseOne(QStringLiteral("Mode$ CantSacrifice | ValidCard$ Card.IsRemembered | Bogus$ 1"),
                 QStringLiteral("RememberObjects$ Targeted"));
    EXPECT_FALSE(odd.supported());
    EXPECT_TRUE(odd.reasons.contains(QStringLiteral("static:mode.CantSacrifice"))) << joined(odd).toStdString();
    EXPECT_TRUE(hasPrefix(odd.reasons, QStringLiteral("static:CantSacrifice:"))) << joined(odd).toStdString();
    // A gate that reads the Effect's source can't be judged later from the table.
    const EffectStaticSpec gated =
        parseOne(QStringLiteral("Mode$ CantSacrifice | ValidCard$ Card.IsRemembered | IsPresent$ Creature.Self"),
                 QStringLiteral("RememberObjects$ Targeted"));
    EXPECT_FALSE(gated.supported());
    EXPECT_TRUE(gated.reasons.contains(QStringLiteral("static:CantSacrifice:condition")))
        << joined(gated).toStdString();
}

TEST(T5EffectStaticProhibitB, CantPutCounterAndIgnoreLegendRuleAreSupported)
{
    // Both are read from an Effect's lines by server_cant_actions.cpp anyStatic.
    const EffectStaticSpec counter =
        parseOne(QStringLiteral("Mode$ CantPutCounter | ValidCard$ Card.IsRemembered | CounterType$ P1P1"),
                 QStringLiteral("RememberObjects$ Targeted"));
    EXPECT_TRUE(counter.supported()) << joined(counter).toStdString();
    const EffectStaticSpec legend = parseOne(QStringLiteral("Mode$ IgnoreLegendRule | ValidCard$ Card.IsRemembered"),
                                             QStringLiteral("RememberObjects$ Targeted"));
    EXPECT_TRUE(legend.supported()) << joined(legend).toStdString();
    // A remembered set the link never made stays manual.
    const EffectStaticSpec unheld = parseOne(QStringLiteral("Mode$ IgnoreLegendRule | ValidCard$ Card.IsRemembered"));
    EXPECT_FALSE(unheld.supported());
    EXPECT_TRUE(unheld.reasons.contains(QStringLiteral("static:remembered"))) << joined(unheld).toStdString();
}

TEST(T5EffectStaticProhibitB, CantPhaseIsSupported)
{
    // #2483: CantPhaseIn / CantPhaseOut are read from an Effect's lines like CantSacrifice.
    for (const char *mode : {"CantPhaseIn", "CantPhaseOut"}) {
        const EffectStaticSpec spec =
            parseOne(QStringLiteral("Mode$ %1 | ValidCard$ Card.IsRemembered").arg(QLatin1String(mode)),
                     QStringLiteral("RememberObjects$ Targeted"));
        EXPECT_TRUE(spec.supported()) << mode << ": " << joined(spec).toStdString();
        const EffectStaticSpec unheld =
            parseOne(QStringLiteral("Mode$ %1 | ValidCard$ Card.IsRemembered").arg(QLatin1String(mode)));
        EXPECT_FALSE(unheld.supported()) << mode;
    }
}

TEST(T5EffectStaticProhibitB, UnspentManaKnownShapeIsSupported)
{
    // server_game.cpp unspentManaFor reads an Effect's UnspentMana line: only the shape it can run is accepted.
    const EffectStaticSpec plain = parseOne(QStringLiteral("Mode$ UnspentMana | ValidPlayer$ You | ManaType$ Red"));
    EXPECT_TRUE(plain.supported()) << joined(plain).toStdString();
    const EffectStaticSpec opponent = parseOne(QStringLiteral("Mode$ UnspentMana | ValidPlayer$ Opponent"));
    EXPECT_FALSE(opponent.supported());
    EXPECT_TRUE(hasPrefix(opponent.reasons, QStringLiteral("static:UnspentMana:"))) << joined(opponent).toStdString();
    const EffectStaticSpec odd = parseOne(QStringLiteral("Mode$ UnspentMana | Bogus$ 1"));
    EXPECT_FALSE(odd.supported());
    EXPECT_TRUE(hasPrefix(odd.reasons, QStringLiteral("static:UnspentMana:"))) << joined(odd).toStdString();
}

TEST(T5EffectStaticProhibitB, ModesTheServerAlreadyReadsStaySupported)
{
    EXPECT_TRUE(parseOne(QStringLiteral("Mode$ CantBeCast | ValidCard$ Card.IsRemembered | Caster$ You"),
                         QStringLiteral("RememberObjects$ Targeted"))
                    .supported());
    EXPECT_TRUE(parseOne(QStringLiteral("Mode$ CantGainLife | ValidPlayer$ You")).supported());
    EXPECT_TRUE(parseOne(QStringLiteral("Mode$ CantPlayLand | Player$ You")).supported());
}

TEST(T5EffectStaticProhibitB, EffectHostedUntapOtherPlayerIsRead)
{
    // #2379: the untap step reads UntapOtherPlayer from Effect statics as well as printed ones.
    const EffectStaticSpec spec = parseOne(QStringLiteral("Mode$ UntapOtherPlayer | ValidCard$ Creature.YouCtrl"));
    EXPECT_TRUE(spec.supported()) << joined(spec).toStdString();
}

TEST(T5EffectStaticProhibitB, ModesWithoutAServerReaderStayManual)
{
    // No server reader enforces these from an Effect's statics yet, so hosting them stays manual with the mode reason
    // rather than running a static nothing applies.
    const QList<QPair<QString, QString>> cases = {
        {QStringLiteral("IgnoreHexproof"), QStringLiteral("Mode$ IgnoreHexproof")},
        {QStringLiteral("IgnoreShroud"), QStringLiteral("Mode$ IgnoreShroud")},
        {QStringLiteral("CantTransform"), QStringLiteral("Mode$ CantTransform")},
        {QStringLiteral("CanAdapt"), QStringLiteral("Mode$ CanAdapt")},
        {QStringLiteral("CantBecomeMonarch"), QStringLiteral("Mode$ CantBecomeMonarch")},
        {QStringLiteral("AlternativeCost"),
         QStringLiteral("Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | Cost$ 1")},
    };
    for (const auto &[api, line] : cases) {
        const EffectStaticSpec spec = parseOne(line);
        EXPECT_FALSE(spec.supported()) << line.toStdString();
        EXPECT_TRUE(spec.reasons.contains(QStringLiteral("static:mode.") + api))
            << line.toStdString() << ": " << joined(spec).toStdString();
    }
    // Panharmonicon is read for the cards the Effect remembers (#3272); any other line keeps its own reason.
    const EffectStaticSpec doubler =
        parseOne(QStringLiteral("Mode$ Panharmonicon | ValidMode$ ChangesZone | ValidCard$ Creature.YouCtrl"));
    EXPECT_FALSE(doubler.supported());
    EXPECT_TRUE(doubler.reasons.contains(QStringLiteral("static:Panharmonicon"))) << joined(doubler).toStdString();
}
