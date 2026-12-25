// KW-MIRACLE: `K:Miracle:<cost>` and a Continuous static granting `Miracle:<cost>` to cards in hand.
// Scripts are made-up cards; the static is shaped like a real Forge `S:` line.

#include <gtest/gtest.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kGrantLine =
    "Mode$ Continuous | Affected$ Card.Instant+YouOwn,Card.Sorcery+YouOwn | AffectedZone$ Hand | "
    "AddKeyword$ Miracle:2 | Description$ Each instant and sorcery card in your hand has miracle {2}.";

FaceSupport supportOfStatic(const QString &line)
{
    CardFace face;
    face.statics.append(ScriptAbility::parse(line));
    return checkSupport(face);
}

const KeywordSupport *keywordEntry(const FaceSupport &support, const QString &family)
{
    for (const KeywordSupport &entry : support.keywordLines) {
        if (entry.family == family) {
            return &entry;
        }
    }
    return nullptr;
}
} // namespace

TEST(MiracleSpecTest, PrintedMiracleParses)
{
    const AltCastSpec spec = AltCastSpec::parse(QStringLiteral("Miracle:1 W"));
    EXPECT_EQ(spec.kind, AltCastSpec::Miracle);
    EXPECT_TRUE(spec.isSupported()) << spec.reasons.join(',').toStdString();
    EXPECT_EQ(spec.cost.mana.shards.size(), 2);

    CardFace face;
    face.keywords = {QStringLiteral("Flying"), QStringLiteral("Miracle:W")};
    EXPECT_EQ(AltCastSpec::firstSupported(face, AltCastSpec::Miracle).kind, AltCastSpec::Miracle);
    EXPECT_EQ(AltCastSpec::firstSupported(face, AltCastSpec::Madness).kind, AltCastSpec::None);
}

TEST(MiracleSpecTest, MiracleWithoutACostIsNotSupported)
{
    const AltCastSpec bare = AltCastSpec::parse(QStringLiteral("Miracle"));
    EXPECT_EQ(bare.kind, AltCastSpec::Miracle);
    EXPECT_FALSE(bare.isSupported());
    EXPECT_TRUE(bare.reasons.contains(QStringLiteral("field:cost")));
    EXPECT_FALSE(AltCastSpec::parse(QStringLiteral("Miracle:2:extra")).isSupported());
}

TEST(MiracleSpecTest, KeywordLineIsRecognised)
{
    const CardScript script = CardScript::parse(
        QStringLiteral("Name:Test Wonder\nManaCost:4 W W\nTypes:Sorcery\nK:Miracle:W\nA:SP$ Draw | NumCards$ 1\n"));
    const FaceSupport support = checkSupport(script.faces[0]);
    const KeywordSupport *entry = keywordEntry(support, QStringLiteral("Miracle"));
    ASSERT_NE(entry, nullptr);
    EXPECT_TRUE(entry->recognised);
    EXPECT_TRUE(entry->parsed) << entry->reasons.join(',').toStdString();
}

TEST(MiracleSpecTest, HandGrantOfMiracleIsSupported)
{
    const ZoneKeywordGrant grant = ZoneKeywordGrant::parse(ScriptAbility::parse(QString::fromLatin1(kGrantLine)));
    EXPECT_TRUE(grant.present);
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(',').toStdString();
    EXPECT_EQ(grant.keywords, QStringList({"Miracle:2"}));
    const FaceSupport support = supportOfStatic(QString::fromLatin1(kGrantLine));
    EXPECT_TRUE(support.vetoReasons.isEmpty()) << support.vetoReasons.join(',').toStdString();
}

TEST(MiracleSpecTest, OtherHandGrantsStayManual)
{
    // Foretell in hand is read since #2791 (zone_keyword_grant_test).
    for (const char *keyword : {"Madness:ManaCost"}) {
        const QString line =
            QStringLiteral("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand | AddKeyword$ ") +
            QString::fromLatin1(keyword);
        const ZoneKeywordGrant grant = ZoneKeywordGrant::parse(ScriptAbility::parse(line));
        EXPECT_FALSE(grant.supported()) << keyword;
        const QString name = QString::fromLatin1(keyword).section(QLatin1Char(':'), 0, 0);
        EXPECT_TRUE(supportOfStatic(line).vetoReasons.contains(QStringLiteral("zone-keyword:") + name)) << keyword;
    }
    // A gate on the grant stays manual even for Miracle.
    EXPECT_FALSE(ZoneKeywordGrant::parse(ScriptAbility::parse(QStringLiteral(
                                             "Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand | "
                                             "AddKeyword$ Miracle:2 | Condition$ PlayerTurn")))
                     .supported());
}
