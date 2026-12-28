// T8-736: Mode$ MustTarget statics (Coalition Flag, Coalition Honor Guard, Standard Bearer) are supported.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kFlagLine = "S:Mode$ MustTarget | ValidSA$ Spell.OppCtrl,Activated.OppCtrl | ValidTarget$ Flagbearer | "
                        "ValidZone$ Battlefield | Description$ x\n";

bool staticSupported(const QString &line)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:W\nTypes:Creature Human Flagbearer\nPT:1/1\n") + line;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return !s.vetoedByStatic;
}
} // namespace

TEST(MustTargetSpec, TheFlagbearerStaticIsSupported)
{
    EXPECT_TRUE(staticSupported(QString::fromLatin1(kFlagLine)));
}

TEST(MustTargetSpec, AFormTheServerDoesNotRunStaysManual)
{
    EXPECT_FALSE(staticSupported(QStringLiteral(
        "S:Mode$ MustTarget | ValidSA$ Spell.OppCtrl | ValidTarget$ Flagbearer | ValidZone$ Graveyard\n")));
    EXPECT_FALSE(staticSupported(QStringLiteral(
        "S:Mode$ MustTarget | ValidSA$ Spell.OppCtrl | ValidTarget$ Flagbearer | ValidZone$ Battlefield | Foo$ 1\n")));
}
