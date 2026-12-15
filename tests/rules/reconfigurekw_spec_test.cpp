// KW-RECONFIGURE: `K:Reconfigure:<cost>` is expanded into a gated Attach, a gated Unattach and a "not a creature while
// attached" static, all of which the support check accepts. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardScript parseCard(const char *keywords)
{
    return CardScript::parse(QStringLiteral("Name:Test Blade\nManaCost:2\nTypes:Artifact Creature Equipment Construct\n"
                                            "PT:2/2\n") +
                             QString::fromLatin1(keywords) + QLatin1Char('\n'));
}

const KeywordSupport *reconfigure(const FaceSupport &s)
{
    for (const KeywordSupport &k : s.keywordLines) {
        if (k.family == QLatin1String("Reconfigure")) {
            return &k;
        }
    }
    return nullptr;
}
} // namespace

TEST(ReconfigurekwSpecTest, ParsesPlainCost)
{
    QString cost;
    ASSERT_TRUE(AttachSpec::parseReconfigure("Reconfigure:2 R", cost));
    EXPECT_EQ(cost, "2 R");
    EXPECT_TRUE(AttachSpec::parseReconfigure("Reconfigure:5", cost));
    EXPECT_FALSE(AttachSpec::parseReconfigure("Reconfigure", cost));
    EXPECT_FALSE(AttachSpec::parseReconfigure("Reconfigure:", cost));
    EXPECT_FALSE(AttachSpec::parseReconfigure("Reconfigure:2:extra", cost));
    EXPECT_FALSE(AttachSpec::parseReconfigure("Reconfigure:2 | X$ 1", cost));
    EXPECT_FALSE(AttachSpec::parseReconfigure("Equip:2", cost));
}

TEST(ReconfigurekwSpecTest, ExpandsIntoAttachUnattachAndStatic)
{
    const CardScript script = parseCard("K:Reconfigure:3");
    const CardFace &face = script.faces[0];
    ASSERT_EQ(face.abilities.size(), 2);
    EXPECT_EQ(face.abilities[0].api, "Attach");
    EXPECT_EQ(face.abilities[0].param("Cost"), "3");
    EXPECT_EQ(face.abilities[0].param("ValidTgts"), "Creature.YouCtrl+Other");
    EXPECT_EQ(face.abilities[0].param("SorcerySpeed"), "True");
    EXPECT_EQ(face.abilities[1].api, "Unattach");
    EXPECT_EQ(face.abilities[1].param("Defined"), "Self");
    EXPECT_EQ(face.abilities[1].param("SorcerySpeed"), "True");
    ASSERT_EQ(face.statics.size(), 1);
    EXPECT_EQ(face.statics[0].param("RemoveType"), "Creature");
}

TEST(ReconfigurekwSpecTest, NoKeywordNoExpansion)
{
    const CardScript script = parseCard("K:Equip:3");
    EXPECT_TRUE(script.faces[0].statics.isEmpty());
    EXPECT_EQ(script.faces[0].abilities.size(), 0);
}

TEST(ReconfigurekwSpecTest, WholeFaceIsSupported)
{
    const CardScript script = parseCard("K:Reconfigure:3");
    const FaceSupport s = checkSupport(script.faces[0]);
    const KeywordSupport *k = reconfigure(s);
    ASSERT_NE(k, nullptr);
    EXPECT_TRUE(k->recognised);
    EXPECT_TRUE(k->reasons.isEmpty()) << k->reasons.join(",").toStdString();
    ASSERT_EQ(s.abilities.size(), 2);
    for (const AbilitySupport &a : s.abilities) {
        EXPECT_EQ(a.source.toStdString() + ":" + a.reasons.join(",").toStdString(), a.source.toStdString() + ":");
    }
    EXPECT_FALSE(s.abilitiesVetoed) << s.vetoReasons.join(",").toStdString();
}

TEST(ReconfigurekwSpecTest, ColouredCostIsSupported)
{
    const FaceSupport s = checkSupport(parseCard("K:Reconfigure:2 R").faces[0]);
    ASSERT_NE(reconfigure(s), nullptr);
    EXPECT_TRUE(reconfigure(s)->reasons.isEmpty());
    ASSERT_EQ(s.abilities.size(), 2);
    EXPECT_TRUE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[1].supported);
}

TEST(ReconfigurekwSpecTest, OddCostStaysManual)
{
    const CardScript script = parseCard("K:Reconfigure:2:extra");
    EXPECT_EQ(script.faces[0].abilities.size(), 0); // nothing expanded
    const FaceSupport s = checkSupport(script.faces[0]);
    ASSERT_NE(reconfigure(s), nullptr);
    EXPECT_EQ(reconfigure(s)->reasons, QStringList{"keyword:Reconfigure.cost"});
}

TEST(ReconfigurekwSpecTest, UnsupportedUnattachShapesRefused)
{
    const auto unattach = [](const char *line) {
        const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact Equipment\nA:AB$ ") +
                             QString::fromLatin1(line) + QLatin1Char('\n');
        const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
        return s.abilities.size() == 1 && s.abilities[0].supported;
    };
    EXPECT_TRUE(unattach("Unattach | Cost$ 1 | Defined$ Self | SorcerySpeed$ True"));
    EXPECT_FALSE(unattach("Unattach | Cost$ 1 | Defined$ Enchanted"));
    EXPECT_FALSE(unattach("Unattach | Cost$ 1 | Defined$ Self | Bogus$ 1"));
}
