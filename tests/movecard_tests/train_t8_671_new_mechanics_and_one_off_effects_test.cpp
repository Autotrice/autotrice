// t8-671: MakeCard `DefinedName$ TriggeredCard` is read (Kithkin Brinefarer); the other card references stay manual.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rng/rng_abstract.h>

RNG_Abstract *rng = nullptr;

using namespace rules;

namespace
{
QStringList reasonsOf(const char *makeCard)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") +
                         QString::fromLatin1(makeCard) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
} // namespace

TEST(T8671MakeCard, DefinedNameTriggeredCardIsRead)
{
    const QStringList r = reasonsOf("MakeCard | Conjure$ True | DefinedName$ TriggeredCard | Zone$ Hand");
    EXPECT_FALSE(r.contains("param:MakeCard.DefinedName"));
    EXPECT_FALSE(r.contains("makecard:name"));
}

TEST(T8671MakeCard, OtherCardReferencesStayManual)
{
    EXPECT_TRUE(reasonsOf("MakeCard | Conjure$ True | DefinedName$ ChosenCard | Zone$ Hand")
                    .contains("param:MakeCard.DefinedName"));
    EXPECT_TRUE(reasonsOf("MakeCard | Conjure$ True | DefinedName$ TriggeredCard | Zone$ Hand | RememberMade$ True")
                    .contains("param:MakeCard.DefinedName"));
}
