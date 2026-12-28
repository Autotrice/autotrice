// t8-674: Counter RememberSplicedOntoCounteredSpell$ (Minamo's Meddling): the cards spliced onto the countered
// spell, which the discard reads by name. The resolve is tested in t8_568_splice_run_the_spliced_text_test.cpp.
// The other reasons of the slice stay manual (see the PR); the near misses below pin that they are still refused.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &script)
{
    const FaceSupport s = checkSupport(CardScript::parse(script).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out.append(a.reasons);
    }
    out.append(s.vetoReasons);
    out.removeDuplicates();
    return out;
}

const QString kMeddling = QStringLiteral(
    "Name:Test Meddling\nManaCost:2 U U\nTypes:Instant\n"
    "A:SP$ Counter | TargetType$ Spell | TgtPrompt$ Select target spell | ValidTgts$ Card | SubAbility$ DBDisCard | "
    "RememberSplicedOntoCounteredSpell$ True\n"
    "SVar:DBDisCard:DB$ Discard | Defined$ TargetedController | DiscardValid$ Card.sharesNameWith Remembered | "
    "Mode$ RevealDiscardAll | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
} // namespace

TEST(T8_674RememberResults, SplicedOntoCounteredSpellIsRead)
{
    const QStringList reasons = reasonsOf(kMeddling);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8_674RememberResults, OtherCounterParamsStayManual)
{
    QString script = kMeddling;
    script.replace(QStringLiteral("RememberSplicedOntoCounteredSpell$ True"),
                   QStringLiteral("RememberSplicedOntoCounteredSpell$ True | SpliceCount$ 2"));
    const QStringList reasons = reasonsOf(script);
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Counter.SpliceCount"))) << reasons.join(",").toStdString();
}
